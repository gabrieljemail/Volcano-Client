// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/entities/pickups.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_PICKUP_FLIGHT_H
#define VOLCANO_PICKUP_FLIGHT_H

#include <glm/glm.hpp>

namespace Volcano {

// The path of a picked-up entity into its collector: vanilla's ItemPickupParticle.
struct PickupFlight {
    static constexpr int LIFE_TICKS = 3;

    glm::vec3 from{ 0.0f };
    glm::vec3 target{ 0.0f };
    glm::vec3 previousTarget{ 0.0f };
    int life = 0;

    PickupFlight() = default;
    PickupFlight(const glm::vec3& start, const glm::vec3& end) : from(start), target(end), previousTarget(end) {}

    // The point aimed at: halfway from the collector's feet up to its eyes.
    static glm::vec3 TargetOn(const glm::vec3& feet, float eyeHeight)
    {
        return feet + glm::vec3(0.0f, eyeHeight * 0.5f, 0.0f);
    }

    // One tick. False once the flight is over.
    bool Step(const glm::vec3& newTarget)
    {
        if (++life >= LIFE_TICKS) return false;
        previousTarget = target;
        target = newTarget;
        return true;
    }

    // Along the square of the age, toward the target as it moves between ticks.
    glm::vec3 Position(float partialTick) const
    {
        const float time = (static_cast<float>(life) + partialTick) / static_cast<float>(LIFE_TICKS);
        return glm::mix(from, glm::mix(previousTarget, target, partialTick), time * time);
    }
};

} // namespace Volcano

#endif
