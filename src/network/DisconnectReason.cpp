#include "DisconnectReason.hpp"
#include <memory>
#include <sstream>
#include <variant>
#include <nlohmann/json.hpp>
#include "../dialog/Dialog.hpp"
#include "NBT.hpp"
#include "ReconnectPolicy.hpp"
#include "TextComponent.hpp"
#include "VarInt.hpp"

namespace Volcano {

namespace {

DisconnectReason FromTag(const NBT::Tag& tag)
{
    DisconnectReason reason;
    reason.fromServer = true;
    reason.styled = ParseTextComponent(tag);
    reason.text = PlainText(reason.styled);
    if (const auto* compound = std::get_if<std::unique_ptr<NBT::TagCompound>>(&tag.value); compound != nullptr && *compound)
    {
        if (auto found = (*compound)->find("translate"); found != (*compound)->end())
        {
            if (const std::string* key = std::get_if<std::string>(&found->second.value)) reason.key = *key;
        }
    }
    return reason;
}

} // namespace

DisconnectReason DisconnectReason::FromNetwork(PacketReader& reader)
{
    auto type = static_cast<NBT::TagType>(reader.ReadByte());
    if (type == NBT::TagType::End) return { "", {}, "", true };
    std::istringstream stream(std::string(reinterpret_cast<const char*>(reader.Cursor()), reader.Remaining()), std::ios::binary);
    return FromTag(NBT::Tag{ type, NBT::ReadPayload(stream, type) });
}

DisconnectReason DisconnectReason::FromLoginJson(const std::string& text)
{
    nlohmann::json component = nlohmann::json::parse(text, nullptr, false);
    if (component.is_discarded()) return { text, {}, "", true };
    return FromTag(Dialogs::JsonToTag(component));
}

DisconnectReason DisconnectReason::FromAccountError(const std::string& error)
{
    // MSAccountManager's and OS::HttpRequest's own texts: no answer, or an HTTP 5xx, may pass.
    for (const char* passing : { " (5", "Couldn't connect", "Couldn't start the network", "The request failed" })
    {
        if (error.find(passing) != std::string::npos) return { error, {}, ReconnectPolicy::KEY_SESSION_SERVERS_DOWN, false };
    }
    return { error, {}, ReconnectPolicy::KEY_INVALID_SESSION, false };
}

} // namespace Volcano
