#pragma once
#ifndef VOLCANO_GUI_HUD_WIDGET_H
#define VOLCANO_GUI_HUD_WIDGET_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <Pincel/Element.hpp>

namespace Volcano::GUI {

// The nine points of a rectangle, used both for the point on the screen a widget hangs from and for the point on the
// widget that sits there.
enum class Anchor : uint8_t {
    TopLeft, TopCenter, TopRight,
    MiddleLeft, Center, MiddleRight,
    BottomLeft, BottomCenter, BottomRight,
};

// Where a widget is, and how big. This is all a HUD editor has to change, and what hud.json stores.
//
// The widget's `pivot` point is put on the screen's `anchor` point, and then moved by (x, y). The offsets are in HUD
// units (vanilla's GUI units: the hotbar is 182 wide) and are plain screen directions, +x to the right and +y down,
// whichever anchor is used, so a widget on the bottom edge sits at a negative y.
struct WidgetLayout {
    Anchor anchor = Anchor::TopLeft;
    Anchor pivot = Anchor::TopLeft;
    float x = 0.0f;
    float y = 0.0f;
    float scale = 1.0f;   // On top of the GUI scale.
    bool visible = true;

    // A layout whose pivot is the same point as its anchor, which is what most edge-hugging widgets want.
    static WidgetLayout At(Anchor anchor, float x, float y)
    {
        WidgetLayout layout;
        layout.anchor = anchor;
        layout.pivot = anchor;
        layout.x = x;
        layout.y = y;
        return layout;
    }

    bool operator==(const WidgetLayout& other) const
    {
        return anchor == other.anchor && pivot == other.pivot && x == other.x && y == other.y && scale == other.scale
            && visible == other.visible;
    }
};

// The sizes a widget builds with. The HUD's art is drawn at (GUI scale + 1) screen pixels per texture pixel, as in
// vanilla, and its panels and chat at GUI scale pixels per unit; both are multiplied by the widget's own scale.
struct HudMetrics {
    int scale = 1;
    float factor = 1.0f; // The widget layout's scale.
    int screenWidth = 0;
    int screenHeight = 0;

    // Texture pixels of vanilla's HUD art to screen pixels.
    int Art(float pixels) const
    {
        return static_cast<int>(std::lround(pixels * static_cast<float>(scale + 1) * factor));
    }
    // The pixel font draws one font pixel at one art pixel.
    int FontPixels(float pixels) const { return Art(pixels); }
    // UI units (panels, chat) to screen pixels.
    int Units(float units) const
    {
        return static_cast<int>(std::lround(units * static_cast<float>(scale) * factor));
    }
    // A whole number of screen pixels per texture pixel, for sprites.
    int ArtScale() const
    {
        return std::max(1, static_cast<int>(std::lround(static_cast<float>(scale + 1) * factor)));
    }
};

// One piece of the HUD. The manager owns the widget's box (a canvas element placed by the widget's layout), calls
// Build to fill it and Update every frame, and moves it when the layout changes, so a widget never positions itself.
//
// Built-in elements and mods use the same interface. Everything runs on the render thread.
class Widget {
public:
    virtual ~Widget() = default;

    // Stable name for saved layouts and for other code to find the widget by: "volcano:scoreboard", "mymod:radar".
    virtual const char* Id() const = 0;
    // What a HUD editor calls it.
    virtual const char* Name() const = 0;
    virtual WidgetLayout DefaultLayout() const = 0;

    // Fills `box`, an empty vertical stack. Called again, on a cleared box, when the GUI scale, the window or the
    // layout's scale changes. Children placed Absolute sit against the box's own corner.
    virtual void Build(Pincel::Element box, const HudMetrics& metrics) = 0;

    // Once a frame, before the canvas is drawn. Returns whether the widget has something to show; the manager hides
    // the box when it doesn't (an action bar with no message).
    virtual bool Update(const HudMetrics& /*metrics*/) { return true; }

    // The widget's size in pixels, for placing it before it has been drawn once and measured.
    virtual std::pair<int, int> PreferredSize(const HudMetrics& /*metrics*/) const { return { 0, 0 }; }

    // Whether the player has it turned on, shown right now or not. A HUD editor offers only those.
    virtual bool Enabled() const { return true; }

    // For a widget whose element another canvas holds (layouts/Overlay.xml): where it is, in screen pixels, with a zero
    // size while hidden. Its host fills it in and places it by the manager's GetLayout(); Build and Update aren't called.
    struct Bounds { int x = 0, y = 0, width = 0, height = 0; };
    virtual std::optional<Bounds> HostedBounds() const { return std::nullopt; }
};

} // namespace Volcano::GUI

#endif
