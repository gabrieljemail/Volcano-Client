// Checks that chunk packets parse to the last byte for dimensions of different heights (src/renderer/terrain/
// DimensionTypes.hpp), and that light lands at the right world Y. A fixed 24-section parser mis-reads the nether.
// Standalone: compiles the parser itself and stubs the block registry and logger (tests/ChunkParserStubs.cpp).
//   clang++ -std=c++20 -Isrc -Isrc/renderer/terrain -Ithird_party tests/ChunkParserDimensionTests.cpp
//     tests/ChunkParserStubs.cpp src/renderer/terrain/ChunkParser.cpp src/renderer/terrain/DimensionTypes.cpp
//     src/network/NBT.cpp -o ChunkParserDimensionTests && ./ChunkParserDimensionTests
#include <cstdio>
#include <string>
#include <vector>

#include "renderer/terrain/ChunkParser.hpp"
#include "renderer/terrain/DimensionTypes.hpp"

using namespace Volcano;

static int failures = 0;
#define CHECK(condition)                                                                \
    do {                                                                                \
        if (!(condition)) {                                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                  \
            failures++;                                                                 \
        }                                                                               \
    } while (0)

static void Byte(PacketWriter& w, int value)
{
    uint8_t b = static_cast<uint8_t>(value);
    w.WriteBytes(&b, 1);
}

// A chunk packet for `sections` sections whose sky light is 5 in packet section `litSection` only.
static std::vector<uint8_t> MakePacket(int sections, int litSection)
{
    PacketWriter w;
    w.WriteInt(3);           // chunk x
    w.WriteInt(-2);          // chunk z
    w.WriteVarInt(0);        // heightmaps
    w.WriteVarInt(0);        // size
    for (int i = 0; i < sections; i++) {
        w.WriteShort(0);     // block count
        w.WriteShort(0);     // fluid count
        Byte(w, 0);      // single-valued block states
        w.WriteVarInt(0);
        Byte(w, 0);      // single-valued biomes
        w.WriteVarInt(0);
    }
    w.WriteVarInt(0);        // block entities

    auto bitset = [&](int bit) {
        if (bit < 0) { w.WriteVarInt(0); return; }
        w.WriteVarInt(1);
        w.WriteLong(1LL << bit);
    };
    bitset(litSection + 1);  // sky mask (bit 0 is the boundary section below)
    bitset(-1);              // block mask
    bitset(-1);              // empty sky mask
    bitset(-1);              // empty block mask

    w.WriteVarInt(1);        // sky arrays
    w.WriteVarInt(2048);
    for (int i = 0; i < 2048; i++) Byte(w, 0x55);
    w.WriteVarInt(0);        // block arrays
    return w.Data();
}

static void Check(const char* what, DimensionExtent extent, int litSection)
{
    DimensionTypes::Begin();
    DimensionTypes::Add("test:dim", extent);
    DimensionTypes::Select(0);

    std::vector<uint8_t> bytes = MakePacket(extent.SectionCount(), litSection);
    PacketReader reader(bytes.data(), bytes.size());
    std::unique_ptr<Chunk> chunk;
    bool threw = false;
    try {
        chunk = ChunkParser::ParseChunkDataPacket(reader);
    } catch (const std::exception& e) {
        std::printf("%s: threw %s\n", what, e.what());
        threw = true;
    }
    CHECK(!threw);
    if (threw) return;
    std::printf("%s: %zu bytes left\n", what, reader.Remaining());
    CHECK(reader.Remaining() == 0);

    int worldY = extent.minY + litSection * 16 + 5;
    int localY = worldY - WORLD_MIN_Y;
    bool insideWindow = localY >= 0 && localY < CHUNK_SIZE_Y;
    if (insideWindow) {
        CHECK(chunk->getSkyLight(4, localY, 4) == 5);
        CHECK(chunk->getSkyLight(4, localY + 16 < CHUNK_SIZE_Y ? localY + 16 : localY - 16, 4) != 5);
    }
}

int main()
{
    Check("overworld 24 sections", { -64, 384 }, 22);
    Check("nether-like 16 sections from y 0", { 0, 256 }, 5);
    Check("short 8 sections from y 0", { 0, 128 }, 3);
    Check("tall 32 sections (taller than the chunk window)", { -64, 512 }, 20);
    Check("shifted 24 sections from y -128", { -128, 384 }, 10);

    // An id the registry lacks keeps the previous dimension.
    DimensionTypes::Select(99);
    CHECK(DimensionTypes::Current().minY == -128);

    // Vanilla entries sent without data use vanilla's values.
    DimensionTypes::Begin();
    DimensionTypes::Add("minecraft:overworld", std::nullopt);
    DimensionTypes::Add("minecraft:the_nether", std::nullopt);
    DimensionTypes::Select(1);
    CHECK(DimensionTypes::Current().minY == 0 && DimensionTypes::Current().height == 256);

    std::printf(failures == 0 ? "All dimension checks passed\n" : "%d check(s) failed\n", failures);
    return failures == 0 ? 0 : 1;
}
