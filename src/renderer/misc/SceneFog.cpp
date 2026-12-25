// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/fog.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "SceneFog.hpp"
#include <algorithm>

namespace Volcano {

namespace {

constexpr uint32_t LAVA_COLOR = 0x991A00;
constexpr uint32_t POWDER_SNOW_COLOR = 0x9FBACC;

glm::vec3 FogColor(const SceneFog::Inputs& in)
{
    switch (in.medium)
    {
    case CameraMedium::Lava: return SceneFog::Rgb(LAVA_COLOR);
    case CameraMedium::PowderSnow: return SceneFog::Rgb(POWDER_SNOW_COLOR);
    case CameraMedium::Water: return SceneFog::Rgb(in.waterColor);
    default: return in.airColor;
    }
}

// How black the void below the world, blindness or darkness makes the fog.
float Blackness(const SceneFog::Inputs& in)
{
    float range = in.flatWorld ? 1.0f : 32.0f;
    float blackness = std::clamp((range + in.minY - in.cameraY) / range, 0.0f, 1.0f);
    if (in.blindness.active)
    {
        return in.blindness.EndsWithin(20.0f) ? std::max(blackness, in.blindness.remaining / 20.0f) : 1.0f;
    }
    return in.hasDarkness ? std::max(blackness, in.darkness) : blackness;
}

} // namespace

SceneFog SceneFog::For(const Inputs& in)
{
    const bool lava = in.medium == CameraMedium::Lava;
    const bool snow = in.medium == CameraMedium::PowderSnow;

    SceneFog fog;
    fog.color = FogColor(in);
    if (!lava && !snow)
    {
        float light = 1.0f - Blackness(in);
        fog.color *= light * light;
    }

    // Night vision, or eyes used to the water, lift the color toward its brightest shade.
    float brighten = in.medium == CameraMedium::Water ? in.waterVision : in.nightVision;
    if (fog.color.r != 0.0f && fog.color.g != 0.0f && fog.color.b != 0.0f)
    {
        float brightest = std::max(fog.color.r, std::max(fog.color.g, fog.color.b));
        fog.color = glm::mix(fog.color, fog.color / brightest, brighten);
    }

    fog.hidesSky = lava || snow || in.blindness.active || in.hasDarkness;
    if (lava || snow)
    {
        if (in.spectator) { fog.start = -8.0f; fog.end = in.renderDistance * 0.5f; }
        else if (snow) { fog.start = 0.0f; fog.end = 2.0f; }
        else if (in.seesThroughLava) { fog.start = 0.0f; fog.end = 5.0f; }
        else { fog.start = 0.25f; fog.end = 1.0f; }
        fog.skyEnd = fog.cloudEnd = fog.end;
    }
    else if (in.blindness.active)
    {
        constexpr float BLIND_DISTANCE = 5.0f;
        float strength = in.blindness.infinite ? 1.0f : std::clamp(in.blindness.remaining / 20.0f, 0.0f, 1.0f);
        fog.end = glm::mix(in.renderDistance, BLIND_DISTANCE, strength);
        fog.start = fog.end * 0.25f;
        fog.skyEnd = fog.cloudEnd = fog.end * 0.8f;
    }
    else if (in.hasDarkness)
    {
        constexpr float DARK_DISTANCE = 15.0f;
        fog.end = glm::mix(in.renderDistance, DARK_DISTANCE, in.darkness);
        fog.start = fog.end * 0.75f;
        fog.skyEnd = fog.cloudEnd = fog.end;
    }
    else if (in.medium == CameraMedium::Water)
    {
        fog.start = -8.0f;
        fog.end = 96.0f * in.waterDistanceScale * std::max(0.25f, in.waterVision);
        fog.skyEnd = fog.cloudEnd = fog.end;
    }
    return fog;
}

} // namespace Volcano
