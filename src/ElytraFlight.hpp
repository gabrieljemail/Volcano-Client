// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/motion.rs, crates/horizon-client/src/game/entities/fireworks.rs and crates/horizon-world/src/view_direction.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_ELYTRA_FLIGHT_H
#define VOLCANO_ELYTRA_FLIGHT_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>

namespace Volcano {

// The arithmetic of an elytra glide, bit for bit as vanilla does it: angles and the sine table in float, velocity in
// double. Include it only from files built without fast-math (TickLoop.cpp), or the results drift.
class ElytraFlight {
public:
    static constexpr float DEG_TO_RAD = 0.017453292f; // Mth.DEG_TO_RAD
    static constexpr double SLOW_FALLING_GRAVITY = 0.01;

    // Mth.sin and Mth.cos up to 26.3: a table of 65536 floats, its index truncated.
    static float Sin(double radians) { return Table()[Index(radians * TABLE_SCALE)]; }
    static float Cos(double radians) { return Table()[Index(radians * TABLE_SCALE + 16384.0)]; }

    // Entity.calculateViewVector. Vanilla's angles in degrees: pitch down positive, yaw 0 facing south.
    static glm::dvec3 LookVector(float pitch, float yaw)
    {
        const float pitchRadians = pitch * DEG_TO_RAD;
        const float yawRadians = -yaw * DEG_TO_RAD;
        const float cosYaw = Cos(static_cast<double>(yawRadians));
        const float sinYaw = Sin(static_cast<double>(yawRadians));
        const float cosPitch = Cos(static_cast<double>(pitchRadians));
        const float sinPitch = Sin(static_cast<double>(pitchRadians));
        const float x = sinYaw * cosPitch;
        const float z = cosYaw * cosPitch;
        return glm::dvec3(static_cast<double>(x), static_cast<double>(-sinPitch), static_cast<double>(z));
    }

    // LivingEntity.getEffectiveGravity: Slow Falling only softens a fall.
    static double EffectiveGravity(double gravity, double velocityY, bool slowFalling)
    {
        return velocityY <= 0.0 && slowFalling ? std::min(gravity, SLOW_FALLING_GRAVITY) : gravity;
    }

    // LivingEntity.aiStep: movement too small to matter is dropped before the tick's own.
    static glm::dvec3 DropTinyVelocity(glm::dvec3 v)
    {
        if (v.x * v.x + v.z * v.z < 9.0e-6) v.x = v.z = 0.0;
        if (std::fabs(v.y) < 0.003) v.y = 0.0;
        return v;
    }

    // LivingEntity.updateFallFlyingMovement: the velocity the player moves by this tick.
    static glm::dvec3 GlideStep(const glm::dvec3& v, float pitch, float yaw, double gravity)
    {
        const glm::dvec3 look = LookVector(pitch, yaw);
        const float lean = pitch * DEG_TO_RAD;
        const double lookLength = std::sqrt(look.x * look.x + look.z * look.z);
        const double speed = std::sqrt(v.x * v.x + v.z * v.z);
        const double cosLean = std::cos(static_cast<double>(lean));
        const double lift = cosLean * cosLean;

        double x = v.x, y = v.y + gravity * (-1.0 + lift * 0.75), z = v.z;
        // Falling turns into forward speed.
        if (y < 0.0 && lookLength > 0.0)
        {
            const double convert = y * -0.1 * lift;
            x = x + look.x * convert / lookLength;
            y = y + convert;
            z = z + look.z * convert / lookLength;
        }
        // Looking up turns forward speed into height.
        if (lean < 0.0f && lookLength > 0.0)
        {
            const double convert = speed * static_cast<double>(-Sin(static_cast<double>(lean))) * 0.04;
            x = x - look.x * convert / lookLength;
            y = y + convert * 3.2;
            z = z - look.z * convert / lookLength;
        }
        // The flight bends toward the look direction.
        if (lookLength > 0.0)
        {
            x = x + (look.x / lookLength * speed - x) * 0.1;
            z = z + (look.z / lookLength * speed - z) * 0.1;
        }
        return glm::dvec3(x * static_cast<double>(0.99f), y * static_cast<double>(0.98f), z * static_cast<double>(0.99f));
    }

    // FireworkRocketEntity.tick, for a rocket attached to a gliding entity.
    static glm::dvec3 RocketBoost(const glm::dvec3& v, float pitch, float yaw)
    {
        const glm::dvec3 look = LookVector(pitch, yaw);
        return glm::dvec3(
            v.x + (look.x * 0.1 + (look.x * 1.5 - v.x) * 0.5),
            v.y + (look.y * 0.1 + (look.y * 1.5 - v.y) * 0.5),
            v.z + (look.z * 0.1 + (look.z * 1.5 - v.z) * 0.5));
    }

    // LivingEntity.handleFallFlyingCollisions: what a wall costs, from the horizontal speeds before and after it.
    static float WallHitDamage(double speedBefore, double speedAfter)
    {
        return static_cast<float>((speedBefore - speedAfter) * 10.0 - 3.0);
    }

private:
    static constexpr double TABLE_SCALE = 10430.378350470453;

    static size_t Index(double position)
    {
        return static_cast<size_t>(static_cast<int64_t>(position) & 65535);
    }

    static const std::array<float, 65536>& Table()
    {
        static const std::array<float, 65536> table = []
        {
            std::array<float, 65536> values{};
            for (size_t i = 0; i < values.size(); i++)
            {
                values[i] = static_cast<float>(std::sin(static_cast<double>(i) / TABLE_SCALE));
            }
            return values;
        }();
        return table;
    }
};

} // namespace Volcano

#endif
