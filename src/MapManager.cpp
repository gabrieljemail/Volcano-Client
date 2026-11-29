#include "MapManager.hpp"

#include <algorithm>

namespace Volcano {

namespace {

// Vanilla's MapColor table: the base colour of each id 0-61 (0 is "no colour"), as 0xRRGGBB.
constexpr uint32_t BASE_COLORS[62] = {
    0,        8368696,  16247203, 13092807, 16711680, 10526975, 10987431, 31744,
    16777215, 10791096, 9923917,  7368816,  4210943,  9402184,  16776437, 14188339,
    11685080, 6724056,  15066419, 8375321,  15892389, 5000268,  10066329, 5013401,
    8339378,  3361970,  6704179,  6717235,  10040115, 1644825,  16445005, 6085589,
    4882687,  55610,    8476209,  7340544,  13742497, 10441252, 9787244,  7367818,
    12223780, 6780213,  10505550, 3746083,  8874850,  5725276,  8014168,  4996700,
    4993571,  5001770,  9321518,  2430480,  12398641, 9715553,  6035741,  1474182,
    3837580,  5647422,  1356933,  6579300,  14200723, 8365974,
};

// A colour byte is base id * 4 + brightness; the brightness picks one of these multipliers (out of 255).
constexpr int SHADE[4] = { 180, 220, 255, 135 };

void ColorToRgba(uint8_t colorByte, uint8_t* out)
{
    int base = colorByte >> 2;
    if (base == 0 || base >= 62)
    {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    uint32_t rgb = BASE_COLORS[base];
    int shade = SHADE[colorByte & 3];
    out[0] = static_cast<uint8_t>(((rgb >> 16) & 0xFF) * shade / 255);
    out[1] = static_cast<uint8_t>(((rgb >> 8) & 0xFF) * shade / 255);
    out[2] = static_cast<uint8_t>((rgb & 0xFF) * shade / 255);
    out[3] = 255;
}

} // namespace

void MapManager::OnMapData(int32_t mapId, int8_t scale, bool locked, int columns, int rows, int x, int y,
    const uint8_t* colors, size_t colorCount)
{
    std::lock_guard<std::mutex> lock(mapsMutex);
    Image& image = maps[mapId];
    if (image.rgba.empty()) image.rgba.assign(static_cast<size_t>(SIZE) * SIZE * 4, 0);
    image.scale = scale;
    image.locked = locked;

    if (columns > 0 && rows > 0 && colors != nullptr)
    {
        for (int row = 0; row < rows; row++)
        {
            int py = y + row;
            if (py < 0 || py >= SIZE) continue;
            for (int column = 0; column < columns; column++)
            {
                int px = x + column;
                size_t index = static_cast<size_t>(row) * columns + column;
                if (px < 0 || px >= SIZE || index >= colorCount) continue;
                ColorToRgba(colors[index], &image.rgba[(static_cast<size_t>(py) * SIZE + px) * 4]);
            }
        }
    }
    image.version++;
}

bool MapManager::GetIfNewer(int32_t mapId, uint64_t knownVersion, Image& out) const
{
    std::lock_guard<std::mutex> lock(mapsMutex);
    auto found = maps.find(mapId);
    if (found == maps.end() || found->second.version <= knownVersion) return false;
    out = found->second;
    return true;
}

bool MapManager::Has(int32_t mapId) const
{
    std::lock_guard<std::mutex> lock(mapsMutex);
    return maps.contains(mapId);
}

void MapManager::Clear()
{
    std::lock_guard<std::mutex> lock(mapsMutex);
    maps.clear();
}

} // namespace Volcano
