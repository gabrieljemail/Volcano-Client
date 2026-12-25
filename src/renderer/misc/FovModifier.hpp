// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/camera.rs, crates/horizon-client/src/game/interface/fov.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_FOV_MODIFIER_H
#define VOLCANO_FOV_MODIFIER_H

namespace Volcano {

// Vanilla's field of view: what the player does moves a modifier, which is eased once a tick and drawn between ticks.
class FovModifier {
public:
    static constexpr float MIN = 0.1f;
    static constexpr float MAX = 1.5f;
    static constexpr float SPYGLASS = 0.1f;
    static constexpr float FLUID_FACTOR = 0.85714287f; // 60 / 70

    struct Player
    {
        bool flying = false;
        float movementSpeed = 0.1f; // The attribute, with the sprint modifier.
        float walkingSpeed = 0.1f;  // From the server's abilities.
        bool drawingBow = false;
        float useTicks = 0.0f;
        bool scoping = false;       // A spyglass in use, in first person.
    };

    float previous = 1.0f;
    float current = 1.0f;

    // AbstractClientPlayer.getFieldOfViewModifier. An effectScale of 1 is vanilla's full FOV Effects, 0 is none.
    static float Target(const Player& player, float effectScale);

    // Camera.tickFov.
    void Tick(float target);

    float At(float partialTick) const { return previous + (current - previous) * partialTick; }
    void Reset() { previous = current = 1.0f; }

    // Camera.modifyFovBasedOnDeathOrFluid. A negative deathTicks means alive.
    static float ForDeathOrFluid(float degrees, float effectScale, float deathTicks, bool inFluid);
};

} // namespace Volcano

#endif
