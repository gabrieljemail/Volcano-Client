#pragma once
#ifndef VOLCANO_GUI_NAMETAG_RENDERER_H
#define VOLCANO_GUI_NAMETAG_RENDERER_H

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include <Pincel/Pincel.hpp>
#include "PincelRasterizer.hpp"
#include "../../network/TextComponent.hpp"

namespace Volcano::GUI {

// The tags over players' (and, for debugging, other entities') heads, drawn with Pincel.
// It has a canvas of its own, drawn over the frame before the HUD so the HUD stays on top.
// GUIController decides which tags exist and where they are on screen; this only draws them.
// Render thread only.
class NametagRenderer {
public:
    // One tag, already projected. `x` and `y` are canvas pixels at the top of the head.
    struct Tag {
        uint32_t id = 0;                    // The entity's id; keeps its element between frames.
        float x = 0.0f;
        float y = 0.0f;
        float distance = 0.0f;              // Blocks from the camera.
        float scale = 1.0f;                 // 1 is the base font size; less shrinks the tag, as it would for distance.
        float alpha = 1.0f;                 // Fades the tag out toward the far end of its range.
        std::vector<ChatSegment> segments;  // The name, with its team's color, prefix and suffix.
        std::string detail;                 // A second line under the name, for the debug tags. Usually empty.
    };

    bool Init(Engine::RenderEngine& engine);
    void Shutdown();

    // Brings the tags up to date and uploads them to the GPU. Call it with the scene's camera already built, after
    // BeginFrame and before SubmitFrame, so it is outside the render pass. `baseFontSize` is the text size, in
    // canvas pixels, of a tag with scale 1.
    void Update(const Engine::RenderExtent& extent, const std::vector<Tag>& tags, float baseFontSize);

    // Lays the tags over the frame, inside the main render pass. Does nothing if Update wasn't called this frame.
    void Record(Engine::FrameContext& frame);

    // Whether the last Update had anything to draw, so a frame without tags skips the draw.
    bool HasContent() const { return drawn; }

private:
    // The elements of one entity's tag. They outlive the frames the tag is on screen, hidden, so a tag that flickers
    // at the edge of the screen isn't rebuilt each time; they are removed after a while unused.
    struct Entry {
        Pincel::Element wrapper;
        Pincel::Element name;
        Pincel::Element detail;     // Invalid until the tag first has a detail line.
        uint16_t fontSize = 0;      // What the elements are currently laid out for.
        uint16_t lines = 0;
        float shadowAlpha = -1.0f;  // The alpha the text shadow was last set for.
        uint64_t lastUsed = 0;
        bool shown = false;
    };

    std::unordered_map<uint32_t, Entry> entries;
    uint64_t frameNumber = 0;
    std::unique_ptr<PincelRasterizer> rasterizer;
    std::unique_ptr<Pincel::Canvas> canvas;
    bool ready = false;
    bool drawn = false;
    uint32_t width = 0;
    uint32_t height = 0;
};

} // namespace Volcano::GUI

#endif
