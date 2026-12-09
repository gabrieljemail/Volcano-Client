// Checks the LOD1 reduction (src/renderer/terrain/LodReduce.hpp): a 2x2x2 group
// is solid at SOLID_THRESHOLD blocks, one bump is dropped, and a section maps
// each cell to its own 2x2x2 group.
// Standalone:
//   clang++ -std=c++20 -Isrc tests/LodReduceTests.cpp src/renderer/terrain/LodReduce.cpp -o LodReduceTests
//     && ./LodReduceTests
#include <array>
#include <cstdio>

#include "renderer/terrain/LodReduce.hpp"

using namespace Volcano;

static int failures = 0;
#define CHECK(condition)                                                                \
    do {                                                                                \
        if (!(condition)) {                                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                  \
            failures++;                                                                 \
        }                                                                               \
    } while (0)

static void TestGroupThreshold()
{
    std::array<bool, 8> group{};
    CHECK(!LodReduce::ReduceGroup(group));

    group[0] = true;
    CHECK(!LodReduce::ReduceGroup(group)); // One bump is dropped.

    group[1] = true;
    CHECK(LodReduce::ReduceGroup(group)); // Two solid blocks make a solid cell.

    group.fill(true);
    CHECK(LodReduce::ReduceGroup(group));
}

static void TestSectionMapsGroups()
{
    std::array<bool, LodReduce::SECTION_BLOCKS> solid{};
    std::array<bool, LodReduce::CELLS> cells{};

    // Fill the 2x2x2 group behind cell (3, 5, 7) with two solid blocks.
    const int bx = 6;
    const int by = 10;
    const int bz = 14;
    solid[(by * 16 + bz) * 16 + bx] = true;
    solid[(by * 16 + bz) * 16 + bx + 1] = true;

    LodReduce::ReduceSection(solid, cells);

    CHECK(cells[LodReduce::CellIndex(3, 5, 7)]);
    CHECK(!cells[LodReduce::CellIndex(3, 5, 6)]);
    CHECK(!cells[LodReduce::CellIndex(0, 0, 0)]);

    int solidCells = 0;
    for (bool cell : cells) solidCells += cell ? 1 : 0;
    CHECK(solidCells == 1);
}

static void TestFullSectionIsFullCells()
{
    std::array<bool, LodReduce::SECTION_BLOCKS> solid{};
    solid.fill(true);
    std::array<bool, LodReduce::CELLS> cells{};
    LodReduce::ReduceSection(solid, cells);
    for (bool cell : cells) CHECK(cell);
}

int main()
{
    TestGroupThreshold();
    TestSectionMapsGroups();
    TestFullSectionIsFullCells();
    if (failures == 0) std::printf("LodReduceTests: all passed\n");
    return failures == 0 ? 0 : 1;
}
