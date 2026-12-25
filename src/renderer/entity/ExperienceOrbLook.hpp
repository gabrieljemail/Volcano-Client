// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/entities.rs, crates/horizon-client/src/game/entities/orb_draw.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_EXPERIENCE_ORB_LOOK_H
#define VOLCANO_EXPERIENCE_ORB_LOOK_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>

namespace Volcano {

// How vanilla's ExperienceOrbRenderer draws an orb: a camera-facing quad out of a 4x4 sheet of icons.
class ExperienceOrbLook {
public:
    static constexpr float SIZE = 0.3f;               // Edge length in blocks.
    static constexpr float LIFT = 0.1f;               // The quad's origin above the orb's feet.
    static constexpr float CENTRE = 0.25f * SIZE;     // The quad runs from -0.25 to 0.75 of its size along the view's up.
    static constexpr float LIGHT_PROBE_HEIGHT = 0.425f; // The orb's eye height, where its light is read.

    // ExperienceOrb.getIcon.
    static int Icon(int32_t value)
    {
        constexpr int32_t STEPS[] = { 3, 7, 17, 37, 73, 149, 307, 617, 1237, 2477 };
        int icon = 0;
        for (int32_t step : STEPS) if (value >= step) icon++;
        return icon;
    }

    // u0, v0, u1, v1 of an icon within the sheet.
    static glm::vec4 IconUv(int icon)
    {
        const float u = static_cast<float>(icon % 4) * 0.25f;
        const float v = static_cast<float>(icon / 4) * 0.25f;
        return glm::vec4(u, v, u + 0.25f, v + 0.25f);
    }

    // The green-to-yellow pulse, half see-through, in vanilla's whole 0-255 steps. `age` is in ticks.
    static glm::vec4 Color(float age)
    {
        const float phase = age / 2.0f;
        const int red = static_cast<int>((std::sin(phase) + 1.0f) * 0.5f * 255.0f);
        const int blue = static_cast<int>((std::sin(phase + 4.1887903f) + 1.0f) * 0.1f * 255.0f);
        return glm::vec4(static_cast<float>(red), 255.0f, static_cast<float>(blue), 128.0f) / 255.0f;
    }

    // An orb glows: seven levels brighter than the block it is in.
    static int BlockLight(int block) { return std::clamp(block + 7, 0, 15); }
};

} // namespace Volcano

#endif
