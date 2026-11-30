#pragma once
#ifndef MESH_H
#define MESH_H

#include <cmath>
#include <cstdint>
#include <chrono>
#include <glm/glm.hpp>

namespace Volcano {

// Where the viewer is and how far plants are still drawn, in whole chunks: a section's plants (grass, flowers, ferns...)
// are skipped when its chunk is further than `chunks` from the viewer's. 0 draws them everywhere.
struct PlantCulling {
    int viewerChunkX = 0;
    int viewerChunkZ = 0;
    int chunks = 0;
};

// A run of a mesh's indices to draw.
struct DrawRange {
    uint32_t first = 0;
    uint32_t count = 0;
};

struct Vertex {
    glm::vec3 position;
    glm::vec3 color;
    glm::vec2 uv;
};

// One drawable chunk-section mesh. Deliberately backend-neutral: the buffer
// fields are OPAQUE GPU HANDLES, not a Vulkan or D3D11 type - the active
// backend's SlabBuffer hands out its own buffer pointer (VkBuffer or
// ID3D11Buffer*) and each backend casts back to its own type at draw time.
// vertexOffset /
// indexOffset are BYTE offsets into those shared slab buffers (see
// SlabBuffer), so a mesh never owns its memory; the mesher gives the region
// back through SlabBuffer::Free when the mesh is replaced or removed.
struct Mesh {
    void* vertexBuffer = nullptr;
    uint64_t vertexOffset = 0;
    uint32_t vertexCount = 0;

    void* indexBuffer = nullptr;
    uint64_t indexOffset = 0;
    uint32_t indexCount = 0;
    // The last this many indices are the section's plants, drawn only within the plant distance (PlantCulling). They
    // sit at the end of the index buffer so a far section just draws a shorter range.
    uint32_t plantIndexCount = 0;

    // Exact byte sizes of the slab regions above (0 if not slab-allocated),
    // so the region can be handed back via SlabBuffer::Free when this mesh
    // is replaced or removed
    uint64_t vertexBytes = 0;
    uint64_t indexBytes = 0;

    glm::mat4 modelMatrix = glm::mat4(1.0f);
    std::chrono::steady_clock::time_point fadeStart{};

    // The mesher had geometry but couldn't get slab space for it. Not a mesh
    // to draw (every count is 0): the caller must keep whatever mesh the
    // section already has and retry later, rather than treat it as "nothing
    // to draw here" and erase it.
    bool allocationFailed = false;

    // Terrain meshes keep their indices grouped by the direction the face looks (ChunkMesher's face order: up, down,
    // north, south, east, west): group g is [faceIndexStart[g], faceIndexStart[g + 1]). Zero for every other mesh.
    uint32_t faceIndexStart[7] = { 0, 0, 0, 0, 0, 0, 0 };
    bool HasFaceGroups() const { return indexCount > 0 && faceIndexStart[6] == indexCount; }

    // What to draw of this section for a viewer, as at most 6 ranges of the index buffer; returns how many. All of it,
    // except that the plants are left out beyond the plant distance (`plants`), and the faces that look away from the
    // viewer are left out (`viewer`, in world space): a face pointing +x can only be seen from beyond the section's
    // west side, and so on, so for a terrain section on one side of the camera about half of its faces never need
    // to reach the vertex shader.
    uint32_t DrawRanges(const PlantCulling* plants, const glm::vec3* viewer, DrawRange out[6]) const {
        uint32_t limit = indexCount;
        if (plants != nullptr && plantIndexCount != 0 && plants->chunks > 0) {
            const int chunkX = static_cast<int>(std::floor(modelMatrix[3].x / 16.0f));
            const int chunkZ = static_cast<int>(std::floor(modelMatrix[3].z / 16.0f));
            const int dx = chunkX - plants->viewerChunkX, dz = chunkZ - plants->viewerChunkZ;
            if (dx * dx + dz * dz > plants->chunks * plants->chunks) limit -= plantIndexCount;
        }
        if (viewer == nullptr || !HasFaceGroups()) {
            if (limit == 0) return 0;
            out[0] = { 0, limit };
            return 1;
        }

        const glm::vec3 origin(modelMatrix[3]);
        const bool visible[6] = {
            viewer->y > origin.y,          // up
            viewer->y < origin.y + 16.0f,  // down
            viewer->z < origin.z + 16.0f,  // north (-z)
            viewer->z > origin.z,          // south (+z)
            viewer->x > origin.x,          // east (+x)
            viewer->x < origin.x + 16.0f,  // west (-x)
        };
        uint32_t count = 0;
        for (int g = 0; g < 6; g++) {
            const uint32_t first = faceIndexStart[g], length = faceIndexStart[g + 1] - faceIndexStart[g];
            if (!visible[g] || length == 0) continue;
            if (count > 0 && out[count - 1].first + out[count - 1].count == first) out[count - 1].count += length;
            else out[count++] = { first, length };
        }
        return count;
    }
};

}; // namespace Volcano

#endif
