#pragma once
#ifndef VOLCANO_CLICK_PREDICTOR_H
#define VOLCANO_CLICK_PREDICTOR_H

#include <algorithm>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "ItemStack.hpp"

namespace Volcano::ClickPredictor {

// Predicts what a click does to a window before the server answers, the way vanilla's own client runs
// AbstractContainerMenu.clicked locally (MultiPlayerGameMode.handleContainerInput) and tells the server which slots
// changed. The server stays the authority: whatever it sends back (Set Container Slot / Content) replaces the
// prediction, which is also the rollback when a click was refused.
//
// Only clicks whose outcome is fully known here are predicted. A slot with special rules (crafting results, armor,
// furnace slots, the slots of menus this client has no layout rules for) is Locked: a click that touches one is left
// for the server to answer, as before.

enum class Rule : uint8_t {
    Free,   // Takes any item and gives any item up.
    Locked, // Nothing is predicted for a click involving it.
};

// How quick move (Shift+click) is routed, which depends on the menu.
enum class Kind : uint8_t {
    Player,        // The player's own window (protocol window 0).
    Generic,       // Chest-style menus: a container grid above the player's 36 slots.
    CraftingTable, // Result at 0 and a 3x3 grid, then the player's 36.
    Other,         // No quick move prediction.
};

// Protocol click modes (ServerboundContainerClickPacket's ContainerInput).
enum Mode : int32_t {
    PICKUP = 0,
    QUICK_MOVE = 1,
    SWAP = 2,
    CLONE = 3,
    THROW = 4,
    QUICK_CRAFT = 5,
    PICKUP_ALL = 6,
};

constexpr int32_t OUTSIDE = -999;

struct Window {
    Kind kind = Kind::Other;
    std::vector<ItemStack> slots; // In protocol order.
    std::vector<Rule> rules;      // The same length as `slots`.
    ItemStack carried;
    // Largest stack of an item (items.json "stackSize"); 64 when unknown.
    std::function<int32_t(int32_t)> maxStack = [](int32_t) { return 64; };
    // True for items that may belong in an armor or equipment slot, which quick move would try first. Those are left
    // to the server since this client has no equipment data.
    std::function<bool(int32_t)> mayEquip = [](int32_t) { return false; };
};

struct Result {
    bool predicted = false;
    std::vector<int32_t> changed; // Slots whose contents differ afterwards, ascending.
};

namespace detail {

inline bool Same(const ItemStack& a, const ItemStack& b)
{
    return a.itemId == b.itemId && a.damage == b.damage && a.maxDamage == b.maxDamage && a.glint == b.glint;
}

inline int32_t Max(const Window& window, const ItemStack& item)
{
    return std::clamp(window.maxStack(item.itemId), 1, 99);
}

inline void Normalize(ItemStack& item)
{
    if (item.count == 0) item = ItemStack{};
}

inline bool Valid(const Window& window, int32_t slot)
{
    return slot >= 0 && static_cast<size_t>(slot) < window.slots.size();
}

// Vanilla's AbstractContainerMenu.moveItemStackTo: first onto matching stacks that have room, then into empty slots,
// walking [start, end) forward or in reverse. Takes from `item` and returns whether anything moved.
inline bool MoveTo(Window& window, ItemStack& item, int32_t start, int32_t end, bool reverse)
{
    bool moved = false;
    int32_t limit = Max(window, item);
    auto at = [&](int32_t i) { return reverse ? end - 1 - (i - start) : i; };

    if (limit > 1)
    {
        for (int32_t i = start; i < end && item.count > 0; i++)
        {
            int32_t index = at(i);
            ItemStack& target = window.slots[static_cast<size_t>(index)];
            if (window.rules[static_cast<size_t>(index)] != Rule::Free || target.IsEmpty() || !Same(target, item)) continue;
            int32_t room = limit - target.count;
            if (room <= 0) continue;
            int32_t amount = std::min<int32_t>(room, item.count);
            target.count = static_cast<uint8_t>(target.count + amount);
            item.count = static_cast<uint8_t>(item.count - amount);
            moved = true;
        }
    }
    for (int32_t i = start; i < end && item.count > 0; i++)
    {
        int32_t index = at(i);
        ItemStack& target = window.slots[static_cast<size_t>(index)];
        if (window.rules[static_cast<size_t>(index)] != Rule::Free || !target.IsEmpty()) continue;
        int32_t amount = std::min<int32_t>(limit, item.count);
        target = item;
        target.count = static_cast<uint8_t>(amount);
        item.count = static_cast<uint8_t>(item.count - amount);
        moved = true;
    }
    Normalize(item);
    return moved;
}

inline bool Pickup(Window& window, int32_t slotIndex, uint8_t button)
{
    if (slotIndex == OUTSIDE)
    {
        if (window.carried.IsEmpty()) return true;
        if (button == 0) window.carried = ItemStack{};
        else if (button == 1)
        {
            window.carried.count--;
            Normalize(window.carried);
        }
        else return false;
        return true;
    }
    if (!Valid(window, slotIndex) || button > 1) return false;
    if (window.rules[static_cast<size_t>(slotIndex)] != Rule::Free) return false;

    ItemStack& slot = window.slots[static_cast<size_t>(slotIndex)];
    ItemStack& carried = window.carried;
    if (slot.IsEmpty() && carried.IsEmpty()) return true;

    if (carried.IsEmpty())
    {
        if (button == 0)
        {
            carried = slot;
            slot = ItemStack{};
        }
        else
        {
            uint8_t half = static_cast<uint8_t>((slot.count + 1) / 2);
            carried = slot;
            carried.count = half;
            slot.count = static_cast<uint8_t>(slot.count - half);
            Normalize(slot);
        }
        return true;
    }

    int32_t limit = Max(window, carried);
    if (slot.IsEmpty())
    {
        int32_t amount = button == 0 ? std::min<int32_t>(carried.count, limit) : 1;
        slot = carried;
        slot.count = static_cast<uint8_t>(amount);
        carried.count = static_cast<uint8_t>(carried.count - amount);
        Normalize(carried);
        return true;
    }

    if (Same(slot, carried))
    {
        int32_t room = limit - slot.count;
        int32_t amount = button == 0 ? std::min<int32_t>(carried.count, room) : std::min<int32_t>(1, room);
        if (amount > 0)
        {
            slot.count = static_cast<uint8_t>(slot.count + amount);
            carried.count = static_cast<uint8_t>(carried.count - amount);
            Normalize(carried);
        }
        return true;
    }

    // A different item: they trade places if the whole carried stack fits.
    if (carried.count <= limit) std::swap(slot, carried);
    return true;
}

inline bool QuickMove(Window& window, int32_t slotIndex)
{
    if (!Valid(window, slotIndex) || window.kind == Kind::Other) return false;
    if (window.rules[static_cast<size_t>(slotIndex)] != Rule::Free) return false;
    ItemStack& slot = window.slots[static_cast<size_t>(slotIndex)];
    if (slot.IsEmpty()) return true;

    int32_t total = static_cast<int32_t>(window.slots.size());
    ItemStack item = slot;
    bool moved = false;

    switch (window.kind)
    {
    case Kind::Player:
        if (total != 46) return false;
        if (slotIndex >= 9 && slotIndex < 45)
        {
            // Armor and the like would go to their slot first; this client can't tell which items those are.
            if (window.mayEquip(item.itemId)) return false;
            moved = slotIndex < 36 ? MoveTo(window, item, 36, 45, false) : MoveTo(window, item, 9, 36, false);
        }
        else
        {
            moved = MoveTo(window, item, 9, 45, false); // From the grid, armor or off hand.
        }
        break;
    case Kind::Generic:
    {
        int32_t containerCount = total - 36;
        if (containerCount < 1) return false;
        moved = slotIndex < containerCount ? MoveTo(window, item, containerCount, total, true)
                                           : MoveTo(window, item, 0, containerCount, false);
        break;
    }
    case Kind::CraftingTable:
        if (total != 46) return false;
        if (slotIndex >= 1 && slotIndex < 10) moved = MoveTo(window, item, 10, 46, true);
        else if (window.mayEquip(item.itemId)) return false;
        else moved = slotIndex < 37 ? MoveTo(window, item, 37, 46, false) : MoveTo(window, item, 10, 37, false);
        break;
    default:
        return false;
    }

    if (moved) slot = item;
    return true;
}

// Mode 2: swap the slot with a hotbar slot (button 0-8) or the off hand (40).
inline bool Swap(Window& window, int32_t slotIndex, uint8_t button)
{
    if (!Valid(window, slotIndex) || !window.carried.IsEmpty()) return false;
    int32_t total = static_cast<int32_t>(window.slots.size());
    int32_t other;
    if (button <= 8)
    {
        other = (window.kind == Kind::Player ? 36 : total - 9) + button;
    }
    else if (button == 40 && window.kind == Kind::Player)
    {
        other = 45;
    }
    else return false;
    if (!Valid(window, other) || other == slotIndex) return other == slotIndex;
    if (window.rules[static_cast<size_t>(slotIndex)] != Rule::Free || window.rules[static_cast<size_t>(other)] != Rule::Free) return false;

    ItemStack& first = window.slots[static_cast<size_t>(slotIndex)];
    ItemStack& second = window.slots[static_cast<size_t>(other)];
    if (first.IsEmpty() && second.IsEmpty()) return true;
    // The stack going into `slotIndex` must fit its limit (it is a whole stack of the hotbar slot).
    if (!second.IsEmpty() && second.count > Max(window, second)) return false;
    std::swap(first, second);
    return true;
}

// Mode 4: drop one item (button 0) or the whole stack (button 1) of the slot.
inline bool Throw(Window& window, int32_t slotIndex, uint8_t button)
{
    if (!Valid(window, slotIndex) || !window.carried.IsEmpty() || button > 1) return false;
    if (window.rules[static_cast<size_t>(slotIndex)] != Rule::Free) return false;
    ItemStack& slot = window.slots[static_cast<size_t>(slotIndex)];
    if (slot.IsEmpty()) return true;
    if (button == 1) slot = ItemStack{};
    else
    {
        slot.count--;
        Normalize(slot);
    }
    return true;
}

// Mode 6 (a double click): gather matching stacks from the whole window into the carried stack, partial stacks
// before full ones. Result slots are never taken from.
inline bool PickupAll(Window& window, int32_t slotIndex, uint8_t button)
{
    if (button != 0 || window.carried.IsEmpty()) return false;
    if (slotIndex != OUTSIDE && !Valid(window, slotIndex)) return false;
    int32_t limit = Max(window, window.carried);

    for (int pass = 0; pass < 2; pass++)
    {
        for (size_t i = 0; i < window.slots.size() && window.carried.count < limit; i++)
        {
            if (window.rules[i] != Rule::Free) continue;
            ItemStack& candidate = window.slots[i];
            if (candidate.IsEmpty() || !Same(candidate, window.carried)) continue;
            bool full = candidate.count >= Max(window, candidate);
            if ((pass == 0) == full) continue; // First the stacks that aren't full, then the full ones.
            int32_t amount = std::min<int32_t>(limit - window.carried.count, candidate.count);
            window.carried.count = static_cast<uint8_t>(window.carried.count + amount);
            candidate.count = static_cast<uint8_t>(candidate.count - amount);
            Normalize(candidate);
        }
    }
    return true;
}

} // namespace detail

// Mode 5, dragging the carried stack across slots. `type` is the button
// pattern: 0 left (an even share each), 1 right (one each), 2 middle (full
// stacks, creative only). The packets are a start at OUTSIDE, an add for
// each slot, and an end at OUTSIDE, with buttons type * 4 + 0, 1 and 2.

// Vanilla's canItemQuickReplace: an empty slot, or one holding the same item
// with room (counting the carried stack too unless `sizeMatters`).
inline bool CanQuickReplace(const Window& window, const ItemStack& slot, const ItemStack& item, bool sizeMatters)
{
    if (slot.IsEmpty()) return true;
    if (!detail::Same(slot, item)) return false;
    return slot.count + (sizeMatters ? 0 : item.count) <= detail::Max(window, item);
}

// Whether the drag may take `slot` after the slots in `taken`.
inline bool CanDragInto(const Window& window, const std::vector<int32_t>& taken, int32_t slot, int type)
{
    if (!detail::Valid(window, slot) || window.carried.IsEmpty()) return false;
    if (window.rules[static_cast<size_t>(slot)] != Rule::Free) return false;
    if (std::find(taken.begin(), taken.end(), slot) != taken.end()) return false;
    if (type != 2 && window.carried.count <= taken.size()) return false;
    return CanQuickReplace(window, window.slots[static_cast<size_t>(slot)], window.carried, true);
}

// What the drag would leave: `stacks` is what each of `slots` would hold, `carried` what stays on the cursor.
struct Spread {
    std::vector<ItemStack> stacks;
    ItemStack carried;
};

// Vanilla's end-of-drag distribution, without changing the window.
inline Spread SpreadCarried(const Window& window, const std::vector<int32_t>& slots, int type)
{
    Spread spread;
    spread.carried = window.carried;
    if (window.carried.IsEmpty() || slots.empty()) return spread;

    int32_t limit = detail::Max(window, window.carried);
    int32_t share = type == 0 ? window.carried.count / static_cast<int32_t>(slots.size()) : type == 1 ? 1 : limit;
    int32_t left = window.carried.count;
    for (int32_t index : slots)
    {
        ItemStack stack = detail::Valid(window, index) ? window.slots[static_cast<size_t>(index)] : ItemStack{};
        bool takes = detail::Valid(window, index) && window.rules[static_cast<size_t>(index)] == Rule::Free
            && CanQuickReplace(window, stack, window.carried, true)
            && (type == 2 || window.carried.count >= slots.size());
        if (takes)
        {
            int32_t before = stack.IsEmpty() ? 0 : stack.count;
            int32_t after = std::min(share + before, limit);
            left -= after - before;
            stack = window.carried;
            stack.count = static_cast<uint8_t>(after);
        }
        spread.stacks.push_back(stack);
    }
    spread.carried.count = static_cast<uint8_t>(std::clamp(left, 0, 255));
    detail::Normalize(spread.carried);
    return spread;
}

// Ends a drag on `window` in place. `predicted` is false (nothing changed) when there are no slots to spread over.
inline Result QuickCraft(Window& window, const std::vector<int32_t>& slots, int type)
{
    Result result;
    if (slots.empty() || window.carried.IsEmpty()) return result;

    Spread spread = SpreadCarried(window, slots, type);
    std::vector<ItemStack> before = window.slots;
    for (size_t i = 0; i < slots.size(); i++)
    {
        if (detail::Valid(window, slots[i])) window.slots[static_cast<size_t>(slots[i])] = spread.stacks[i];
    }
    window.carried = spread.carried;

    result.predicted = true;
    for (size_t i = 0; i < window.slots.size(); i++)
    {
        const ItemStack& a = before[i];
        const ItemStack& b = window.slots[i];
        bool differs = a.IsEmpty() != b.IsEmpty() || (!a.IsEmpty() && (!detail::Same(a, b) || a.count != b.count));
        if (differs) result.changed.push_back(static_cast<int32_t>(i));
    }
    return result;
}

// Runs one click on `window` in place. `predicted` is false (and the window is left as it was) when the click is not
// one this client can resolve alone.
inline Result Click(Window& window, int32_t slotIndex, uint8_t button, int32_t mode)
{
    Window before = window;
    bool ok = false;
    switch (mode)
    {
    case PICKUP: ok = detail::Pickup(window, slotIndex, button); break;
    case QUICK_MOVE: ok = window.carried.IsEmpty() && detail::QuickMove(window, slotIndex); break;
    case SWAP: ok = detail::Swap(window, slotIndex, button); break;
    case THROW: ok = detail::Throw(window, slotIndex, button); break;
    case PICKUP_ALL: ok = detail::PickupAll(window, slotIndex, button); break;
    default: break;
    }

    Result result;
    if (!ok)
    {
        window = std::move(before);
        return result;
    }
    result.predicted = true;
    for (size_t i = 0; i < window.slots.size(); i++)
    {
        const ItemStack& a = before.slots[i];
        const ItemStack& b = window.slots[i];
        bool differs = a.IsEmpty() != b.IsEmpty() || (!a.IsEmpty() && (!detail::Same(a, b) || a.count != b.count));
        if (differs) result.changed.push_back(static_cast<int32_t>(i));
    }
    return result;
}

} // namespace Volcano::ClickPredictor

#endif
