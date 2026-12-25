#pragma once
#ifndef VOLCANO_MOVEMENT_REPORTER_H
#define VOLCANO_MOVEMENT_REPORTER_H

#include <cstdint>
#include <glm/glm.hpp>
#include "PacketSink.hpp"

namespace Volcano {

// The local player's movement as of one tick.
struct MovementSample {
    glm::dvec3 position{0.0f};
    float cameraYaw = 0.0f;   // Camera degrees, which turn opposite to
    float cameraPitch = 0.0f; // Minecraft's.
    bool onGround = false;
    bool horizontalCollision = false;
    bool sprinting = false;
    uint8_t inputFlags = 0;   // PlayC2S::PlayerInput's bits.
    int32_t entityId = -1;
};

// Turns movement samples into packets, remembering what the server was last
// told (vanilla's LocalPlayer::sendPosition and friends).
class MovementReporter {
public:
    // The server placed us here: compare later ticks against this.
    void Reset(const MovementSample& sample);

    void ResetPositionReminder() { positionReminder = 0; }

    // Held keys and sprint state. They go before the tick's movement.
    void ReportInput(const MovementSample& sample, PacketSink& sink);

    // At most one movement packet. A rider sends none here (RideController
    // does), but what was last seen is still tracked.
    void ReportMovement(const MovementSample& sample, PacketSink& sink,
            bool riding);

private:
    glm::dvec3 lastSentPosition{0.0f};
    float lastSentYaw = 0.0f;
    float lastSentPitch = 0.0f;
    double continuousYaw = 0.0; // The yaw as sent: unwrapped, like vanilla's.
    int positionReminder = 0;
    bool lastOnGround = false;
    bool lastHorizontalCollision = false;
    bool reportedSprinting = false;
    uint8_t reportedInputFlags = 0;
};

} // namespace Volcano

#endif
