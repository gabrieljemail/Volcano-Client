#include "WorldIngest.hpp"
#include "ModLoader.hpp"
#include "TickLoop.hpp"
#include "renderer/terrain/LightEngine.hpp"
#include "renderer/terrain/models/World.hpp"
#include <chrono>
#include <cmath>
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <vector>

namespace Volcano {

WorldIngest::Result WorldIngest::Run(WorldListener& listener, size_t maxChunks)
{
    std::vector<std::unique_ptr<Chunk>> chunks;
    std::vector<SectionKey> dirtySections;
    std::optional<glm::dvec3> spawnPosition;
    glm::dvec3 spawnVelocity{0.0};
    uint8_t spawnRelativeVelocity = 0;
    size_t waiting = 0;
    std::vector<std::pair<int, int>> pendingUnloads;
    // For BLOCK_CHANGED, fired once the inbox lock is dropped.
    std::vector<PendingBlockEdit> appliedEdits;

    // Block edits, light updates and unloads write chunks the listener may be
    // reading. (Nothing waits here when there are none.)
    bool writesPending = false;
    {
        std::lock_guard<std::mutex> lock(state->networkInbox.mutex);
        writesPending = !state->networkInbox.pendingBlockEdits.empty()
                || !state->networkInbox.pendingLightUpdates.empty()
                || !state->networkInbox.pendingUnloads.empty();
    }
    if (writesPending) listener.HoldReads();

    {
        std::lock_guard<std::mutex> lock(state->networkInbox.mutex);
        NetworkInbox& inbox = state->networkInbox;

        // An edit for a chunk that is still queued waits for it.
        std::set<std::pair<int, int>> queuedChunks;
        if (writesPending && !inbox.pendingBlockEdits.empty())
        {
            for (size_t i = 0, n = inbox.chunks.size(); i < n; i++)
            {
                std::unique_ptr<Chunk> chunk = std::move(inbox.chunks.front());
                inbox.chunks.pop();
                queuedChunks.emplace(chunk->getX(), chunk->getZ());
                inbox.chunks.push(std::move(chunk));
            }
        }
        std::deque<PendingBlockEdit> waitingEdits;

        // Each edit turns into more dirty sections, like a local edit does.
        while (writesPending && !inbox.pendingBlockEdits.empty())
        {
            PendingBlockEdit edit = inbox.pendingBlockEdits.front();
            inbox.pendingBlockEdits.pop_front();
            if (queuedChunks.contains({ edit.position.x >> 4,
                    edit.position.z >> 4 }))
            {
                waitingEdits.push_back(edit);
                continue;
            }
            Block oldBlock = state->world->GetBlock(edit.position.x,
                    edit.position.y, edit.position.z);
            if (state->modLoader != nullptr
                    && state->modLoader->HasHandlers(EventType::BLOCK_CHANGED))
            {
                appliedEdits.push_back(edit);
            }
            for (const SectionKey& key :
                    state->world->SetBlock(edit.position, edit.block))
            {
                inbox.dirtySections.push_back(key);
            }
            if (state->lightEngine != nullptr)
            {
                for (const SectionKey& key : state->lightEngine->OnBlockChanged(
                        edit.position, oldBlock, edit.block))
                {
                    inbox.dirtySections.push_back(key);
                }
            }
        }

        for (const PendingBlockEdit& edit : waitingEdits)
        {
            inbox.pendingBlockEdits.push_back(edit);
        }

        size_t lightUpdates = writesPending
                ? inbox.pendingLightUpdates.size() : 0;
        std::vector<PendingLightUpdate> deferred;
        for (size_t i = 0; i < lightUpdates; i++)
        {
            PendingLightUpdate update =
                    std::move(inbox.pendingLightUpdates.front());
            inbox.pendingLightUpdates.pop_front();
            if (!state->world->HasChunk(update.chunkX, update.chunkZ))
            {
                deferred.push_back(std::move(update));
                continue;
            }
            for (const SectionKey& key :
                    state->world->ApplyLightUpdate(update))
            {
                inbox.dirtySections.push_back(key);
            }
        }
        for (PendingLightUpdate& update : deferred)
        {
            inbox.pendingLightUpdates.push_back(std::move(update));
        }

        while (writesPending && !inbox.pendingUnloads.empty())
        {
            pendingUnloads.push_back(inbox.pendingUnloads.front());
            inbox.pendingUnloads.pop_front();
        }

        while (!inbox.dirtySections.empty())
        {
            dirtySections.push_back(inbox.dirtySections.front());
            inbox.dirtySections.pop_front();
        }
        while (!inbox.chunks.empty() && chunks.size() < maxChunks)
        {
            chunks.push_back(std::move(inbox.chunks.front()));
            inbox.chunks.pop();
        }
        waiting = inbox.chunks.size();
        if (inbox.spawnPosition.has_value())
        {
            spawnPosition = inbox.spawnPosition;
            spawnVelocity = inbox.spawnVelocity;
            spawnRelativeVelocity = inbox.spawnRelativeVelocity;
            inbox.spawnPosition.reset();
        }
    }

    for (const PendingBlockEdit& edit : appliedEdits)
    {
        VC_EventData data{ sizeof(VC_EventData), nullptr, edit.position.x,
                edit.position.y, edit.position.z,
                static_cast<int32_t>(edit.block.visualId) };
        state->modLoader->Fire(EventType::BLOCK_CHANGED, &data);
    }

    // Unloads happen on the only thread that inserts chunks, so they are
    // ordered against loads.
    for (const auto& [chunkX, chunkZ] : pendingUnloads)
    {
        state->world->RemoveChunk(chunkX, chunkZ);
        listener.ChunkUnloaded(chunkX, chunkZ);
    }
    if (writesPending) listener.ReleaseReads();

    if (spawnPosition.has_value())
    {
        MoveToSpawn(*spawnPosition, spawnVelocity, spawnRelativeVelocity);
    }

    // Edits go ahead of new chunks, so one near the player isn't stuck behind
    // a backlog.
    for (const SectionKey& key : dirtySections) listener.SectionDirty(key);

    for (std::unique_ptr<Chunk>& chunk : chunks)
    {
        const int chunkX = chunk->getX();
        const int chunkZ = chunk->getZ();
        chunk->SetFadeStart(std::chrono::steady_clock::now());

        // Inserting over a loaded chunk frees the old one.
        const bool replacing = state->world->HasChunk(chunkX, chunkZ);
        if (replacing) listener.HoldReads();
        state->world->InsertChunk(chunkX, chunkZ, std::move(*chunk));
        if (replacing) listener.ReleaseReads();

        // worldReady must be the last write of the spawn transition: it is set
        // once the spawn chunk can be shown.
        const bool spawningHere = seenSpawn && spawnChunk.has_value()
                && spawnChunk->first == chunkX && spawnChunk->second == chunkZ
                && !state->worldReady.load();
        std::function<void()> ready;
        if (spawningHere)
        {
            ready = [state = state, chunkX, chunkZ]
            {
                // Not if the world was cleared meanwhile (a disconnect).
                if (state->world->HasChunk(chunkX, chunkZ))
                {
                    state->worldReady.store(true);
                }
            };
        }
        listener.ChunkLoaded(chunkX, chunkZ, std::move(ready));
    }

    bool didWork = writesPending || spawnPosition.has_value()
            || !dirtySections.empty() || !chunks.empty();
    return { didWork, waiting };
}

void WorldIngest::MoveToSpawn(glm::dvec3 position, glm::dvec3 velocity,
        uint8_t relativeVelocity)
{
    if (state->worldReady.load())
    {
        // Every later teleport: the tick owns the simulation state by now.
        state->tickLoop->QueueTeleport(position, velocity, relativeVelocity);
        return;
    }

    // Initial spawn. Safe against concurrent Tick() calls only because
    // worldReady is still false, and these writes precede its store.
    state->player->SetPosition(position);
    state->tickLoop->SyncToPlayerPosition();
    spawnChunk = std::make_pair(
            static_cast<int>(std::floor(position.x
                    / static_cast<double>(CHUNK_SIZE_X))),
            static_cast<int>(std::floor(position.z
                    / static_cast<double>(CHUNK_SIZE_Z))));
    seenSpawn = true;
}

} // namespace Volcano
