#include "Chat.hpp"
#include <algorithm>
#include <utility>
#include "../../../Logger.hpp"

namespace Volcano::GUI {

std::mutex Chat::mutex;
std::deque<ChatLine> Chat::lines;
std::vector<ChatSignature> Chat::deletions;
std::atomic<uint64_t> Chat::revision{ 0 };

void Chat::Push(ChatLine line)
{
    line.added = std::chrono::steady_clock::now();
    line.received = std::chrono::system_clock::now();
    std::lock_guard<std::mutex> lock(mutex);
    lines.push_back(std::move(line));
    while (lines.size() > MAX_LINES) lines.pop_front();
    revision++;
}

void Chat::AddMessage(const ChatEvent& event)
{
    ChatLine line;
    line.signature = event.signature;

    // Chat is only drawn, so it goes in the log too: server messages (an anti-cheat's debug output) are evidence.
    std::string text;
    for (const ChatSegment& segment : event.display) text += segment.text;
    if (event.display.empty())
    {
        for (const ChatSegment& segment : event.sender) text += segment.text;
        text += event.sender.empty() ? "" : ": ";
        for (const ChatSegment& segment : event.message) text += segment.text;
    }
    Log::Info("[CHAT] " + text);

    if (!event.display.empty())
    {
        line.segments = event.display;
        Push(std::move(line));
        return;
    }

    if (!event.sender.empty())
    {
        line.segments.push_back(ChatSegment{ "<", 0xAAAAAAu });
        for (const ChatSegment& segment : event.sender) line.segments.push_back(segment);
        line.segments.push_back(ChatSegment{ "> ", 0xAAAAAAu });
    }

    for (const ChatSegment& segment : event.message) line.segments.push_back(segment);

    Push(std::move(line));
}

void Chat::AddLine(const std::string& text, uint32_t colorRGB)
{
    ChatLine line;
    line.segments.push_back(ChatSegment{ text, colorRGB });
    Push(std::move(line));
}

void Chat::DeleteMessage(const ChatSignature& signature)
{
    {
        std::lock_guard<std::mutex> lock(mutex);
        deletions.push_back(signature);
    }
    ApplyDeletions();
}

void Chat::ApplyDeletions()
{
    constexpr auto MIN_SHOWN = std::chrono::seconds(3); // 60 ticks.
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (deletions.empty()) return;
    }

    // Looked up outside the lock, since a log line it writes may land in the chat.
    const std::vector<ChatSegment> marker = Translate("chat.deleted_marker", {}, 0xAAAAAAu, true);
    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(mutex);
    std::erase_if(deletions, [&](const ChatSignature& signature)
    {
        auto line = std::find_if(lines.begin(), lines.end(), [&](const ChatLine& l) { return l.signature == signature; });
        if (line == lines.end()) return true;
        if (now - line->added < MIN_SHOWN) return false;
        line->segments = marker;
        line->signature.reset();
        revision++;
        return true;
    });
}

std::vector<ChatLine> Chat::GetLines()
{
    std::lock_guard<std::mutex> lock(mutex);
    return std::vector<ChatLine>(lines.begin(), lines.end());
}

} // namespace Volcano::GUI
