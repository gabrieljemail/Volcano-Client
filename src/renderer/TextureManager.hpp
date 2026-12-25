#pragma once
#include <vulkan/vulkan_core.h>
#ifndef TEXTURE_MANAGER_H
#define TEXTURE_MANAGER_H

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>
#include <vulkan/vulkan.h>
#include "VulkanInit.hpp"

namespace Volcano {

// The actual layer size is derived from the loaded pack (TextureManager::LayerSize()).
constexpr uint32_t TEXTURE_MIN_LAYER_SIZE = 16;
constexpr uint32_t TEXTURE_MAX_LAYER_SIZE = 128; // Larger textures are downscaled (nearest).

struct TextureArray {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    uint32_t layerCount = 0;
    std::vector<uint8_t> rgbaPixels;
    uint32_t layerSize = 0; // Only the billboard atlas sets this: its layers differ from the block array's.
};

// An animated texture: its frames sit in `frameCount` consecutive layers from `firstLayer`, each shown for
// `frameTicks` ticks (1/20 s) in turn. Static textures have none (the array only holds their first frame).
struct TextureAnimation {
    uint16_t firstLayer = 0;
    uint8_t frameCount = 1;
    uint8_t frameTicks = 1;
};

class TextureManager {
public:
    TextureManager();
    ~TextureManager();

    // Loads every PNG under assets/minecraft/textures/{block,item} as resolved
    // by ResourceManager into a backend-neutral CPU texture array. Layer size
    // is the largest texture (power of two, min 16); smaller textures are
    // upscaled nearest-neighbour. Animation strips use frame 0.
    // Safe to call again: any previous array is destroyed first (see Reload).
    // onProgress, if given, is called with 0..1 as textures are uploaded.
    void LoadResourcePack(const std::function<void(float)>& onProgress = nullptr);

    // Rebuilds the CPU atlas in place. The caller must stop rendering and
    // re-attach it to the active renderer afterwards.
    void Reload(const std::function<void(float)>& onProgress = nullptr);

    // Frees CPU data and any Vulkan allocation. Safe to call repeatedly or
    // before a load; call after rendering stops.
    void Destroy();

    // Uploads this atlas for the Vulkan backend. Other backends upload
    // rgbaPixels through their own device API.
    void UploadVulkan();

    // Edge length in pixels of every layer, and mip count (0 before a load).
    uint32_t LayerSize() const { return layerSize; }
    uint32_t MipLevels() const { return mipLevels; }

    uint16_t GetLayerIndex(const std::string& textureName) const;

    // The layer of a block texture. Some names are both a block texture and an item texture (the signs); the plain
    // lookup above gives the item's, this one the block's.
    uint16_t GetBlockLayerIndex(const std::string& textureName) const;

    // The animation of a texture whose frames were loaded (the four fluid textures today), or null. Its
    // firstLayer is also what GetLayerIndex returns for it.
    const TextureAnimation* GetAnimation(const std::string& textureName) const;

    // Same lookup as GetLayerIndex, without its "not found" log line
    bool HasLayer(const std::string& textureName) const;
    const uint8_t* GetLayerPixels(uint32_t layer) const;

    // The billboard atlas: textures drawn as camera-facing quads (XP orbs, ...), each one layer of its own array, at
    // the size of the biggest of them. Kept apart from the block array so a 64px orb doesn't make every block texture
    // 64px. Looked up by file stem ("experience_orb"). CPU data only: BillboardPass uploads it.
    const TextureArray& Billboards() const { return billboards; }

    // The layer to draw at `ticks` (Application::clientTicks): an animated texture's current frame.
    std::optional<uint16_t> GetBillboardLayer(const std::string& stem, uint64_t ticks = 0) const;

    TextureArray array;
private:
    std::unordered_map<std::string, uint16_t> layerLookup;
    std::unordered_map<std::string, TextureAnimation> animations;
    TextureArray billboards;
    std::unordered_map<std::string, TextureAnimation> billboardLookup;
    uint32_t layerSize = 0;
    uint32_t mipLevels = 0;

    void LoadBillboardAtlas();
    void CreateArrayImage(uint32_t layerCount);
    void AddGrassSideLayer(size_t layerBytes);
    void AddItemTintLayers(size_t layerBytes);
    void AddFluidAnimationLayers(size_t layerBytes);
    void UploadLayer(uint32_t layerIndex, const uint8_t* rgbaPixels, uint32_t width, uint32_t height);
    void GenerateMipmaps();
    void CreateSampler();
};

} // namespace Volcano

#endif
