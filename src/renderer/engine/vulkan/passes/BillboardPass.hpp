#pragma once
#ifndef VOLCANO_ENGINE_PASSES_BILLBOARD_PASS_H
#define VOLCANO_ENGINE_PASSES_BILLBOARD_PASS_H

#include <array>
#include <cstdint>
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include "../../RenderPass.hpp"
#include "../../../misc/BillboardScene.hpp"
#include "../../../TextureManager.hpp"

namespace Volcano::Engine::Passes {

// Draws Billboards(): camera-facing textured quads, each turned by its BillboardConstraint. Textures come from the
// billboard atlas TextureManager builds (VulkanRenderEngine::GetBillboardAtlas). Blended and depth-tested but not
// depth-writing, like ParticlePass.
class BillboardPass : public RenderPass {
public:
    static constexpr const char* NAME = "Billboards";
    static constexpr const char* VERTEX_SHADER = "billboard.vert";
    static constexpr const char* FRAGMENT_SHADER = "billboard.frag";

    BillboardPass() : RenderPass(NAME) {}

    // Submit billboards for this frame before the frame records. The pass clears them once drawn.
    BillboardScene& Billboards() { return scene; }

    void Create(const ShaderLibrary& shaders) override;
    void Record(FrameContext& frame) override;
    void Destroy() override;
    void ReloadShaders(const ShaderLibrary& shaders) override;
    void ReloadTextures(const ShaderLibrary& shaders) override;

private:
    static constexpr size_t FRAME_SLOTS = 4;

    struct Slot {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        BillboardInstance* mapped = nullptr;
    };

    BillboardScene scene;
    std::array<Slot, FRAME_SLOTS> slots;
    VkImage atlasImage = VK_NULL_HANDLE;
    VmaAllocation atlasAllocation = VK_NULL_HANDLE;
    VkImageView atlasView = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    bool atlasReady = false;
    bool atlasFailed = false;

    void CreateDescriptors();
    void CreatePipeline(const ShaderLibrary& shaders);
    void DestroyPipeline();
    bool UploadAtlas(const TextureArray& atlas);
    void DestroyAtlas();
};

} // namespace Volcano::Engine::Passes

#endif
