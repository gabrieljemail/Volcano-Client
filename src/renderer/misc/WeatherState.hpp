#pragma once
#ifndef VOLCANO_WEATHER_STATE_H
#define VOLCANO_WEATHER_STATE_H

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>
#include <glm/glm.hpp>

namespace Volcano {

// How wet the sky is: the rain and thunder levels (0-1) the server reports through Game Event, and the lightning
// flash. OnGameEvent and TriggerLightning run on the network thread; Update and the getters on the render thread.
// Rain moves toward raining/not raining at vanilla's 0.2 per second between the level packets that set it outright.
class WeatherState {
public:
    // Game Event reasons that carry weather. False for any other reason.
    bool OnGameEvent(uint8_t reason, float value)
    {
        switch (reason)
        {
        case 2: // Begin raining: starts from clear sky. (1 is End raining and 2 Begin raining in the protocol.)
            rainGoal.store(1.0f, std::memory_order_relaxed);
            rainSet.store(0.0f, std::memory_order_relaxed);
            return true;
        case 1: // End raining: starts from full rain.
            rainGoal.store(0.0f, std::memory_order_relaxed);
            rainSet.store(1.0f, std::memory_order_relaxed);
            return true;
        case 7: // Rain level change.
            rainSet.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
            return true;
        case 8: // Thunder level change.
            thunderTarget.store(std::clamp(value, 0.0f, 1.0f), std::memory_order_relaxed);
            return true;
        default:
            return false;
        }
    }

    // A lightning bolt struck at `position`: the sky flashes and the thunder follows (see WeatherEffects).
    void TriggerLightning(const glm::vec3& position)
    {
        std::lock_guard<std::mutex> lock(boltMutex);
        pendingBolts.push_back(position);
    }

    // A new world or dimension starts dry.
    void Reset()
    {
        rainGoal.store(0.0f, std::memory_order_relaxed);
        rainSet.store(0.0f, std::memory_order_relaxed);
        thunderTarget.store(0.0f, std::memory_order_relaxed);
    }

    void Update(float deltaTime)
    {
        float set = rainSet.exchange(-1.0f, std::memory_order_relaxed);
        if (set >= 0.0f) rain = set;
        float goal = rainGoal.load(std::memory_order_relaxed);
        float step = RAIN_RATE * deltaTime;
        rain = rain < goal ? std::min(rain + step, goal) : std::max(rain - step, goal);

        // Thunder arrives in steps of its own; ease into them.
        float thunderGoal = thunderTarget.load(std::memory_order_relaxed);
        thunder += (thunderGoal - thunder) * std::min(1.0f, THUNDER_EASE * deltaTime);

        {
            std::lock_guard<std::mutex> lock(boltMutex);
            struck.swap(pendingBolts);
            pendingBolts.clear();
        }
        if (!struck.empty()) flash = 1.0f;
        flash = std::max(0.0f, flash - deltaTime / FLASH_SECONDS);
    }

    // The bolts that arrived since the previous Update().
    const std::vector<glm::vec3>& Strikes() const { return struck; }

    float Rain() const { return rain; }
    float Thunder() const { return thunder; }
    float Flash() const { return flash; }

private:
    static constexpr float RAIN_RATE = 0.2f;
    static constexpr float THUNDER_EASE = 4.0f;
    static constexpr float FLASH_SECONDS = 0.25f;

    // Written by the network thread. rainSet is -1 when nothing is waiting.
    std::atomic<float> rainGoal{0.0f};
    std::atomic<float> rainSet{-1.0f};
    std::atomic<float> thunderTarget{0.0f};
    std::mutex boltMutex; // Guards pendingBolts: written by the network thread, taken by Update().
    std::vector<glm::vec3> pendingBolts;

    // Render thread only.
    std::vector<glm::vec3> struck;
    float rain = 0.0f;
    float thunder = 0.0f;
    float flash = 0.0f;
};

} // namespace Volcano

#endif
