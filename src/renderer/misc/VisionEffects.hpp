// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/screen_effects.rs, crates/horizon-client-render/src/effects.rs, crates/horizon-client-render/src/hud_overlays.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_VISION_EFFECTS_H
#define VOLCANO_VISION_EFFECTS_H

#include <glm/glm.hpp>

namespace Volcano {

// One status effect as the camera sees it.
struct VisionEffect {
    bool active = false;
    bool infinite = false;
    float remaining = 0.0f; // Ticks left, with the fraction of the tick already run.
    bool blend = true;      // False: a new effect is at full strength at once.

    bool EndsWithin(float ticks) const { return active && !infinite && remaining <= ticks; }
};

// MobEffectInstance.BlendState: an effect's strength, eased in and out.
class EffectBlend {
public:
    float previous = 0.0f;
    float current = 0.0f;

    void Tick(const VisionEffect& effect, float ticksIn, float ticksOut, float fadeAtEnd);
    float At(float partialTick) const { return previous + (current - previous) * partialTick; }

private:
    bool wasActive = false;
};

// What the player's state does to their sight, stepped 20 times a second. Render thread only.
class VisionEffects {
public:
    static constexpr int WATER_VISION_TICKS = 600;

    struct Inputs
    {
        VisionEffect nausea;
        VisionEffect darkness;
        bool eyeInWater = false;
        bool spectator = false;
        float eyeBrightness = 1.0f; // Light at the eye after vanilla's light curve, 0-1.
    };

    void Tick(const Inputs& inputs);
    void Reset() { *this = VisionEffects{}; }

    // Once a frame: the spyglass view opens up. `frameTicks` is the frame's length in ticks.
    void UpdateScope(bool scoping, float frameTicks);

    // LocalPlayer.getWaterVision: sight under water clears over 30 seconds.
    float WaterVision() const;

    // GameRenderer.getNightVisionScale: 1, flickering through the last 10 seconds.
    static float NightVision(const VisionEffect& effect);

    // LightTexture's darkness: `modifier` comes off the brightness setting, `pulse` off the light.
    float DarknessModifier(float partialTick, float scale) const { return darkness.At(partialTick) * scale; }
    float DarknessPulse(float partialTick, float scale) const;

    // The spin of the world while nauseous, to multiply into the projection. `scale` is Distortion Effects, 0-1.
    glm::mat4 NauseaSpin(float partialTick, float scale) const;

    EffectBlend nausea;
    EffectBlend darkness;
    float vignette = 1.0f;     // Gui.vignetteBrightness.
    float scopeScale = 0.5f;   // Gui.scopeScale.

private:
    int waterTicks = 0;
    int ticks = 0;
    float spinTime = 0.0f;
    float spinSpeed = 0.0f;
    bool inWater = false;
};

} // namespace Volcano

#endif
