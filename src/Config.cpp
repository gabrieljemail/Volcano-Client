#include "Config.hpp"
#include "Logger.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <type_traits>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include "platform/OS.hpp"
#endif

namespace Volcano {

namespace {

// Directory containing the running executable, so settings.json lives next
// to it regardless of the process's current working directory.
std::string ExecutableDirectory()
{
    std::string exePath;

#ifdef _WIN32
    char buffer[MAX_PATH];
    DWORD length = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
    if (length > 0) exePath.assign(buffer, length);
#else
    exePath = Platform::OS::GetExecutablePath();
#endif

    if (exePath.empty()) return ".";
    size_t slash = exePath.find_last_of("/\\");
    return slash == std::string::npos ? "." : exePath.substr(0, slash);
}

std::vector<std::string> SplitKey(const std::string& key)
{
    std::vector<std::string> segments;
    std::stringstream stream(key);
    std::string segment;
    while (std::getline(stream, segment, '.')) segments.push_back(segment);
    return segments;
}

nlohmann::json ToJson(const ConfigValue& value)
{
    return std::visit([](const auto& v) { return nlohmann::json(v); }, value);
}

// Tries to read node as whichever ConfigValue alternative fallback holds,
// writing the result into out. Returns false if node holds some other JSON
// type (or a value that doesn't fit, e.g. a negative number into uint32_t)
// - the key is then treated as unset.
bool ExtractMatching(const nlohmann::json& node, const ConfigValue& fallback, ConfigValue& out)
{
    return std::visit([&](const auto& fallbackValue) {
        using T = std::decay_t<decltype(fallbackValue)>;
        try {
            out = node.get<T>();
            return true;
        } catch (const nlohmann::json::exception&) {
            return false;
        }
    }, fallback);
}

// Reads raw command-line text as whichever alternative fallback holds; false if it doesn't fit.
bool ParseOverride(const std::string& raw, const ConfigValue& fallback, ConfigValue& out)
{
    if (std::holds_alternative<std::string>(fallback))
    {
        out = raw;
        return true;
    }
    if (std::holds_alternative<bool>(fallback))
    {
        std::string text = raw;
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (text == "true" || text == "1" || text == "yes" || text == "on") { out = true; return true; }
        if (text == "false" || text == "0" || text == "no" || text == "off") { out = false; return true; }
        return false;
    }
    if (raw.empty() || !std::all_of(raw.begin(), raw.end(), [](unsigned char c) { return std::isdigit(c) != 0; })) return false;
    try {
        unsigned long long number = std::stoull(raw);
        if (number > UINT32_MAX) return false;
        out = static_cast<uint32_t>(number);
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

} // namespace

const nlohmann::json* Config::Find(const nlohmann::json& root, const std::string& key)
{
    const nlohmann::json* node = &root;
    for (const std::string& segment : SplitKey(key))
    {
        if (!node->is_object() || !node->contains(segment)) return nullptr;
        node = &(*node)[segment];
    }
    return node;
}

void Config::Assign(nlohmann::json& root, const std::string& key, nlohmann::json value)
{
    std::vector<std::string> segments = SplitKey(key);

    nlohmann::json* node = &root;
    for (size_t i = 0; i + 1 < segments.size(); ++i)
    {
        node = &(*node)[segments[i]];
    }
    (*node)[segments.back()] = std::move(value);
}

void Config::Load(const std::string& settingsFile)
{
    path = settingsFile.empty() ? ExecutableDirectory() + "/settings.json" : settingsFile;

    std::ifstream file(path);
    fresh = !file.is_open();
    if (!fresh)
    {
        try {
            file >> data;
        } catch (const nlohmann::json::exception& e) {
            Log::Error(std::string("[CONFIG] Failed to parse settings.json, falling back to defaults: ") + e.what());
            data = nlohmann::json::object();
        }
    }
    if (!data.is_object()) data = nlohmann::json::object();

    activeInstance = this;
}

void Config::Save() const
{
    std::ofstream file(path);
    if (!file.is_open())
    {
        Log::Error("Failed to write settings to " + path);
        return;
    }
    file << data.dump(4);
}

bool Config::AddOverride(const std::string& key, const std::string& rawValue)
{
    if (key.empty()) return false;
    std::lock_guard<std::mutex> lock(overrideMutex);
    overrides[key] = rawValue;
    hasOverrides.store(true);
    return true;
}

ConfigValue Config::Get(const std::string& key, const ConfigValue& fallback)
{
    if (hasOverrides.load())
    {
        std::lock_guard<std::mutex> lock(overrideMutex);
        auto found = overrides.find(key);
        if (found != overrides.end())
        {
            ConfigValue value;
            if (ParseOverride(found->second, fallback, value)) return value;
            Log::Error("[CONFIG] Command-line value \"" + found->second + "\" doesn't fit setting " + key + "; using the file's.");
            overrides.erase(found); // Said once.
        }
    }

    const nlohmann::json* node = Find(data, key);
    ConfigValue value;
    if (node != nullptr && ExtractMatching(*node, fallback, value)) return value;

    // Unset or invalid
    Assign(data, key, ToJson(fallback));
    Save();
    return fallback;
}

void Config::Set(const std::string& key, const ConfigValue& value)
{
    if (hasOverrides.load())
    {
        std::lock_guard<std::mutex> lock(overrideMutex);
        overrides.erase(key); // A change made in the game beats the command line.
    }
    Assign(data, key, ToJson(value));
    Save();
    version++;
}

void Config::SetStringArray(const std::string& key, const std::vector<std::string>& values)
{
    Assign(data, key, nlohmann::json(values));
    Save();
    version++;
}

std::string Config::ResolvePath(const std::string& relativePath) const
{
    size_t slash = path.find_last_of("/\\");
    std::string dir = slash == std::string::npos ? "." : path.substr(0, slash);
    return dir + "/" + relativePath;
}

std::vector<std::string> Config::GetStringArray(const std::string& key) const
{
    std::vector<std::string> result;
    const nlohmann::json* node = Find(data, key);
    if (node == nullptr || !node->is_array()) return result;

    for (const auto& entry : *node)
    {
        if (entry.is_string()) result.push_back(entry.get<std::string>());
    }
    return result;
}

} // namespace Volcano
