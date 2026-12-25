#include "TextureManager.hpp"
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#include <algorithm>
#include <bit>
#include <cctype>
#include <optional>
#include <stdexcept>
#include <vector>
#include <cstring>
#include <nlohmann/json.hpp>
#include "VulkanInit.hpp"
#include "Logger.hpp"
#include "resources/ResourceManager.hpp"
#include "BiomeColors.hpp"

namespace Volcano {

TextureManager::TextureManager() {
    //
}

TextureManager::~TextureManager() {
    //
}

void TextureManager::Destroy()
{
    if (GetDevice() != VK_NULL_HANDLE)
    {
        if (array.sampler != VK_NULL_HANDLE) vkDestroySampler(GetDevice(), array.sampler, nullptr);
        if (array.view != VK_NULL_HANDLE) vkDestroyImageView(GetDevice(), array.view, nullptr);
        if (array.image != VK_NULL_HANDLE) vmaDestroyImage(vmaAllocator, array.image, array.allocation);
    }
    array = TextureArray{};
    layerLookup.clear();
    animations.clear();
    billboards = TextureArray{};
    billboardLookup.clear();
    layerSize = 0;
    mipLevels = 0;
}

void TextureManager::CreateArrayImage(uint32_t layerCount)
{
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent = { layerSize, layerSize, 1 };
    imageInfo.mipLevels = mipLevels;
    imageInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT; // Source: Pincel reads icons back.
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.arrayLayers = layerCount;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    if (vmaCreateImage(vmaAllocator, &imageInfo, &allocInfo, &array.image, &array.allocation, nullptr) != VK_SUCCESS)
    {
        throw std::runtime_error("[ERROR] Failed to create texture array image!");
    }

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = array.image;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    viewInfo.format = VK_FORMAT_R8G8B8A8_UNORM;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = mipLevels;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = layerCount;

    vkCreateImageView(GetDevice(), &viewInfo, nullptr, &array.view);

    array.layerCount = layerCount;
}

void TextureManager::UploadLayer(uint32_t layerIndex, const uint8_t* rgbaPixels, uint32_t width, uint32_t height)
{
    VkDeviceSize size = static_cast<VkDeviceSize>(width) * height * 4;
    AllocatedBuffer staging = CreateBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);

    void* mapped;
    vmaMapMemory(vmaAllocator, staging.allocation, &mapped);
    memcpy(mapped, rgbaPixels, size);
    vmaUnmapMemory(vmaAllocator, staging.allocation);

    VkCommandBuffer cmd = BeginOneShotCommands();

    TransitionImageLayout(cmd, array.image, 0, 1, layerIndex, 1,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

    VkBufferImageCopy region{};
    region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, layerIndex, 1 };
    region.imageExtent = { width, height, 1 };
    vkCmdCopyBufferToImage(cmd, staging.buffer, array.image,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

    EndOneShotCommands(cmd);

    vmaDestroyBuffer(vmaAllocator, staging.buffer, staging.allocation);
}

namespace {

struct PackTexture
{
    std::string stem;
    std::vector<uint8_t> bytes;
    int width = 0;
    int frameHeight = 0; // Height of frame 0 (animation strips are stacked squares).
};

constexpr uint32_t MAX_TEXTURE_LAYERS = 2048; // Feature level 11.0 guarantees at least this many array layers.
constexpr size_t MAX_FLUID_FRAMES = 255;      // The vertex carries the count in 8 bits.

// Item models that pick one texture out of a numbered family by a property the client doesn't track (a clock's time, a
// compass's angle, a light block's level). Only the frame the model falls back to is ever drawn, so the rest of the
// family (141 of the pack's ~2000 layers) is left out of the array to make room for the layers added after the pack.
bool IsUnusedAnimationFrame(const std::string& stem)
{
    static constexpr const char* FAMILIES[] = { "clock_", "compass_", "recovery_compass_", "light_" };
    static constexpr const char* USED[] = { "clock_00", "compass_16", "recovery_compass_16" };
    for (const char* family : FAMILIES)
    {
        size_t length = std::strlen(family);
        if (stem.size() != length + 2 || stem.compare(0, length, family) != 0) continue;
        if (!std::isdigit(static_cast<unsigned char>(stem[length])) || !std::isdigit(static_cast<unsigned char>(stem[length + 1]))) continue;
        for (const char* used : USED) if (stem == used) return false;
        return true;
    }
    return false;
}

// How a fluid's animated strip plays: its frame height and, in order, the strip frames it shows (a frame the mcmeta
// holds for longer than its frametime is repeated). Empty when the fluid isn't animated.
struct FluidSequence
{
    int width = 0;
    int height = 0;
    int frameHeight = 0;
    int frameTicks = 1;
    std::vector<int> frames;
};

std::optional<FluidSequence> ReadFluidSequence(const char* stem)
{
    ResourceManager& resources = ResourceManager::Instance();
    const std::string path = std::string("assets/minecraft/textures/block/") + stem + ".png";
    std::optional<std::vector<uint8_t>> bytes = resources.ReadBytes(path);
    if (!bytes) return std::nullopt;

    FluidSequence result;
    int channels = 0;
    if (!stbi_info_from_memory(bytes->data(), static_cast<int>(bytes->size()), &result.width, &result.height, &channels)
        || result.width <= 0 || result.height <= 0)
    {
        return std::nullopt;
    }

    result.frameHeight = (result.height > result.width && result.height % result.width == 0) ? result.width : result.height;
    if (auto meta = resources.ReadBytes(path + ".mcmeta"))
    {
        nlohmann::json json = nlohmann::json::parse(meta->begin(), meta->end(), nullptr, false);
        if (json.is_object() && json.contains("animation") && json["animation"].is_object())
        {
            const nlohmann::json& animation = json["animation"];
            if (animation.contains("frametime") && animation["frametime"].is_number_integer())
                result.frameTicks = std::max(1, animation["frametime"].get<int>());
            if (animation.contains("height") && animation["height"].is_number_integer())
                result.frameHeight = std::max(1, animation["height"].get<int>());
            if (animation.contains("frames") && animation["frames"].is_array())
            {
                for (const nlohmann::json& frame : animation["frames"])
                {
                    int index = -1, time = result.frameTicks;
                    if (frame.is_number_integer()) index = frame.get<int>();
                    else if (frame.is_object() && frame.contains("index") && frame["index"].is_number_integer())
                    {
                        index = frame["index"].get<int>();
                        if (frame.contains("time") && frame["time"].is_number_integer()) time = frame["time"].get<int>();
                    }
                    if (index < 0) continue;
                    int repeats = std::max(1, (time + result.frameTicks / 2) / result.frameTicks);
                    for (int i = 0; i < repeats; i++) result.frames.push_back(index);
                }
            }
        }
    }

    int stripFrames = std::max(1, result.height / std::max(result.frameHeight, 1));
    if (result.frames.empty())
    {
        for (int i = 0; i < stripFrames; i++) result.frames.push_back(i);
    }
    result.frames.erase(std::remove_if(result.frames.begin(), result.frames.end(),
        [&](int index) { return index >= stripFrames; }), result.frames.end());
    if (result.frames.size() > MAX_FLUID_FRAMES) result.frames.resize(MAX_FLUID_FRAMES);
    if (result.frames.size() < 2) return std::nullopt; // Not animated: the static first frame stays.
    return result;
}

constexpr const char* FLUID_STEMS[] = { "water_still", "water_flow", "lava_still", "lava_flow" };

// Billboard textures, relative to assets/minecraft/textures. Each becomes a layer of the billboard atlas, or one
// layer per frame when it is an animated block texture.
constexpr const char* BILLBOARD_TEXTURES[] = { "entity/experience/experience_orb", "block/fire_0", "block/fire_1" };

// A texture's see-through texels are often stored black, and the mip chain averages that black into the texels around
// it: leaves darken and grow dark fringes with distance. Giving the empty texels the average color of the solid ones
// leaves the picture alone (their alpha is 0) and keeps the mips from bleeding black.
void BleedTransparentColor(uint8_t* rgba, size_t pixelCount)
{
    uint64_t sum[3] = { 0, 0, 0 };
    uint64_t solid = 0;
    bool hasEmpty = false;
    for (size_t i = 0; i < pixelCount; i++)
    {
        const uint8_t* pixel = rgba + i * 4;
        if (pixel[3] == 0) { hasEmpty = true; continue; }
        if (pixel[3] < 128) continue;
        sum[0] += pixel[0]; sum[1] += pixel[1]; sum[2] += pixel[2];
        solid++;
    }
    if (!hasEmpty || solid == 0) return;

    const uint8_t average[3] = { static_cast<uint8_t>(sum[0] / solid), static_cast<uint8_t>(sum[1] / solid),
        static_cast<uint8_t>(sum[2] / solid) };
    for (size_t i = 0; i < pixelCount; i++)
    {
        uint8_t* pixel = rgba + i * 4;
        if (pixel[3] != 0) continue;
        pixel[0] = average[0]; pixel[1] = average[1]; pixel[2] = average[2];
    }
}

std::string StemOf(const std::string& logicalPath)
{
    size_t slash = logicalPath.find_last_of('/');
    std::string name = slash == std::string::npos ? logicalPath : logicalPath.substr(slash + 1);
    size_t dot = name.find_last_of('.');
    return dot == std::string::npos ? name : name.substr(0, dot);
}

} // namespace

void TextureManager::Reload(const std::function<void(float)>& onProgress)
{
    LoadResourcePack(onProgress);
}

void TextureManager::LoadResourcePack(const std::function<void(float)>& onProgress)
{
    Destroy();

    ResourceManager& resources = ResourceManager::Instance();

    // Later sources win a bare-stem collision (item over block). The block texture isn't dropped: it keeps its own
    // layer under "<stem>@block" (GetBlockLayerIndex), because a sign's board and its inventory icon, say, are both
    // "oak_sign" and the board was being drawn with the icon.
    std::vector<PackTexture> textures;
    std::unordered_map<std::string, size_t> stemIndex;
    std::vector<PackTexture> shadowedBlocks;
    size_t found = 0;
    uint32_t skipped = 0;
    uint32_t unusedFrames = 0;
    for (const char* subdir : { "assets/minecraft/textures/block", "assets/minecraft/textures/item" })
    {
        for (const std::string& path : resources.List(subdir, ".png", false))
        {
            found++;
            if (IsUnusedAnimationFrame(StemOf(path)))
            {
                unusedFrames++;
                continue;
            }
            std::optional<std::vector<uint8_t>> bytes = resources.ReadBytes(path);
            int w = 0, h = 0, channels = 0;
            if (!bytes || !stbi_info_from_memory(bytes->data(), static_cast<int>(bytes->size()), &w, &h, &channels) || w <= 0 || h <= 0)
            {
                skipped++;
                continue;
            }

            PackTexture texture;
            texture.stem = StemOf(path);
            texture.bytes = std::move(*bytes);
            texture.width = w;
            texture.frameHeight = (h > w && h % w == 0) ? w : h;

            auto existing = stemIndex.find(texture.stem);
            if (existing != stemIndex.end())
            {
                PackTexture shadowed = std::move(textures[existing->second]);
                shadowed.stem += "@block";
                textures[existing->second] = std::move(texture);
                shadowedBlocks.push_back(std::move(shadowed));
                continue;
            }
            stemIndex[texture.stem] = textures.size();
            textures.push_back(std::move(texture));
        }
    }

    // The array has a hardware limit on its layers (2048 on some GPUs) and what doesn't fit is dropped from the end, so
    // the block copies go last, the signs' first: a dropped copy only means that block draws with its item's texture,
    // as every shared name used to.
    std::stable_partition(shadowedBlocks.begin(), shadowedBlocks.end(),
        [](const PackTexture& texture) { return texture.stem.find("sign") != std::string::npos; });
    for (PackTexture& texture : shadowedBlocks) textures.push_back(std::move(texture));

    Log::Info("Found " + std::to_string(found) + " texture files");
    if (unusedFrames > 0)
    {
        Log::Info("Left out " + std::to_string(unusedFrames) + " frames of clock, compass and light textures that nothing draws");
    }
    if (skipped > 0)
    {
        Log::Info("Skipped " + std::to_string(skipped) + " unreadable textures");
    }

    if (textures.empty())
    {
        Log::Error("No textures found! Cannot create texture array.");
        return;
    }

    // Layer size: largest frame dimension, power of two, clamped.
    uint32_t largest = TEXTURE_MIN_LAYER_SIZE;
    for (const PackTexture& texture : textures)
    {
        largest = std::max(largest, static_cast<uint32_t>(std::max(texture.width, texture.frameHeight)));
    }
    uint32_t size = std::bit_ceil(largest);

    uint32_t maxSize = TEXTURE_MAX_LAYER_SIZE;
    if (size > maxSize)
    {
        Log::Info("Largest texture needs " + std::to_string(size) + "px layers; clamping to " + std::to_string(maxSize));
        size = maxSize;
    }
    layerSize = size;
    mipLevels = static_cast<uint32_t>(std::bit_width(size));

    // The grass side, the item tints and the fluid frames are added after the pack's own textures, so their layers are
    // set aside first: the pack can't use up the array and leave them out (which would drop the grass side's tint, the
    // items' tints and the fluid animation).
    uint32_t reserved = 0;
    {
        bool grassSide = false, grassOverlay = false;
        for (const PackTexture& texture : textures)
        {
            if (texture.stem == "grass_block_side") grassSide = true;
            else if (texture.stem == "grass_block_side_overlay") grassOverlay = true;
            if (ClassifyTint(texture.stem).source == TintSource::Grass) reserved++; // Its "_item" copy.
        }
        if (grassSide && grassOverlay) reserved++;
        for (const char* stem : FLUID_STEMS)
        {
            if (std::optional<FluidSequence> fluid = ReadFluidSequence(stem)) reserved += static_cast<uint32_t>(fluid->frames.size());
        }
    }
    const uint32_t maxBase = MAX_TEXTURE_LAYERS > reserved ? MAX_TEXTURE_LAYERS - reserved : 0;
    if (textures.size() > maxBase)
    {
        Log::Warn("Too many textures (" + std::to_string(textures.size()) + ") for " + std::to_string(MAX_TEXTURE_LAYERS)
            + " array layers with " + std::to_string(reserved) + " reserved; dropping the last "
            + std::to_string(textures.size() - maxBase));
        textures.resize(maxBase);
    }

    array.layerCount = static_cast<uint32_t>(textures.size());
    const size_t layerBytes = static_cast<size_t>(layerSize) * layerSize * 4;
    array.rgbaPixels.resize(layerBytes * array.layerCount);

    std::vector<uint8_t> scaled(static_cast<size_t>(layerSize) * layerSize * 4);
    uint32_t layer = 0;
    for (PackTexture& texture : textures)
    {
        int w, h, channels;
        uint8_t* pixels = stbi_load_from_memory(texture.bytes.data(), static_cast<int>(texture.bytes.size()),
            &w, &h, &channels, STBI_rgb_alpha);
        if (!pixels)
        {
            Log::Error("Failed to decode texture: " + texture.stem);
            std::fill(scaled.begin(), scaled.end(), 0); // Keep the layer defined.
            std::memcpy(array.rgbaPixels.data() + static_cast<size_t>(layer) * layerBytes,
                scaled.data(), layerBytes);
            layer++;
            continue;
        }

        // Nearest-neighbour resample of frame 0 to the layer size.
        size_t frameHeight = static_cast<size_t>(texture.frameHeight);
        for (uint32_t y = 0; y < layerSize; y++)
        {
            size_t sy = static_cast<size_t>(y) * frameHeight / layerSize;
            for (uint32_t x = 0; x < layerSize; x++)
            {
                size_t sx = static_cast<size_t>(x) * w / layerSize;
                memcpy(&scaled[(static_cast<size_t>(y) * layerSize + x) * 4], &pixels[(sy * w + sx) * 4], 4);
            }
        }
        stbi_image_free(pixels);

        BleedTransparentColor(scaled.data(), static_cast<size_t>(layerSize) * layerSize);
        std::memcpy(array.rgbaPixels.data() + static_cast<size_t>(layer) * layerBytes,
            scaled.data(), layerBytes);
        layerLookup[texture.stem] = static_cast<uint16_t>(layer);
        texture.bytes = {};
        layer++;

        if (onProgress) onProgress(static_cast<float>(layer) / static_cast<float>(textures.size()));
    }

    AddGrassSideLayer(layerBytes);
    AddItemTintLayers(layerBytes);
    AddFluidAnimationLayers(layerBytes);

    LoadBillboardAtlas();

    double megabytes = static_cast<double>(layerSize) * layerSize * 4 * array.layerCount * 4.0 / 3.0 / (1024.0 * 1024.0);
    Log::Info("Decoded " + std::to_string(array.layerCount) + " textures into CPU array ("
        + std::to_string(layerSize) + "px, ~" + std::to_string(static_cast<int>(megabytes)) + " MB).");
}

// Vanilla draws the grass block's side as two quads: grass_block_side, then grass_block_side_overlay over it with the
// biome tint. The terrain mesher draws one face per block, so the two are merged here into one extra layer,
// "grass_block_side_tinted": where the overlay has a pixel it replaces the side's pixel, and the layer's alpha says
// which is which - 255 for overlay (to be tinted), 128 for the untinted rest. terrain.frag turns that alpha into a
// mask (and the face is opaque anyway). Smooth mipmaps blend the two alphas into a soft mask.
void TextureManager::AddGrassSideLayer(size_t layerBytes)
{
    constexpr uint32_t maxLayers = 2048;
    auto side = layerLookup.find("grass_block_side");
    auto overlay = layerLookup.find("grass_block_side_overlay");
    if (side == layerLookup.end() || overlay == layerLookup.end() || array.layerCount >= maxLayers) return;

    uint32_t newLayer = array.layerCount;
    array.rgbaPixels.resize(layerBytes * (newLayer + 1));
    const uint8_t* base = array.rgbaPixels.data() + static_cast<size_t>(side->second) * layerBytes;
    const uint8_t* over = array.rgbaPixels.data() + static_cast<size_t>(overlay->second) * layerBytes;
    uint8_t* out = array.rgbaPixels.data() + static_cast<size_t>(newLayer) * layerBytes;
    for (size_t i = 0; i < layerBytes; i += 4)
    {
        float coverage = static_cast<float>(over[i + 3]) / 255.0f;
        for (int c = 0; c < 3; c++)
        {
            out[i + c] = static_cast<uint8_t>(static_cast<float>(base[i + c]) * (1.0f - coverage)
                + static_cast<float>(over[i + c]) * coverage + 0.5f);
        }
        out[i + 3] = static_cast<uint8_t>(128.0f + coverage * 127.0f + 0.5f);
    }
    array.layerCount = newLayer + 1;
    layerLookup["grass_block_side_tinted"] = static_cast<uint16_t>(newLayer);
}

// Items have no biome to read, so vanilla tints them with one fixed color (items/<name>.json: the grass colormap at
// temperature 0.5, downfall 1.0). Item meshes carry no tint of their own, so each grass-tinted texture gets a copy
// with that color multiplied in, "<name>_item", which ItemModel picks instead of the plain layer. That covers
// inventory icons, the hand and dropped items on both backends without touching a shader. For the grass block this
// tints the overlay quad that draws over the side.
void TextureManager::AddItemTintLayers(size_t layerBytes)
{
    constexpr uint32_t maxLayers = 2048;

    int mapWidth = 0, mapHeight = 0;
    stbi_uc* colormap = nullptr;
    if (auto bytes = ResourceManager::Instance().ReadBytes("assets/minecraft/textures/colormap/grass.png"))
    {
        int channels = 0;
        colormap = stbi_load_from_memory(bytes->data(), static_cast<int>(bytes->size()), &mapWidth, &mapHeight, &channels, STBI_rgb_alpha);
    }
    uint32_t color = 0x91BD59; // Plains, if the colormap is missing.
    if (colormap != nullptr && mapWidth > 0 && mapHeight > 0)
    {
        // Vanilla's ColorMapColor with temperature 0.5, downfall 1.0.
        int x = std::clamp(static_cast<int>(0.5f * static_cast<float>(mapWidth - 1)), 0, mapWidth - 1);
        int y = std::clamp(static_cast<int>(0.5f * static_cast<float>(mapHeight - 1)), 0, mapHeight - 1);
        const stbi_uc* p = colormap + (static_cast<size_t>(y) * static_cast<size_t>(mapWidth) + static_cast<size_t>(x)) * 4;
        color = (static_cast<uint32_t>(p[0]) << 16) | (static_cast<uint32_t>(p[1]) << 8) | p[2];
    }
    if (colormap != nullptr) stbi_image_free(colormap);

    std::vector<std::pair<std::string, uint16_t>> tinted;
    for (const auto& [name, layer] : layerLookup)
    {
        if (ClassifyTint(name).source == TintSource::Grass) tinted.emplace_back(name, layer);
    }

    const uint32_t channels[3] = { (color >> 16) & 0xFFu, (color >> 8) & 0xFFu, color & 0xFFu };
    for (const auto& [name, layer] : tinted)
    {
        if (array.layerCount >= maxLayers) break;
        uint32_t newLayer = array.layerCount;
        array.rgbaPixels.resize(layerBytes * (newLayer + 1));
        const uint8_t* from = array.rgbaPixels.data() + static_cast<size_t>(layer) * layerBytes;
        uint8_t* out = array.rgbaPixels.data() + static_cast<size_t>(newLayer) * layerBytes;
        for (size_t i = 0; i < layerBytes; i += 4)
        {
            for (int c = 0; c < 3; c++) out[i + c] = static_cast<uint8_t>((from[i + c] * channels[c] + 127u) / 255u);
            out[i + 3] = from[i + 3];
        }
        array.layerCount = newLayer + 1;
        layerLookup[name + "_item"] = static_cast<uint16_t>(newLayer);
    }
}

// Water and lava are animated strips (stacked square frames, listed by <name>.png.mcmeta). Each strip's frames,
// in the order the mcmeta plays them, become consecutive layers at the end of the array, and the fluid shaders
// step through them with the clock. Frames the mcmeta holds for longer than its frametime are repeated.
void TextureManager::AddFluidAnimationLayers(size_t layerBytes)
{
    for (const char* stem : FLUID_STEMS)
    {
        std::optional<FluidSequence> fluid = ReadFluidSequence(stem);
        if (!fluid) continue; // Not animated: the static first frame stays.
        if (array.layerCount + fluid->frames.size() > MAX_TEXTURE_LAYERS)
        {
            Log::Warn(std::string("No room in the texture array for the ") + stem + " animation; it stays still.");
            continue;
        }

        std::optional<std::vector<uint8_t>> bytes = ResourceManager::Instance().ReadBytes(
            std::string("assets/minecraft/textures/block/") + stem + ".png");
        if (!bytes) continue;
        int w = 0, h = 0, channels = 0;
        stbi_uc* pixels = stbi_load_from_memory(bytes->data(), static_cast<int>(bytes->size()), &w, &h, &channels, STBI_rgb_alpha);
        if (pixels == nullptr) continue;

        const size_t frameHeight = static_cast<size_t>(fluid->frameHeight);
        const uint32_t firstLayer = array.layerCount;
        array.rgbaPixels.resize(layerBytes * (firstLayer + fluid->frames.size()));
        for (size_t frame = 0; frame < fluid->frames.size(); frame++)
        {
            uint8_t* out = array.rgbaPixels.data() + (static_cast<size_t>(firstLayer) + frame) * layerBytes;
            const size_t top = static_cast<size_t>(fluid->frames[frame]) * frameHeight;
            for (uint32_t y = 0; y < layerSize; y++)
            {
                size_t sy = top + static_cast<size_t>(y) * frameHeight / layerSize;
                for (uint32_t x = 0; x < layerSize; x++)
                {
                    size_t sx = static_cast<size_t>(x) * static_cast<size_t>(w) / layerSize;
                    std::memcpy(out + (static_cast<size_t>(y) * layerSize + x) * 4, pixels + (sy * static_cast<size_t>(w) + sx) * 4, 4);
                }
            }
        }
        stbi_image_free(pixels);

        array.layerCount = firstLayer + static_cast<uint32_t>(fluid->frames.size());
        layerLookup[stem] = static_cast<uint16_t>(firstLayer);
        animations[stem] = { static_cast<uint16_t>(firstLayer), static_cast<uint8_t>(fluid->frames.size()),
            static_cast<uint8_t>(std::min(fluid->frameTicks, 255)) };
    }
}

const TextureAnimation* TextureManager::GetAnimation(const std::string& textureName) const
{
    auto it = animations.find(textureName);
    return it != animations.end() ? &it->second : nullptr;
}

uint16_t TextureManager::GetLayerIndex(const std::string& textureName) const
{
    auto it = layerLookup.find(textureName);
    // return it != layerLookup.end() ? it->second : 0;
    if (it == layerLookup.end()) {
        Log::Error("Texture not found: " + textureName);
        return 0;
    }
    return it->second;
}

uint16_t TextureManager::GetBlockLayerIndex(const std::string& textureName) const
{
    auto it = layerLookup.find(textureName + "@block");
    return it != layerLookup.end() ? it->second : GetLayerIndex(textureName);
}

bool TextureManager::HasLayer(const std::string& textureName) const
{
    return layerLookup.contains(textureName);
}

const uint8_t* TextureManager::GetLayerPixels(uint32_t layer) const
{
    if (layer >= array.layerCount || layerSize == 0) return nullptr;
    size_t layerBytes = static_cast<size_t>(layerSize) * layerSize * 4;
    return array.rgbaPixels.data() + static_cast<size_t>(layer) * layerBytes;
}

// Each billboard texture is decoded and stored at the size of the biggest one (a power of two, clamped like the block
// array's), nearest-sampled. An animated block texture gets a layer per frame, in the order its mcmeta plays them;
// any other strip only its first. No mips: a billboard is drawn at its own scale.
void TextureManager::LoadBillboardAtlas()
{
    struct Source
    {
        std::string stem;
        int width = 0;
        int frameHeight = 0;
        int frameTicks = 1;
        std::vector<int> frames{ 0 };
        std::vector<uint8_t> rgba;
    };

    ResourceManager& resources = ResourceManager::Instance();
    std::vector<Source> sources;
    for (const char* name : BILLBOARD_TEXTURES)
    {
        const std::string path = std::string("assets/minecraft/textures/") + name + ".png";
        std::optional<std::vector<uint8_t>> bytes = resources.ReadBytes(path);
        int w = 0, h = 0, channels = 0;
        if (!bytes || !stbi_info_from_memory(bytes->data(), static_cast<int>(bytes->size()), &w, &h, &channels) || w <= 0 || h <= 0)
        {
            Log::Warn("Billboard texture not found: " + path);
            continue;
        }
        uint8_t* pixels = stbi_load_from_memory(bytes->data(), static_cast<int>(bytes->size()), &w, &h, &channels, STBI_rgb_alpha);
        if (!pixels)
        {
            Log::Warn("Failed to decode billboard texture: " + path);
            continue;
        }

        Source source;
        source.stem = StemOf(name);
        source.width = w;
        source.frameHeight = (h > w && h % w == 0) ? w : h;
        if (std::string_view(name).starts_with("block/"))
        {
            if (std::optional<FluidSequence> sequence = ReadFluidSequence(source.stem.c_str()))
            {
                source.frameHeight = sequence->frameHeight;
                source.frameTicks = sequence->frameTicks;
                source.frames = std::move(sequence->frames);
            }
        }
        source.rgba.assign(pixels, pixels + static_cast<size_t>(w) * h * 4);
        stbi_image_free(pixels);
        sources.push_back(std::move(source));
    }
    if (sources.empty()) return;

    uint32_t largest = TEXTURE_MIN_LAYER_SIZE;
    for (const Source& source : sources)
    {
        largest = std::max(largest, static_cast<uint32_t>(std::max(source.width, source.frameHeight)));
    }
    const uint32_t size = std::min(std::bit_ceil(largest), TEXTURE_MAX_LAYER_SIZE);
    const size_t layerBytes = static_cast<size_t>(size) * size * 4;

    billboards.layerSize = size;
    for (const Source& source : sources) billboards.layerCount += static_cast<uint32_t>(source.frames.size());
    billboards.rgbaPixels.assign(layerBytes * billboards.layerCount, 0);
    uint32_t layer = 0;
    for (const Source& source : sources)
    {
        billboardLookup[source.stem] = { static_cast<uint16_t>(layer), static_cast<uint8_t>(source.frames.size()),
            static_cast<uint8_t>(std::clamp(source.frameTicks, 1, 255)) };
        for (int frame : source.frames)
        {
            uint8_t* out = billboards.rgbaPixels.data() + static_cast<size_t>(layer) * layerBytes;
            const size_t top = static_cast<size_t>(frame) * source.frameHeight;
            for (uint32_t y = 0; y < size; y++)
            {
                size_t sy = top + static_cast<size_t>(y) * source.frameHeight / size;
                for (uint32_t x = 0; x < size; x++)
                {
                    size_t sx = static_cast<size_t>(x) * source.width / size;
                    memcpy(out + (static_cast<size_t>(y) * size + x) * 4, &source.rgba[(sy * source.width + sx) * 4], 4);
                }
            }
            BleedTransparentColor(out, static_cast<size_t>(size) * size);
            layer++;
        }
    }

    Log::Info("Billboard atlas: " + std::to_string(sources.size()) + " textures in "
        + std::to_string(billboards.layerCount) + " layers at " + std::to_string(size) + "px.");
}

std::optional<uint16_t> TextureManager::GetBillboardLayer(const std::string& stem, uint64_t ticks) const
{
    auto found = billboardLookup.find(stem);
    if (found == billboardLookup.end()) return std::nullopt;
    const TextureAnimation& animation = found->second;
    return static_cast<uint16_t>(animation.firstLayer + (ticks / animation.frameTicks) % animation.frameCount);
}

void TextureManager::UploadVulkan()
{
    if (array.layerCount == 0 || array.rgbaPixels.empty())
    {
        throw std::runtime_error("[ERROR] Cannot upload an empty texture array.");
    }
    if (GetDevice() == VK_NULL_HANDLE || vmaAllocator == VK_NULL_HANDLE)
    {
        throw std::runtime_error("[ERROR] Vulkan texture upload requested without an initialized device.");
    }

    CreateArrayImage(array.layerCount);
    size_t layerBytes = static_cast<size_t>(layerSize) * layerSize * 4;
    for (uint32_t layer = 0; layer < array.layerCount; ++layer)
    {
        UploadLayer(layer, GetLayerPixels(layer), layerSize, layerSize);
    }
    GenerateMipmaps();
    CreateSampler();

    double megabytes = static_cast<double>(layerBytes) * array.layerCount * 4.0 / 3.0 / (1024.0 * 1024.0);
    Log::Info("Uploaded " + std::to_string(array.layerCount) + " Vulkan texture layers (~"
        + std::to_string(static_cast<int>(megabytes)) + " MB including mips).");
}

void TextureManager::GenerateMipmaps()
{
    VkCommandBuffer cmd = BeginOneShotCommands();

    int32_t mipWidth = static_cast<int32_t>(layerSize);
    int32_t mipHeight = static_cast<int32_t>(layerSize);

    // Only mip 0 of each layer was uploaded to (and transitioned to
    // TRANSFER_DST_OPTIMAL) in UploadLayer; mips 1..N-1 are still
    // VK_IMAGE_LAYOUT_UNDEFINED. Walk the chain, blitting each mip down from
    // the previous one, so every level actually contains downsampled data
    // instead of uninitialized VRAM.
    for (uint32_t mip = 1; mip < mipLevels; mip++)
    {
        VkImageMemoryBarrier toSrcBarrier{};
        toSrcBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toSrcBarrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toSrcBarrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        toSrcBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toSrcBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toSrcBarrier.image = array.image;
        toSrcBarrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 1, 0, array.layerCount };
        toSrcBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toSrcBarrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            0, 0, nullptr, 0, nullptr, 1, &toSrcBarrier);

        VkImageMemoryBarrier toDstBarrier{};
        toDstBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toDstBarrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        toDstBarrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toDstBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toDstBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toDstBarrier.image = array.image;
        toDstBarrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, mip, 1, 0, array.layerCount };
        toDstBarrier.srcAccessMask = 0;
        toDstBarrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            0, 0, nullptr, 0, nullptr, 1, &toDstBarrier);

        int32_t nextWidth = mipWidth > 1 ? mipWidth / 2 : 1;
        int32_t nextHeight = mipHeight > 1 ? mipHeight / 2 : 1;

        VkImageBlit blit{};
        blit.srcOffsets[0] = {0, 0, 0};
        blit.srcOffsets[1] = {mipWidth, mipHeight, 1};
        blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 0, array.layerCount };
        blit.dstOffsets[0] = {0, 0, 0};
        blit.dstOffsets[1] = {nextWidth, nextHeight, 1};
        blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, array.layerCount };
        vkCmdBlitImage(cmd,
            array.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            array.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            1, &blit, VK_FILTER_LINEAR);

        VkImageMemoryBarrier toReadBarrier{};
        toReadBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        toReadBarrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        toReadBarrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        toReadBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toReadBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toReadBarrier.image = array.image;
        toReadBarrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 1, 0, array.layerCount };
        toReadBarrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        toReadBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            0, 0, nullptr, 0, nullptr, 1, &toReadBarrier);

        mipWidth = nextWidth;
        mipHeight = nextHeight;
    }

    // The last mip level was only ever a blit destination (still
    // TRANSFER_DST_OPTIMAL) - move it to its final shader-readable layout too.
    VkImageMemoryBarrier lastBarrier{};
    lastBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    lastBarrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    lastBarrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    lastBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    lastBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    lastBarrier.image = array.image;
    lastBarrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, mipLevels - 1, 1, 0, array.layerCount };
    lastBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    lastBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &lastBarrier);

    EndOneShotCommands(cmd);
}

void TextureManager::CreateSampler()
{
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_NEAREST;
    samplerInfo.minFilter = VK_FILTER_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    samplerInfo.anisotropyEnable = VK_FALSE;
    samplerInfo.maxAnisotropy = 1.0f;
    samplerInfo.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    samplerInfo.unnormalizedCoordinates = VK_FALSE;
    samplerInfo.compareEnable = VK_FALSE;
    samplerInfo.compareOp = VK_COMPARE_OP_ALWAYS;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.mipLodBias = 0.0f;
    samplerInfo.minLod = 0.0f;
    samplerInfo.maxLod = static_cast<float>(mipLevels);

    if (vkCreateSampler(GetDevice(), &samplerInfo, nullptr, &array.sampler) != VK_SUCCESS) {
        throw std::runtime_error("[ERROR] Failed to create texture sampler!");
    }
}

} // namespace Volcano
