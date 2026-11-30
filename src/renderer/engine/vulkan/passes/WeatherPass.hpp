#pragma once
#ifndef VOLCANO_ENGINE_PASSES_WEATHER_PASS_H
#define VOLCANO_ENGINE_PASSES_WEATHER_PASS_H

#include <array>
#include <cstdint>
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include "../../RenderPass.hpp"
#include "../../../misc/WeatherScene.hpp"

namespace Volcano::Engine::Passes {

// Rain and snow: vanilla's falling columns around the camera, rebuilt on the CPU every frame (WeatherScene,
// shared with Direct3D 11) and drawn blended, depth-tested but not depth-writing, so the drops never hide things
// in the Hi-Z pyramid. Rain and snow are the two layers of one texture array.
// Setting: Graphics.WeatherRadius.
class WeatherPass : public RenderPass {
public:
    static constexpr const char* NAME = "Weather";
    static constexpr const char* VERTEX_SHADER = "weather.vert";
    static constexpr const char* FRAGMENT_SHADER = "weather.frag";

    WeatherPass() : RenderPass(NAME) {}

    void Create(const ShaderLibrary& shaders) override;
    void Record(FrameContext& frame) override;
    void Destroy() override;
    void ReloadShaders(const ShaderLibrary& shaders) override;
    void ReloadTextures(const ShaderLibrary& shaders) override;

private:
    static constexpr size_t FRAME_SLOTS = 4;

    // One vertex buffer per frame in flight.
    struct Slot {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        WeatherScene::Vertex* mapped = nullptr;
    };

    WeatherScene scene;
    std::array<Slot, FRAME_SLOTS> slots;
    VkImage textureImage = VK_NULL_HANDLE;
    VmaAllocation textureAllocation = VK_NULL_HANDLE;
    VkImageView textureView = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;

    void CreateDescriptors();
    void CreatePipeline(const ShaderLibrary& shaders);
    void DestroyPipeline();
    bool UploadTexture();
    void DestroyTexture();
};

} // namespace Volcano::Engine::Passes

#endif
