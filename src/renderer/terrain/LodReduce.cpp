#include "renderer/terrain/LodReduce.hpp"

#include <cstddef>

namespace Volcano {

bool LodReduce::ReduceGroup(const std::array<bool, 8>& solidBlocks)
{
    int solid = 0;
    for (bool block : solidBlocks) solid += block ? 1 : 0;
    return solid >= SOLID_THRESHOLD;
}

std::size_t LodReduce::CellIndex(int x, int y, int z)
{
    return static_cast<std::size_t>((y * CELL_SIZE + z) * CELL_SIZE + x);
}

void LodReduce::ReduceSection(const std::array<bool, SECTION_BLOCKS>& solid,
    std::array<bool, CELLS>& cells)
{
    for (int y = 0; y < CELL_SIZE; y++)
    {
        for (int z = 0; z < CELL_SIZE; z++)
        {
            for (int x = 0; x < CELL_SIZE; x++)
            {
                std::array<bool, 8> group{};
                std::size_t n = 0;
                for (int dy = 0; dy < 2; dy++)
                {
                    for (int dz = 0; dz < 2; dz++)
                    {
                        for (int dx = 0; dx < 2; dx++)
                        {
                            int bx = x * 2 + dx;
                            int by = y * 2 + dy;
                            int bz = z * 2 + dz;
                            std::size_t index = static_cast<std::size_t>(
                                (by * SECTION_SIZE + bz) * SECTION_SIZE + bx);
                            group[n++] = solid[index];
                        }
                    }
                }
                cells[CellIndex(x, y, z)] = ReduceGroup(group);
            }
        }
    }
}

}
