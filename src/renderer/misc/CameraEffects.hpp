// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/interface/fov.rs, crates/horizon-client-render/src/camera.rs, crates/horizon-client-render/src/fog.rs, crates/horizon-client-render/src/screen_effects.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_CAMERA_EFFECTS_H
#define VOLCANO_CAMERA_EFFECTS_H

#include <cstdint>
#include <string>
#include <glm/glm.hpp>
#include "../engine/SceneView.hpp"
#include "CameraZoom.hpp"
#include "FovModifier.hpp"
#include "SceneFog.hpp"
#include "VisionEffects.hpp"

namespace Volcano {

struct Application;

// What the player's state does to the picture: field of view, zoom, fog, night vision, darkness, nausea and the overlays
// in front of the camera. Reads the game's state, steps vanilla's per-tick easing and fills in the SceneView. Render
// thread only; the parts are public so a mod can read or replace them.
class CameraEffects {
public:
    explicit CameraEffects(Application* application) : state(application) {}

    // Once a frame, before the projection is built.
    void Update(float deltaTime);

    // The projection's field of view, in degrees.
    float FieldOfView() const;

    // How much of the usual mouse turning is left while scoping or zoomed.
    float TurnScale() const;

    // The nausea spin, to multiply in after view bobbing.
    glm::mat4 Spin() const { return vision.NauseaSpin(partialTick, distortionScale); }

    // Fog, light and overlays. Call last: it replaces the sky colors the rest of the scene set up.
    void Apply(Engine::SceneView& scene);

    // Zoom key, once a frame.
    void SetZoomHeld(bool held);

    FovModifier fov;
    CameraZoom zoom;
    VisionEffects vision;
    CameraMedium medium = CameraMedium::Air;
    bool flyBoost = false; // Flying at sprint speed, which vanilla counts as sprinting.

private:
    // The status effects that matter here, by registry id.
    struct Effects
    {
        VisionEffect nausea, fireResistance, blindness, nightVision, conduitPower, darkness;
    };

    void Tick();
    void ReadEffects();
    CameraMedium FindMedium(const Engine::SceneView& scene) const;
    bool IsPowderSnow(const glm::ivec3& block) const;
    uint16_t FindWall() const;
    float EyeBrightness() const;
    float FovEffectScale() const;
    float DeathTicks() const;
    float Percent(const char* key, uint32_t fallback) const;
    bool Toggle(const char* key, bool fallback) const;
    bool HoldsUse(uint8_t action) const;
    bool WearsPumpkin() const;
    glm::vec3 Eye() const;
    void ApplyFog(Engine::SceneView& scene);
    void ApplyOverlays(Engine::SceneView& scene);

    Application* state;
    Effects effects;
    float accumulator = 0.0f;
    float partialTick = 0.0f;
    float distortionScale = 1.0f;
    float darknessScale = 1.0f;
    float dayBrightness = 1.0f; // Of the last frame.
    bool firstPerson = true;
    bool scoping = false;
    bool eyeInWater = false;
    bool spectator = false;
};

} // namespace Volcano

#endif
