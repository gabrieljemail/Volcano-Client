#pragma once
#ifndef VOLCANO_GUI_LAYOUT_OVERLAY_H
#define VOLCANO_GUI_LAYOUT_OVERLAY_H

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <Pincel/Pincel.hpp>
#include "PincelRasterizer.hpp"
#include "hud/Widget.hpp"

namespace Volcano {
struct Application;
}

namespace Volcano::GUI {

// What an overlay part gets each frame. Sizes are in UI units, like the layout's.
struct OverlayFrame {
    int width = 0;
    int height = 0;
    float scale = 1.0f;      // Pixels per UI unit.
    double seconds = 0.0;    // ImGui's clock.
    bool screenOpen = false; // A Screen covers the game.
};

// The code behind one piece of layouts/Overlay.xml: it finds its elements by id and fills them in.
// Render thread only.
class OverlayPart {
public:
    virtual ~OverlayPart() = default;

    // The layout was loaded (again): every Element from before is invalid, so look them up here.
    virtual void Bind(Pincel::Canvas& canvas) = 0;
    // Once a frame. Returns whether the part has something on screen; hide its elements when it doesn't.
    virtual bool Update(const OverlayFrame& frame) = 0;
};

// Markup over the HUD and over screens, all from layouts/Overlay.xml (which includes one file per part). It takes no
// input. A frame where no part shows anything costs neither a layout nor a draw.
// Render thread only.
class LayoutOverlay {
public:
    explicit LayoutOverlay(Application* application) : state(application) {}

    bool Init(Engine::RenderEngine& engine);
    void Shutdown();
    void AddPart(std::unique_ptr<OverlayPart> part);

    void Update(float guiScale, const Engine::RenderExtent& extent, bool screenOpen);
    void Record(Engine::FrameContext& frame);

    // Reads the layout again next frame (after a resource reload).
    void ReloadResources() { loaded = false; }

    // Puts an element where a widget layout says, including the layout's scale. Call it every frame: the element's
    // size is what it measured the last time it was drawn.
    static void Place(Pincel::Element element, const WidgetLayout& layout, const OverlayFrame& frame);

private:
    bool Load();

    Application* state;
    std::unique_ptr<PincelRasterizer> rasterizer;
    std::unique_ptr<Pincel::Canvas> canvas;
    std::vector<std::unique_ptr<OverlayPart>> parts;
    bool loaded = false;
    bool failed = false; // The layout has a mistake: logged once, not tried again until a reload.
    bool shown = false;
};

} // namespace Volcano::GUI

#endif
