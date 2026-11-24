#pragma once
#ifndef BIOME_COLORS_H
#define BIOME_COLORS_H

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <glm/glm.hpp>

namespace Volcano {

// What decides a texture's tint, mirrored from vanilla's BlockColors: the grass colormap, the foliage colormap, the
// water color of the biome, the dry foliage colormap (leaf litter), or one fixed color whatever the biome. The
// first four come from the server's biome registry (BiomeRegistry), blended over the neighbouring biomes by
// BiomeTintGrid; the mesher bakes the result into each vertex.
enum class TintSource : uint8_t
{
    None,
    Grass,
    Foliage,
    Water,
    DryFoliage,
    Constant,   // TextureTint::constant
    GrassSide,  // The grass block's side: only the overlay pixels are grass colored (see TextureManager).
};

struct TextureTint
{
    TintSource source = TintSource::None;
    uint32_t constant = 0; // 0xRRGGBB, for TintSource::Constant.
};

// Vanilla's tints by block texture name. Leaves are tinted by foliage except spruce and birch (fixed colors);
// azalea, cherry and pale oak leaves are not tinted at all in vanilla.
inline TextureTint ClassifyTint(const std::string& textureName)
{
    static const std::unordered_set<std::string> grass = {
        "grass_block_top",
        "grass_block_side_overlay",
        "grass",
        "short_grass",
        "tall_grass",
        "tall_grass_bottom",
        "tall_grass_top",
        "fern",
        "large_fern_bottom",
        "large_fern_top",
        "sugar_cane",
        "bush",
        "pink_petals_stem",
        "wildflowers_stem",
    };
    static const std::unordered_set<std::string> foliage = {
        "oak_leaves",
        "jungle_leaves",
        "acacia_leaves",
        "dark_oak_leaves",
        "mangrove_leaves",
        "vine",
    };
    static const std::unordered_set<std::string> dry = {
        "leaf_litter",
    };
    static const std::unordered_map<std::string, uint32_t> constants = {
        { "spruce_leaves", 0x619961 },
        { "birch_leaves", 0x80A755 },
        { "lily_pad", 0x208030 },
        { "attached_melon_stem", 0xE0C71C },
        { "attached_pumpkin_stem", 0xE0C71C },
    };

    if (textureName == "water_still" || textureName == "water_flow") return { TintSource::Water, 0 };
    if (grass.contains(textureName)) return { TintSource::Grass, 0 };
    if (foliage.contains(textureName)) return { TintSource::Foliage, 0 };
    if (dry.contains(textureName)) return { TintSource::DryFoliage, 0 };
    auto fixed = constants.find(textureName);
    if (fixed != constants.end()) return { TintSource::Constant, fixed->second };
    return {};
}

// The tint kind the shaders see, three bits in both vertex formats. The color itself travels in the vertex; the kind
// only picks shader behaviour: water is drawn translucent with its own look, grass plants sway and darken toward the
// ground, and the grass block's side reads its tint mask from the texture's alpha.
enum class BiomeTint : uint8_t
{
    None = 0,
    Foliage = 1, // Foliage, dry foliage and fixed colors: just multiply.
    Water = 2,
    Grass = 3,
    GrassSide = 7,
};

inline BiomeTint ShaderKind(TintSource source)
{
    switch (source)
    {
        case TintSource::Grass: return BiomeTint::Grass;
        case TintSource::Water: return BiomeTint::Water;
        case TintSource::GrassSide: return BiomeTint::GrassSide;
        case TintSource::Foliage:
        case TintSource::DryFoliage:
        case TintSource::Constant: return BiomeTint::Foliage;
        case TintSource::None: break;
    }
    return BiomeTint::None;
}

} // namespace Volcano

#endif
