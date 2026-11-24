// Standalone checks for the inventory click prediction (src/inventory/ClickPredictor.hpp).
// Build: clang++ -std=c++20 -Isrc/inventory tests/ClickPredictorTests.cpp -o ClickPredictorTests && ./ClickPredictorTests
#include <cstdio>
#include <cstdlib>
#include "ClickPredictor.hpp"

using namespace Volcano;
using namespace Volcano::ClickPredictor;

static int failures = 0;
#define CHECK(condition)                                                                \
    do {                                                                                \
        if (!(condition)) {                                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                  \
            failures++;                                                                 \
        }                                                                               \
    } while (0)

constexpr int32_t DIRT = 1, STONE = 2, PEARL = 3, SWORD = 4, HELMET = 5;

static Window MakeWindow(Kind kind, size_t count)
{
    Window window;
    window.kind = kind;
    window.slots.assign(count, ItemStack{});
    window.rules.assign(count, Rule::Free);
    window.maxStack = [](int32_t id) { return id == PEARL ? 16 : id == SWORD ? 1 : 64; };
    window.mayEquip = [](int32_t id) { return id == HELMET; };
    return window;
}

static ItemStack Stack(int32_t id, int count) { ItemStack s; s.itemId = id; s.count = static_cast<uint8_t>(count); return s; }

int main()
{
    // Pickup, place, merge, swap, with the item's own stack limit.
    {
        Window w = MakeWindow(Kind::Player, 46);
        w.slots[10] = Stack(DIRT, 10);
        Result r = Click(w, 10, 0, PICKUP);
        CHECK(r.predicted && w.slots[10].IsEmpty() && w.carried.count == 10 && r.changed == std::vector<int32_t>{ 10 });
        r = Click(w, 11, 0, PICKUP);
        CHECK(w.slots[11].count == 10 && w.carried.IsEmpty());
        w.carried = Stack(DIRT, 60);
        w.slots[11] = Stack(DIRT, 10);
        Click(w, 11, 0, PICKUP);
        CHECK(w.slots[11].count == 64 && w.carried.count == 6);
        w.carried = Stack(STONE, 5);
        Click(w, 11, 0, PICKUP);
        CHECK(w.slots[11].itemId == STONE && w.carried.itemId == DIRT && w.carried.count == 64);
    }
    {   // Right click: half, one, merge one.
        Window w = MakeWindow(Kind::Player, 46);
        w.slots[10] = Stack(DIRT, 11);
        Click(w, 10, 1, PICKUP);
        CHECK(w.carried.count == 6 && w.slots[10].count == 5);
        Click(w, 12, 1, PICKUP);
        CHECK(w.slots[12].count == 1 && w.carried.count == 5);
        Click(w, 12, 1, PICKUP);
        CHECK(w.slots[12].count == 2 && w.carried.count == 4);
    }
    {   // Stack limits: pearls stop at 16, a sword takes one.
        Window w = MakeWindow(Kind::Player, 46);
        w.carried = Stack(PEARL, 40);
        Click(w, 10, 0, PICKUP);
        CHECK(w.slots[10].count == 16 && w.carried.count == 24);
        Window s = MakeWindow(Kind::Player, 46);
        s.carried = Stack(SWORD, 1);
        Click(s, 10, 1, PICKUP);
        CHECK(s.slots[10].count == 1 && s.carried.IsEmpty());
    }
    {   // Outside: left drops it all, right one.
        Window w = MakeWindow(Kind::Player, 46);
        w.carried = Stack(DIRT, 3);
        Click(w, OUTSIDE, 1, PICKUP);
        CHECK(w.carried.count == 2);
        Click(w, OUTSIDE, 0, PICKUP);
        CHECK(w.carried.IsEmpty());
    }
    {   // A locked slot is left to the server and nothing changes.
        Window w = MakeWindow(Kind::Player, 46);
        w.rules[0] = Rule::Locked;
        w.slots[0] = Stack(DIRT, 4);
        Result r = Click(w, 0, 0, PICKUP);
        CHECK(!r.predicted && w.slots[0].count == 4 && w.carried.IsEmpty());
    }
    {   // Quick move in the player's window: main to hotbar (merging first), hotbar to main, armor stays unpredicted.
        Window w = MakeWindow(Kind::Player, 46);
        w.slots[10] = Stack(DIRT, 30);
        w.slots[37] = Stack(DIRT, 50);
        Result r = Click(w, 10, 0, QUICK_MOVE);
        CHECK(r.predicted && w.slots[37].count == 64 && w.slots[36].count == 16 && w.slots[10].IsEmpty());
        r = Click(w, 36, 0, QUICK_MOVE);
        CHECK(w.slots[9].count == 16 && w.slots[36].IsEmpty());
        w.slots[11] = Stack(HELMET, 1);
        r = Click(w, 11, 0, QUICK_MOVE);
        CHECK(!r.predicted && w.slots[11].itemId == HELMET);
    }
    {   // Chest: container to player fills from the end (hotbar last slot first), player to container from the start.
        Window w = MakeWindow(Kind::Generic, 27 + 36);
        w.slots[0] = Stack(DIRT, 5);
        Result r = Click(w, 0, 0, QUICK_MOVE);
        CHECK(r.predicted && w.slots[62].count == 5 && w.slots[0].IsEmpty());
        r = Click(w, 62, 0, QUICK_MOVE);
        CHECK(w.slots[0].count == 5 && w.slots[62].IsEmpty());
    }
    {   // Crafting table: grid to the player's inventory.
        Window w = MakeWindow(Kind::CraftingTable, 46);
        w.rules[0] = Rule::Locked;
        w.slots[3] = Stack(DIRT, 2);
        Click(w, 3, 0, QUICK_MOVE);
        CHECK(w.slots[45].count == 2 && w.slots[3].IsEmpty());
    }
    {   // Hotbar swap and drop.
        Window w = MakeWindow(Kind::Player, 46);
        w.slots[10] = Stack(DIRT, 9);
        w.slots[38] = Stack(STONE, 3);
        Click(w, 10, 2, SWAP);
        CHECK(w.slots[10].itemId == STONE && w.slots[38].itemId == DIRT);
        Click(w, 38, 0, THROW);
        CHECK(w.slots[38].count == 8);
        Click(w, 38, 1, THROW);
        CHECK(w.slots[38].IsEmpty());
    }
    {   // Double click gathers partial stacks before full ones.
        Window w = MakeWindow(Kind::Player, 46);
        w.carried = Stack(DIRT, 10);
        w.slots[9] = Stack(DIRT, 64);
        w.slots[10] = Stack(DIRT, 20);
        w.slots[11] = Stack(DIRT, 40);
        w.slots[12] = Stack(STONE, 1);
        Result r = Click(w, 12, 0, PICKUP_ALL);
        CHECK(r.predicted && w.carried.count == 64 && w.slots[10].IsEmpty() && w.slots[11].count == 6 && w.slots[9].count == 64);
    }
    {   // Modes the predictor doesn't know are left alone.
        Window w = MakeWindow(Kind::Player, 46);
        w.slots[10] = Stack(DIRT, 1);
        Result r = Click(w, 10, 0, QUICK_CRAFT);
        CHECK(!r.predicted);
    }

    if (failures == 0) std::printf("All click prediction checks passed.\n");
    return failures == 0 ? 0 : 1;
}
