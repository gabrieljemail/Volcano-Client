// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/interface/hud_editor.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_GUI_HUD_EDITOR_SCREEN_H
#define VOLCANO_GUI_HUD_EDITOR_SCREEN_H

#include <optional>
#include <string>
#include <vector>
#include <Pincel/Element.hpp>
#include "../hud/WidgetManager.hpp"
#include "../models/Screen.hpp"

namespace Volcano {
struct Application;
}

namespace Volcano::GUI {

class ControlRenderer;

// Moves and resizes the HUD's widgets with the mouse (layouts/HudEditor.xml). It is a view over WidgetManager, so
// built-in, PvP and mod widgets are treated alike, and what it changes is saved to hud.json when it closes.
// Render thread only.
class HudEditorScreen {
public:
    // Opens the editor over the game. `returnTo` is shown when it is done; null goes back to the game. Does nothing
    // outside a world, where there is no HUD.
    static void Open(Application* state, Screen* returnTo = nullptr);
    static bool CanOpen(const Application* state);

private:
    // A widget's box in HUD units.
    struct Box {
        std::string id;
        std::string name;
        WidgetLayout layout;
        bool shown = false; // False for a widget with nothing to show, framed at a nominal size with its name.
        float x = 0.0f, y = 0.0f, width = 0.0f, height = 0.0f;
    };
    struct Frame {
        std::string id;
        Pincel::Element box;
        Pincel::Element label;
    };

    explicit HudEditorScreen(Application* application);

    void Build(ControlRenderer& ui);
    void Update(ControlRenderer& ui);
    void Finish();

    std::vector<Box> Boxes(float screenWidth, float screenHeight) const;
    const Box* Under(const std::vector<Box>& boxes, float x, float y) const;
    // Moves the dragged widget to the mouse, snapping it.
    void Drag(std::vector<Box>& boxes, float mouseX, float mouseY, float screenWidth, float screenHeight);
    void DrawFrames(ControlRenderer& ui, const std::vector<Box>& boxes, const std::string& hot, float hudToUi);
    void ReactToolbar(ControlRenderer& ui);

    Application* state;
    Screen* screen = nullptr;
    Screen* returnTo = nullptr;

    std::vector<Frame> frames;
    std::string dragged; // The id of the widget being moved.
    float grabX = 0.0f, grabY = 0.0f; // Where in it the mouse holds it.
    std::optional<float> guideX, guideY;
    unsigned lastButtons = 0xFF; // Buttons already down when it opens don't count.
};

} // namespace Volcano::GUI

#endif
