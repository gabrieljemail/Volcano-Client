#include "ServerPacks.hpp"
#include "ResourceReloader.hpp"
#include "../Logger.hpp"
#include "../platform/OS.hpp"
#include <openssl/evp.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <utility>

namespace Volcano::ServerPacks {

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

constexpr size_t MAX_PACK_BYTES = 512u * 1024u * 1024u;
constexpr auto RELOAD_TIMEOUT = 2min;

struct State
{
    std::mutex mutex;
    std::condition_variable wake;
    std::vector<std::pair<Uuid, std::string>> active; // Oldest first.
    int downloads = 0;
    uint64_t received = 0;
    uint64_t total = 0;
    uint64_t epoch = 0;        // Bumped by Clear(); a download from an older one is dropped.
    uint64_t changeCount = 0;  // Bumped whenever `active` changes.
    uint64_t seen = 0;         // changeCount when the running reload took its snapshot.
    uint64_t loadedChange = 0; // changeCount a finished reload has applied.
    bool reloading = false;
    bool reloadPending = false; // Clear() dropped a pack; RequestPendingReload() owes the reload.
};

// Never destroyed: a detached worker can still be using it while the process exits.
State& Shared()
{
    static State* state = new State;
    return *state;
}

std::string Sha1Hex(const uint8_t* data, size_t size)
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    EVP_Digest(data, size, digest, &length, EVP_sha1(), nullptr);
    static const char digits[] = "0123456789abcdef";
    std::string hex;
    for (unsigned int i = 0; i < length; i++)
    {
        hex += digits[digest[i] >> 4];
        hex += digits[digest[i] & 15];
    }
    return hex;
}

std::string NormalizedHash(const std::string& hash)
{
    if (hash.size() != 40) return {};
    std::string lower = hash;
    for (char& c : lower)
    {
        if (!std::isxdigit(static_cast<unsigned char>(c))) return {};
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return lower;
}

std::vector<uint8_t> ReadFile(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) return {};
    std::streamoff size = file.tellg();
    if (size <= 0) return {};
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), size);
    return file ? bytes : std::vector<uint8_t>{};
}

// Puts the pack at `path` (from the cache or the network). False after logging why not.
bool Fetch(const std::string& directory, const Offer& offer, std::string& path)
{
    State& state = Shared();
    std::string expected = NormalizedHash(offer.hash);
    std::error_code error;
    fs::create_directories(directory, error);

    if (!expected.empty())
    {
        fs::path cached = fs::path(directory) / (expected + ".zip");
        std::vector<uint8_t> bytes = ReadFile(cached);
        if (!bytes.empty() && Sha1Hex(bytes.data(), bytes.size()) == expected)
        {
            path = cached.string();
            return true;
        }
    }

    std::vector<uint8_t> body;
    std::string why;
    bool fetched = Platform::OS::HttpGet(offer.url, body, why, [&state](uint64_t received, uint64_t total)
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.received = received;
        state.total = total;
    }, true);
    if (!fetched)
    {
        Log::Error("[PACK] Couldn't download the server resource pack: " + why);
        return false;
    }
    if (body.size() > MAX_PACK_BYTES || body.size() < 4 || body[0] != 'P' || body[1] != 'K')
    {
        Log::Error("[PACK] The server resource pack isn't a zip file, or is too large.");
        return false;
    }

    std::string actual = Sha1Hex(body.data(), body.size());
    if (!expected.empty() && actual != expected)
    {
        Log::Error("[PACK] The server resource pack doesn't match its hash (got " + actual + ").");
        return false;
    }

    fs::path target = fs::path(directory) / (actual + ".zip");
    fs::path partial = fs::path(directory) / (actual + ".part");
    {
        std::ofstream file(partial, std::ios::binary | std::ios::trunc);
        file.write(reinterpret_cast<const char*>(body.data()), static_cast<std::streamsize>(body.size()));
        if (!file)
        {
            Log::Error("[PACK] Couldn't save the server resource pack to " + directory);
            return false;
        }
    }
    fs::rename(partial, target, error);
    if (error)
    {
        Log::Error("[PACK] Couldn't save the server resource pack: " + error.message());
        return false;
    }
    path = target.string();
    return true;
}

void Run(std::string directory, Offer offer, uint64_t epoch, std::function<void(Result)> report)
{
    State& state = Shared();
    std::string path;
    bool ok = Fetch(directory, offer, path);

    uint64_t change = 0;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.downloads--;
        if (state.epoch != epoch)
        {
            state.wake.notify_all();
            return; // The connection ended while this was downloading.
        }
        if (ok)
        {
            std::erase_if(state.active, [&](const auto& entry) { return entry.first == offer.uuid; });
            state.active.emplace_back(offer.uuid, path);
            change = ++state.changeCount;
        }
    }
    state.wake.notify_all();

    if (!ok)
    {
        report(Result::FailedDownload);
        return;
    }
    report(Result::Downloaded);

    // Loaded means a reload that read the pack list after this pack went into it has finished.
    auto deadline = std::chrono::steady_clock::now() + RELOAD_TIMEOUT;
    std::unique_lock<std::mutex> lock(state.mutex);
    for (;;)
    {
        if (state.epoch != epoch) return;
        if (state.loadedChange >= change) break;
        if (std::chrono::steady_clock::now() > deadline)
        {
            lock.unlock();
            report(Result::FailedReload);
            return;
        }
        if (!state.reloading)
        {
            lock.unlock();
            ResourceReloader::Request();
            lock.lock();
        }
        state.wake.wait_for(lock, 250ms);
    }
    lock.unlock();
    report(Result::Loaded);
}

std::string Megabytes(uint64_t bytes)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return text;
}

} // namespace

void Add(const std::string& directory, const Offer& offer, std::function<void(Result)> report)
{
    if (offer.url.rfind("http://", 0) != 0 && offer.url.rfind("https://", 0) != 0)
    {
        Log::Error("[PACK] The server offered a resource pack with an unusable address: " + offer.url);
        report(Result::InvalidUrl);
        return;
    }

    State& state = Shared();
    uint64_t epoch = 0;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.downloads++; // Before the reload request, so the reload waits for this.
        state.received = state.total = 0;
        epoch = state.epoch;
    }
    Log::Info("[PACK] Server resource pack offered: " + offer.url);
    report(Result::Accepted);
    ResourceReloader::Request();
    std::thread(Run, directory, offer, epoch, std::move(report)).detach();
}

void Remove(const std::optional<Uuid>& uuid)
{
    State& state = Shared();
    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        size_t before = state.active.size();
        if (uuid.has_value()) std::erase_if(state.active, [&](const auto& entry) { return entry.first == *uuid; });
        else state.active.clear();
        changed = state.active.size() != before;
        if (changed) state.changeCount++;
    }
    if (changed) ResourceReloader::Request();
}

void Clear()
{
    State& state = Shared();
    std::lock_guard<std::mutex> lock(state.mutex);
    bool had = !state.active.empty();
    state.active.clear();
    state.epoch++;
    if (had)
    {
        state.changeCount++;
        state.reloadPending = true;
    }
}

void RequestPendingReload()
{
    State& state = Shared();
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        if (!state.reloadPending) return;
        state.reloadPending = false;
    }
    ResourceReloader::Request();
}

std::vector<std::string> ActivePaths()
{
    State& state = Shared();
    std::lock_guard<std::mutex> lock(state.mutex);
    std::vector<std::string> paths;
    for (auto it = state.active.rbegin(); it != state.active.rend(); ++it) paths.push_back(it->second);
    return paths;
}

bool WaitForDownloads(const std::function<void(float, const std::string&)>& tick, const std::function<bool()>& abort)
{
    State& state = Shared();
    bool waited = false;
    for (;;)
    {
        uint64_t received = 0;
        uint64_t total = 0;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            if (state.downloads == 0 || (abort && abort()))
            {
                state.seen = state.changeCount;
                break;
            }
            received = state.received;
            total = state.total;
        }
        waited = true;

        std::string status = "Downloading server resource pack";
        if (total > 0) status += " (" + Megabytes(received) + " of " + Megabytes(total) + ")";
        else if (received > 0) status += " (" + Megabytes(received) + ")";
        status += "...";
        tick(total > 0 ? static_cast<float>(received) / static_cast<float>(total) : -1.0f, status);
        std::this_thread::sleep_for(16ms);
    }
    return waited;
}

void ReloadStarted()
{
    State& state = Shared();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.reloading = true;
    state.seen = state.changeCount;
}

void ReloadFinished()
{
    State& state = Shared();
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        state.reloading = false;
        state.loadedChange = std::max(state.loadedChange, state.seen);
    }
    state.wake.notify_all();
}

} // namespace Volcano::ServerPacks
