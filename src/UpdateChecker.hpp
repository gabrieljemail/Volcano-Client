#pragma once
#ifndef VOLCANO_UPDATE_CHECKER_H
#define VOLCANO_UPDATE_CHECKER_H

#include <optional>
#include <string>

namespace Volcano {

// Where the update check reads, and where the banner sends the player. Both are https addresses; an empty one turns
// the check off, so nothing is requested until real addresses are put here.
//   UPDATE_INFO_URL      a small JSON file: { "version": "0.8.0", "notes": "One line of what's new." }
//   UPDATE_DOWNLOAD_URL  the page (or file) the banner opens in the browser. The JSON can't change it, so a bad or
//                        tampered info file can only claim a version, never redirect the player.
// Only a loopback address may be plain http (local testing with `npx http-server website`); everything else needs https.
inline constexpr const char* UPDATE_INFO_URL = "https://gabriel.jemail.us/dl/version.json";
inline constexpr const char* UPDATE_DOWNLOAD_URL = "https://gabriel.jemail.us/vc/";

// This build's version, "major.minor.patch". CMake sets it from -DVOLCANO_VERSION (CI passes the release tag).
#ifdef VOLCANO_VERSION
inline constexpr const char* CLIENT_VERSION = VOLCANO_VERSION;
#else
inline constexpr const char* CLIENT_VERSION = "0.0.0";
#endif

struct UpdateInfo {
    std::string version;
    std::string notes;
};

class UpdateChecker {
public:
    // Fetches the info file once, on a background thread. Does nothing when UPDATE_INFO_URL is empty or the
    // Updates.CheckForUpdates setting is off. Safe to call again; only the first call starts a check.
    static void Start();

    // The newer version found, once the check has finished; nullopt before that, on any failure, and when this
    // build is up to date. Thread safe.
    static std::optional<UpdateInfo> Available();

    // True when `candidate` is a higher dotted version than `current` ("0.10.0" > "0.9.9"). A "-suffix" (such as
    // "-ci") is ignored, and anything that isn't numbers separated by dots compares as not newer.
    static bool IsNewer(const std::string& candidate, const std::string& current);
};

} // namespace Volcano

#endif
