// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/mobs.rs and crates/horizon-client/src/game/interface/perspective.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_ELYTRA_WINGS_H
#define VOLCANO_ELYTRA_WINGS_H

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <string>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

namespace Volcano {

// Vanilla's ElytraAnimationState and fallFlyTicks for one wearer: the wing angles ease toward their pose 20 times a
// second and are blended in between.
class ElytraWings {
public:
    using Angles = std::array<float, 3>; // xRot, yRot, zRot of the left wing, radians.

    static constexpr float PI = glm::pi<float>();
    static constexpr Angles RESTING = { PI / 12.0f, 0.0f, -PI / 12.0f };
    static constexpr float CROUCH_DROP = 3.0f;  // Model units the wings sink while sneaking.
    static constexpr float BACK_OFFSET = 2.0f;  // Model units behind the body's middle.

    Angles previous{};
    Angles current{};
    int glideTicks = 0;

    void Tick(bool gliding, bool crouching, const glm::vec3& velocity)
    {
        previous = current;
        const Angles target = Target(gliding, crouching, velocity);
        for (size_t i = 0; i < current.size(); i++) current[i] += (target[i] - current[i]) * 0.3f;
        glideTicks = gliding ? glideTicks + 1 : 0;
    }

    // Runs the ticks that have passed since the last call.
    void Advance(bool gliding, bool crouching, const glm::vec3& velocity, std::chrono::steady_clock::time_point now)
    {
        constexpr float MAX_TICKS = 40.0f; // Everything has settled by then.
        if (!started)
        {
            started = true;
            lastTime = now;
        }
        elapsedTicks = std::min(elapsedTicks + std::chrono::duration<float>(now - lastTime).count() * 20.0f, MAX_TICKS);
        lastTime = now;
        for (; elapsedTicks >= 1.0f; elapsedTicks -= 1.0f) Tick(gliding, crouching, velocity);
    }

    // The angles as drawn now, between the last two ticks.
    Angles DrawnAngles() const { return AnglesAt(elapsedTicks); }

    Angles AnglesAt(float partial) const
    {
        Angles angles;
        for (size_t i = 0; i < angles.size(); i++) angles[i] = previous[i] + (current[i] - previous[i]) * partial;
        return angles;
    }

    // Ticks this glide has lasted, for the body's tilt.
    float GlideTicks() const { return static_cast<float>(glideTicks) + elapsedTicks; }

    // One wing's turn; the right wing mirrors the left.
    static glm::vec3 WingRotation(const std::string& part, const Angles& angles)
    {
        const float side = part == "right_wing" ? -1.0f : 1.0f;
        return glm::vec3(angles[0], side * angles[1], side * angles[2]);
    }

private:
    bool started = false;
    float elapsedTicks = 0.0f;
    std::chrono::steady_clock::time_point lastTime{};

    static Angles Target(bool gliding, bool crouching, const glm::vec3& velocity)
    {
        if (gliding)
        {
            // A dive folds the wings.
            const float speed = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z);
            const float spread = velocity.y < 0.0f && speed > 0.0f ? 1.0f - std::pow(-velocity.y / speed, 1.5f) : 1.0f;
            return { PI / 12.0f + (PI / 9.0f - PI / 12.0f) * spread, 0.0f,
                -PI / 12.0f + (-PI / 2.0f + PI / 12.0f) * spread };
        }
        if (crouching) return { PI * 2.0f / 9.0f, 0.08726646f, -PI / 4.0f };
        return RESTING;
    }
};

} // namespace Volcano

#endif
