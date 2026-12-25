#pragma once
#ifndef VOLCANO_ENGINE_PASSES_SCREEN_EFFECT_PASS_H
#define VOLCANO_ENGINE_PASSES_SCREEN_EFFECT_PASS_H

#include <array>
#include <vector>
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include "../../RenderPass.hpp"
#include "../../../misc/ScreenEffectScene.hpp"

namespace Volcano::Engine::Passes {

// The overlays in front of the camera: in-wall block, water, fire, vignette, pumpkin, spyglass, frost and nausea.
// ScreenEffectScene (shared with Direct3D 11) lays them out; this draws each as one push-constant quad over the world
// and the hand, with no depth. SceneView::overlays says which are on.
class ScreenEffectPass : public RenderPass {
public:
    static constexpr const char* NAME = "ScreenEffects";
    static constexpr const char* VERTEX_SHADER = "screen_effect.vert";
    static constexpr const char* FRAGMENT_SHADER = "screen_effect.frag";

    ScreenEffectPass() : RenderPass(NAME) {}

    void Create(const ShaderLibrary& shaders) override;
    void Record(FrameContext& frame) override;
    void Destroy() override;
    void ReloadShaders(const ShaderLibrary& shaders) override;
    void ReloadTextures(const ShaderLibrary& shaders) override;

    ScreenEffectScene scene;

private:
    // Most textures a session shows: a handful of overlays and one for each kind of block the head got into.
    static constexpr uint32_t MAX_TEXTURES = 1024;

    // One per scene texture, uploaded when it is first drawn.
    struct Texture
    {
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkDescriptorSet set = VK_NULL_HANDLE;
        bool tried = false;
    };

    std::vector<Texture> textures;
    std::array<VkSampler, 2> samplers{}; // Nearest, linear.
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    std::array<VkPipeline, ScreenEffectScene::BLEND_COUNT> pipelines{};

    void CreateDescriptors();
    void CreatePipelines(const ShaderLibrary& shaders);
    void DestroyPipelines();
    VkDescriptorSet SetFor(uint32_t index);
    bool Upload(const ScreenEffectScene::Texture& source, Texture& texture);
    void DestroyTextures();
};

} // namespace Volcano::Engine::Passes

#endif
