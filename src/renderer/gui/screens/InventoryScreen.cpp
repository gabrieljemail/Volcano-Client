#include "InventoryScreen.hpp"
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <imgui.h>
#include "../ControlRenderer.hpp"
#include "../GUIController.hpp"
#include "../ItemSlotView.hpp"
#include "../PlayerPreview.hpp"
#include "../PincelSprite.hpp"
#include "../Theme.hpp"
#include "DropKey.hpp"
#include "InputHandler.hpp"
#include "ItemTooltip.hpp"
#include "inventory/ItemRegistry.hpp"
#include "inventory/ToolStats.hpp"
#include "network/SkinFetcher.hpp"

// The network side, declared here rather than including NetworkClient.hpp (see GUIController.cpp for why).
namespace Volcano {
void SendContainerClick(Application* state, int32_t windowId, int32_t stateId, int32_t slot, uint8_t button,
                        int32_t mode, const std::vector<std::pair<int32_t, ItemStack>>& changed,
                        const ItemStack& carriedItem);
}

namespace Volcano::GUI {

namespace {

using Pincel::Color;
using Pincel::Element;
using Pincel::Orientation;
using Pincel::PointerEvents;
using Pincel::Position;

constexpr float ITEM_SIZE = 16.0f;
constexpr float PANEL_WIDTH = 176.0f;
constexpr int HOTBAR_SLOTS = 9;
constexpr const char* ART = "assets/minecraft/textures/gui/";

constexpr Color LABEL_COLOR{ 64, 64, 64 }; // Vanilla's, on the light panel.
constexpr Color NO_SHADOW{ 0, 0, 0, 0.0f }; // Dark text gets no shadow, which would only muddy it.
constexpr Color DRAG_SHADE{ 255, 255, 255, 0.5f }; // Over the slots a drag has crossed, vanilla's 0x80ffffff.

// Where each slot of the open window goes, in texture pixels: the top-left of the 16x16 item area,
// relative to the panel (its art already has the slot frames drawn).
struct SlotDef {
    int32_t index; // The protocol slot index.
    float x;
    float y;
};

struct Layout {
    std::vector<SlotDef> slots;
    std::string background = std::string(ART) + "container/inventory.png";
    float panelHeight = 166.0f;
    int genericRows = 0; // Above 0: generic_54's art, drawn in a top and a bottom piece.
    float titleX = 8.0f;
    int32_t windowId = 0;
    int32_t windowType = 0;
    int32_t containerCount = 0;

    bool SameAs(const Layout& other) const
    {
        return windowId == other.windowId && windowType == other.windowType && containerCount == other.containerCount;
    }
};

Layout ComputeLayout(Application* state)
{
    Layout layout;
    {
        std::lock_guard<std::mutex> lock(state->inventory.mutex);
        layout.windowId = state->inventory.activeWindowId;
        layout.windowType = state->inventory.activeWindowType;
        layout.containerCount = static_cast<int32_t>(state->inventory.containerSlots.size());
    }
    int32_t containerCount = layout.containerCount;
    std::vector<SlotDef>& slots = layout.slots;

    // The player's inventory and hotbar, placed by their first protocol index.
    auto addPlayerSlots = [&](int32_t firstMain, float mainY, int32_t firstHotbar, float hotbarY)
    {
        for (int row = 0; row < 3; row++)
        {
            for (int col = 0; col < 9; col++)
            {
                slots.push_back({ firstMain + row * 9 + col, 8.0f + static_cast<float>(col) * 18.0f, mainY + static_cast<float>(row) * 18.0f });
            }
        }
        for (int col = 0; col < 9; col++) slots.push_back({ firstHotbar + col, 8.0f + static_cast<float>(col) * 18.0f, hotbarY });
    };

    if (layout.windowId == 0)
    {
        for (int i = 0; i < 4; i++) slots.push_back({ 5 + i, 8.0f, 8.0f + static_cast<float>(i) * 18.0f });
        slots.push_back({ 45, 77.0f, 62.0f });
        for (int row = 0; row < 2; row++)
        {
            for (int col = 0; col < 2; col++)
            {
                slots.push_back({ 1 + row * 2 + col, 98.0f + static_cast<float>(col) * 18.0f, 18.0f + static_cast<float>(row) * 18.0f });
            }
        }
        slots.push_back({ 0, 154.0f, 28.0f });
        addPlayerSlots(9, 84.0f, 36, 142.0f);
    }
    else if (layout.windowType == InventoryManager::CRAFTING_MENU_TYPE && containerCount >= 10)
    {
        layout.background = std::string(ART) + "container/crafting_table.png";
        layout.titleX = 29.0f;
        slots.push_back({ 0, 124.0f, 35.0f });
        for (int row = 0; row < 3; row++)
        {
            for (int col = 0; col < 3; col++)
            {
                slots.push_back({ 1 + row * 3 + col, 30.0f + static_cast<float>(col) * 18.0f, 17.0f + static_cast<float>(row) * 18.0f });
            }
        }
        addPlayerSlots(containerCount, 84.0f, containerCount + 27, 142.0f);
    }
    else if (layout.windowType == InventoryManager::FURNACE_MENU_TYPE && containerCount >= 3)
    {
        layout.background = std::string(ART) + "container/furnace.png";
        slots.push_back({ 0, 56.0f, 17.0f });
        slots.push_back({ 1, 56.0f, 53.0f });
        slots.push_back({ 2, 116.0f, 35.0f });
        addPlayerSlots(containerCount, 84.0f, containerCount + 27, 142.0f);
    }
    else
    {
        // A chest-style grid, which is also the fallback for any menu without a layout of its own.
        layout.background = std::string(ART) + "container/generic_54.png";
        layout.genericRows = std::max(1, (containerCount + 8) / 9);
        layout.panelHeight = 114.0f + static_cast<float>(layout.genericRows) * 18.0f;
        for (int32_t i = 0; i < containerCount; i++)
        {
            slots.push_back({ i, 8.0f + static_cast<float>(i % 9) * 18.0f, 18.0f + static_cast<float>(i / 9) * 18.0f });
        }
        addPlayerSlots(containerCount, layout.panelHeight - 82.0f, containerCount + 27, layout.panelHeight - 24.0f);
    }
    return layout;
}

// ---- The screen ----

struct InventoryView {
    Layout layout;
    std::vector<ItemSlotView> slots;
    Element title;
    Element highlightBack;
    Element highlightFront;
    Element cursor;          // Fixed, following the mouse, with the carried stack in it.
    ItemSlotView carried;
    Element tooltip;
    int32_t tooltipItem = -1;
    int32_t tooltipDamage = -1;
    DropKeyTracker dropKey;
    Element player;          // The player model beside the armor slots (the player's own window only).
    int playerWidth = 0;
    int playerHeight = 0;
    int playerLookX = INT_MIN; // What the picture was last drawn for, in quarter GUI units; see UpdatePlayerPreview.
    int playerLookY = INT_MIN;
    int playerArt = 0;
    bool playerRealSkin = false;
    std::vector<uint8_t> playerPixels;
    int32_t lastClickSlot = INT_MIN; // For double clicks: the slot of the last left click and when it happened.
    double lastClickTime = -1.0;
    Element panel;           // The window itself: a click outside its rectangle drops the cursor stack.

    // A drag of the carried stack across slots, to spread it. `type` is the mouse button's number (0 left, 1 right,
    // 2 middle), which is also the click pattern the server expects.
    struct SpreadDrag {
        bool active = false;
        int type = 0;
        std::vector<int32_t> slots; // Protocol indices, in the order they were crossed.
    };
    SpreadDrag drag;
};

Element AddArt(Element parent, const Sprite& sprite, int left, int top)
{
    Pincel::Insets at;
    at.left = left;
    at.top = top;
    auto image = sprite.AddTo(parent);
    if (!image) return Element();
    image->SetPosition(Position::Absolute).SetInsets(at).SetPointerEvents(PointerEvents::None);
    return *image;
}

void BuildInventory(ControlRenderer& ui, Application* state, Screen& screen, InventoryView& view)
{
    int art = ui.Units(1.0f) + 1; // Screen pixels per vanilla texture pixel.
    int logical = 256;            // The container sheets' size in those, whatever the pack's resolution.
    auto pixels = [art](float texels) { return static_cast<int>(std::lround(texels * static_cast<float>(art))); };
    int fontPixels = (ui.Units(1.0f) + 1) * static_cast<int>(Theme::SMALL_FONT_SIZE);

    view.layout = ComputeLayout(state);
    const Layout& layout = view.layout;

    // The panel only holds things placed against it, and lets the mouse through to the backdrop.
    Element panel = ui.Column().AddStack(Orientation::Vertical);
    panel.SetSize(static_cast<uint16_t>(pixels(PANEL_WIDTH)), static_cast<uint16_t>(pixels(layout.panelHeight)))
        .SetPointerEvents(PointerEvents::None);
    view.panel = panel;
    view.drag = InventoryView::SpreadDrag{};

    Sprite background = Sprite::Cached(layout.background);
    if (layout.genericRows > 0)
    {
        int topHeight = 17 + layout.genericRows * 18;
        AddArt(panel, background.Region(logical, logical, 0, 0, 176, topHeight, art), 0, 0);
        AddArt(panel, background.Region(logical, logical, 0, 126, 176, 96, art), 0, pixels(static_cast<float>(topHeight)));
    }
    else
    {
        AddArt(panel, background.Region(logical, logical, 0, 0, 176, static_cast<int>(layout.panelHeight), art), 0, 0);
    }

    // The player's own window has the player in the frame left of the crafting grid (vanilla's 26,8 to 75,78).
    view.player = Element();
    if (layout.windowId == 0)
    {
        view.playerWidth = pixels(49.0f);
        view.playerHeight = pixels(70.0f);
        Sprite blank;
        blank.width = view.playerWidth;
        blank.height = view.playerHeight;
        blank.rgba.assign(static_cast<size_t>(blank.width) * static_cast<size_t>(blank.height) * 4, 0);
        view.player = AddArt(panel, blank, pixels(26.0f), pixels(8.0f));
        view.playerLookX = INT_MIN;
        view.playerLookY = INT_MIN;
    }

    // The container's own name and "Inventory" over the player's part.
    view.title = Element();
    if (layout.windowId != 0)
    {
        Pincel::Insets titleAt;
        titleAt.left = pixels(layout.titleX);
        titleAt.top = pixels(6.0f);
        view.title = panel.AddText(screen.title);
        view.title.SetPosition(Position::Absolute).SetInsets(titleAt).SetForeground(LABEL_COLOR)
            .SetTextShadow(NO_SHADOW).SetPointerEvents(PointerEvents::None);

        Pincel::Insets inventoryAt;
        inventoryAt.left = pixels(8.0f);
        inventoryAt.top = pixels(layout.panelHeight - 94.0f);
        panel.AddText("Inventory").SetPosition(Position::Absolute).SetInsets(inventoryAt).SetForeground(LABEL_COLOR)
            .SetTextShadow(NO_SHADOW).SetPointerEvents(PointerEvents::None);
    }

    // The hover highlight goes behind the items and its front half over them.
    view.highlightBack = AddArt(panel, Sprite::Cached(std::string(ART) + "sprites/container/slot_highlight_back.png").Region(24, 24, 0, 0, 24, 24, art), 0, 0);
    view.highlightBack.SetVisible(false);

    view.slots.clear();
    for (const SlotDef& slot : layout.slots)
    {
        view.slots.push_back(ItemSlotView::Add(panel, pixels(slot.x), pixels(slot.y), pixels(ITEM_SIZE), fontPixels));
    }

    view.highlightFront = AddArt(panel, Sprite::Cached(std::string(ART) + "sprites/container/slot_highlight_front.png").Region(24, 24, 0, 0, 24, 24, art), 0, 0);
    view.highlightFront.SetVisible(false);

    // The stack on the cursor, and the item tooltip, over everything and out of the mouse's way.
    view.cursor = ui.Overlay().AddStack(Orientation::Vertical);
    view.cursor.SetPosition(Position::Fixed)
        .SetSize(static_cast<uint16_t>(pixels(ITEM_SIZE)), static_cast<uint16_t>(pixels(ITEM_SIZE)))
        .SetPointerEvents(PointerEvents::None);
    view.carried = ItemSlotView::Add(view.cursor, 0, 0, pixels(ITEM_SIZE), fontPixels);
    view.carried.Slot().SetPointerEvents(PointerEvents::None);

    view.tooltip = ui.Overlay().AddStack(Orientation::Vertical);
    view.tooltip.SetPosition(Position::Fixed)
        .SetPointerEvents(PointerEvents::None)
        .SetPadding(static_cast<uint16_t>(pixels(4.0f)))
        .SetBackground(Color{ 16, 0, 16, 240.0f / 255.0f })
        .SetBorder(static_cast<uint16_t>(std::max(1, pixels(1.0f))), Color{ 60, 8, 140 })
        .SetVisible(false);
    view.tooltipItem = -1;
    view.tooltipDamage = -1;
}

// Redraws the player to look at the mouse, like vanilla: the head and body follow the cursor by an angle that grows
// with its distance from the middle of the frame. Only when the look (in quarter GUI units), the skin or the scale
// changed, so a still mouse costs nothing.
void UpdatePlayerPreview(ControlRenderer& ui, Application* state, InventoryView& view, int art)
{
    Element::Rect rect = view.player.GetRect();
    const Pincel::MouseInput& mouse = ui.Mouse();
    float scale = static_cast<float>(art);
    float dx = 0.0f;
    float dy = 0.0f;
    if (!std::isnan(mouse.x))
    {
        dx = (static_cast<float>(mouse.x) - (static_cast<float>(rect.x) + static_cast<float>(rect.w) * 0.5f)) / scale;
        dy = (static_cast<float>(mouse.y) - (static_cast<float>(rect.y) + static_cast<float>(rect.h) * 0.5f)) / scale;
    }

    // The local player's own skin, once downloaded; Steve until then.
    SkinImage skin;
    bool real = false;
    if (state->skinFetcher != nullptr)
    {
        real = state->skinFetcher->TryGetSkin("local", skin);
        if (!real)
        {
            Application::SkinSource source;
            bool known = false;
            {
                std::lock_guard<std::mutex> lock(state->skinSourcesMutex);
                auto found = state->skinSources.find("local");
                if (found != state->skinSources.end())
                {
                    source = found->second;
                    known = true;
                }
            }
            if (known) state->skinFetcher->Request("local", source.url, source.slim);
        }
    }

    int lookX = static_cast<int>(std::lround(dx * 4.0f));
    int lookY = static_cast<int>(std::lround(dy * 4.0f));
    if (lookX == view.playerLookX && lookY == view.playerLookY && art == view.playerArt && real == view.playerRealSkin) return;

    const uint8_t* pixels = nullptr;
    bool slim = false;
    if (real)
    {
        pixels = skin.pixels.data();
        slim = skin.slim;
    }
    else
    {
        const Sprite& steve = Sprite::Cached("assets/minecraft/textures/entity/player/wide/steve.png");
        if (steve.width == 64 && steve.height == 64) pixels = steve.rgba.data();
    }
    if (pixels == nullptr) return;

    PlayerPreview::Look look;
    look.mouseDx = static_cast<float>(lookX) * 0.25f;
    look.mouseDy = static_cast<float>(lookY) * 0.25f;
    if (!PlayerPreview::Render(pixels, slim, view.playerWidth, view.playerHeight, scale, look, view.playerPixels)) return;
    view.player.SetImage(view.playerPixels.data(), static_cast<uint32_t>(view.playerWidth), static_cast<uint32_t>(view.playerHeight));
    view.playerLookX = lookX;
    view.playerLookY = lookY;
    view.playerArt = art;
    view.playerRealSkin = real;
}

void UpdateInventory(ControlRenderer& ui, Application* state, Screen& screen, InventoryView& view)
{
    // A different window (the player's, a chest, a furnace...) has different slots.
    if (!ComputeLayout(state).SameAs(view.layout))
    {
        ui.Rebuild();
        return;
    }
    int art = ui.Units(1.0f) + 1;
    auto pixels = [art](float texels) { return static_cast<int>(std::lround(texels * static_cast<float>(art))); };

    if (view.player.IsValid()) UpdatePlayerPreview(ui, state, view, art);

    std::array<ItemStack, InventoryManager::ARMOR_SIZE> armorItems;
    std::array<ItemStack, 5> craftingItems; // 0 = result, 1-4 = 2x2 grid.
    ItemStack offhandItem;
    std::array<ItemStack, InventoryManager::MAIN_INVENTORY_SIZE> mainItems;
    std::array<ItemStack, HOTBAR_SLOTS> hotbarItems;
    std::vector<ItemStack> containerItems;
    int32_t activeWindowId;
    ItemStack carriedItem;
    {
        std::lock_guard<std::mutex> lock(state->inventory.mutex);
        for (size_t i = 0; i < armorItems.size(); i++) armorItems[i] = state->inventory.armor.Get(i);
        offhandItem = state->inventory.offhand.Get(0);
        for (size_t i = 0; i < craftingItems.size(); i++) craftingItems[i] = state->inventory.crafting.Get(i);
        for (size_t i = 0; i < mainItems.size(); i++) mainItems[i] = state->inventory.mainInventory.Get(i);
        for (size_t i = 0; i < hotbarItems.size(); i++) hotbarItems[i] = state->inventory.hotbar.Get(i);
        containerItems = state->inventory.containerSlots;
        activeWindowId = state->inventory.activeWindowId;
        carriedItem = state->inventory.carriedItem;
    }
    int32_t containerCount = static_cast<int32_t>(containerItems.size());

    // The item at a protocol slot index in this layout.
    static const ItemStack emptyItem{};
    auto itemAt = [&](int32_t index) -> const ItemStack&
    {
        if (activeWindowId == 0)
        {
            if (index >= 0 && index <= 4) return craftingItems[static_cast<size_t>(index)];
            if (index >= 5 && index <= 8) return armorItems[static_cast<size_t>(index - 5)];
            if (index >= 9 && index <= 35) return mainItems[static_cast<size_t>(index - 9)];
            if (index >= 36 && index <= 44) return hotbarItems[static_cast<size_t>(index - 36)];
            if (index == 45) return offhandItem;
            return emptyItem;
        }
        if (index < 0) return emptyItem;
        if (index < containerCount) return containerItems[static_cast<size_t>(index)];
        int32_t playerSlot = index - containerCount;
        if (playerSlot < 27) return mainItems[static_cast<size_t>(playerSlot)];
        if (playerSlot < 36) return hotbarItems[static_cast<size_t>(playerSlot - 27)];
        return emptyItem;
    };

    if (view.title.IsValid()) view.title.SetText(screen.title);
    const std::vector<SlotDef>& defs = view.layout.slots;
    for (size_t i = 0; i < defs.size(); i++) view.slots[i].Set(itemAt(defs[i].index));

    auto windowAndState = [&](int32_t& windowId, int32_t& stateId)
    {
        std::lock_guard<std::mutex> lock(state->inventory.mutex);
        windowId = state->inventory.activeWindowId;
        stateId = windowId == 0 ? state->inventory.playerStateId : state->inventory.activeWindowStateId;
    };

    // A click: predicted here the way vanilla's client does (InventoryManager::PredictClick), then told to the server
    // together with what it changed. The server's answer replaces the prediction, so a refused click rolls back. Clicks
    // the prediction can't resolve (a crafting result, armor, furnace slots) leave everything to the server.
    auto click = [&](int32_t protocolIndex, uint8_t button, int32_t mode)
    {
        int32_t windowId, stateId;
        windowAndState(windowId, stateId);
        InventoryManager::PredictedClick predicted = state->inventory.PredictClick(protocolIndex, button, mode);
        ItemStack cursorItem = predicted.carried;
        if (!predicted.predicted)
        {
            std::lock_guard<std::mutex> lock(state->inventory.mutex);
            cursorItem = state->inventory.carriedItem;
        }
        SendContainerClick(state, windowId, stateId, protocolIndex, button, mode, predicted.changed, cursorItem);
    };

    // Which slot is under the mouse. By position, since a pressed element may keep Pincel's hover during a drag.
    const Pincel::MouseInput& mouse = ui.Mouse();
    int hovered = -1;
    for (size_t i = 0; i < defs.size() && !std::isnan(mouse.x); i++)
    {
        Element::Rect rect = view.slots[i].Slot().GetRect();
        if (mouse.x >= rect.x && mouse.x < rect.x + rect.w && mouse.y >= rect.y && mouse.y < rect.y + rect.h)
        {
            hovered = static_cast<int>(i);
        }
    }
    bool shiftHeld = ImGui::GetIO().KeyShift;

    // Dragging the carried stack across slots spreads it: the left button gives each slot an even share, the right
    // one item each, and the middle (creative) full stacks. A drag over fewer than two slots is a plain click.
    InventoryView::SpreadDrag& drag = view.drag;
    bool spread = false; // This frame's release spread the stack, so the click it also is gets dropped.
    if (carriedItem.IsEmpty() || shiftHeld)
    {
        drag = InventoryView::SpreadDrag{};
    }
    else if (!drag.active && hovered >= 0)
    {
        for (int type = 0; type < 3; type++)
        {
            if (type == 2 && !state->canInstabuild.load(std::memory_order_relaxed)) break;
            if (!ImGui::IsMouseClicked(type)) continue;
            drag.active = true;
            drag.type = type;
            drag.slots.clear();
            break;
        }
    }
    if (drag.active)
    {
        if (ImGui::IsMouseDown(drag.type))
        {
            int32_t index = hovered >= 0 ? defs[static_cast<size_t>(hovered)].index : INT_MIN;
            if (hovered >= 0 && state->inventory.CanDragInto(index, drag.slots, drag.type)) drag.slots.push_back(index);
        }
        else
        {
            if (drag.slots.size() >= 2)
            {
                // Start, each slot, then the end with what the spread changed.
                int32_t windowId, stateId;
                windowAndState(windowId, stateId);
                uint8_t start = static_cast<uint8_t>(drag.type * 4);
                SendContainerClick(state, windowId, stateId, -999, start, 5, {}, carriedItem);
                for (int32_t index : drag.slots)
                {
                    SendContainerClick(state, windowId, stateId, index, static_cast<uint8_t>(start + 1), 5, {}, carriedItem);
                }
                InventoryManager::PredictedClick predicted = state->inventory.PredictQuickCraft(drag.slots, drag.type);
                SendContainerClick(state, windowId, stateId, -999, static_cast<uint8_t>(start + 2), 5, predicted.changed,
                    predicted.carried);
                spread = true;
            }
            drag = InventoryView::SpreadDrag{};
        }
    }

    // While dragging over two or more slots, they show what the spread would leave, and are shaded like vanilla's.
    ItemStack shownCarried = carriedItem;
    if (drag.active && drag.slots.size() >= 2)
    {
        InventoryManager::DragPreview preview = state->inventory.PreviewQuickCraft(drag.slots, drag.type);
        if (preview.valid)
        {
            shownCarried = preview.carried;
            for (const auto& [index, stack] : preview.stacks)
            {
                for (size_t i = 0; i < defs.size(); i++)
                {
                    if (defs[i].index == index) view.slots[i].Set(stack);
                }
            }
        }
    }
    for (size_t i = 0; i < defs.size(); i++)
    {
        bool shaded = drag.active
            && std::find(drag.slots.begin(), drag.slots.end(), defs[i].index) != drag.slots.end();
        view.slots[i].Slot().SetBackground(shaded ? DRAG_SHADE : Color{ 0, 0, 0, 0.0f });
    }

    // Which slot was clicked, with which button.
    bool slotClicked = spread;
    for (size_t i = 0; i < defs.size(); i++)
    {
        Element slot = view.slots[i].Slot();

        for (uint8_t button : { Pincel::MouseButton::Left, Pincel::MouseButton::Right })
        {
            if (slotClicked || !slot.WasClicked(button)) continue;
            slotClicked = true;
            uint8_t protocolButton = button == Pincel::MouseButton::Right ? 1 : 0;
            int32_t index = defs[i].index;
            double now = ImGui::GetTime();
            bool doubleClick = protocolButton == 0 && !carriedItem.IsEmpty() && view.lastClickSlot == index
                && now - view.lastClickTime < 0.25;
            if (shiftHeld && carriedItem.IsEmpty() && !itemAt(index).IsEmpty()) click(index, protocolButton, 1); // Quick move.
            else if (doubleClick) click(index, 0, 6); // Gathers the matching stacks onto the cursor.
            else click(index, protocolButton, 0);
            view.lastClickSlot = doubleClick ? INT_MIN : (protocolButton == 0 ? index : INT_MIN);
            view.lastClickTime = now;
        }
    }

    // A click outside the window drops what is on the cursor. Inside it, between the slots, nothing happens.
    Element::Rect window = view.panel.GetRect();
    bool outside = !std::isnan(mouse.x)
        && (mouse.x < window.x || mouse.x >= window.x + window.w || mouse.y < window.y || mouse.y >= window.y + window.h);
    Element backdrop = ui.Backdrop();
    for (uint8_t button : { Pincel::MouseButton::Left, Pincel::MouseButton::Right })
    {
        if (slotClicked || !outside || carriedItem.IsEmpty() || !backdrop.WasClicked(button)) continue;
        slotClicked = true;
        uint8_t protocolButton = button == Pincel::MouseButton::Right ? 1 : 0;

        click(-999, protocolButton, 0);
    }

    // The hotbar keys swap the hovered slot with that hotbar slot, and the drop key (tap one, hold or Ctrl the
    // stack) drops the hovered slot.
    DropKeyTracker::Result drop = view.dropKey.Update(state->input->IsActive("DropItem"), state->input->IsActive("DropItemHold"),
        state->input->IsActive("DropItemRelease"), ImGui::GetIO().KeyCtrl, ImGui::GetIO().DeltaTime);
    if (hovered >= 0 && carriedItem.IsEmpty())
    {
        int32_t index = defs[static_cast<size_t>(hovered)].index;
        for (int32_t hotbarSlot = 0; hotbarSlot < HOTBAR_SLOTS; hotbarSlot++)
        {
            if (state->input->WasActivated("Hotbar." + std::to_string(hotbarSlot)))
            {
                click(index, static_cast<uint8_t>(hotbarSlot), 2);
                break;
            }
        }
        if (drop != DropKeyTracker::Result::NONE && !itemAt(index).IsEmpty())
        {
            click(index, drop == DropKeyTracker::Result::STACK ? 1 : 0, 4);
        }
    }

    // The highlight around the hovered slot.
    for (Element highlight : { view.highlightBack, view.highlightFront })
    {
        highlight.SetVisible(hovered >= 0);
        if (hovered < 0) continue;
        Pincel::Insets at;
        at.left = pixels(defs[static_cast<size_t>(hovered)].x - 4.0f);
        at.top = pixels(defs[static_cast<size_t>(hovered)].y - 4.0f);
        highlight.SetInsets(at);
    }

    // The carried stack follows the cursor.
    view.carried.Set(shownCarried);
    view.cursor.SetVisible(!shownCarried.IsEmpty() && !std::isnan(mouse.x));
    if (!std::isnan(mouse.x))
    {
        Pincel::Insets at;
        at.left = static_cast<int>(mouse.x) - pixels(ITEM_SIZE) / 2;
        at.top = static_cast<int>(mouse.y) - pixels(ITEM_SIZE) / 2;
        view.cursor.SetInsets(at);
    }

    // The tooltip of the hovered stack (not while carrying one, as in vanilla).
    const ItemStack& hoveredItem = hovered >= 0 ? itemAt(defs[static_cast<size_t>(hovered)].index) : emptyItem;
    bool showTooltip = hovered >= 0 && carriedItem.IsEmpty() && !hoveredItem.IsEmpty() && !std::isnan(mouse.x);
    view.tooltip.SetVisible(showTooltip);
    if (!showTooltip) return;

    if (hoveredItem.itemId != view.tooltipItem || hoveredItem.damage != view.tooltipDamage)
    {
        view.tooltipItem = hoveredItem.itemId;
        view.tooltipDamage = hoveredItem.damage;
        view.tooltip.RemoveChildren();
        for (const TooltipLine& line : TooltipLines(hoveredItem))
        {
            std::vector<Pincel::TextSpan> spans = SpansOf(line);
            if (!spans.empty()) view.tooltip.AddRichText(spans);
        }
    }

    Element::Rect size = view.tooltip.GetRect();
    int x = static_cast<int>(mouse.x) + pixels(12.0f);
    int y = static_cast<int>(mouse.y) - pixels(12.0f);
    x = std::clamp(x, 0, std::max(0, ui.Width() - size.w));
    y = std::clamp(y, 0, std::max(0, ui.Height() - size.h));
    Pincel::Insets at;
    at.left = x;
    at.top = y;
    view.tooltip.SetInsets(at);
}

} // namespace

Screen* CreateInventoryScreen(Application* state)
{
    Screen* screen = GUIController::CreateScreen("Inventory", /* closable */ true);
    screen->showTitle = false; // The panel carries its own.
    screen->fontSize = Theme::SMALL_FONT_SIZE;
    screen->fontInArtPixels = true;

    auto view = std::make_shared<InventoryView>();
    screen->build = [state, screen, view](ControlRenderer& ui) { BuildInventory(ui, state, *screen, *view); };
    screen->update = [state, screen, view](ControlRenderer& ui) { UpdateInventory(ui, state, *screen, *view); };
    return screen;
}

} // namespace Volcano::GUI
