#pragma once
#ifndef GUI_SCREEN_H
#define GUI_SCREEN_H

#include <functional>
#include <string>
#include <vector>
#include "GUIComponent.hpp"

namespace Volcano::GUI {

class ControlRenderer;

// A fullscreen, Minecraft-like menu screen (e.g. the connect screen, a
// future pause/options menu). Only one Screen is ever active at a time -
// GUIController draws it in place of every other window and blocks game
// input until it's closed.
struct Screen {
    std::string title;
    std::vector<GUIComponent*> components;
    bool closable = true; // whether Esc is allowed to dismiss this screen
    // Columns for labeled controls (sliders, options, number fields). Plain
    // buttons and text always span the full width, centered.
    int columns = 1;
    // Draw resources/logo.png (128x128) in place of the title text.
    bool showLogo = false;
    // The main menu: GUIController also draws the elements added with AddMenuElement over it.
    bool mainMenu = false;
    // False for a screen that draws its own title (or has none).
    bool showTitle = true;
    // Text size; 0 is the standard one. In UI units, or in art pixels (see Theme::SMALL_FONT_SIZE) if fontInArtPixels.
    float fontSize = 0.0f;
    bool fontInArtPixels = false;

    // A Pincel XML layout in layouts/ (e.g. "MainMenu.xml") that is drawn instead of the components above, set by
    // GUIController::CreateScreen(layoutPath). The layout's sizes are in UI units. `build` runs after each load
    // to look up its elements by id (ControlRenderer::Find) and `update` every frame to react to them. If the
    // file can't be loaded the components are drawn instead, so give the screen some when it has to be usable.
    std::string layoutPath;

    // Components drawn inside the layout's containers: each slot's components are built (as a run of labeled
    // controls, buttons and text) into the element with the slot's id. Ignored when the layout isn't drawn.
    struct LayoutSlot {
        std::string id;
        std::vector<GUIComponent*> components;
    };
    std::vector<LayoutSlot> slots;

    // Whether hovering a control shows the floating tooltip. A screen that shows it elsewhere (Settings' info
    // sidebar) turns this off and gets `hover` each frame instead, with the hovered component or nullptr.
    bool floatingTooltips = true;
    std::function<void(GUIComponent*)> hover;

    // Escape hatch for content the generic TEXT/BUTTON/INPUT component stack
    // can't express
    std::function<void()> customContent;

    // For content that changes while the screen is up (a list of servers) but
    // still wants the standard look. `build` adds elements after the components
    // whenever the screen is built, `update` runs every frame after drawing to
    // react to them, and ControlRenderer::Rebuild() runs `build` again. Both
    // run on the render thread; a screen with either is drawn by Pincel.
    std::function<void(ControlRenderer&)> build;
    std::function<void(ControlRenderer&)> update;

    // Keeps the in-game HUD drawn, under the screen (the HUD editor).
    bool showHud = false;
    // Runs when the screen stops being the open one, whatever closed or replaced it.
    std::function<void()> closed;
};

} // namespace Volcano::GUI

#endif
