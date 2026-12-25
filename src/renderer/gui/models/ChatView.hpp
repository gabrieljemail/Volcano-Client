// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/chat.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_GUI_CHAT_VIEW_H
#define VOLCANO_GUI_CHAT_VIEW_H

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>
#include "Chat.hpp"

namespace Volcano::GUI {

// How the kept messages are laid out. The defaults show each one as it came.
struct ChatViewOptions {
    bool timestamps = false; // Chat.Timestamps
    bool compact = false;    // Chat.Compact
    std::string query;       // Only messages holding this show, in any case. A blank one shows all.

    bool operator==(const ChatViewOptions&) const = default;
};

struct ChatRow {
    std::vector<ChatSegment> segments; // As drawn, with the time and the count.
    std::string plain;                 // The message alone.
    uint32_t repeats = 1;
};

// Lays the kept chat messages out as rows. It never changes the messages, so an option turned off shows them as before.
class ChatView {
public:
    static std::vector<ChatRow> Build(const std::vector<ChatLine>& lines, const ChatViewOptions& options);

    // The same text and style, and neither one signed (the server may delete a signed message by itself).
    static bool Repeats(const ChatLine& last, const ChatLine& next);
    static std::string TimeText(std::chrono::system_clock::time_point time); // Local, "14:05".
    static std::string LowerCase(const std::string& text); // Latin, Greek and Cyrillic letters.
};

} // namespace Volcano::GUI

#endif
