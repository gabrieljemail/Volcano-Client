#pragma once
#ifndef VOLCANO_ENGINE_PASSES_CHUNK_DRAW_BATCH_H
#define VOLCANO_ENGINE_PASSES_CHUNK_DRAW_BATCH_H

#include <cstdint>
#include <vector>
#include <vulkan/vulkan.h>
#include "../../../models/AllocatedBuffer.hpp"
#include "../../../models/Mesh.hpp"

namespace Volcano::Engine::Passes {

// Draws a list of chunk-section Meshes with one vkCmdDrawIndexedIndirect
// instead of a bind/push-constant/draw per section (Graphics.IndirectDraw).
//
// Every mesh of a list lives in the same two slab buffers (see SlabBuffer), so
// a section is just a VkDrawIndexedIndirectCommand pointing into them
// (firstIndex/vertexOffset from the mesh's slab offsets). What used to be the
// per-draw push constant
class ChunkDrawBatch {
public:
    static constexpr uint32_t FRAMES = 3;        // >= maxFramesInFlight
    static constexpr uint32_t CAPACITY = 65536;  // sections per list per frame; any beyond are skipped

    void Create();
    void Destroy();

    // Writes the commands/instance data for `meshes` and records the draws.
    // `vertexStride` is the mesh vertex size in bytes (slab vertex offsets are
    // always multiples of it). Returns the triangles submitted.
    // `groupByBuffer` reorders the draws so meshes in the same slab blocks are adjacent, which turns one draw call per
    // block change into one per block pair. Only for depth-tested opaque lists: the order of a blended list matters.
    // `plants`, when given, drops the plant indices of sections beyond its distance; `viewer` (a world position) drops
    // the faces of terrain sections that look away from it. See Mesh::DrawRanges.
    uint64_t Draw(VkCommandBuffer cmd, uint32_t frameIndex, const std::vector<const Mesh*>& meshes, VkDeviceSize vertexStride,
        bool groupByBuffer = false, const PlantCulling* plants = nullptr, const glm::vec3* viewer = nullptr);

private:
    AllocatedBuffer instances[FRAMES]{};
    AllocatedBuffer commands[FRAMES]{};
    void* instancesMapped[FRAMES]{};
    void* commandsMapped[FRAMES]{};
};

} // namespace Volcano::Engine::Passes

#endif
