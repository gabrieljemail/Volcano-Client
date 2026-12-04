#include "ChatTypes.hpp"
#include "../Logger.hpp"
#include "../resources/ResourceManager.hpp"
#include <cstdlib>
#include <mutex>

namespace Volcano::ChatTypes {

namespace {

struct ChatType {
    std::string translationKey;
    std::vector<std::string> parameters; // "sender", "content" or "target", in the order the format uses them.
    uint32_t color = 0xFFFFFFu;
    bool italic = false;
};

std::mutex g_mutex;
std::vector<ChatType> g_types;

} // namespace

void Begin()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_types.clear();
}

void Add(const std::string& name, const nlohmann::json& data)
{
    ChatType type;
    try {
        nlohmann::json json = data;
        if (json.is_null() || json.empty()) {
            if (name.rfind("minecraft:", 0) == 0) {
                auto bytes = ResourceManager::Instance().ReadBytes("data/minecraft/chat_type/" + name.substr(10) + ".json");
                if (bytes) json = nlohmann::json::parse(bytes->begin(), bytes->end());
            }
        }
        if (json.is_object() && json.contains("chat") && json["chat"].is_object()) {
            const nlohmann::json& chat = json["chat"];
            type.translationKey = chat.value("translation_key", std::string());
            if (chat.contains("parameters") && chat["parameters"].is_array()) {
                for (const nlohmann::json& parameter : chat["parameters"])
                    if (parameter.is_string()) type.parameters.push_back(parameter.get<std::string>());
            }
            if (chat.contains("style") && chat["style"].is_object()) {
                const nlohmann::json& style = chat["style"];
                if (style.contains("color") && style["color"].is_string())
                    type.color = ResolveColorName(style["color"].get<std::string>(), 0xFFFFFFu);
                type.italic = style.value("italic", false);
            }
        }
    } catch (const std::exception& e) {
        Log::Warn("Couldn't read chat type " + name + ": " + e.what());
    }
    if (std::getenv("VOLCANO_DEBUG_CHAT") != nullptr)
    {
        std::string params;
        for (const std::string& parameter : type.parameters) params += parameter + ",";
        Log::Info("[CHATDBG] chat_type " + name + ": key='" + type.translationKey + "' params=[" + params + "]");
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    g_types.push_back(std::move(type)); // Kept even when empty, so the ids after it still line up.
}

std::optional<std::vector<ChatSegment>> Decorate(int32_t id, const std::vector<ChatSegment>& sender,
    const std::vector<ChatSegment>& content, const std::vector<ChatSegment>* target)
{
    // The id on the wire is the registry index plus one (0 would mean an inline type).
    id--;
    ChatType type;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (id < 0 || static_cast<size_t>(id) >= g_types.size()) return std::nullopt;
        type = g_types[static_cast<size_t>(id)];
    }
    if (type.translationKey.empty()) return std::nullopt;

    std::vector<std::vector<ChatSegment>> args;
    for (const std::string& parameter : type.parameters) {
        if (parameter == "sender") args.push_back(sender);
        else if (parameter == "content") args.push_back(content);
        else if (parameter == "target") args.push_back(target != nullptr ? *target : std::vector<ChatSegment>());
        else args.emplace_back();
    }
    return Translate(type.translationKey, args, type.color, type.italic);
}

} // namespace Volcano::ChatTypes
