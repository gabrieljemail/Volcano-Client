#pragma once
#ifndef VOLCANO_CHAT_EVENT_H
#define VOLCANO_CHAT_EVENT_H

#include <optional>
#include <vector>
#include "../TextComponent.hpp"
#include "ChatSignature.hpp"

namespace Volcano {

// Decoded, display-ready form of an incoming System Chat Message or Player
// Chat Message packet
struct ChatEvent {
    std::vector<ChatSegment> sender;  // empty for system messages (no sender to show)
    std::vector<ChatSegment> message;
    std::vector<ChatSegment> display; // The whole line as its chat type lays it out; empty to show "<sender> message".
    std::optional<ChatSignature> signature; // A signed player message's, by which the server can delete it.
};

} // namespace Volcano

#endif
