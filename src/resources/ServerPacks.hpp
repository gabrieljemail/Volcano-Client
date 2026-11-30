#pragma once
#ifndef VOLCANO_RESOURCES_SERVER_PACKS_H
#define VOLCANO_RESOURCES_SERVER_PACKS_H

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace Volcano {

// Resource packs a server pushes (Add / Remove Resource Pack). A pack is downloaded to serverpacks/<sha1>.zip next to
// the exe, then sits above the user's packs in ResourceManager until the connection ends or the server removes it.
// A namespace like ResourceReloader, for the same reason: Application has no slot for it.
namespace ServerPacks {

using Uuid = std::array<uint8_t, 16>;

// Values of the Resource Pack Response packet.
enum class Result : int32_t
{
    Loaded = 0,
    Declined = 1,
    FailedDownload = 2,
    Accepted = 3,
    Downloaded = 4,
    InvalidUrl = 5,
    FailedReload = 6,
    Discarded = 7,
};

struct Offer
{
    Uuid uuid{};
    std::string url;
    std::string hash; // Lowercase hex SHA-1, or empty / malformed for none.
};

// Takes the offer: reports Accepted, then downloads on a worker thread, reports Downloaded, hands the pack to the next
// resource reload and reports Loaded once that reload has applied it (or FailedDownload / FailedReload). A bad address
// reports InvalidUrl and does nothing else. `report` runs on the calling thread for the first result and on the worker
// for the rest; it must be thread safe and may outlive nothing it captures by reference. `directory` is the cache folder.
// Asks for a reload at once, so the splash screen shows while the download runs (see WaitForDownloads).
void Add(const std::string& directory, const Offer& offer, std::function<void(Result)> report);

// Drops one pack (nullopt = all of them) and asks for a reload if that changed anything.
void Remove(const std::optional<Uuid>& uuid);

// Drops every pack and any download still running (its result is discarded), because the connection is over.
// The reload that puts the user's own packs back is deferred to RequestPendingReload(), so the caller can run it
// after the old world is gone instead of remeshing that world for nothing.
void Clear();

// Asks for the reload Clear() owes, if any.
void RequestPendingReload();

// Disk paths of the packs in force, highest priority (newest) first. Thread safe.
std::vector<std::string> ActivePaths();

// Render thread, from inside a reload that is already showing the splash: blocks while downloads run, calling
// `tick(fraction, status)` often (fraction is 0..1, or negative when the size isn't known). Returns early when
// `abort()` is true. Returns whether it had to wait at all.
bool WaitForDownloads(const std::function<void(float fraction, const std::string& status)>& tick,
    const std::function<bool()>& abort);

// The reloader brackets the part of a reload that reads the pack list with these, so a pack that arrives mid-reload
// gets another one instead of a false "loaded".
void ReloadStarted();
void ReloadFinished();

} // namespace ServerPacks

} // namespace Volcano

#endif
