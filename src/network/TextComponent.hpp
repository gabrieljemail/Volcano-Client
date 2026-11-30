#pragma once
#ifndef VOLCANO_TEXT_COMPONENT_H
#define VOLCANO_TEXT_COMPONENT_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "NBT.hpp"
#include "VarInt.hpp"

namespace Volcano {

// One contiguously-styled run of a flattened text component - a
// component's "text"/"extra" tree collapses into an ordered list of these
// so callers (the chat window, debug logging) don't need to walk NBT
// themselves.
struct ChatClick;
struct ChatHover;

struct ChatSegment {
    std::string text;
    uint32_t colorRGB = 0xFFFFFFu; // packed 0xRRGGBB, defaults to white
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strikethrough = false;
    std::shared_ptr<const ChatClick> click; // What clicking this run does, or null.
    std::shared_ptr<const ChatHover> hover; // What hovering this run shows, or null.
};

// A component's click_event. The value is the url, command, page number or text, whichever the kind uses.
struct ChatClick {
    enum class Kind { OpenUrl, RunCommand, SuggestCommand, CopyToClipboard, ChangePage };
    Kind kind = Kind::OpenUrl;
    std::string value;
};

// A component's hover_event, reduced to the text its tooltip shows (lines are separated by a newline character). An
// item shows its name, count and lore; an entity its name and type.
struct ChatHover {
    std::vector<ChatSegment> text;
};

// Flattens a text component already parsed as an NBT::Tag (a String tag for
// plain text, a Compound tag for anything styled, or a List tag for an
// implicit array of components
std::vector<ChatSegment> ParseTextComponent(const NBT::Tag& tag);

// Reads one network-encoded (unnamed - network NBT omits the root tag's
// name) text component directly off `reader` and flattens it the same way
// as ParseTextComponent, leaving `reader` positioned right after it.
std::vector<ChatSegment> ReadTextComponent(PacketReader& reader);

// Concatenates a flattened component's runs back into plain text (styling
// discarded) - for logging or anywhere only the words matter.
std::string PlainText(const std::vector<ChatSegment>& segments);

// The color a name ("gold") or "#rrggbb" stands for, or `fallback`.
uint32_t ResolveColorName(const std::string& name, uint32_t fallback);

// The lang entry `key` filled in with already-flattened arguments (the "%s" slots, in order), in the given color and
// italic. Arguments keep their own styling, but one left at the default white takes `color`. An unknown key shows itself.
std::vector<ChatSegment> Translate(const std::string& key, const std::vector<std::vector<ChatSegment>>& args,
    uint32_t color = 0xFFFFFFu, bool italic = false);

// Re-reads assets/minecraft/lang/en_us.json through ResourceManager. Thread
// safe; call after ResourceManager::Reload().
void ReloadLang();

} // namespace Volcano

#endif
