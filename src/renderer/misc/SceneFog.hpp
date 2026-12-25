// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/fog.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_SCENE_FOG_H
#define VOLCANO_SCENE_FOG_H

#include <cstdint>
#include <glm/glm.hpp>
#include "VisionEffects.hpp"

namespace Volcano {

// What the camera is inside of (vanilla's FogType).
enum class CameraMedium : uint8_t { Air, Water, Lava, PowderSnow };

// Vanilla's FogRenderer: the fog's color and distances for one frame.
struct SceneFog {
    static constexpr float NO_FOG = 1.0e6f;

    struct Inputs
    {
        CameraMedium medium = CameraMedium::Air;
        glm::vec3 airColor{0.0f};      // The sky's horizon, for a camera in the open.
        uint32_t waterColor = 0x050533;
        float waterDistanceScale = 1.0f; // The biome's: swamps are murkier.
        float waterVision = 0.0f;
        float renderDistance = 128.0f; // Blocks.
        float cameraY = 64.0f;
        float minY = -64.0f;
        bool flatWorld = false;
        bool spectator = false;
        bool seesThroughLava = false;  // Fire Resistance, or the clear lava setting.
        VisionEffect blindness;
        bool hasDarkness = false;
        float darkness = 0.0f;         // The effect's blend, 0-1.
        float nightVision = 0.0f;
    };

    glm::vec3 color{0.0f};
    float start = NO_FOG;    // Linear over the straight distance to the camera.
    float end = NO_FOG + 1.0f;
    float skyEnd = NO_FOG;
    float cloudEnd = NO_FOG;
    bool hidesSky = false;   // Only the fog's color shows behind the world.

    static SceneFog For(const Inputs& inputs);

    static glm::vec3 Rgb(uint32_t color)
    {
        return glm::vec3((color >> 16) & 0xFFu, (color >> 8) & 0xFFu, color & 0xFFu) / 255.0f;
    }
};

} // namespace Volcano

#endif
