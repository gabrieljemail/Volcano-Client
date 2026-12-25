#include "MeshingThread.hpp"
#include "../../CrashReporter.hpp"
#include "../../game/WorldIngest.hpp"
#include "ChunkMesher.hpp"
#include "models/ChunkSection.hpp"
#include "../misc/NonCubicMesher.hpp"
#include "Logger.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <unordered_map>
#include <mutex>
#include <unordered_set>
#include <utility>

namespace Volcano {

namespace {

// Meshes one section (both the cube and non-cubic passes) and upserts the
// three render-list maps by SectionKey
struct SectionMeshTiming { double cubeMs; double nonCubicMs; bool retry; };

SectionMeshTiming MeshAndUpsertSection(Application* state, const TextureManager* textureManager,
    const Chunk& chunk, const SectionKey& key)
{
    auto meshStart = std::chrono::steady_clock::now();
    Mesh mesh = ChunkMesher::MeshChunkSection(chunk, *state->world, *textureManager, key.sectionY);
    auto cubeDone = std::chrono::steady_clock::now();
    NonCubicMesher::ChunkMeshes nonCubicMeshes =
        NonCubicMesher::MeshChunkSection(chunk, *state->world, *textureManager, key.sectionY);
    mesh.fadeStart = chunk.GetFadeStart();
    nonCubicMeshes.cutout.fadeStart = chunk.GetFadeStart();
    nonCubicMeshes.translucent.fadeStart = chunk.GetFadeStart();
    auto meshDone = std::chrono::steady_clock::now();

    // A section that came back with nothing to draw (e.g. the last block in
    // it was just broken) gets its map entry erased instead of replaced -
    // otherwise a zero-count Mesh would sit in the render list forever
    // (harmless to draw, but never cleaned up, and would look like a stale
    // slab allocation if anyone went looking).
    //
    // Whatever mesh this replaces or erases hands its slab regions back
    // (SlabBuffer::Free delays actual reuse until no in-flight frame can
    // still be drawing it) - without this every remesh leaked its old
    // region and the slabs filled up from edits/light updates alone.
    auto upsert = [&](std::mutex& mutex, std::unordered_map<SectionKey, Mesh, SectionKeyHash>& list, const Mesh& m)
    {
        // Out of slab space: leave the section's current mesh drawing (stale but
        // present) rather than erasing it - the caller retries.
        if (m.allocationFailed) return;
        std::lock_guard<std::mutex> lock(mutex);
        auto existing = list.find(key);
        if (existing != list.end()) ReleaseMeshSlabs(existing->second);
        if (m.vertexCount > 0) list.insert_or_assign(key, m);
        else if (existing != list.end()) list.erase(existing);
        state->meshListGeneration++;
    };
    upsert(state->renderListMutex, state->renderList, mesh);
    upsert(state->nonCubicRenderListMutex, state->nonCubicRenderList, nonCubicMeshes.cutout);
    upsert(state->translucentRenderListMutex, state->translucentRenderList, nonCubicMeshes.translucent);

    const bool retry = mesh.allocationFailed || nonCubicMeshes.cutout.allocationFailed
        || nonCubicMeshes.translucent.allocationFailed;

    SectionMeshTiming timing{
        std::chrono::duration<double, std::milli>(cubeDone - meshStart).count(),
        std::chrono::duration<double, std::milli>(meshDone - cubeDone).count(),
        retry
    };

    // Smoothed for the debug HUD, which is the only reader
    if (state->debugHudVisible)
    {
        float total = static_cast<float>(timing.cubeMs + timing.nonCubicMs);
        float previous = state->timings.meshMs.load();
        state->timings.meshMs.store(previous + (total - previous) * 0.05f);
    }
    return timing;
}

// The threads that do the meshing. The meshing thread below (the master) decides what needs meshing and applies
// everything that writes the world; these run MeshAndUpsertSection for the sections it submits, a few at a time.
//
// A section is queued at most once: submitting one that is already waiting just joins that job (it will read the
// newest blocks anyway), and submitting one that is running is rerun when it finishes, so two jobs never mesh the same
// section at once and an older result can't land over a newer one. Jobs for edits run before jobs for loading chunks.
//
// Gate() stops workers from starting jobs and waits for the running ones: the master gates before it writes blocks,
// light or the chunk list, so a worker never reads a chunk that is changing or being freed.
class MeshWorkerPool
{
public:
    using Process = std::function<void(const SectionKey&)>;

    MeshWorkerPool(size_t count, Process processIn) : process(std::move(processIn))
    {
        for (size_t i = 0; i < count; i++)
        {
            threads.emplace_back([this](std::stop_token token)
            {
                CrashReporter::InstallForThread();
                Run(token);
            });
        }
    }

    ~MeshWorkerPool()
    {
        for (std::jthread& thread : threads) thread.request_stop();
        work.notify_all();
        threads.clear(); // Joins.
    }

    void Submit(const SectionKey& key, bool high, std::function<void()> done = {})
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (auto active = running.find(key); active != running.end())
            {
                active->second.rerun = true;
                if (done) active->second.done.push_back(std::move(done));
                return;
            }
            if (auto waiting = queued.find(key); waiting != queued.end())
            {
                if (done) waiting->second.push_back(std::move(done));
                if (!high || waiting->second.high) return;
                waiting->second.high = true; // Also queue it with the edits, which run first.
                highQueue.push_back(key);
            }
            else
            {
                Pending pending;
                pending.high = high;
                if (done) pending.done.push_back(std::move(done));
                queued.emplace(key, std::move(pending));
                (high ? highQueue : normalQueue).push_back(key);
            }
        }
        work.notify_one();
    }

    // No new job starts until Ungate(); returns once the running ones are done.
    void Gate()
    {
        std::unique_lock<std::mutex> lock(mutex);
        gated = true;
        idle.wait(lock, [this] { return inFlight == 0; });
    }

    void Ungate()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            gated = false;
        }
        work.notify_all();
    }

    size_t Queued()
    {
        std::lock_guard<std::mutex> lock(mutex);
        return queued.size();
    }

    size_t WorkerCount() const { return threads.size(); }

private:
    struct Pending
    {
        bool high = false;
        std::vector<std::function<void()>> done;
        void push_back(std::function<void()> callback) { done.push_back(std::move(callback)); }
    };
    struct Running
    {
        bool rerun = false;
        std::vector<std::function<void()>> done; // Of submits that came in while it ran; run after the rerun.
    };

    void Run(std::stop_token token)
    {
        std::unique_lock<std::mutex> lock(mutex);
        while (true)
        {
            work.wait(lock, token, [this] { return !gated && (!highQueue.empty() || !normalQueue.empty()); });
            if (token.stop_requested()) return;

            std::deque<SectionKey>& source = !highQueue.empty() ? highQueue : normalQueue;
            SectionKey key = source.front();
            source.pop_front();
            auto waiting = queued.find(key);
            if (waiting == queued.end()) continue; // Already taken through its other queue entry.
            Pending pending = std::move(waiting->second);
            queued.erase(waiting);
            running.emplace(key, Running{});
            inFlight++;

            lock.unlock();
            try
            {
                process(key);
            }
            catch (const std::exception& e)
            {
                Log::Error(std::string("[MESH] A mesh worker failed: ") + e.what());
            }
            for (std::function<void()>& callback : pending.done) callback();
            lock.lock();

            inFlight--;
            Running finished = std::move(running.extract(key).mapped());
            if (finished.rerun)
            {
                Pending again;
                again.high = true;
                again.done = std::move(finished.done);
                queued.emplace(key, std::move(again));
                highQueue.push_back(key);
                work.notify_one();
            }
            if (inFlight == 0) idle.notify_all();
        }
    }

    Process process;
    std::mutex mutex;
    std::condition_variable_any work;
    std::condition_variable idle;
    std::deque<SectionKey> highQueue;
    std::deque<SectionKey> normalQueue;
    std::unordered_map<SectionKey, Pending, SectionKeyHash> queued;
    std::unordered_map<SectionKey, Running, SectionKeyHash> running;
    size_t inFlight = 0;
    bool gated = false;
    std::vector<std::jthread> threads; // Last, so they stop before what they use is destroyed.
};

MeshingThread* activeMeshing = nullptr; // The thread pauseMeshingHook acts on.

} // namespace

void ReleaseMeshSlabs(const Mesh& mesh)
{
    if (!ChunkMesher::ReleaseMesh(mesh)) NonCubicMesher::ReleaseMesh(mesh);
}

MeshingThread::MeshingThread(Application* stateIn, const TextureManager* textureManagerIn)
    : state(stateIn), textureManager(textureManagerIn)
{
    // Application::ResetWorldState can't include the meshers itself (NetDiag
    // builds Application without them), so it calls through this hook.
    releaseMeshSlabsHook = &ReleaseMeshSlabs;

    // Clearing the world (disconnect, server switch) frees chunks a section being meshed still references, so
    // ResetWorldState parks this thread around it.
    activeMeshing = this;
    pauseMeshingHook = [](bool pause)
    {
        if (activeMeshing == nullptr) return;
        if (pause) activeMeshing->Pause();
        else activeMeshing->Resume();
    };
}

MeshingThread::~MeshingThread()
{
    pauseMeshingHook = nullptr;
    activeMeshing = nullptr;
}

void MeshingThread::Start()
{
    worker = std::jthread([this](std::stop_token st) { CrashReporter::InstallForThread(); ThreadEntry(st); });
}

void MeshingThread::RequestStop()
{
    worker.request_stop();
}

void MeshingThread::Stop()
{
    worker.request_stop();
    if (worker.joinable()) worker.join();
}

void MeshingThread::Pause()
{
    if (!worker.joinable()) return;
    pauseRequested.store(true);
    while (!paused.load() && worker.joinable() && !state->shouldClose)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void MeshingThread::Resume()
{
    pauseRequested.store(false);
    // Let the worker leave its parked state so an immediate Pause() waits properly.
    while (paused.load() && worker.joinable() && !state->shouldClose)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void MeshingThread::ThreadEntry(std::stop_token stopToken)
{
    Log::Info("Meshing thread created.");

    // Sections whose last mesh couldn't get slab space (see SectionMeshTiming::
    // retry), with when to try again. A short delay lets frees land and keeps a
    // full slab from turning into a busy loop. Moved back into
    // NetworkInbox::dirtySections below once due.
    constexpr auto RETRY_DELAY = std::chrono::milliseconds(250);
    std::vector<std::pair<SectionKey, std::chrono::steady_clock::time_point>> retryQueue;

    // Sections a worker couldn't mesh for want of slab space, handed back to this thread to retry.
    std::mutex workerRetryMutex;
    std::vector<SectionKey> workerRetries;

    // How many sections mesh at once. Graphics.MeshWorkers = 0 picks from the core count, leaving two for the render and
    // network threads.
    uint32_t configuredWorkers = 0;
    if (state->config != nullptr) configuredWorkers = std::get<uint32_t>(state->config->Get("Graphics.MeshWorkers", 0u));
    const size_t workerCount = configuredWorkers > 0
        ? configuredWorkers
        : std::clamp<size_t>(std::thread::hardware_concurrency() > 2 ? std::thread::hardware_concurrency() - 2 : 1, 1, 6);

    MeshWorkerPool pool(workerCount, [&](const SectionKey& key)
    {
        // The chunk is looked up when the job runs, so it meshes whatever is there now; gone means skip it.
        const Chunk* chunk = state->world->GetChunk(key.chunkX, key.chunkZ);
        if (chunk == nullptr) return;
        SectionMeshTiming timing = MeshAndUpsertSection(state, textureManager, *chunk, key);
        if (timing.retry)
        {
            std::lock_guard<std::mutex> lock(workerRetryMutex);
            workerRetries.push_back(key);
        }
        if (Log::MeshEventsEnabled())
        {
            Log::Info("[MESH] section (" + std::to_string(key.chunkX) + "," + std::to_string(key.chunkZ) + ","
                + std::to_string(key.sectionY) + "): " + std::to_string(timing.cubeMs) + "ms cube + "
                + std::to_string(timing.nonCubicMs) + "ms non-cube");
        }
    });
    Log::Info("Meshing with " + std::to_string(workerCount) + " workers.");

    // The slabs are made by whichever mesh comes first, which with several workers would be a race: make them here,
    // before submitting, and again after a pause (a resource reload shuts them down).
    bool slabsReady = false;
    auto submit = [&](const SectionKey& key, bool high, std::function<void()> done = {})
    {
        if (!slabsReady)
        {
            ChunkMesher::PrepareSlabs();
            NonCubicMesher::PrepareSlabs();
            slabsReady = true;
        }
        pool.Submit(key, high, std::move(done));
    };

    // Meshes what WorldIngest says changed.
    struct Mesher : WorldListener {
        Application* state = nullptr;
        MeshWorkerPool* pool = nullptr;
        std::function<void(const SectionKey&, bool, std::function<void()>)>
                submit;
        size_t queueDepth = 0;

        void HoldReads() override { pool->Gate(); }
        void ReleaseReads() override { pool->Ungate(); }

        // Drops every section of the chunk from the three render lists,
        // handing their slab regions back.
        void ChunkUnloaded(int chunkX, int chunkZ) override
        {
            auto dropSections = [&](std::mutex& mutex,
                    std::unordered_map<SectionKey, Mesh, SectionKeyHash>& list)
            {
                std::lock_guard<std::mutex> lock(mutex);
                for (int sectionY = 0; sectionY < SECTIONS_PER_CHUNK; sectionY++)
                {
                    auto it = list.find(SectionKey{ chunkX, chunkZ, sectionY });
                    if (it == list.end()) continue;
                    ReleaseMeshSlabs(it->second);
                    list.erase(it);
                    state->meshListGeneration++;
                }
            };
            dropSections(state->renderListMutex, state->renderList);
            dropSections(state->nonCubicRenderListMutex,
                    state->nonCubicRenderList);
            dropSections(state->translucentRenderListMutex,
                    state->translucentRenderList);
        }

        // If the chunk has unloaded since, the worker finds nothing to do.
        void SectionDirty(const SectionKey& key) override
        {
            submit(key, true, {});
        }

        // `ready` runs once the chunk's last section has a mesh.
        void ChunkLoaded(int chunkX, int chunkZ,
                std::function<void()> ready) override
        {
            const Chunk* chunk = state->world->GetChunk(chunkX, chunkZ);
            std::vector<int> sectionsToMesh;
            for (int sectionY = 0; sectionY < SECTIONS_PER_CHUNK; sectionY++)
            {
                if (!chunk->IsSectionEmpty(sectionY)) sectionsToMesh.push_back(sectionY);
            }

            if (sectionsToMesh.empty())
            {
                if (ready) ready();
            }
            else
            {
                auto remaining = std::make_shared<std::atomic<int>>(
                        static_cast<int>(sectionsToMesh.size()));
                for (int sectionY : sectionsToMesh)
                {
                    std::function<void()> done;
                    if (ready)
                    {
                        done = [remaining, ready]
                        {
                            if (remaining->fetch_sub(1) == 1) ready();
                        };
                    }
                    submit({ chunkX, chunkZ, sectionY }, false, std::move(done));
                }
            }

            // Loaded neighbors meshed this border as air; remesh them now that
            // the chunk exists. Edges and diagonals both, since fluid corner
            // heights read diagonals. After the chunk's own sections in the
            // queue, so a new chunk finishes before the old ones are touched up.
            for (int dz = -1; dz <= 1; dz++)
            {
                for (int dx = -1; dx <= 1; dx++)
                {
                    if (dx == 0 && dz == 0) continue;
                    const Chunk* neighbor = state->world->GetChunk(chunkX + dx, chunkZ + dz);
                    if (neighbor == nullptr) continue;
                    for (int sectionY = 0; sectionY < SECTIONS_PER_CHUNK; sectionY++)
                    {
                        if (neighbor->IsSectionEmpty(sectionY)) continue;
                        submit({ chunkX + dx, chunkZ + dz, sectionY }, false, {});
                    }
                }
            }

            if (Log::MeshEventsEnabled())
            {
                Log::Info("[MESH] chunk (" + std::to_string(chunkX) + "," + std::to_string(chunkZ) + "): "
                    + std::to_string(sectionsToMesh.size()) + "/" + std::to_string(SECTIONS_PER_CHUNK)
                    + " sections queued, " + std::to_string(queueDepth) + " waiting");
            }
        }
    } mesher;
    mesher.state = state;
    mesher.pool = &pool;
    mesher.submit = submit;

    WorldIngest ingest(state);

    constexpr size_t MAX_CHUNKS_PER_PASS = 16;

    while (!stopToken.stop_requested() && !state->shouldClose)
    {
        // Pause() handshake: the workers are held and idle, and this thread parked, so nothing is meshing.
        if (pauseRequested.load())
        {
            pool.Gate();
            paused.store(true);
            while (pauseRequested.load() && !stopToken.stop_requested() && !state->shouldClose)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            slabsReady = false;
            pool.Ungate();
            paused.store(false);
            continue;
        }

        // Sections a worker found no slab space for, once due.
        auto retryNow = std::chrono::steady_clock::now();
        {
            std::lock_guard<std::mutex> retryLock(workerRetryMutex);
            for (const SectionKey& key : workerRetries) retryQueue.emplace_back(key, retryNow + RETRY_DELAY);
            workerRetries.clear();
        }
        for (auto it = retryQueue.begin(); it != retryQueue.end();)
        {
            if (it->second <= retryNow)
            {
                std::lock_guard<std::mutex> lock(state->networkInbox.mutex);
                state->networkInbox.dirtySections.push_back(it->first);
                it = retryQueue.erase(it);
            }
            else
            {
                ++it;
            }
        }

        size_t queued = pool.Queued();
        {
            std::lock_guard<std::mutex> lock(state->networkInbox.mutex);
            mesher.queueDepth = queued + state->networkInbox.chunks.size();
        }
        WorldIngest::Result result = ingest.Run(mesher, MAX_CHUNKS_PER_PASS);
        mesher.queueDepth = queued + result.chunksWaiting;
        if (state->debugHudVisible) state->timings.meshQueue.store(static_cast<uint32_t>(mesher.queueDepth));

        if (result.didWork)
        {
            // Checkpoint after every pass, not just once the queue empties.
            std::this_thread::yield();
        }
        else
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
}

} // namespace Volcano
