// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/chat.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "ChatView.hpp"
#include <algorithm>
#include <ctime>
#include <utility>

namespace Volcano::GUI {

namespace {

constexpr uint32_t EXTRA_COLOR = 0xAAAAAAu;

bool SameSegments(const std::vector<ChatSegment>& a, const std::vector<ChatSegment>& b);

bool SameSegment(const ChatSegment& a, const ChatSegment& b)
{
    if (a.text != b.text || a.colorRGB != b.colorRGB || a.bold != b.bold || a.italic != b.italic
        || a.underline != b.underline || a.strikethrough != b.strikethrough)
    {
        return false;
    }
    if (!a.click != !b.click || !a.hover != !b.hover) return false;
    if (a.click && (a.click->kind != b.click->kind || a.click->value != b.click->value)) return false;
    return !a.hover || SameSegments(a.hover->text, b.hover->text);
}

bool SameSegments(const std::vector<ChatSegment>& a, const std::vector<ChatSegment>& b)
{
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), SameSegment);
}

} // namespace

bool ChatView::Repeats(const ChatLine& last, const ChatLine& next)
{
    return !last.signature && !next.signature && SameSegments(last.segments, next.segments);
}

std::string ChatView::TimeText(std::chrono::system_clock::time_point time)
{
    const std::time_t seconds = std::chrono::system_clock::to_time_t(time);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    char text[8];
    std::strftime(text, sizeof(text), "%H:%M", &local);
    return text;
}

std::string ChatView::LowerCase(const std::string& text)
{
    std::string lower;
    lower.reserve(text.size());
    for (size_t i = 0; i < text.size(); i++)
    {
        const auto byte = static_cast<unsigned char>(text[i]);
        const bool pair = (byte & 0xE0) == 0xC0 && i + 1 < text.size();
        if (!pair)
        {
            lower += byte >= 'A' && byte <= 'Z' ? static_cast<char>(byte + 32) : text[i];
            continue;
        }
        unsigned letter = (byte & 0x1Fu) << 6 | (static_cast<unsigned char>(text[++i]) & 0x3Fu);
        const bool latin = letter >= 0xC0 && letter <= 0xDE && letter != 0xD7;
        const bool greek = letter >= 0x391 && letter <= 0x3A9;
        const bool cyrillic = letter >= 0x410 && letter <= 0x42F;
        if (latin || greek || cyrillic) letter += 32;
        else if (letter >= 0x400 && letter <= 0x40F) letter += 80;
        lower += static_cast<char>(0xC0 | letter >> 6);
        lower += static_cast<char>(0x80 | (letter & 0x3F));
    }
    return lower;
}

std::vector<ChatRow> ChatView::Build(const std::vector<ChatLine>& lines, const ChatViewOptions& options)
{
    const bool searching = options.query.find_first_not_of(" \t") != std::string::npos;
    const std::string query = LowerCase(options.query);

    std::vector<ChatRow> rows;
    const ChatLine* last = nullptr;
    size_t lastRow = 0;       // Where `last` went, if it is shown.
    bool lastShown = false;
    std::vector<const ChatLine*> newest; // Per row, the message its time comes from.
    for (const ChatLine& line : lines)
    {
        if (line.segments.empty()) continue;
        if (options.compact && last != nullptr && Repeats(*last, line))
        {
            last = &line;
            if (lastShown)
            {
                rows[lastRow].repeats++;
                newest[lastRow] = &line;
            }
            continue;
        }
        last = &line;

        ChatRow row;
        for (const ChatSegment& segment : line.segments) row.plain += segment.text;
        lastShown = !searching || LowerCase(row.plain).find(query) != std::string::npos;
        if (!lastShown) continue;
        row.segments = line.segments;
        lastRow = rows.size();
        rows.push_back(std::move(row));
        newest.push_back(&line);
    }

    for (size_t i = 0; i < rows.size(); i++)
    {
        std::vector<ChatSegment>& segments = rows[i].segments;
        if (options.timestamps)
        {
            segments.insert(segments.begin(), ChatSegment{ "[" + TimeText(newest[i]->received) + "] ", EXTRA_COLOR });
        }
        if (rows[i].repeats > 1)
        {
            segments.push_back(ChatSegment{ " (x" + std::to_string(rows[i].repeats) + ")", EXTRA_COLOR });
        }
    }
    return rows;
}

} // namespace Volcano::GUI
