#include "WeatherScene.hpp"
#include <algorithm>
#include <cmath>
#include <string>
#include <variant>
#include <stb_image.h>
#include "../BiomeRegistry.hpp"
#include "../terrain/models/BlockRegistry.hpp"
#include "../terrain/models/World.hpp"
#include "../../Config.hpp"
#include "../../Logger.hpp"
#include "../../resources/ImageLoad.hpp"

namespace Volcano {

namespace {

constexpr const char* RAIN_TEXTURE = "assets/minecraft/textures/environment/rain.png";
constexpr const char* SNOW_TEXTURE = "assets/minecraft/textures/environment/snow.png";

constexpr uint32_t DEFAULT_RADIUS = 10;
constexpr float REFRESH_SECONDS = 0.25f;

// Vanilla's coldEnoughToSnow: below this temperature, with the temperature falling 0.05 per 40 blocks above 80.
constexpr float SNOW_TEMPERATURE = 0.15f;

// Deterministic per-column randomness (vanilla seeds one from the column too), so a column keeps its own speed and sway.
uint32_t Hash(int x, int z, uint32_t salt)
{
    uint32_t h = static_cast<uint32_t>(x) * 0x9E3779B1u ^ static_cast<uint32_t>(z) * 0x85EBCA77u ^ salt * 0xC2B2AE3Du;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    h *= 0x297A2D39u;
    h ^= h >> 15;
    return h;
}

float Unit(int x, int z, uint32_t salt) { return static_cast<float>(Hash(x, z, salt) & 0xFFFFFFu) / 16777216.0f; }

// Roughly a standard normal: the sum of four uniforms.
float Gauss(int x, int z, uint32_t salt)
{
    return (Unit(x, z, salt) + Unit(x, z, salt + 1) + Unit(x, z, salt + 2) + Unit(x, z, salt + 3) - 2.0f) * 1.7f;
}

bool BlocksWeather(const Block& block)
{
    if (block.hasCollision()) return true;
    if (block.nonCubeVisualId == 0) return false;
    return BlockRegistry::GetNonCubeVisual(block.nonCubeVisualId).shape == BlockRegistry::NonCubeShape::Liquid;
}

// Nearest-neighbour copy of a w x h image into a dstW x dstH layer.
void Resample(const stbi_uc* source, int w, int h, uint8_t* dest, uint32_t dstW, uint32_t dstH)
{
    for (uint32_t y = 0; y < dstH; y++)
    {
        uint32_t sy = std::min<uint32_t>(static_cast<uint32_t>(h) - 1, y * static_cast<uint32_t>(h) / dstH);
        for (uint32_t x = 0; x < dstW; x++)
        {
            uint32_t sx = std::min<uint32_t>(static_cast<uint32_t>(w) - 1, x * static_cast<uint32_t>(w) / dstW);
            std::copy_n(source + (static_cast<size_t>(sy) * static_cast<size_t>(w) + sx) * 4, 4,
                dest + (static_cast<size_t>(y) * dstW + x) * 4);
        }
    }
}

} // namespace

int WeatherScene::HighestBlockY(const World* world, int x, int z)
{
    return world->HighestBlockY(x, z, BlocksWeather);
}

WeatherScene::Precipitation WeatherScene::PrecipitationAt(const World* world, int x, int top, int z)
{
    const BiomeClimate& climate = BiomeRegistry::Get()->ClimateAt(world->GetBiome(x, top, z));
    if (!climate.hasPrecipitation) return Precipitation::None;

    float temperature = climate.temperature;
    if (top > 80) temperature -= static_cast<float>(top - 80) * 0.05f / 40.0f;
    return temperature < SNOW_TEMPERATURE ? Precipitation::Snow : Precipitation::Rain;
}

bool WeatherScene::LoadTextures()
{
    pixels.clear();
    int rainW = 0, rainH = 0, snowW = 0, snowH = 0;
    stbi_uc* rain = LoadImageRGBA(RAIN_TEXTURE, rainW, rainH);
    stbi_uc* snow = LoadImageRGBA(SNOW_TEXTURE, snowW, snowH);
    if (rain == nullptr && snow == nullptr)
    {
        Log::Error("[ERROR] Weather: neither rain.png nor snow.png could be read.");
        return false;
    }

    // A missing one falls back to the other, so the weather still shows.
    if (rain == nullptr) { rain = snow; rainW = snowW; rainH = snowH; snow = nullptr; }
    width = static_cast<uint32_t>(std::max(rainW, snow != nullptr ? snowW : 0));
    height = static_cast<uint32_t>(std::max(rainH, snow != nullptr ? snowH : 0));

    const size_t layerBytes = static_cast<size_t>(width) * height * 4;
    pixels.resize(layerBytes * LAYER_COUNT);
    Resample(rain, rainW, rainH, pixels.data(), width, height);
    Resample(snow != nullptr ? snow : rain, snow != nullptr ? snowW : rainW, snow != nullptr ? snowH : rainH,
        pixels.data() + layerBytes, width, height);

    if (snow != nullptr) stbi_image_free(snow);
    if (rain != nullptr) stbi_image_free(rain);
    return true;
}

void WeatherScene::RefreshColumns(const World* world, int centerX, int centerZ, int radius, float time)
{
    cachedX = centerX;
    cachedZ = centerZ;
    cachedRadius = radius;
    cachedAt = time;

    const int side = 2 * radius + 1;
    for (int dz = -radius; dz <= radius; dz++)
    {
        for (int dx = -radius; dx <= radius; dx++)
        {
            Column& column = columns[static_cast<size_t>((dz + radius) * side + (dx + radius))];
            column = Column{};

            int x = centerX + dx, z = centerZ + dz;
            int highest = HighestBlockY(world, x, z);
            if (highest < WORLD_MIN_Y) continue; // Not loaded, or empty all the way down.

            column.top = highest + 1;
            column.kind = PrecipitationAt(world, x, column.top, z);
        }
    }
}

uint32_t WeatherScene::Build(const Engine::SceneView& scene, Config* config, const World* world, Vertex* out)
{
    if (!Loaded() || world == nullptr || scene.menuBackground || scene.rainLevel <= 0.0f) return 0;

    int radius = static_cast<int>(std::clamp<uint32_t>(
        std::get<uint32_t>(config->Get("Graphics.WeatherRadius", DEFAULT_RADIUS)), 3u, static_cast<uint32_t>(MAX_RADIUS)));
    const glm::vec3 camera = scene.cameraPosition;
    const int centerX = static_cast<int>(std::floor(camera.x));
    const int centerZ = static_cast<int>(std::floor(camera.z));
    const int cameraY = static_cast<int>(std::floor(camera.y));

    if (radius != cachedRadius || centerX != cachedX || centerZ != cachedZ || scene.time - cachedAt > REFRESH_SECONDS
        || scene.time < cachedAt)
    {
        RefreshColumns(world, centerX, centerZ, radius, scene.time);
    }

    const float ticks = scene.time * 20.0f;
    const float rainTicks = std::fmod(ticks, 131072.0f);
    const float snowTicks = std::fmod(ticks, 512.0f);
    const float skyScale = glm::mix(0.35f, 1.0f, scene.dayBrightness);

    uint32_t count = 0;
    const int side = 2 * radius + 1;
    for (int dz = -radius; dz <= radius; dz++)
    {
        for (int dx = -radius; dx <= radius; dx++)
        {
            const Column& column = columns[static_cast<size_t>((dz + radius) * side + (dx + radius))];
            if (column.kind == Precipitation::None) continue;

            int x = centerX + dx, z = centerZ + dz;
            int minY = std::max(cameraY - radius, column.top);
            int maxY = std::max(cameraY + radius, column.top);
            if (minY == maxY) continue;

            // Light where the drops are seen from: the camera's height, or the ground if that is higher.
            LightSample sample = world->GetLightSample(x, std::max(cameraY, column.top), z);
            float light = std::max(static_cast<float>(sample.block) / 15.0f * 0.9f,
                static_cast<float>(sample.sky) / 15.0f * skyScale);
            light = std::max(light, 0.18f);

            // The column's centre relative to the camera, and the quad's edge across the line of sight.
            float centerDx = static_cast<float>(x) + 0.5f - camera.x;
            float centerDz = static_cast<float>(z) + 0.5f - camera.z;
            float distance = std::sqrt(centerDx * centerDx + centerDz * centerDz);
            float edgeX = 1.0f, edgeZ = 0.0f;
            if (distance > 1e-3f)
            {
                edgeX = -centerDz / distance;
                edgeZ = centerDx / distance;
            }
            float ratio = distance / static_cast<float>(radius);
            float fade = 1.0f - ratio * ratio;

            float alpha, u0 = 0.0f, u1 = 1.0f, vShift, layer;
            if (column.kind == Precipitation::Rain)
            {
                float offset = static_cast<float>(Hash(x, z, 1) & 255u);
                vShift = -(rainTicks + offset) / 32.0f * (3.0f + Unit(x, z, 2));
                alpha = (fade * 0.5f + 0.5f) * scene.rainLevel;
                layer = 0.0f;
            }
            else
            {
                float swayU = Unit(x, z, 3) + snowTicks * 0.01f * Gauss(x, z, 4);
                float swayV = Unit(x, z, 8) + snowTicks * Gauss(x, z, 9) * 0.001f;
                u0 += swayU;
                u1 += swayU;
                vShift = -snowTicks / 512.0f + swayV;
                alpha = (fade * 0.3f + 0.5f) * scene.rainLevel;
                layer = 1.0f;
            }
            alpha *= 1.0f - scene.FogAt(glm::vec3(centerDx, 0.0f, centerDz));

            float xa = centerDx - edgeX * 0.5f, za = centerDz - edgeZ * 0.5f;
            float xb = centerDx + edgeX * 0.5f, zb = centerDz + edgeZ * 0.5f;
            float yTop = static_cast<float>(maxY) - camera.y, yBottom = static_cast<float>(minY) - camera.y;
            float vTop = static_cast<float>(minY) * 0.25f + vShift;
            float vBottom = static_cast<float>(maxY) * 0.25f + vShift;

            const Vertex topA{ xa, yTop, za, u0, vTop, light, alpha, layer };
            const Vertex topB{ xb, yTop, zb, u1, vTop, light, alpha, layer };
            const Vertex bottomB{ xb, yBottom, zb, u1, vBottom, light, alpha, layer };
            const Vertex bottomA{ xa, yBottom, za, u0, vBottom, light, alpha, layer };
            out[count++] = topA;
            out[count++] = topB;
            out[count++] = bottomB;
            out[count++] = topA;
            out[count++] = bottomB;
            out[count++] = bottomA;
        }
    }
    return count;
}

} // namespace Volcano
