#pragma once
#ifndef VOLCANO_GUI_TEXT_WRAP_H
#define VOLCANO_GUI_TEXT_WRAP_H

#include <cstddef>
#include <functional>
#include <string>
#include <vector>
#include "network/TextComponent.hpp"

namespace Volcano::GUI {

// The width of one character, bold or not.
using CharacterWidth = std::function<float(const std::string& character, bool bold)>;

struct TextCharacter {
    std::string bytes;  // UTF-8.
    size_t segment = 0; // Which of the text's segments it is in.
};

inline std::vector<TextCharacter> SplitCharacters(const std::vector<ChatSegment>& text)
{
    std::vector<TextCharacter> characters;
    for (size_t i = 0; i < text.size(); i++)
    {
        for (char byte : text[i].text)
        {
            const bool continues = (static_cast<unsigned char>(byte) & 0xC0) == 0x80;
            if (continues && !characters.empty()) characters.back().bytes += byte;
            else characters.push_back({ std::string(1, byte), i });
        }
    }
    return characters;
}

inline float TextWidth(const std::vector<ChatSegment>& text, const CharacterWidth& widthOf)
{
    float width = 0.0f;
    for (const TextCharacter& character : SplitCharacters(text)) width += widthOf(character.bytes, text[character.segment].bold);
    return width;
}

// Splits styled text into rows no wider than `maxWidth`, as vanilla's font splitter does: at the last space, or inside a
// word that is longer than a row, and at line breaks. Empty text has no rows.
inline std::vector<std::vector<ChatSegment>> WrapText(const std::vector<ChatSegment>& text, float maxWidth,
    const CharacterWidth& widthOf)
{
    const std::vector<TextCharacter> characters = SplitCharacters(text);
    std::vector<std::vector<ChatSegment>> rows;
    auto addRow = [&](size_t from, size_t to)
    {
        std::vector<ChatSegment> row;
        for (size_t i = from; i < to; i++)
        {
            if (i == from || characters[i].segment != characters[i - 1].segment)
            {
                row.push_back(text[characters[i].segment]);
                row.back().text.clear();
            }
            row.back().text += characters[i].bytes;
        }
        rows.push_back(std::move(row));
    };

    constexpr size_t NONE = static_cast<size_t>(-1);
    size_t start = 0, space = NONE;
    float width = 0.0f;
    for (size_t i = 0; i < characters.size(); i++)
    {
        const std::string& bytes = characters[i].bytes;
        size_t end = NONE;
        if (bytes == "\n") end = i;
        else
        {
            if (bytes == " ") space = i;
            width += widthOf(bytes, text[characters[i].segment].bold);
            if (width > maxWidth && i > start) end = space != NONE ? space : i;
        }
        if (end == NONE) continue;

        addRow(start, end);
        // The space or line break it was split at belongs to neither row.
        const bool dropped = characters[end].bytes == " " || characters[end].bytes == "\n";
        start = end + (dropped ? 1 : 0);
        i = start - 1; // Measure the next row from its start.
        space = NONE;
        width = 0.0f;
    }
    if (start < characters.size()) addRow(start, characters.size());
    return rows;
}

} // namespace Volcano::GUI

#endif
