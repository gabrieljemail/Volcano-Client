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

bool InventoryManager::BuildPredictionWindow(ClickPredictor::Window& window)
{
    using ClickPredictor::Rule;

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
        if (slot == nullptr) return false; // A layout this client doesn't know: leave it to the server.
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
    return true;
}

// Writes what a prediction changed back into the window, and describes it for the packet.
InventoryManager::PredictedClick InventoryManager::ApplyPrediction(const ClickPredictor::Window& window,
    const ClickPredictor::Result& result)
{
    PredictedClick out;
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

InventoryManager::PredictedClick InventoryManager::PredictClick(int32_t protocolIndex, uint8_t button, int32_t mode)
{
    std::lock_guard<std::mutex> lock(mutex);
    ClickPredictor::Window window;
    if (!BuildPredictionWindow(window)) return PredictedClick{};

    ClickPredictor::Result result = ClickPredictor::Click(window, protocolIndex, button, mode);
    if (!result.predicted) return PredictedClick{};
    return ApplyPrediction(window, result);
}

InventoryManager::PredictedClick InventoryManager::PredictQuickCraft(const std::vector<int32_t>& slots, int type)
{
    std::lock_guard<std::mutex> lock(mutex);
    ClickPredictor::Window window;
    if (!BuildPredictionWindow(window)) return PredictedClick{};

    ClickPredictor::Result result = ClickPredictor::QuickCraft(window, slots, type);
    if (!result.predicted) return PredictedClick{};
    return ApplyPrediction(window, result);
}

InventoryManager::DragPreview InventoryManager::PreviewQuickCraft(const std::vector<int32_t>& slots, int type)
{
    std::lock_guard<std::mutex> lock(mutex);
    DragPreview preview;
    ClickPredictor::Window window;
    if (!BuildPredictionWindow(window)) return preview;

    ClickPredictor::Spread spread = ClickPredictor::SpreadCarried(window, slots, type);
    for (size_t i = 0; i < slots.size(); i++) preview.stacks.emplace_back(slots[i], spread.stacks[i]);
    preview.carried = spread.carried;
    preview.valid = true;
    return preview;
}

bool InventoryManager::CanDragInto(int32_t slot, const std::vector<int32_t>& taken, int type)
{
    std::lock_guard<std::mutex> lock(mutex);
    ClickPredictor::Window window;
    return BuildPredictionWindow(window) && ClickPredictor::CanDragInto(window, taken, slot, type);
}

} // namespace Volcano
