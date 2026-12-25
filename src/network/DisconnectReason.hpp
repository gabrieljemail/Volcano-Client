#pragma once
#ifndef VOLCANO_DISCONNECT_REASON_H
#define VOLCANO_DISCONNECT_REASON_H

#include <string>
#include <vector>
#include "TextComponent.hpp"

namespace Volcano {

// Why a connection ended: what the player reads, and what the reconnect policy needs to judge it.
struct DisconnectReason {
    std::string text;
    std::vector<ChatSegment> styled; // The same with its colours; empty when it has none.
    std::string key;         // The translation key, when the reason was a translatable component; otherwise empty.
    bool fromServer = false; // The server gave the reason, rather than the connection failing.

    // The component of a Configuration or Play Disconnect packet.
    static DisconnectReason FromNetwork(PacketReader& reader);
    // The Login Disconnect packet's component, which is JSON.
    static DisconnectReason FromLoginJson(const std::string& json);
    // A failed sign-in or session join: a refusal, or Microsoft's or Mojang's servers being out of reach.
    static DisconnectReason FromAccountError(const std::string& error);
};

} // namespace Volcano

#endif
