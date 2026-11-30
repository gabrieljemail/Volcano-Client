#pragma once
#ifndef VOLCANO_WEATHER_EFFECTS_H
#define VOLCANO_WEATHER_EFFECTS_H

#include <random>
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include "../engine/SceneView.hpp"

namespace Volcano {

struct Application;

// What the weather does that isn't a quad: vanilla's rain on the ground (the patter around the player, quieter
// under cover, with a splash particle where a drop lands) and the thunder that follows a lightning bolt, late by
// the distance. Runs on the render thread, 20 ticks a second.
class WeatherEffects {
public:
    explicit WeatherEffects(Application* application) : state(application) {}

    // Once per frame, after WeatherState::Update. `scene` carries the camera and the rain level.
    void Update(const Engine::SceneView& scene, float deltaTime);

private:
    struct PendingSound {
        float delay;       // Seconds until it plays.
        std::string base;  // Sound stem, e.g. "thunder".
        float volume;
        float pitch;
    };

    void Tick(const Engine::SceneView& scene);
    void Play(const std::string& stem, float volume, float pitch);

    Application* state;
    float accumulator = 0.0f;
    int rainSoundTime = 0; // Vanilla's counter: patter gets likelier the longer it has been quiet.
    std::vector<PendingSound> pending;
    std::mt19937 rng{ std::random_device{}() };
};

} // namespace Volcano

#endif
