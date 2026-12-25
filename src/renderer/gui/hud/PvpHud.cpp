// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/entities/pvp.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "PvpHud.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <utility>
#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "InputHandler.hpp"
#include "KeyBindings.hpp"
#include "Logger.hpp"
#include "PvpTracker.hpp"
#include "../GUIController.hpp"
#include "../PincelSprite.hpp"
#include "../../../inventory/ItemRegistry.hpp"

namespace Volcano::GUI {

using Pincel::Color;
using Pincel::Element;

namespace {

const Color LIT_KEY{ 255, 255, 255, 180.0f / 255.0f };
const Color LIT_TEXT{ 0, 0, 0 };
constexpr float LINE_STEP = 13.0f; // One line's box and a gap.

Color ToColor(uint32_t rgb)
{
    return Color{ static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb) };
}

// A line of the column right of the keystrokes, from the bottom.
WidgetLayout ReadoutAt(int line)
{
    return WidgetLayout::At(Anchor::BottomLeft, 76.0f, -28.0f - LINE_STEP * static_cast<float>(line));
}

std::string LocalClock(std::time_t time)
{
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    return PvpStats::ClockText(local.tm_hour, local.tm_min);
}

} // namespace

PvpHud::PvpHud(Application* application, WidgetManager& manager) : state(application), widgets(manager)
{
    Add("volcano:keystrokes", "Keystrokes", "Hud.Keystrokes", "pvpKeystrokes",
        WidgetLayout::At(Anchor::BottomLeft, 2.0f, -28.0f),
        { "pvpKeyForwardLabel", "pvpKeyLeftLabel", "pvpKeyBackLabel", "pvpKeyRightLabel", "pvpKeyAttackLabel",
            "pvpKeyAttackClicks", "pvpKeyUseLabel", "pvpKeyUseClicks", "pvpKeyJumpLabel" },
        [this] { return UpdateKeystrokes(); });
    readouts.back()->ownBackground = true;

    Add("volcano:clicks", "Clicks per Second", "Hud.Clicks", "pvpClicks", ReadoutAt(0),
        { "pvpClicksTitle", "pvpClicksAttack", "pvpClicksDivider", "pvpClicksUse" }, [this] { return UpdateClicks(); });
    Add("volcano:reach", "Reach", "Hud.Reach", "pvpReach", ReadoutAt(1), { "pvpReachTitle", "pvpReachValue" }, [this]
    {
        std::optional<uint32_t> reach = state->pvpTracker->Reach();
        if (reach) SetText("pvpReachValue", PvpStats::Hundredths(*reach));
        return reach.has_value();
    });
    readouts.back()->sample = { { "pvpReachValue", "3.00" } };
    Add("volcano:combo", "Combo", "Hud.Combo", "pvpCombo", ReadoutAt(2), { "pvpComboTitle", "pvpComboValue" }, [this]
    {
        SetText("pvpComboValue", std::to_string(state->pvpTracker->Combo()));
        return true;
    });
    Add("volcano:speed", "Speed", "Hud.Speed", "pvpSpeed", ReadoutAt(3), { "pvpSpeedValue", "pvpSpeedTitle" }, [this]
    {
        glm::vec3 position = state->player->GetPosition();
        SetText("pvpSpeedValue", PvpStats::Tenths(speed.Sample(position.x, position.z, now)));
        return true;
    });

    Add("volcano:clock", "Clock", "Hud.Clock", "pvpClock", WidgetLayout::At(Anchor::TopRight, -2.0f, 54.0f),
        { "pvpClockValue" }, [this]
    {
        std::time_t second = std::time(nullptr);
        if (second != clockSecond) clockText = LocalClock(second);
        clockSecond = second;
        SetText("pvpClockValue", clockText);
        return true;
    });
    Add("volcano:fps", "FPS", "Hud.FPS", "pvpFps", WidgetLayout::At(Anchor::TopRight, -2.0f, 54.0f + LINE_STEP),
        { "pvpFpsValue", "pvpFpsTitle" }, [this]
    {
        SetText("pvpFpsValue", std::to_string(std::lround(GUIController::GetFPS())));
        return true;
    });
    // The server measures the ping, so there is none at first, and none worth showing in a world of one's own.
    Add("volcano:ping", "Ping", "Hud.Ping", "pvpPing", WidgetLayout::At(Anchor::TopRight, -2.0f, 54.0f + 2.0f * LINE_STEP),
        { "pvpPingValue", "pvpPingTitle" }, [this]
    {
        int32_t ping = state->pvpTracker->Ping();
        if (ping <= 0 || state->pvpTracker->Server().empty()) return false;
        SetText("pvpPingValue", std::to_string(ping));
        return true;
    });
    readouts.back()->sample = { { "pvpPingValue", "50" } };

    Add("volcano:held_count", "Held Item Count", "Hud.HeldCount", "pvpHeldCount",
        WidgetLayout::At(Anchor::BottomRight, -2.0f, -28.0f), { "pvpHeldCountValue" }, [this] { return UpdateHeldCount(); });
    readouts.back()->sample = { { "pvpHeldCountValue", "64" } };
    Add("volcano:coordinates", "Coordinates", "Hud.Coordinates", "pvpCoordinates",
        WidgetLayout::At(Anchor::BottomRight, -2.0f, -50.0f),
        { "pvpCoordinatesTitle", "pvpCoordinatesValue", "pvpFacingTitle", "pvpFacingValue" }, [this]
    {
        if (state->pvpTracker->ReducedDebugInfo()) return false; // The server hides them.
        glm::vec3 position = state->player->GetPosition();
        char text[64];
        std::snprintf(text, sizeof(text), "%d %d %d", static_cast<int>(std::floor(position.x)),
            static_cast<int>(std::floor(position.y)), static_cast<int>(std::floor(position.z)));
        SetText("pvpCoordinatesValue", text);
        // The camera's yaw turns the other way from Minecraft's.
        SetText("pvpFacingValue", PvpStats::Facing(-static_cast<double>(state->player->camera.GetYaw())));
        return true;
    });
    readouts.back()->sample = { { "pvpCoordinatesValue", "0 64 0" }, { "pvpFacingValue", "North" } };
    Add("volcano:server", "Server Address", "Hud.Server", "pvpServer",
        WidgetLayout::At(Anchor::BottomRight, -2.0f, -74.0f), { "pvpServerValue" }, [this]
    {
        std::string server = state->pvpTracker->Server();
        if (!server.empty()) SetText("pvpServerValue", server);
        return !server.empty();
    });
    readouts.back()->sample = { { "pvpServerValue", "play.example.com" } };
}

void PvpHud::Add(const char* id, const char* name, const char* setting, const char* element, WidgetLayout layout,
    std::vector<std::string> texts, std::function<bool()> update)
{
    auto readout = std::make_shared<Readout>();
    readout->id = id;
    readout->setting = setting;
    readout->element = element;
    readout->texts = std::move(texts);
    readout->update = std::move(update);

    HostedWidget::Description described;
    described.id = id;
    described.name = name;
    described.layout = layout;
    described.enabled = [readout] { return readout->enabled; };
    described.hostedBounds = [readout] { return readout->bounds; };
    widgets.Register(std::make_unique<HostedWidget>(std::move(described)));
    readouts.push_back(std::move(readout));
}

void PvpHud::Bind(Pincel::Canvas& target)
{
    canvas = &target;
    elements.clear();
    shownTexts.clear();
    shownItem = 0;
    auto find = [&](const std::string& id)
    {
        std::optional<Element> element = target.Find(id);
        if (element) elements[id] = *element;
        else Log::Error("PvpHud: layouts/overlay/PvpHud.xml has no element \"" + id + "\"");
        return element.value_or(Element());
    };
    for (const std::shared_ptr<Readout>& readout : readouts)
    {
        readout->box = find(readout->element);
        readout->box.SetPointerEvents(Pincel::PointerEvents::None).SetVisible(false);
        readout->shown = false;
        for (const std::string& id : readout->texts) find(id);
    }
    for (const Key& key : keys) find(key.element);
    find("pvpHeldCountIcon");
    configVersion = ~0ull;
}

void PvpHud::Refresh()
{
    configVersion = state->config->GetVersion();
    style = PvpStyle::Read(*state->config);
    for (Key& key : keys)
    {
        std::string name = KeyBindings::GetKey(*state->config, key.binding);
        if (!KeyBindings::KeyCode(name, key.code)) key.code = 0;
        // The jump bar has room for a whole name.
        SetText(std::string(key.element) + "Label", &key == &keys[JUMP] ? name : KeyLabel(name));
    }
    for (const std::shared_ptr<Readout>& readout : readouts)
    {
        readout->enabled = std::get<bool>(state->config->Get(readout->setting, false));
        Paint(*readout);
    }
    for (const Key& key : keys) PaintKey(key);
}

void PvpHud::Paint(const Readout& readout)
{
    Color color = ToColor(PvpColor::At(style.textColor).rgb);
    // Vanilla's shadow is the text at a quarter of its brightness.
    Color shadow{ static_cast<uint8_t>(color.r / 4), static_cast<uint8_t>(color.g / 4), static_cast<uint8_t>(color.b / 4),
        style.textShadow ? 1.0f : 0.0f };
    for (const std::string& id : readout.texts)
    {
        Element text = elements[id];
        text.SetForeground(color);
        // The clicks under the mouse buttons are too small for one.
        if (readout.ownBackground && id.ends_with("Clicks")) text.SetTextShadow(Color{ 0, 0, 0, 0.0f }, 0, 0);
        else text.SetTextShadow(shadow, 1, 1);
    }
    if (readout.ownBackground) return;
    Element box = readout.box;
    box.SetBackground(Color{ 0, 0, 0, style.background ? static_cast<float>(style.opacity) / 100.0f : 0.0f });
}

void PvpHud::PaintKey(const Key& key)
{
    Color color = key.lit ? LIT_TEXT : ToColor(PvpColor::At(style.textColor).rgb);
    Color dim{ 0, 0, 0, style.background ? static_cast<float>(style.opacity) / 100.0f : 0.0f };
    elements[key.element].SetBackground(key.lit ? LIT_KEY : dim);

    Element label = elements[std::string(key.element) + "Label"];
    label.SetForeground(color);
    Color shadow{ static_cast<uint8_t>(color.r / 4), static_cast<uint8_t>(color.g / 4), static_cast<uint8_t>(color.b / 4),
        style.textShadow && !key.lit ? 1.0f : 0.0f };
    label.SetTextShadow(shadow, 1, 1);
    auto clicks = elements.find(std::string(key.element) + "Clicks");
    if (clicks != elements.end()) clicks->second.SetForeground(color);
}

void PvpHud::SetText(const std::string& id, const std::string& text)
{
    auto [shown, fresh] = shownTexts.try_emplace(id, text);
    if (!fresh && shown->second == text) return;
    shown->second = text;
    elements[id].SetText(text);
}

std::string PvpHud::KeyLabel(const std::string& keyName)
{
    static const std::map<std::string, std::string> SHORT{
        { "Left Mouse", "LMB" }, { "Right Mouse", "RMB" }, { "Middle Mouse", "MMB" },
        { "Left Shift", "LSft" }, { "Right Shift", "RSft" }, { "Left Control", "LCtl" }, { "Right Control", "RCtl" },
        { "Left Alt", "LAlt" }, { "Right Alt", "RAlt" }, { "Caps Lock", "Caps" }, { "Space", "Spc" },
        { "Backspace", "Back" }, { "Up", "Up" }, { "Down", "Dn" }, { "Left", "Lt" }, { "Right", "Rt" }, { "None", "-" },
    };
    auto known = SHORT.find(keyName);
    if (known != SHORT.end()) return known->second;
    if (keyName.starts_with("Mouse")) return "M" + keyName.substr(5);
    if (keyName.starts_with("Numpad ")) return "N" + keyName.substr(7, 3);
    return keyName.substr(0, 4);
}

void PvpHud::CountClicks()
{
    if (!playing) return;
    const Key& attack = keys[ATTACK];
    const Key& use = keys[USE];
    if (attack.code != 0 && state->input->IsKeyPressed(attack.code)) attackClicks.Press(now);
    if (use.code != 0 && state->input->IsKeyPressed(use.code)) useClicks.Press(now);
}

bool PvpHud::UpdateKeystrokes()
{
    for (Key& key : keys)
    {
        bool lit = playing && key.code != 0 && state->input->IsKeyDown(key.code);
        if (lit == key.lit) continue;
        key.lit = lit;
        PaintKey(key);
    }
    SetText("pvpKeyAttackClicks", std::to_string(attackClicks.PerSecond(now)) + " CPS");
    SetText("pvpKeyUseClicks", std::to_string(useClicks.PerSecond(now)) + " CPS");
    return true;
}

bool PvpHud::UpdateClicks()
{
    SetText("pvpClicksAttack", std::to_string(attackClicks.PerSecond(now)));
    SetText("pvpClicksUse", std::to_string(useClicks.PerSecond(now)));
    return true;
}

// How many of the held item the player carries; for a bow or crossbow, how many arrows. Nothing for a single item.
bool PvpHud::UpdateHeldCount()
{
    InventoryManager::Snapshot inventory = state->inventory.TakeSnapshot();
    const ItemStack& held = inventory.hotbar[std::min<size_t>(inventory.selectedHotbarSlot, inventory.hotbar.size() - 1)];
    if (held.IsEmpty()) return false;
    const ItemRegistry::ItemTypeInfo* info = ItemRegistry::Lookup(held.itemId);
    bool ranged = info != nullptr && (info->name == "bow" || info->name == "crossbow");

    int total = 0;
    const ItemStack* first = nullptr;
    auto count = [&](const ItemStack& stack)
    {
        if (stack.IsEmpty()) return;
        if (ranged)
        {
            const ItemRegistry::ItemTypeInfo* type = ItemRegistry::Lookup(stack.itemId);
            if (type == nullptr
                || (type->name != "arrow" && type->name != "spectral_arrow" && type->name != "tipped_arrow")) return;
        }
        else if (stack.itemId != held.itemId) return;
        if (first == nullptr) first = &stack;
        total += stack.count;
    };
    for (const ItemStack& stack : inventory.hotbar) count(stack);
    for (const ItemStack& stack : inventory.main) count(stack);
    count(inventory.offhand);
    if (first == nullptr || (!ranged && total <= 1)) return false;

    if (first->DisplayItemId() != shownItem)
    {
        shownItem = first->DisplayItemId();
        const Sprite* sprite = GUIController::GetItemSprite(*first);
        bool drawn = sprite != nullptr && sprite->SetOn(elements["pvpHeldCountIcon"]);
        elements["pvpHeldCountIcon"].SetVisible(drawn);
    }
    SetText("pvpHeldCountValue", std::to_string(total));
    return true;
}

bool PvpHud::Update(const OverlayFrame& frame)
{
    if (state->config->GetVersion() != configVersion) Refresh();

    bool inWorld = GUIController::IsHudVisible() && state->player != nullptr && state->pvpTracker != nullptr
        && state->connectionPhase.load() == ConnectionPhase::Playing;
    playing = inWorld && !GUIController::IsScreenOpen() && !GUIController::IsChatInputOpen();
    const bool editing = inWorld && GUIController::IsScreenOpen(); // The HUD editor.
    now = PvpTracker::Now();
    CountClicks();

    bool any = false;
    for (const std::shared_ptr<Readout>& readout : readouts)
    {
        WidgetLayout layout = widgets.GetLayout(readout->id);
        // F3's columns would run through them.
        bool show = inWorld && readout->enabled && layout.visible && !state->debugHudVisible;
        if (show && !readout->update())
        {
            show = editing;
            if (editing) for (const auto& [id, text] : readout->sample) SetText(id, text);
        }
        if (show != readout->shown)
        {
            readout->shown = show;
            readout->box.SetVisible(show);
        }
        readout->bounds = {};
        if (!show) continue;
        any = true;

        LayoutOverlay::Place(readout->box, layout, frame);
        // Drawn once unseen, so it can be placed by its real size.
        Element::Rect rect = readout->box.GetRect();
        bool measured = rect.w > 0 && rect.h > 0;
        readout->box.SetOpacity(measured ? 1.0f : 0.0f);
        if (!measured) continue;
        readout->bounds.x = static_cast<int>(std::lround(static_cast<float>(rect.x) * frame.scale));
        readout->bounds.y = static_cast<int>(std::lround(static_cast<float>(rect.y) * frame.scale));
        readout->bounds.width = static_cast<int>(std::lround(static_cast<float>(rect.w) * frame.scale));
        readout->bounds.height = static_cast<int>(std::lround(static_cast<float>(rect.h) * frame.scale));
    }
    return any;
}

} // namespace Volcano::GUI
