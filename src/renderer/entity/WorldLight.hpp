#pragma once
#ifndef VOLCANO_WORLD_LIGHT_H
#define VOLCANO_WORLD_LIGHT_H

#include <algorithm>
#include <glm/glm.hpp>
#include "../engine/SceneView.hpp"

namespace Volcano {

// The terrain shaders' light curve on the CPU, for things drawn without a light input of their own.
class WorldLight {
public:
    // How bright a surface is (0 to 1) at these light levels (0 to 15).
    static float Brightness(const Engine::SceneView& scene, int sky, float block)
    {
        if (!scene.lightingEnabled) return 1.0f;
        auto curve = [&](float light)
        {
            const float level = light / 15.0f;
            return level / (1.0f + scene.lightFalloff * (1.0f - level));
        };
        const float skyBrightness = glm::mix(0.05f, 1.0f, curve(static_cast<float>(sky)) * scene.dayBrightness);
        const float blockBrightness = glm::mix(0.05f, 1.0f, curve(block));
        const float level = scene.EffectLight(std::max(std::min(skyBrightness, 0.85f), blockBrightness));
        const float dark = 1.0f - level;
        return glm::mix(level, 1.0f - dark * dark * dark * dark, scene.brightnessFactor);
    }
};

} // namespace Volcano

#endif
