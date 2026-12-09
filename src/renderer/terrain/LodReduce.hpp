#pragma once
#ifndef LODREDUCE_H
#define LODREDUCE_H

#include <array>
#include <cstddef>
#include <cstdint>

namespace Volcano {

// Reduces a 16x16x16 section of solid flags to 8x8x8 LOD cells, each covering
// a 2x2x2 group of blocks. Cell (x, y, z) covers blocks (2x..2x+1, 2y..2y+1,
// 2z..2z+1). Flags use the same layout as the section: index (y * 16 + z) * 16 + x.
class LodReduce {
public:
    static constexpr int SECTION_SIZE = 16;
    static constexpr int CELL_SIZE = 8;
    static constexpr int SECTION_BLOCKS = SECTION_SIZE * SECTION_SIZE * SECTION_SIZE;
    static constexpr int CELLS = CELL_SIZE * CELL_SIZE * CELL_SIZE;

    // A cell is solid when at least this many of its eight blocks are solid.
    // One solid block is a bump, so it is dropped and flat ground stays flat.
    static constexpr int SOLID_THRESHOLD = 2;

    static bool ReduceGroup(const std::array<bool, 8>& solidBlocks);
    static void ReduceSection(const std::array<bool, SECTION_BLOCKS>& solid,
        std::array<bool, CELLS>& cells);
    static std::size_t CellIndex(int x, int y, int z);
};

}

#endif
