// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/entities/pvp.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_GUI_HUD_PVP_HUD_H
#define VOLCANO_GUI_HUD_PVP_HUD_H

#include <array>
#include <cstdint>
#include <ctime>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "../LayoutOverlay.hpp"
#include "PvpStats.hpp"
#include "PvpStyle.hpp"
#include "WidgetManager.hpp"

namespace Volcano::GUI {

// The PvP widgets of layouts/overlay/PvpHud.xml: keystrokes, clicks, reach, combo, speed, ping, coordinates, server,
// FPS, clock and held item count. Each is off until its Hud.* setting is on. They are widgets like the HUD's own
// (WidgetManager lists and places them); only their elements live on the overlay's canvas.
// Render thread only.
class PvpHud : public OverlayPart {
public:
    // Registers the widgets with the HUD's manager, which has to outlive this.
    PvpHud(Application* application, WidgetManager& manager);

    void Bind(Pincel::Canvas& canvas) override;
    bool Update(const OverlayFrame& frame) override;

    // One widget: a box in the XML and what fills it. `update` returns whether there is something to show.
    struct Readout {
        std::string id;      // "volcano:reach"
        std::string setting; // "Hud.Reach"
        std::string element; // "pvpReach"
        std::vector<std::string> texts; // Ids of the texts to style.
        std::function<bool()> update;
        std::vector<std::pair<std::string, std::string>> sample; // What it says in the editor with nothing to show.
        bool ownBackground = false; // Its keys have the background, not the box.

        Pincel::Element box;
        bool enabled = false;
        bool shown = true;
        Widget::Bounds bounds;
    };

    // One key of the keystrokes widget.
    struct Key {
        const char* binding; // A KeyBindings id.
        const char* element;
        uint16_t code = 0;   // 0 when unbound.
        bool lit = false;
    };

private:
    void Add(const char* id, const char* name, const char* setting, const char* element, WidgetLayout layout,
        std::vector<std::string> texts, std::function<bool()> update);
    // Reads the settings again and paints everything with them.
    void Refresh();
    void Paint(const Readout& readout);
    void PaintKey(const Key& key);
    void CountClicks();
    void SetText(const std::string& id, const std::string& text);

    bool UpdateKeystrokes();
    bool UpdateClicks();
    bool UpdateHeldCount();

    // What a key says on its box: its letter, or a short name.
    static std::string KeyLabel(const std::string& keyName);

    Application* state;
    WidgetManager& widgets;
    Pincel::Canvas* canvas = nullptr;
    // Shared with the manager's widgets, which may outlive this part.
    std::vector<std::shared_ptr<Readout>> readouts;
    std::map<std::string, Pincel::Element> elements;
    std::map<std::string, std::string> shownTexts;

    uint64_t configVersion = ~0ull;
    PvpStyle style;
    bool playing = false; // The game has the keyboard and mouse: no screen, no chat box.
    double now = 0.0;

    enum KeyIndex : size_t { FORWARD, LEFT, BACK, RIGHT, ATTACK, USE, JUMP };
    std::array<Key, 7> keys{ {
        { "MoveForward", "pvpKeyForward" }, { "MoveLeft", "pvpKeyLeft" }, { "MoveBack", "pvpKeyBack" },
        { "MoveRight", "pvpKeyRight" }, { "Attack", "pvpKeyAttack" }, { "Use", "pvpKeyUse" }, { "Jump", "pvpKeyJump" },
    } };
    PvpStats::Clicks attackClicks;
    PvpStats::Clicks useClicks;
    PvpStats::Speed speed;
    std::time_t clockSecond = 0;
    std::string clockText;
    int32_t shownItem = 0; // Whose icon the held count shows.
};

} // namespace Volcano::GUI

#endif
