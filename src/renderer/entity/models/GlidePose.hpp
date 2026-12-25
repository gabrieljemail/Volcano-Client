// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/mobs/render.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_GLIDE_POSE_H
#define VOLCANO_GLIDE_POSE_H

#include <algorithm>
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace Volcano {

// How a gliding body lies in the air: tipped flat along the look direction and rolled toward where it really flies.
struct GlidePose {
    float amount = 0.0f;      // 0 upright .. 1 flat, over the glide's first 10 ticks.
    float turn = 0.0f;        // Radians, from the look direction to the velocity.
    float limbDivisor = 1.0f; // Fast flight stills the arms and legs.

    // `headPitch` (down positive) and `headYaw` (0 facing +Z, positive toward +X) in radians.
    static GlidePose From(float ticks, const glm::vec3& velocity, float headPitch, float headYaw)
    {
        GlidePose pose;
        pose.amount = std::clamp(ticks * ticks / 100.0f, 0.0f, 1.0f);

        const glm::vec2 look = glm::vec2(std::sin(headYaw), std::cos(headYaw)) * std::cos(headPitch);
        const glm::vec2 flight(velocity.x, velocity.z);
        const float lookSquared = glm::dot(look, look), flightSquared = glm::dot(flight, flight);
        if (lookSquared > 1.0e-5f && flightSquared > 1.0e-5f)
        {
            const float cosine = glm::dot(look, flight) / std::sqrt(lookSquared * flightSquared);
            const float side = flight.x * look.y - flight.y * look.x;
            pose.turn = glm::sign(side) * std::acos(std::min(std::abs(cosine), 1.0f));
        }

        const float speed = glm::dot(velocity, velocity) / 0.2f;
        pose.limbDivisor = std::max(speed * speed * speed, 1.0f);
        return pose;
    }

    // Turns the whole body about its feet, in world-local space (Y up, facing +Z).
    glm::mat3 Tilt(float headPitch) const
    {
        glm::mat4 tilt = glm::rotate(glm::mat4(1.0f), amount * (glm::half_pi<float>() + headPitch), glm::vec3(1, 0, 0));
        return glm::mat3(glm::rotate(tilt, turn, glm::vec3(0, 1, 0)));
    }
};

} // namespace Volcano

#endif
