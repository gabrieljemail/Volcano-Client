#include "UpdateChecker.hpp"
#include "Config.hpp"
#include "Logger.hpp"
#include "platform/OS.hpp"
#include <atomic>
#include <cctype>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <nlohmann/json.hpp>

namespace Volcano {

namespace {

std::atomic<bool> started{false};
std::mutex resultMutex;
std::optional<UpdateInfo> result;

// "1.2.3-ci" -> {1, 2, 3}; empty when it isn't numbers separated by dots.
std::vector<uint32_t> ParseVersion(const std::string& text)
{
    std::vector<uint32_t> parts;
    std::string digits;
    auto flush = [&]() -> bool
    {
        if (digits.empty() || digits.size() > 6) return false;
        parts.push_back(static_cast<uint32_t>(std::stoul(digits)));
        digits.clear();
        return true;
    };
    for (char c : text)
    {
        if (std::isdigit(static_cast<unsigned char>(c))) digits += c;
        else if (c == '.') { if (!flush()) return {}; }
        else if (c == '-' || c == '+') break;
        else return {};
    }
    if (!flush()) return {};
    return parts;
}

void Check()
{
    std::vector<uint8_t> body;
    std::string error;
    std::string url = UPDATE_INFO_URL;
    bool loopback = url.rfind("http://127.0.0.1", 0) == 0 || url.rfind("http://localhost", 0) == 0;
    if (!Platform::OS::HttpGet(url, body, error, nullptr, loopback))
    {
        Log::Info("[UPDATE] Couldn't check for updates: " + error);
        return;
    }

    UpdateInfo info;
    try {
        nlohmann::json json = nlohmann::json::parse(body.begin(), body.end());
        info.version = json.at("version").get<std::string>();
        if (json.contains("notes") && json["notes"].is_string()) info.notes = json["notes"].get<std::string>();
    } catch (const nlohmann::json::exception& e) {
        Log::Info(std::string("[UPDATE] The update info isn't valid: ") + e.what());
        return;
    }

    if (!UpdateChecker::IsNewer(info.version, CLIENT_VERSION))
    {
        Log::Info(std::string("[UPDATE] Up to date (") + CLIENT_VERSION + ", latest " + info.version + ")");
        return;
    }
    Log::Info("[UPDATE] Version " + info.version + " is available (this is " + CLIENT_VERSION + ")");
    std::lock_guard<std::mutex> lock(resultMutex);
    result = std::move(info);
}

} // namespace

bool UpdateChecker::IsNewer(const std::string& candidate, const std::string& current)
{
    std::vector<uint32_t> a = ParseVersion(candidate);
    std::vector<uint32_t> b = ParseVersion(current);
    if (a.empty() || b.empty()) return false;
    size_t count = a.size() > b.size() ? a.size() : b.size();
    for (size_t i = 0; i < count; ++i)
    {
        uint32_t x = i < a.size() ? a[i] : 0;
        uint32_t y = i < b.size() ? b[i] : 0;
        if (x != y) return x > y;
    }
    return false;
}

void UpdateChecker::Start()
{
    if (std::string(UPDATE_INFO_URL).empty()) return;
    Config* config = Config::Active();
    if (config != nullptr && !std::get<bool>(config->Get("Updates.CheckForUpdates", true))) return;
    if (started.exchange(true)) return;
    std::thread(Check).detach();
}

std::optional<UpdateInfo> UpdateChecker::Available()
{
    std::lock_guard<std::mutex> lock(resultMutex);
    return result;
}

} // namespace Volcano
