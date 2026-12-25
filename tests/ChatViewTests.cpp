// Standalone checks for the chat extras: the times, the combined repeats and the search, and that the messages stay as
// they were. Build: clang++ -std=c++20 -Isrc tests/ChatViewTests.cpp src/renderer/gui/models/ChatView.cpp -o ChatViewTests
#include <cstdio>
#include "renderer/gui/models/ChatView.hpp"

using namespace Volcano;
using namespace Volcano::GUI;

static int failures = 0;
#define CHECK(condition)                                                                \
    do {                                                                                \
        if (!(condition)) {                                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                  \
            failures++;                                                                 \
        }                                                                               \
    } while (0)

static ChatLine Line(const std::string& text, int minute = 0, uint32_t color = 0xFFFFFFu)
{
    std::tm local{};
    local.tm_year = 126;
    local.tm_mday = 5;
    local.tm_hour = 14;
    local.tm_min = minute;
    ChatLine line;
    line.segments = { ChatSegment{ text, color } };
    line.received = std::chrono::system_clock::from_time_t(std::mktime(&local));
    return line;
}

static std::string Shown(const ChatRow& row)
{
    std::string text;
    for (const ChatSegment& segment : row.segments) text += segment.text;
    return text;
}

int main()
{
    std::vector<ChatLine> lines = { Line("hi", 1), Line("hi", 2), Line("hi", 3), Line("Bye", 4), Line("hi", 5) };

    // Off: each message as it came.
    std::vector<ChatRow> rows = ChatView::Build(lines, {});
    CHECK(rows.size() == 5 && Shown(rows[0]) == "hi" && rows[0].segments.size() == 1);

    // Repeats count up and take the newest one's time.
    rows = ChatView::Build(lines, { true, true, "" });
    CHECK(rows.size() == 3);
    CHECK(Shown(rows[0]) == "[14:03] hi (x3)" && rows[0].plain == "hi" && rows[0].repeats == 3);
    CHECK(Shown(rows[1]) == "[14:04] Bye" && Shown(rows[2]) == "[14:05] hi");
    CHECK(lines.size() == 5 && lines[0].segments.size() == 1);

    // Another color, a signature or another click is another message.
    CHECK(!ChatView::Repeats(Line("a"), Line("a", 0, 0xFF0000u)));
    ChatLine isSigned = Line("a");
    isSigned.signature.emplace();
    CHECK(!ChatView::Repeats(isSigned, isSigned));
    ChatLine one = Line("a"), two = Line("a");
    one.segments[0].click = std::make_shared<ChatClick>(ChatClick{ ChatClick::Kind::OpenUrl, "x" });
    two.segments[0].click = std::make_shared<ChatClick>(ChatClick{ ChatClick::Kind::OpenUrl, "x" });
    CHECK(ChatView::Repeats(one, two));
    two.segments[0].click = std::make_shared<ChatClick>(ChatClick{ ChatClick::Kind::OpenUrl, "y" });
    CHECK(!ChatView::Repeats(one, two));

    // Search: any case, a blank query shows all, and the time isn't searched.
    CHECK(ChatView::Build(lines, { false, false, "BY" }).size() == 1);
    CHECK(ChatView::Build(lines, { false, false, "  " }).size() == 5);
    CHECK(ChatView::Build(lines, { true, false, "14:" }).empty());
    rows = ChatView::Build(lines, { false, true, "h" });
    CHECK(rows.size() == 2 && rows[0].repeats == 3 && rows[1].repeats == 1);
    CHECK(ChatView::LowerCase("\xC3\x89\xD0\x96\xD0\x81x\xE2\x82\xAC") == "\xC3\xA9\xD0\xB6\xD1\x91x\xE2\x82\xAC");

    if (failures == 0) std::printf("all chat view tests passed\n");
    return failures == 0 ? 0 : 1;
}
