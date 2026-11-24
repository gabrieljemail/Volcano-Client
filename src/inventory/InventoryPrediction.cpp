#include "InventoryManager.hpp"
#include <string>
#include "ClickPredictor.hpp"
#include "ItemRegistry.hpp"

namespace Volcano {

namespace {

// MenuType ids (see InventoryManager::CRAFTING_MENU_TYPE): generic_9x1 to generic_9x6, generic_3x3 and hopper are
// plain grids of free slots, so quick move and every click on them behave the same as in the player's inventory.
bool IsPlainContainer(int32_t menuType)
{
    return (menuType >= 0 && menuType <= 6) || menuType == 16;
}

bool EndsWith(const std::string& text, const char* suffix)
{
    std::string end(suffix);
    return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0;
}

// Items quick move would try to wear or hold first. Names stand in for the equippable component.
bool MayEquip(int32_t itemId)
{
    const ItemRegistry::ItemTypeInfo* info = ItemRegistry::Lookup(itemId);
    if (info == nullptr) return false;
    const std::string& name = info->name;
    return EndsWith(name, "_helmet") || EndsWith(name, "_chestplate") || EndsWith(name, "_leggings")
        || EndsWith(name, "_boots") || EndsWith(name, "_head") || EndsWith(name, "_skull") || name == "elytra"
        || name == "carved_pumpkin" || name == "shield";
}

int32_t MaxStack(int32_t itemId)
{
    const ItemRegistry::ItemTypeInfo* info = ItemRegistry::Lookup(itemId);
    return info != nullptr ? info->maxStackSize : 64;
}

} // namespace

InventoryManager::PredictedClick InventoryManager::PredictClick(int32_t protocolIndex, uint8_t button, int32_t mode)
{
    using ClickPredictor::Rule;

    std::lock_guard<std::mutex> lock(mutex);
    PredictedClick out;

    ClickPredictor::Window window;
    window.maxStack = MaxStack;
    window.mayEquip = MayEquip;
    window.carried = carriedItem;

    size_t slotCount;
    if (activeWindowId == 0)
    {
        window.kind = ClickPredictor::Kind::Player;
        slotCount = 46;
    }
    else
    {
        window.kind = IsPlainContainer(activeWindowType) ? ClickPredictor::Kind::Generic
            : activeWindowType == CRAFTING_MENU_TYPE && containerSlots.size() == 10 ? ClickPredictor::Kind::CraftingTable
            : ClickPredictor::Kind::Other;
        slotCount = containerSlots.size() + MAIN_INVENTORY_SIZE + HOTBAR_SIZE;
    }

    window.slots.resize(slotCount);
    window.rules.assign(slotCount, Rule::Free);
    for (size_t i = 0; i < slotCount; i++)
    {
        ItemStack* slot = GetWindowSlot(static_cast<int32_t>(i));
        if (slot == nullptr) return out; // A layout this client doesn't know: leave it to the server.
        window.slots[i] = *slot;
    }

    if (activeWindowId == 0)
    {
        window.rules[0] = Rule::Locked; // The crafting result.
        for (size_t i = 5; i <= 8; i++) window.rules[i] = Rule::Locked; // Armor takes only matching equipment.
    }
    else if (window.kind == ClickPredictor::Kind::CraftingTable)
    {
        window.rules[0] = Rule::Locked;
    }
    else if (window.kind != ClickPredictor::Kind::Generic)
    {
        for (size_t i = 0; i < containerSlots.size(); i++) window.rules[i] = Rule::Locked;
    }

    ClickPredictor::Result result = ClickPredictor::Click(window, protocolIndex, button, mode);
    if (!result.predicted) return out;

    for (int32_t index : result.changed)
    {
        *GetWindowSlot(index) = window.slots[static_cast<size_t>(index)];
        out.changed.emplace_back(index, window.slots[static_cast<size_t>(index)]);
    }
    carriedItem = window.carried;
    out.carried = window.carried;
    out.predicted = true;
    return out;
}

} // namespace Volcano
