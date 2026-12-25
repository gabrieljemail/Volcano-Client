// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/dynamic_light.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_DYNAMIC_LIGHT_H
#define VOLCANO_DYNAMIC_LIGHT_H

#include <algorithm>
#include <array>
#include <glm/glm.hpp>

namespace Volcano {

// The light sources nearest the camera this frame, as the shaders read them. Empty while the extra is off.
// Client-only and at render time: the light engine and chunk meshes never see it.
class DynamicLightSet {
public:
    static constexpr int MAX = 16;       // Matches dynamicLights[] in the fragment shaders.
    static constexpr float REACH = 96.0f; // Sources farther than this light nothing seen well.
    static constexpr int BURNING = 15;   // An entity on fire, as a fire block.

    std::array<glm::vec4, MAX> lights{}; // xyz: camera-relative position, w: level 1-15. Nearest first.
    int count = 0;

    // Keeps the MAX nearest; among equal distances the first added wins.
    void Add(const glm::vec3& position, const glm::vec3& camera, int level)
    {
        const glm::vec3 offset = position - camera;
        const float distance = glm::dot(offset, offset);
        // Written this way round so NaN is rejected too.
        if (level <= 0 || !(distance <= REACH * REACH)) return;

        const auto begin = distances.begin();
        const int at = static_cast<int>(std::upper_bound(begin, begin + count, distance) - begin);
        if (at == MAX) return;
        for (int i = (std::min)(count, MAX - 1); i > at; i--)
        {
            distances[i] = distances[i - 1];
            lights[i] = lights[i - 1];
        }
        distances[at] = distance;
        lights[at] = glm::vec4(offset, static_cast<float>((std::min)(level, 15)));
        count = (std::min)(count + 1, MAX);
    }

    // The block light (0 to 15) at a camera-relative point, one level less per block: the shaders' DynamicLight.
    float LevelAt(const glm::vec3& cameraRelative) const
    {
        float level = 0.0f;
        for (int i = 0; i < count; i++)
        {
            level = (std::max)(level, lights[i].w - glm::distance(cameraRelative, glm::vec3(lights[i])));
        }
        return level;
    }

private:
    std::array<float, MAX> distances{}; // Squared, beside lights.
};

} // namespace Volcano

#endif
