#pragma once
#ifndef VOLCANO_ENGINE_PASSES_MAP_PASS_H
#define VOLCANO_ENGINE_PASSES_MAP_PASS_H

#include <cstdint>
#include <unordered_map>
#include <vector>
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include "../../RenderPass.hpp"
#include "../../../misc/MapScene.hpp"

namespace Volcano {
class MapManager;
}

namespace Volcano::Engine::Passes {

// Draws the maps hanging in item frames (Entity::mapId, pictures from Application::maps): one 1x1 quad per frame,
// sampled from the map's own 128x128 texture, which is made when the map is first seen and refilled whenever the
// server sends more of it. Depth-tested, not depth-writing. Vulkan only for now.
class MapPass : public RenderPass {
public:
    static constexpr const char* NAME = "Maps";
    static constexpr const char* VERTEX_SHADER = "map.vert";
    static constexpr const char* FRAGMENT_SHADER = "map.frag";

    MapPass() : RenderPass(NAME) {}

    void Create(const ShaderLibrary& shaders) override;
    void Record(FrameContext& frame) override;
    void Destroy() override;
    void ReloadShaders(const ShaderLibrary& shaders) override;

    // Draws these quads now, in whatever render pass state is current: the world pass uses it for item frames and the
    // first-person hand (with its own viewport) for the held map. Brings each map's texture up to date first.
    void DrawQuads(VkCommandBuffer cmd, MapManager* maps, const std::vector<MapQuad>& quads);

private:
    static constexpr uint32_t MAX_MAPS = 128;

    struct MapTexture
    {
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkDescriptorSet set = VK_NULL_HANDLE;
        uint64_t version = 0; // The MapManager version that is on the GPU.
    };

    std::unordered_map<int32_t, MapTexture> textures;
    VkSampler sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;

    void CreateDescriptors();
    void CreatePipeline(const ShaderLibrary& shaders);
    void DestroyPipeline();
    MapTexture* FindOrCreate(int32_t mapId);
    void Upload(MapTexture& texture, const uint8_t* rgba, bool firstUpload);
};

} // namespace Volcano::Engine::Passes

#endif
