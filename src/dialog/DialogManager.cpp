#include "DialogManager.hpp"
#include "../Logger.hpp"
#include "../resources/ResourceManager.hpp"

namespace Volcano::Dialogs {

DialogManager& DialogManager::Instance()
{
    static DialogManager manager;
    return manager;
}

void DialogManager::SetRegistry(const std::vector<std::pair<std::string, nlohmann::json>>& entries)
{
    std::lock_guard<std::mutex> lock(mutex);
    registry.clear();
    for (const auto& [name, json] : entries)
    {
        RegistryEntry entry;
        entry.name = name;
        entry.json = json;
        registry.push_back(std::move(entry));
    }
}

void DialogManager::ClearRegistry()
{
    std::lock_guard<std::mutex> lock(mutex);
    registry.clear();
    pending.clear();
}

std::shared_ptr<const Dialog> DialogManager::FindById(int32_t id)
{
    std::string name;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (id < 0 || static_cast<size_t>(id) >= registry.size()) return nullptr;
        const RegistryEntry& entry = registry[static_cast<size_t>(id)];
        if (entry.parsed) return entry.parsed;
        name = entry.name;
    }
    return FindByName(name);
}

std::shared_ptr<const Dialog> DialogManager::FindByName(const std::string& name)
{
    std::string full = name.find(':') == std::string::npos ? "minecraft:" + name : name;
    nlohmann::json json;
    {
        std::lock_guard<std::mutex> lock(mutex);
        for (const RegistryEntry& entry : registry)
        {
            if (entry.name != full) continue;
            if (entry.parsed) return entry.parsed;
            json = entry.json;
            break;
        }
    }

    try
    {
        if (json.is_null() || json.empty())
        {
            // A vanilla dialog sent without data: read it from the bundled data pack.
            if (full.rfind("minecraft:", 0) != 0) return nullptr;
            auto bytes = ResourceManager::Instance().ReadBytes("data/minecraft/dialog/" + full.substr(10) + ".json");
            if (!bytes) return nullptr;
            json = nlohmann::json::parse(bytes->begin(), bytes->end());
        }
        std::shared_ptr<const Dialog> parsed = ParseDialog(json);
        std::lock_guard<std::mutex> lock(mutex);
        for (RegistryEntry& entry : registry)
        {
            if (entry.name == full) entry.parsed = parsed;
        }
        return parsed;
    }
    catch (const std::exception& e)
    {
        Log::Warn("[DIALOG] Couldn't read dialog " + full + ": " + e.what());
        return nullptr;
    }
}

void DialogManager::QueueShow(std::shared_ptr<const Dialog> dialog, Source source)
{
    if (dialog == nullptr) return;
    std::lock_guard<std::mutex> lock(mutex);
    Pending request;
    request.kind = Pending::Kind::Show;
    request.dialog = std::move(dialog);
    request.source = source;
    pending.push_back(std::move(request));
}

void DialogManager::QueueClear(Source source)
{
    std::lock_guard<std::mutex> lock(mutex);
    Pending request;
    request.kind = Pending::Kind::Clear;
    request.source = source;
    pending.push_back(std::move(request));
}

bool DialogManager::TakePending(Pending& out)
{
    std::lock_guard<std::mutex> lock(mutex);
    if (pending.empty()) return false;
    out = std::move(pending.front());
    pending.erase(pending.begin());
    return true;
}

bool DialogManager::ShowFromMod(const std::string& json, VC_DialogCallback_T callback, void* userData, std::string& error)
{
    try
    {
        std::shared_ptr<const Dialog> dialog = ParseDialog(nlohmann::json::parse(json));
        {
            std::lock_guard<std::mutex> lock(mutex);
            modCallback = callback;
            modUserData = userData;
        }
        QueueShow(std::move(dialog), Source::Mod);
        return true;
    }
    catch (const std::exception& e)
    {
        error = e.what();
        return false;
    }
}

void DialogManager::DeliverToMod(const std::string& actionId, const std::string& payloadJson)
{
    VC_DialogCallback_T callback;
    void* userData;
    {
        std::lock_guard<std::mutex> lock(mutex);
        callback = modCallback;
        userData = modUserData;
    }
    if (callback == nullptr) return;
    try
    {
        callback(actionId.c_str(), payloadJson.c_str(), userData);
    }
    catch (const std::exception& e)
    {
        Log::Error(std::string("[DIALOG] A mod's dialog callback threw: ") + e.what());
    }
}

void DialogManager::ForgetModCallback()
{
    std::lock_guard<std::mutex> lock(mutex);
    modCallback = nullptr;
    modUserData = nullptr;
}

} // namespace Volcano::Dialogs
