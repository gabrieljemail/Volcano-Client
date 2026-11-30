#include "WeatherEffects.hpp"
#include <algorithm>
#include <cmath>
#include <variant>
#include "WeatherScene.hpp"
#include "WeatherState.hpp"
#include "../../audio/SoundCategory.hpp"
#include "../particle/ParticleSystem.hpp"
#include "../terrain/models/World.hpp"
#include "../../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "../../Application.hpp"
#endif
#include "../../audio/SoundRegistry.hpp"

namespace Volcano {

namespace {

constexpr float TICK_SECONDS = 0.05f;
constexpr int PATTER_RADIUS = 10;     // Columns around the camera that a drop can land in.
constexpr int MAX_DROPS_PER_TICK = 50;

// Vanilla's volume and pitch for the two patters and the two bolt sounds.
constexpr float RAIN_VOLUME = 0.2f, RAIN_PITCH = 1.0f;
constexpr float RAIN_ABOVE_VOLUME = 0.1f, RAIN_ABOVE_PITCH = 0.5f;
constexpr float THUNDER_VOLUME = 1.0f;
constexpr float IMPACT_VOLUME = 1.0f;
constexpr float SOUND_BLOCKS_PER_SECOND = 40.0f; // Thunder travels this fast, so a far bolt is heard late.

} // namespace

void WeatherEffects::Update(const Engine::SceneView& scene, float deltaTime)
{
    if (state == nullptr || state->weather == nullptr) return;

    // Thunder for each bolt that just struck, late by its distance (the bolt's flash is in WeatherState).
    for (const glm::vec3& bolt : state->weather->Strikes())
    {
        float distance = glm::distance(bolt, scene.cameraPosition);
        std::uniform_real_distribution<float> unit(0.0f, 1.0f);
        pending.push_back({ distance / SOUND_BLOCKS_PER_SECOND, "thunder", THUNDER_VOLUME, 0.8f + unit(rng) * 0.2f });
        pending.push_back({ distance / SOUND_BLOCKS_PER_SECOND, "lightning_impact", IMPACT_VOLUME, 0.5f + unit(rng) * 0.2f });
    }
    for (PendingSound& sound : pending) sound.delay -= deltaTime;
    for (const PendingSound& sound : pending)
    {
        if (sound.delay <= 0.0f) Play(sound.base, sound.volume, sound.pitch);
    }
    pending.erase(std::remove_if(pending.begin(), pending.end(), [](const PendingSound& sound) { return sound.delay <= 0.0f; }),
        pending.end());

    if (scene.menuBackground) return;
    accumulator = std::min(accumulator + deltaTime, 0.25f);
    while (accumulator >= TICK_SECONDS)
    {
        accumulator -= TICK_SECONDS;
        Tick(scene);
    }
}

// Vanilla's tickRainSounds: a handful of random columns near the camera per tick, each a chance to land a drop.
void WeatherEffects::Tick(const Engine::SceneView& scene)
{
    if (scene.rainLevel <= 0.0f || state->world == nullptr) return;

    const World* world = state->world;
    const int cameraX = static_cast<int>(std::floor(scene.cameraPosition.x));
    const int cameraY = static_cast<int>(std::floor(scene.cameraPosition.y));
    const int cameraZ = static_cast<int>(std::floor(scene.cameraPosition.z));
    std::uniform_int_distribution<int> offset(-PATTER_RADIUS, PATTER_RADIUS);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);

    int drops = std::min(static_cast<int>(100.0f * scene.rainLevel * scene.rainLevel), MAX_DROPS_PER_TICK);
    bool landed = false;
    int landedY = 0;
    for (int i = 0; i < drops; i++)
    {
        int x = cameraX + offset(rng), z = cameraZ + offset(rng);
        int highest = WeatherScene::HighestBlockY(world, x, z);
        int top = highest + 1;
        if (highest < WORLD_MIN_Y || top > cameraY + 10 || top < cameraY - 10) continue;
        if (WeatherScene::PrecipitationAt(world, x, top, z) != WeatherScene::Precipitation::Rain) continue;

        landed = true;
        landedY = top;
        if (state->particles != nullptr)
        {
            ParticleSpawn splash;
            splash.type = state->particles->TypeId("rain");
            splash.position = glm::dvec3(x + unit(rng), top + 0.05, z + unit(rng));
            if (splash.type >= 0) state->particles->Spawn(splash);
        }
    }

    if (landed && static_cast<int>(rng() % 3u) < rainSoundTime++)
    {
        rainSoundTime = 0;
        // Heard from under cover when something sits over the camera's own column and the drop landed above it.
        bool covered = landedY > cameraY + 1
            && WeatherScene::HighestBlockY(world, cameraX, cameraZ) + 1 > cameraY;
        if (covered) Play("rain", RAIN_ABOVE_VOLUME, RAIN_ABOVE_PITCH);
        else Play("rain", RAIN_VOLUME, RAIN_PITCH);
    }
}

// The stem is the file's name without its number: rain -> rain1..rain4, thunder -> thunder1..thunder3.
void WeatherEffects::Play(const std::string& stem, float volume, float pitch)
{
    if (state->soundRegistry == nullptr || state->audioManager == nullptr) return;

    std::vector<std::string> variants;
    for (int i = 1; i <= 8; i++)
    {
        std::string name = state->soundRegistry->FindByStem("minecraft:", stem + std::to_string(i));
        if (!name.empty()) variants.push_back(std::move(name));
    }
    if (variants.empty()) return;

    float scaled = volume
        * SoundCategories::Volume(state->config, SoundCategory::Weather);
    const std::string& sound = variants[rng() % variants.size()];
    state->soundRegistry->Play(state->audioManager, sound, scaled, pitch);
}

} // namespace Volcano
