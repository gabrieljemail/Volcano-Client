#include "BiomeTintGrid.hpp"
#include <algorithm>

namespace Volcano {

BiomeTintGrid::BiomeTintGrid(const BiomeRegistry::Snapshot& biomes, int radius, int sectionY, const BiomeAt& biomeAt)
{
    radius = std::clamp(radius, 0, 7);
    const int span = 16 + 2 * radius;

    for (int layer = 0; layer < LAYERS; layer++) {
        const int y = sectionY * 16 + layer * 4;

        // The biome ids of this layer, padded by the blend radius on every side.
        std::vector<int> ids(static_cast<size_t>(span) * static_cast<size_t>(span));
        for (int dz = 0; dz < span; dz++) {
            for (int dx = 0; dx < span; dx++) {
                ids[static_cast<size_t>(dz) * static_cast<size_t>(span) + static_cast<size_t>(dx)] =
                    biomeAt(dx - radius, y, dz - radius);
            }
        }

        for (int lz = 0; lz < 16; lz++) {
            for (int lx = 0; lx < 16; lx++) {
                uint32_t sumGrass[3] = {}, sumFoliage[3] = {}, sumWater[3] = {}, sumDry[3] = {};
                uint32_t count = 0;
                for (int dz = 0; dz <= 2 * radius; dz++) {
                    for (int dx = 0; dx <= 2 * radius; dx++) {
                        int id = ids[static_cast<size_t>(lz + dz) * static_cast<size_t>(span) + static_cast<size_t>(lx + dx)];
                        if (id < 0) continue;
                        const BiomeColorSet& colors = biomes.At(id);
                        for (int c = 0; c < 3; c++) {
                            int shift = 16 - 8 * c;
                            sumGrass[c] += (colors.grass >> shift) & 0xFFu;
                            sumFoliage[c] += (colors.foliage >> shift) & 0xFFu;
                            sumWater[c] += (colors.water >> shift) & 0xFFu;
                            sumDry[c] += (colors.dryFoliage >> shift) & 0xFFu;
                        }
                        count++;
                    }
                }

                auto average = [&](const uint32_t (&sum)[3]) {
                    if (count == 0) return uint32_t{ 0xFFFFFF };
                    return (((sum[0] + count / 2) / count) << 16) | (((sum[1] + count / 2) / count) << 8)
                        | ((sum[2] + count / 2) / count);
                };
                int index = Index(lx, lz, layer);
                grass[static_cast<size_t>(index)] = average(sumGrass);
                foliage[static_cast<size_t>(index)] = average(sumFoliage);
                water[static_cast<size_t>(index)] = average(sumWater);
                dry[static_cast<size_t>(index)] = average(sumDry);
            }
        }
    }
}

uint32_t BiomeTintGrid::Color(TintSource source, int lx, int ly, int lz) const
{
    lx = std::clamp(lx, 0, 15);
    lz = std::clamp(lz, 0, 15);
    size_t index = static_cast<size_t>(Index(lx, lz, (ly & 15) >> 2));
    switch (source) {
        case TintSource::Grass:
        case TintSource::GrassSide: return grass[index];
        case TintSource::Foliage: return foliage[index];
        case TintSource::Water: return water[index];
        case TintSource::DryFoliage: return dry[index];
        case TintSource::Constant:
        case TintSource::None: break;
    }
    return 0xFFFFFF;
}

} // namespace Volcano
