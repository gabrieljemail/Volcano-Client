#pragma once
#ifndef VOLCANO_WEATHER_SCENE_H
#define VOLCANO_WEATHER_SCENE_H

#include <array>
#include <cstdint>
#include <vector>
#include <glm/glm.hpp>
#include "../engine/SceneView.hpp"

namespace Volcano {

class Config;
class World;

// The CPU half of rain and snow, shared by the Vulkan WeatherPass and the Direct3D 11 one: vanilla's falling
// columns (textures/environment/rain.png and snow.png) around the camera, one camera-facing quad per block column
// from the highest block up to the camera's reach, rain or snow by the biome's climate, scrolling and fading with
// distance. Each backend only owns the two-layer texture and the vertex buffer and draws what Build() writes.
// Setting: Graphics.WeatherRadius (3-10 blocks of columns, default 10).
class WeatherScene {
public:
    static constexpr int MAX_RADIUS = 10;
    static constexpr uint32_t MAX_VERTICES = 6u * (2 * MAX_RADIUS + 1) * (2 * MAX_RADIUS + 1);
    static constexpr uint32_t LAYER_COUNT = 2; // 0 rain, 1 snow.

    // Matches weather.vert's inputs: camera-relative position, texture coordinate, light, opacity, texture layer.
    struct Vertex {
        float x, y, z;
        float u, v;
        float light;
        float alpha;
        float layer;
    };

    // Matches weather.vert's Push block (push constants on Vulkan, cbuffer b0 on D3D11): the view's rotation only.
    struct Push {
        glm::mat4 viewProj;
    };

    enum class Precipitation : uint8_t { None, Rain, Snow };

    // The top of a column for weather: the highest block that stops rain (or a fluid), or WORLD_MIN_Y - 1 where the
    // chunk isn't loaded. The drops start one block above it.
    static int HighestBlockY(const World* world, int x, int z);

    // What falls on the column at (x, z) whose first open block is `top`: none in a dry biome, snow where it is cold
    // enough (colder with height, as in vanilla), rain otherwise.
    static Precipitation PrecipitationAt(const World* world, int x, int top, int z);

    // Reads rain.png and snow.png from the resource pack into one RGBA layer each, both resampled (nearest) to the
    // larger of the two sizes. False if neither is usable.
    bool LoadTextures();
    bool Loaded() const { return !pixels.empty(); }
    uint32_t TextureWidth() const { return width; }
    uint32_t TextureHeight() const { return height; }
    const std::vector<uint8_t>& Pixels() const { return pixels; } // LAYER_COUNT layers, one after another.

    // Writes this frame's quads into `out` (room for MAX_VERTICES) and returns how many; 0 when it is dry, in a
    // menu, or nothing is loaded. Not thread safe: call from the render thread.
    uint32_t Build(const Engine::SceneView& scene, Config* config, const World* world, Vertex* out);

private:
    static constexpr int MAX_COLUMNS = (2 * MAX_RADIUS + 1) * (2 * MAX_RADIUS + 1);

    // What falls on one column, and where it starts.
    struct Column {
        int top = 0;                 // The first free block above the highest solid one.
        Precipitation kind = Precipitation::None;
    };

    void RefreshColumns(const World* world, int centerX, int centerZ, int radius, float time);

    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> pixels;

    // Heights and climates change rarely, so they are re-read a few times a second, not every frame.
    std::array<Column, MAX_COLUMNS> columns{};
    int cachedX = 0, cachedZ = 0, cachedRadius = -1;
    float cachedAt = -1.0f;
};

} // namespace Volcano

#endif
