// Standalone checks for Update Advancements and Recipe Book Add (src/network/AdvancementTracker.hpp, RecipeUnlocks.hpp).
// Build: clang++ -std=c++20 -Isrc tests/AdvancementTrackerTests.cpp src/network/AdvancementTracker.cpp src/network/RecipeUnlocks.cpp src/network/ItemTemplate.cpp src/network/NBT.cpp src/renderer/gui/ToastQueue.cpp -o AdvancementTrackerTests && ./AdvancementTrackerTests
#include <cstdio>
#include <algorithm>
#include "Logger.hpp"
#include "inventory/ItemRegistry.hpp"
#include "network/AdvancementTracker.hpp"
#include "network/RecipeUnlocks.hpp"
#include "network/SlotSkipper.hpp"

using namespace Volcano;

static int failures = 0;
#define CHECK(condition)                                                                \
    do {                                                                                \
        if (!(condition)) {                                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                  \
            failures++;                                                                 \
        }                                                                               \
    } while (0)

// What the client provides: plain string texts, and stacks without components.
namespace Volcano {
void Log::Warn(const std::string&) {}
std::vector<ChatSegment> ReadTextComponent(PacketReader& reader)
{
    std::string text;
    reader.ReadByte();
    text.resize(static_cast<uint16_t>(reader.ReadShort()));
    reader.ReadBytes(reinterpret_cast<uint8_t*>(text.data()), text.size());
    return { ChatSegment{ text } };
}
struct SlotSkipper::Impl {};
SlotSkipper::SlotSkipper(const std::string&) {}
SlotSkipper::~SlotSkipper() = default;
SlotSkipper& SlotSkipper::Instance() { static SlotSkipper skipper(""); return skipper; }
bool SlotSkipper::SkipComponents(PacketReader&, int32_t, int32_t, SlotComponentValues&) const { return false; }
int32_t ItemRegistry::LookupId(const std::string&) { return -1; }
} // namespace Volcano

static void WriteByte(PacketWriter& out, uint8_t value) { out.WriteBytes(&value, 1); }

static void WriteText(PacketWriter& out, const std::string& text)
{
    WriteByte(out, 8); // An NBT string.
    out.WriteShort(static_cast<int16_t>(text.size()));
    out.WriteBytes(reinterpret_cast<const uint8_t*>(text.data()), text.size());
}

static void WriteItem(PacketWriter& out, int id)
{
    for (int value : { id, 1, 0, 0 }) out.WriteVarInt(value);
}

// One advancement with a display and the criteria a AND (b OR c).
static void WriteAdvancement(PacketWriter& out, const std::string& id, const std::string& parent, int flags, int frame = 0)
{
    out.WriteString(id);
    out.WriteBool(!parent.empty());
    if (!parent.empty()) out.WriteString(parent);
    out.WriteBool(true);
    WriteText(out, "Title of " + id);
    WriteText(out, "Description");
    WriteItem(out, 7);
    out.WriteVarInt(frame);
    out.WriteInt(flags);
    if (flags & 1) out.WriteString("minecraft:gui/advancements/backgrounds/stone");
    out.WriteFloat(1.0f);
    out.WriteFloat(2.5f);
    out.WriteVarInt(2);
    out.WriteVarInt(1);
    out.WriteString("a");
    out.WriteVarInt(2);
    out.WriteString("b");
    out.WriteString("c");
    out.WriteBool(false);
}

static void WriteProgress(PacketWriter& out, const std::string& id, const std::vector<std::string>& done)
{
    out.WriteString(id);
    out.WriteVarInt(3);
    for (const std::string criterion : { "a", "b", "c" })
    {
        const bool obtained = std::find(done.begin(), done.end(), criterion) != done.end();
        out.WriteString(criterion);
        out.WriteBool(obtained);
        if (obtained) out.WriteLong(1700000000000);
    }
}

static size_t Send(AdvancementTracker& tracker, GUI::ToastQueue& toasts, const PacketWriter& packet)
{
    PacketReader reader(packet.Data().data(), packet.Data().size());
    tracker.OnPacket(reader, &toasts);
    CHECK(reader.Remaining() == 0);
    return toasts.Take().size();
}

int main()
{
    AdvancementTracker tracker;
    GUI::ToastQueue toasts;

    // The first list: children before parents, one without its parent, and one already complete.
    PacketWriter first;
    first.WriteBool(true);
    first.WriteVarInt(4);
    WriteAdvancement(first, "child", "root", 2, 2);
    WriteAdvancement(first, "root", "", 3);
    WriteAdvancement(first, "orphan", "nobody", 2);
    WriteAdvancement(first, "quiet", "root", 4);
    first.WriteVarInt(0);
    first.WriteVarInt(1);
    WriteProgress(first, "root", { "a", "c" });
    first.WriteBool(true);
    CHECK(Send(tracker, toasts, first) == 0);
    CHECK(tracker.GetAdvancements().size() == 3 && !tracker.Find("orphan"));
    CHECK(tracker.IsDone("root") && !tracker.IsDone("child"));
    CHECK(tracker.Find("root")->display->background == "minecraft:gui/advancements/backgrounds/stone");
    CHECK(tracker.Find("root")->display->y == 2.5f && tracker.Find("quiet")->display->hidden);

    auto progress = [&](const std::string& id, const std::vector<std::string>& done, bool show = true)
    {
        PacketWriter packet;
        packet.WriteBool(false);
        packet.WriteVarInt(0);
        packet.WriteVarInt(0);
        packet.WriteVarInt(1);
        WriteProgress(packet, id, done);
        packet.WriteBool(show);
        return packet;
    };
    CHECK(Send(tracker, toasts, progress("child", { "a" })) == 0); // Not complete yet.
    CHECK(Send(tracker, toasts, progress("child", { "b", "c" })) == 0);
    CHECK(Send(tracker, toasts, progress("quiet", { "a", "b" })) == 0); // Without show_toast.
    CHECK(Send(tracker, toasts, progress("orphan", { "a", "b" })) == 0);
    CHECK(Send(tracker, toasts, progress("child", { "a", "b" }, false)) == 0);
    {
        PacketWriter packet = progress("child", { "a", "b" });
        PacketReader reader(packet.Data().data(), packet.Data().size());
        tracker.OnPacket(reader, &toasts);
        std::vector<GUI::ToastEvent> events = toasts.Take();
        CHECK(events.size() == 1 && events[0].frame == GUI::ToastFrame::Goal && events[0].icon.itemId == 7);
        CHECK(events.size() == 1 && events[0].title[0].text == "Title of child");
    }
    {   // A truncated packet changes nothing.
        std::vector<uint8_t> cut(first.Data().begin(), first.Data().end() - 9);
        PacketReader reader(cut.data(), cut.size());
        bool threw = false;
        try { tracker.OnPacket(reader, &toasts); } catch (const std::exception&) { threw = true; }
        CHECK(threw && tracker.IsDone("child"));
    }
    {   // Removing the root takes its children.
        PacketWriter packet;
        packet.WriteBool(false);
        packet.WriteVarInt(0);
        packet.WriteVarInt(1);
        packet.WriteString("root");
        packet.WriteVarInt(0);
        packet.WriteBool(true);
        Send(tracker, toasts, packet);
        CHECK(tracker.GetAdvancements().empty() && tracker.GetProgress("child").empty());
    }

    // Two recipes, the second to be announced.
    PacketWriter recipes;
    recipes.WriteVarInt(2);
    for (int i = 0; i < 2; i++)
    {
        recipes.WriteVarInt(i);
        recipes.WriteVarInt(1); // Shaped, 2 x 1: a tag, and a composite of an item with a remainder.
        recipes.WriteVarInt(2);
        recipes.WriteVarInt(1);
        recipes.WriteVarInt(2);
        recipes.WriteVarInt(6);
        recipes.WriteString("minecraft:planks");
        recipes.WriteVarInt(10);
        recipes.WriteVarInt(1);
        for (int value : { 9, 4, 11, 4, 12 }) recipes.WriteVarInt(value);
        recipes.WriteVarInt(5); // The result, a stack.
        WriteItem(recipes, 20 + i);
        recipes.WriteVarInt(4); // The station, an item.
        recipes.WriteVarInt(30);
        recipes.WriteVarInt(0); // No group.
        recipes.WriteVarInt(3);
        recipes.WriteBool(true);
        recipes.WriteVarInt(2);
        recipes.WriteVarInt(0);
        recipes.WriteString("minecraft:planks");
        recipes.WriteVarInt(3);
        recipes.WriteVarInt(11);
        recipes.WriteVarInt(12);
        WriteByte(recipes, i == 1 ? 3 : 2);
    }
    recipes.WriteBool(true);
    PacketReader reader(recipes.Data().data(), recipes.Data().size());
    std::vector<RecipeUnlocks::Recipe> announced = RecipeUnlocks::Read(reader);
    CHECK(announced.size() == 1 && announced[0].result.itemId == 21 && announced[0].station.itemId == 30);
    CHECK(reader.Remaining() == 1); // Whether the list replaces the old one.

    if (failures == 0) std::printf("AdvancementTracker: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
