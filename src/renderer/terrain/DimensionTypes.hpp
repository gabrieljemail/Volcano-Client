#pragma once
#ifndef VOLCANO_DIMENSION_TYPES_H
#define VOLCANO_DIMENSION_TYPES_H

#include <cstdint>
#include <optional>
#include <string>

namespace Volcano {

// How tall a dimension is, from its dimension type (minecraft:dimension_type): the world Y of its lowest block
// and its height in blocks. The chunk packets carry one section of 16 blocks per 16 of height and nothing else
// that says how many, so the parser has to know this to stay aligned with the data.
struct DimensionExtent {
    int minY = -64;   // Multiple of 16. Vanilla's overworld.
    int height = 384; // Multiple of 16.

    int SectionCount() const { return height / 16; }
};

// The server's dimension type registry (sent during configuration) and which of its entries the player's
// dimension uses (the dimension type id in Login Play and Respawn). Written and read on the network thread, but
// locked anyway so a mod or tool may ask too.
class DimensionTypes {
public:
    // Start of a dimension_type registry: forget the previous connection's.
    static void Begin();

    // One registry entry, in the order sent (that order is the id Login Play and Respawn refer to). `data` is
    // the entry's min_y and height; empty for a vanilla entry the server left out because we said we know the
    // vanilla pack, in which case vanilla's own values are used.
    static void Add(const std::string& name, std::optional<DimensionExtent> data);

    // The player's dimension type id (Login Play, Respawn). An id the registry does not have keeps the previous
    // dimension and logs why.
    static void Select(int32_t typeId);

    // The extent the next chunk packet is read with.
    static DimensionExtent Current();

    // Vanilla's values for its own dimension types; the overworld's for a name it does not know.
    static DimensionExtent VanillaExtent(const std::string& name);

    // True when an extent is usable: multiples of 16, and a height the protocol allows (16..4064).
    static bool Valid(const DimensionExtent& extent);
};

} // namespace Volcano

#endif
