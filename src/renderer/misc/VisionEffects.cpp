// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/screen_effects.rs, crates/horizon-client-render/src/effects.rs, crates/horizon-client-render/src/hud_overlays.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "VisionEffects.hpp"
#include <algorithm>
#include <cmath>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace Volcano {

void EffectBlend::Tick(const VisionEffect& effect, float ticksIn, float ticksOut, float fadeAtEnd)
{
    if (!effect.active)
    {
        previous = current = 0.0f;
        wasActive = false;
        return;
    }

    float target = effect.EndsWithin(fadeAtEnd) ? 0.0f : 1.0f;
    if (!wasActive && !effect.blend)
    {
        previous = current = target;
        wasActive = true;
        return;
    }

    wasActive = true;
    previous = current;
    float step = 1.0f / (target > 0.0f ? ticksIn : ticksOut);
    current += std::clamp(target - current, -step, step);
}

void VisionEffects::Tick(const Inputs& inputs)
{
    ticks++;

    inWater = inputs.eyeInWater;
    int step = inWater ? (inputs.spectator ? 10 : 1) : -10;
    waterTicks = std::clamp(waterTicks + step, 0, WATER_VISION_TICKS);

    constexpr float NAUSEA_IN = 150.0f, NAUSEA_OUT = 20.0f, NAUSEA_FADE = 60.0f, NAUSEA_SPEED = 7.0f;
    nausea.Tick(inputs.nausea, NAUSEA_IN, NAUSEA_OUT, NAUSEA_FADE);
    spinSpeed = nausea.current > 0.0f ? NAUSEA_SPEED : 0.0f;
    spinTime += spinSpeed;

    constexpr float DARKNESS_BLEND = 22.0f;
    darkness.Tick(inputs.darkness, DARKNESS_BLEND, DARKNESS_BLEND, DARKNESS_BLEND);

    vignette += (std::clamp(1.0f - inputs.eyeBrightness, 0.0f, 1.0f) - vignette) * 0.01f;
}

void VisionEffects::UpdateScope(bool scoping, float frameTicks)
{
    scopeScale = scoping ? scopeScale + 0.5f * std::min(frameTicks, 1.0f) * (1.125f - scopeScale) : 0.5f;
}

float VisionEffects::WaterVision() const
{
    if (!inWater) return 0.0f;
    if (waterTicks >= WATER_VISION_TICKS) return 1.0f;

    float time = static_cast<float>(waterTicks);
    float quick = std::clamp(time / 100.0f, 0.0f, 1.0f);
    float slow = time < 100.0f ? 0.0f : std::clamp((time - 100.0f) / 500.0f, 0.0f, 1.0f);
    return quick * 0.6f + slow * 0.39999998f;
}

float VisionEffects::NightVision(const VisionEffect& effect)
{
    if (!effect.active) return 0.0f;
    if (effect.infinite || effect.remaining > 200.0f) return 1.0f;
    return 0.7f + std::sin(effect.remaining * glm::pi<float>() * 0.2f) * 0.3f;
}

float VisionEffects::DarknessPulse(float partialTick, float scale) const
{
    float wave = std::cos((static_cast<float>(ticks) - partialTick) * glm::pi<float>() * 0.025f);
    return std::max(wave * 0.45f * DarknessModifier(partialTick, scale), 0.0f) * scale;
}

glm::mat4 VisionEffects::NauseaSpin(float partialTick, float scale) const
{
    float intensity = nausea.At(partialTick) * scale * scale;
    if (intensity <= 0.0f) return glm::mat4(1.0f);

    float skew = 5.0f / (intensity * intensity + 5.0f) - intensity * 0.04f;
    skew *= skew;
    const glm::vec3 axis(0.0f, glm::one_over_root_two<float>(), glm::one_over_root_two<float>());
    float angle = glm::radians(spinTime + partialTick * spinSpeed);

    glm::mat4 spin = glm::rotate(glm::mat4(1.0f), angle, axis);
    spin = glm::scale(spin, glm::vec3(1.0f / skew, 1.0f, 1.0f));
    return glm::rotate(spin, -angle, axis);
}

} // namespace Volcano
