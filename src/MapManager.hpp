#pragma once
#ifndef VOLCANO_MAP_MANAGER_H
#define VOLCANO_MAP_MANAGER_H

#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace Volcano {

// The maps the server has sent (Map Item Data): one 128x128 picture per map id, as RGBA, kept up to date as colour
// patches arrive. Filled maps and item frames name a map by id (ItemStack::mapId, Entity::mapId); the renderers read
// the picture from here.
//
// Threads: the network thread writes (OnMapData), the render thread reads (Get). Every method locks mapsMutex.
class MapManager {
public:
    static constexpr int SIZE = 128;

    struct Image
    {
        std::vector<uint8_t> rgba; // SIZE * SIZE * 4, row 0 at the top; transparent where the map has no colour.
        uint64_t version = 0;      // Counts the updates, so a renderer only uploads what changed.
        int8_t scale = 0;
        bool locked = false;
    };

    // One Map Item Data packet's colour patch: `columns` x `rows` map colour bytes at (x, y), or none when columns is 0.
    void OnMapData(int32_t mapId, int8_t scale, bool locked, int columns, int rows, int x, int y,
        const uint8_t* colors, size_t colorCount);

    // Copies a map's picture if it is newer than `knownVersion`. Returns false when there is no such map or nothing new.
    bool GetIfNewer(int32_t mapId, uint64_t knownVersion, Image& out) const;

    // Whether the server has sent this map yet.
    bool Has(int32_t mapId) const;

    // Forgets every map (a new server).
    void Clear();

private:
    std::unordered_map<int32_t, Image> maps;
    mutable std::mutex mapsMutex;
};

} // namespace Volcano

#endif
