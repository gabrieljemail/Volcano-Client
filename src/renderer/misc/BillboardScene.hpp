#pragma once
#ifndef VOLCANO_RENDERER_MISC_BILLBOARD_SCENE_H
#define VOLCANO_RENDERER_MISC_BILLBOARD_SCENE_H

#include <cstddef>
#include <cstdint>
#include <vector>
#include <glm/glm.hpp>

namespace Volcano {

// How a billboard turns to face the camera (vanilla's billboard_render_constraints).
enum class BillboardConstraint : uint8_t { Fixed = 0, Vertical = 1, Horizontal = 2, Center = 3 };

// One quad as the GPU reads it: one instance per billboard, shared by Vulkan and Direct3D 11.
struct BillboardInstance {
    glm::vec4 positionSize; // Camera-relative centre, then width.
    glm::vec4 color;
    glm::vec4 uv;           // u0, v0, u1, v1 within its layer.
    glm::vec4 params;       // Layer, roll in radians, constraint, height over width (0: square).
    glm::vec4 fog;          // Fog color, then how much of it covers the quad.
};

// What a caller submits for one billboard, in world space.
struct Billboard {
    glm::vec3 position{ 0.0f };
    float size = 1.0f;   // Width in blocks.
    float height = 0.0f; // 0 is square.
    glm::vec4 color{ 1.0f };
    glm::vec4 uv{ 0.0f, 0.0f, 1.0f, 1.0f };
    glm::vec4 fog{ 0.0f }; // Color and amount; none by default.
    uint32_t layer = 0;
    float roll = 0.0f;
    BillboardConstraint constraint = BillboardConstraint::Fixed;
};

// The billboards to draw this frame. Clear it, Add to it, and the pass draws what it holds and clears it again.
class BillboardScene {
public:
    static constexpr size_t MAX_BILLBOARDS = 4096;

    // Returns false once the scene is full.
    bool Add(const Billboard& billboard, const glm::vec3& cameraPosition);
    void Clear() { instances.clear(); }

    const std::vector<BillboardInstance>& Instances() const { return instances; }

private:
    std::vector<BillboardInstance> instances;
};

} // namespace Volcano

#endif
