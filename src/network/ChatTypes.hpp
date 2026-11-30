#pragma once
#ifndef VOLCANO_CHAT_TYPES_H
#define VOLCANO_CHAT_TYPES_H

#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "TextComponent.hpp"

namespace Volcano::ChatTypes {

// The minecraft:chat_type registry: how a chat message is laid out around the sender's name and the text ("<%s> %s" for
// chat, "[%s] %s" for /say, ...). Entries are numbered in the order the server sends them, which is what Player Chat and
// Disguised Chat name.
void Begin();

// Adds the next entry. `data` is null for a vanilla type sent without data, which is read from the bundled data pack.
void Add(const std::string& name, const nlohmann::json& data);

// The whole line for message type `id`, or nothing if the id isn't known (the caller then falls back to "<name> text").
std::optional<std::vector<ChatSegment>> Decorate(int32_t id, const std::vector<ChatSegment>& sender,
    const std::vector<ChatSegment>& content, const std::vector<ChatSegment>* target);

} // namespace Volcano::ChatTypes

#endif
