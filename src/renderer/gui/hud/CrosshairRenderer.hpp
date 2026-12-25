#pragma once
#ifndef VOLCANO_GUI_HUD_CROSSHAIR_RENDERER_H
#define VOLCANO_GUI_HUD_CROSSHAIR_RENDERER_H

#include <cstdint>
#include <vector>
#include <vulkan/vulkan.h>
#include "CrosshairShape.hpp"

struct ImDrawCmd;
struct ImDrawList;
struct ID3D11BlendState;

namespace Volcano {
struct Application;
}

namespace Volcano::GUI {

// The custom crosshair (Crosshair.* in settings.json), drawn as pixels on an ImGui draw list on both backends.
// "Inverted" needs vanilla's blending, which ImGui has no draw command for, so a callback switches to it.
// Render thread only.
class CrosshairRenderer {
public:
    explicit CrosshairRenderer(Application* application) : state(application) {}

    // Off means vanilla's sprite.
    bool Enabled();
    // Draws it in the middle of the screen, a GUI pixel being `unit` of ImGui's units.
    void Draw(ImDrawList* drawList, float unit);

    // The render pass ImGui draws in; Vulkan only.
    void SetRenderPass(VkRenderPass pass) { renderPass = pass; }
    // Frees what the inverted blending made. With the GPU idle.
    void Shutdown();

    CrosshairShape shape;
    bool custom = false;
    bool outline = false;
    uint32_t color = 0;       // 0 inverts what is under it, then PvpColor::ALL.
    uint32_t entityColor = 0; // On a living entity: 0 keeps `color`, 1 inverts, then PvpColor::ALL.

private:
    void Refresh();
    bool OnLivingEntity() const;
    bool CreateInvertPipeline(VkPipelineLayout layout);
    static void BeginInvert(const ImDrawList* list, const ImDrawCmd* command);
#ifdef _WIN32
    void BeginInvertD3D11(void* renderState); // CrosshairRendererD3D11.cpp
    void ReleaseD3D11();
#endif

    Application* state;
    uint64_t configVersion = ~0ull;
    std::vector<CrosshairMask::Run> shapeRuns; // Rebuilt when a setting changes.
    std::vector<CrosshairMask::Run> rimRuns;

    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkPipeline invertPipeline = VK_NULL_HANDLE;
    ID3D11BlendState* invertBlend = nullptr;
    bool invertFailed = false; // Drawn white instead.
};

} // namespace Volcano::GUI

#endif
