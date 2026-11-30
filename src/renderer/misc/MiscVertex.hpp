#pragma once
#ifndef VOLCANO_MISC_VERTEX_H
#define VOLCANO_MISC_VERTEX_H

#include <cstdint>
#include <array>
#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

namespace Volcano {

// Vertex format for the non-cubic render pass (see NonCubicMesher and
// misc.vert/misc.frag). Unlike PackedVertex, this geometry (cross
// billboards, partial-volume boxes) needs sub-block-fraction positions,
// which don't fit PackedVertex's integer bitfield encoding
struct MiscVertex {
    glm::vec3 position; // Chunk-local block-space position; the model matrix places the chunk in the world, same as terrain vertices.
    glm::vec2 uv;        // 0..1 per face
    // textureLayer (bits 0-15), blockLight (bits 16-19), skyLight (bits
    // 20-23), tintMode (bits 24-26
    uint32_t packed;
    // The face's biome color as RGB565 in the low 16 bits (already blended over the neighbouring biomes by the
    // mesher), used when tintMode is not 0. The high 16 bits are PackAnimation's.
    uint32_t tint = 0;

    static uint32_t Pack(uint16_t textureLayer, uint8_t skyLight, uint8_t blockLight, uint8_t tintMode) {
        return (static_cast<uint32_t>(textureLayer) & 0xFFFFu)
            | ((static_cast<uint32_t>(blockLight) & 0xFu) << 16)
            | ((static_cast<uint32_t>(skyLight) & 0xFu) << 20)
            | ((static_cast<uint32_t>(tintMode) & 0x7u) << 24);
    }

    // The tint's high bits for an animated texture: frame count (bits 16-23) and ticks per frame (24-31). The vertex
    // shaders step textureLayer through that many consecutive layers with the clock.
    static uint32_t PackAnimation(uint8_t frameCount, uint8_t frameTicks) {
        return (static_cast<uint32_t>(frameCount) << 16) | (static_cast<uint32_t>(frameTicks) << 24);
    }

    static VkVertexInputBindingDescription getBindingDescription() {
        VkVertexInputBindingDescription bindingDescription{};
        bindingDescription.binding = 0;
        bindingDescription.stride = sizeof(MiscVertex);
        bindingDescription.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        return bindingDescription;
    }

    static std::array<VkVertexInputAttributeDescription, 4> getAttributeDescriptions() {
        std::array<VkVertexInputAttributeDescription, 4> attributeDescriptions{};

        attributeDescriptions[0].binding = 0;
        attributeDescriptions[0].location = 0;
        attributeDescriptions[0].format = VK_FORMAT_R32G32B32_SFLOAT;
        attributeDescriptions[0].offset = offsetof(MiscVertex, position);

        attributeDescriptions[1].binding = 0;
        attributeDescriptions[1].location = 1;
        attributeDescriptions[1].format = VK_FORMAT_R32G32_SFLOAT;
        attributeDescriptions[1].offset = offsetof(MiscVertex, uv);

        attributeDescriptions[2].binding = 0;
        attributeDescriptions[2].location = 2;
        attributeDescriptions[2].format = VK_FORMAT_R32_UINT;
        attributeDescriptions[2].offset = offsetof(MiscVertex, packed);

        attributeDescriptions[3].binding = 0;
        attributeDescriptions[3].location = 3;
        attributeDescriptions[3].format = VK_FORMAT_R32_UINT;
        attributeDescriptions[3].offset = offsetof(MiscVertex, tint);

        return attributeDescriptions;
    }
};

} // namespace Volcano

#endif
