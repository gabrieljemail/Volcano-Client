#pragma once
#ifndef VOLCANO_BIOME_REGISTRY_H
#define VOLCANO_BIOME_REGISTRY_H

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Volcano {

// One biome's block tint colors, 0xRRGGBB.
struct BiomeColorSet {
    uint32_t grass = 0x91BD59;      // Plains, vanilla's default when a biome is unknown.
    uint32_t foliage = 0x77AB2F;
    uint32_t dryFoliage = 0x8F7B4A;
    uint32_t water = 0x3F76E4;
};

// The fog a camera sees under water in a biome.
struct WaterFog {
    uint32_t color = 0x050533;
    float distanceScale = 1.0f; // Of vanilla's 96 blocks.
};

// What the server's minecraft:worldgen/biome registry says about one biome (the fields that decide its colors).
struct BiomeInfo {
    WaterFog waterFog;              // attributes visual/water_fog_color and visual/water_fog_end_distance.
    std::string name;               // "minecraft:plains"
    float temperature = 0.8f;
    float downfall = 0.4f;
    bool hasPrecipitation = true;   // false in deserts, savannas, badlands, the Nether and the End.
    std::optional<int32_t> grassColor; // effects.grass_color, when the biome overrides the colormap.
    std::optional<int32_t> foliageColor;
    std::optional<int32_t> dryFoliageColor;
    int32_t waterColor = 0x3F76E4;  // Always present in vanilla's data.
    std::string grassModifier;      // effects.grass_color_modifier: "none", "dark_forest" or "swamp".
};

// Vanilla's own biome climate and color overrides, by name ("minecraft:swamp" or "swamp"). The client tells the server it
// already has the vanilla data pack (Known Packs), so the server leaves the contents of every vanilla biome out of the
// registry it sends and only a modded biome arrives with data. Fills `info` for a vanilla name; false for other names.
bool FillVanillaBiome(BiomeInfo& info);

// What weather does in a biome.
struct BiomeClimate {
    float temperature = 0.8f;
    bool hasPrecipitation = true;
};

// The biome ids a chunk carries index into the registry the server sent during configuration, in the order it sent
// it. Set() turns that list into colors once (using the colormap images in the resource pack, the way vanilla does)
// and the meshers read the result through a snapshot, so a registry that is replaced mid-mesh stays consistent.
class BiomeRegistry {
public:
    struct Snapshot {
        std::vector<BiomeColorSet> biomes;
        BiomeColorSet fallback; // For an id past the end of the list.
        std::vector<BiomeClimate> climates; // Same order as `biomes`.
        BiomeClimate fallbackClimate;
        std::vector<WaterFog> waterFogs; // Same order as `biomes`.

        WaterFog WaterFogAt(int id) const {
            return id >= 0 && static_cast<size_t>(id) < waterFogs.size() ? waterFogs[static_cast<size_t>(id)] : WaterFog{};
        }

        const BiomeColorSet& At(int id) const {
            return id >= 0 && static_cast<size_t>(id) < biomes.size() ? biomes[static_cast<size_t>(id)] : fallback;
        }

        const BiomeClimate& ClimateAt(int id) const {
            return id >= 0 && static_cast<size_t>(id) < climates.size() ? climates[static_cast<size_t>(id)] : fallbackClimate;
        }
    };

    // Replaces the registry. Safe from any thread.
    static void Set(const std::vector<BiomeInfo>& biomes);

    // Back to "every biome is plains" (a new connection).
    static void Clear();

    // The current colors; never null.
    static std::shared_ptr<const Snapshot> Get();

    // Bumps whenever Set()/Clear() changes the colors, so a mesh built before it knows it is out of date.
    static uint32_t Generation();
};

} // namespace Volcano

#endif
