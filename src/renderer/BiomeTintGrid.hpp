#pragma once
#ifndef VOLCANO_BIOME_TINT_GRID_H
#define VOLCANO_BIOME_TINT_GRID_H

#include <array>
#include <cstdint>
#include <functional>
#include <vector>
#include "BiomeColors.hpp"
#include "BiomeRegistry.hpp"

namespace Volcano {

// The biome colors of one 16x16x16 chunk section, blended the way vanilla does: every block's color is the average
// of the biome colors in a square of (2 * radius + 1) blocks around it, at its own height. Biomes are stored per
// 4x4x4 cell, so the grid holds four height layers. The mesher builds it only for a section that has a tinted
// face, and bakes the colors it reads into the vertices.
class BiomeTintGrid {
public:
    // Biome id at chunk-local x/z (which can lie up to `radius` blocks outside 0..15, in a neighbouring chunk) and
    // y. A negative id means "not loaded" and is left out of the average.
    using BiomeAt = std::function<int(int lx, int ly, int lz)>;

    BiomeTintGrid(const BiomeRegistry::Snapshot& biomes, int radius, int sectionY, const BiomeAt& biomeAt);

    // 0xRRGGBB for a block of the section: lx and lz 0..15, ly the chunk-local Y.
    uint32_t Color(TintSource source, int lx, int ly, int lz) const;

private:
    static constexpr int LAYERS = 4;
    static constexpr int CELLS = 16 * 16 * LAYERS;
    std::array<uint32_t, CELLS> grass{}, foliage{}, water{}, dry{};

    static int Index(int lx, int lz, int layer) { return (layer * 16 + lz) * 16 + lx; }
};

} // namespace Volcano

#endif
