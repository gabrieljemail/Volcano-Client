#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <glm/glm.hpp>
#include "ChunkDrawBatch.hpp"
#include "../../../VulkanInit.hpp"

namespace Volcano::Engine::Passes {

void ChunkDrawBatch::Create()
{
    for (uint32_t i = 0; i < FRAMES; i++)
    {
        instances[i] = CreateBuffer(sizeof(glm::vec4) * CAPACITY, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true);
        commands[i] = CreateBuffer(sizeof(VkDrawIndexedIndirectCommand) * CAPACITY, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, true);
        if (instances[i].buffer == VK_NULL_HANDLE || commands[i].buffer == VK_NULL_HANDLE)
        {
            throw std::runtime_error("[ERROR] Failed to allocate indirect chunk draw buffers.");
        }
        vmaMapMemory(vmaAllocator, instances[i].allocation, &instancesMapped[i]);
        vmaMapMemory(vmaAllocator, commands[i].allocation, &commandsMapped[i]);
    }
}

void ChunkDrawBatch::Destroy()
{
    for (uint32_t i = 0; i < FRAMES; i++)
    {
        if (instances[i].buffer != VK_NULL_HANDLE)
        {
            vmaUnmapMemory(vmaAllocator, instances[i].allocation);
            vmaDestroyBuffer(vmaAllocator, instances[i].buffer, instances[i].allocation);
        }
        if (commands[i].buffer != VK_NULL_HANDLE)
        {
            vmaUnmapMemory(vmaAllocator, commands[i].allocation);
            vmaDestroyBuffer(vmaAllocator, commands[i].buffer, commands[i].allocation);
        }
        instances[i] = AllocatedBuffer{};
        commands[i] = AllocatedBuffer{};
        instancesMapped[i] = nullptr;
        commandsMapped[i] = nullptr;
    }
}

uint64_t ChunkDrawBatch::Draw(VkCommandBuffer cmd, uint32_t frameIndex, const std::vector<const Mesh*>& givenMeshes, VkDeviceSize vertexStride,
    bool groupByBuffer, const PlantCulling* plants, const glm::vec3* viewer)
{
    if (givenMeshes.empty()) return 0;

    static thread_local std::vector<const Mesh*> grouped;
    const std::vector<const Mesh*>* source = &givenMeshes;
    if (groupByBuffer)
    {
        grouped = givenMeshes;
        // Mesh buffer fields are opaque handles (void*); order them by address
        // so meshes sharing a slab block sort adjacently.
        std::stable_sort(grouped.begin(), grouped.end(), [](const Mesh* a, const Mesh* b)
        {
            const uintptr_t va = reinterpret_cast<uintptr_t>(a->vertexBuffer);
            const uintptr_t vb = reinterpret_cast<uintptr_t>(b->vertexBuffer);
            if (va != vb) return va < vb;
            return reinterpret_cast<uintptr_t>(a->indexBuffer) < reinterpret_cast<uintptr_t>(b->indexBuffer);
        });
        source = &grouped;
    }
    const std::vector<const Mesh*>& meshes = *source;

    const uint32_t slot = frameIndex % FRAMES;
    auto* instanceData = static_cast<glm::vec4*>(instancesMapped[slot]);
    auto* commandData = static_cast<VkDrawIndexedIndirectCommand*>(commandsMapped[slot]);
    const VkBuffer instanceBuffer = instances[slot].buffer;
    const VkBuffer commandBuffer = commands[slot].buffer;
    const auto now = std::chrono::steady_clock::now();
    constexpr float FADE_SECONDS = 0.75f; // Same as ChunkMeshPass::DrawMesh.

    uint32_t count = 0;
    uint32_t runStart = 0;
    VkBuffer runVertexBuffer = VK_NULL_HANDLE, runIndexBuffer = VK_NULL_HANDLE;
    const void* runVertexHandle = nullptr, * runIndexHandle = nullptr;
    uint64_t triangles = 0;

    // Meshes normally all share one vertex/index buffer pair, so this is one
    // draw; a pair change (e.g. a slab swapped out) starts another.
    auto flush = [&]()
    {
        if (count == runStart) return;
        VkDeviceSize zero = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &runVertexBuffer, &zero);
        vkCmdBindVertexBuffers(cmd, 1, 1, &instanceBuffer, &zero);
        vkCmdBindIndexBuffer(cmd, runIndexBuffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexedIndirect(cmd, commandBuffer, runStart * sizeof(VkDrawIndexedIndirectCommand),
            count - runStart, sizeof(VkDrawIndexedIndirectCommand));
        runStart = count;
    };

    for (const Mesh* mesh : meshes)
    {
        if (count >= CAPACITY) break;
        if (mesh->indexCount == 0 || mesh->vertexOffset % vertexStride != 0) continue;
        if (count + 6 > CAPACITY) break; // Room for every run this mesh could need.

        if (count > runStart && (mesh->vertexBuffer != runVertexHandle || mesh->indexBuffer != runIndexHandle)) flush();
        if (count == runStart)
        {
            runVertexHandle = mesh->vertexBuffer;
            runIndexHandle = mesh->indexBuffer;
            runVertexBuffer = static_cast<VkBuffer>(mesh->vertexBuffer);
            runIndexBuffer = static_cast<VkBuffer>(mesh->indexBuffer);
        }

        float fade = 1.0f;
        if (mesh->fadeStart.time_since_epoch().count() != 0)
        {
            fade = std::clamp(std::chrono::duration<float>(now - mesh->fadeStart).count() / FADE_SECONDS, 0.0f, 1.0f);
        }

        // One command per run of indices to draw (usually one; a terrain section split by the faces that look away).
        DrawRange ranges[6];
        const uint32_t rangeCount = mesh->DrawRanges(plants, viewer, ranges);
        for (uint32_t r = 0; r < rangeCount && count < CAPACITY; r++)
        {
            commandData[count] = {
                ranges[r].count, 1,
                static_cast<uint32_t>(mesh->indexOffset / sizeof(uint32_t)) + ranges[r].first,
                static_cast<int32_t>(mesh->vertexOffset / vertexStride),
                count
            };
            instanceData[count] = glm::vec4(glm::vec3(mesh->modelMatrix[3]), fade);
            triangles += ranges[r].count / 3;
            count++;
        }
    }
    flush();

    if (count > 0)
    {
        vmaFlushAllocation(vmaAllocator, instances[slot].allocation, 0, sizeof(glm::vec4) * count);
        vmaFlushAllocation(vmaAllocator, commands[slot].allocation, 0, sizeof(VkDrawIndexedIndirectCommand) * count);
    }
    return triangles;
}

} // namespace Volcano::Engine::Passes
