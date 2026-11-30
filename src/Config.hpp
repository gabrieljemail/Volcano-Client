#pragma once
#ifndef VOLCANO_CONFIG_H
#define VOLCANO_CONFIG_H

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>
#include <nlohmann/json.hpp>

namespace Volcano {

// Every type a setting can hold. uint32_t covers all of the client's
// numeric settings (widths, distances, counts, ports, ...) so callers don't
// juggle int/float/uint16_t variants of the same lookup.
using ConfigValue = std::variant<std::string, uint32_t, bool>;

// Key-value settings store backed by settings.json, kept next to the
// running executable. A key is a dot-separated path
class Config {
public:
    // Loads settings.json from next to the executable. Missing or
    // unparsable settings.json just starts Get() from an empty store -
    // there's nothing to default up front; each key gets its default (and
    // settings.json gets that key) the first time something calls Get() for
    // it. Also registers this instance as Active() - exactly one Config
    // exists for the process.
    // `settingsFile` replaces the default location (the command line's -s); the same directory then also serves
    // ResolvePath.
    void Load(const std::string& settingsFile = {});

    // Makes Get(key, ...) return `rawValue` (read as the type the caller asks for) instead of what the file holds,
    // for this run only: nothing is written to settings.json for it. A later Set() of the same key drops the
    // override, so a change made in the game wins. Call before other threads start reading. False (and no
    // override) if the key is empty.
    bool AddOverride(const std::string& key, const std::string& rawValue);

    // Writes the current settings back to settings.json.
    void Save() const;

    // Returns the value stored at key, provided it's present and holds the
    // same alternative as fallback. Otherwise
    ConfigValue Get(const std::string& key, const ConfigValue& fallback);

    // Writes value to key immediately (e.g. from a SettingsUpdateEvent).
    void Set(const std::string& key, const ConfigValue& value);

    // Bumped by every Set(). Code that applies settings with side effects
    // (e.g. the window mode - see ApplyWindowSettings in VulkanInit) polls
    // this and only re-reads its keys when it changes.
    uint64_t GetVersion() const { return version.load(); }

    // Reads a JSON array of strings at key (e.g. Network.LocalServerDirs) -
    // not expressible through Get()/ConfigValue, which only covers scalar
    // settings. Missing key, non-array, or non-string entries are simply
    // skipped rather than persisting a default; there's no sensible default
    // list of server directories to write back.
    std::vector<std::string> GetStringArray(const std::string& key) const;

    // True when Load() found no settings.json at all: a first run (or one after the file was deleted), as opposed to
    // an existing file that merely lacks some keys.
    bool IsFresh() const { return fresh; }

    // Whether key exists in the store (any type).
    bool Has(const std::string& key) const { return Find(data, key) != nullptr; }

    // Writes a JSON array of strings at key and saves (bumps GetVersion()).
    void SetStringArray(const std::string& key, const std::vector<std::string>& values);

    // Resolves relativePath against the same directory settings.json lives
    // in (the executable's directory, not the process's current working
    // directory) - e.g. for Network.LogPackets, so the dump file lands next
    // to settings.json regardless of how the client was launched.
    std::string ResolvePath(const std::string& relativePath) const;

    // Global accessor for code with no Application pointer at hand (e.g.
    // Logger's free functions). Null until Application::LoadSettings runs.
    static Config* Active() { return activeInstance; }

private:
    static const nlohmann::json* Find(const nlohmann::json& root, const std::string& key);
    static void Assign(nlohmann::json& root, const std::string& key, nlohmann::json value);

    // Command-line overrides by key. Get() reads it from any thread and Set() erases from it, so it has its own lock.
    std::atomic<bool> hasOverrides{false}; // Set by AddOverride, never cleared: lets Get() skip the lock when there are none.
    std::mutex overrideMutex;
    std::unordered_map<std::string, std::string> overrides;

    nlohmann::json data = nlohmann::json::object();
    std::string path;
    bool fresh = false;
    std::atomic<uint64_t> version{0};

    static inline Config* activeInstance = nullptr;
};

} // namespace Volcano

#endif
