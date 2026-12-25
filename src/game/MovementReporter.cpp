#include "MovementReporter.hpp"
#include "network/PacketIds.hpp"
#include "network/VarInt.hpp"
#include <cmath>

namespace Volcano {

namespace {

// Vanilla's threshold for "did the player move this tick"
// (LocalPlayer::sendPosition: lengthSquared > square(2.0E-4)).
constexpr double MOVE_THRESHOLD_SQUARED = 2.0e-4 * 2.0e-4;

// A still player is still reported once every 20 ticks.
constexpr int POSITION_REMINDER_TICKS = 20;

// MovementFlags: bit 0 onGround, bit 1 hasHorizontalCollision.
uint8_t MovementFlags(const MovementSample& sample)
{
    return static_cast<uint8_t>((sample.onGround ? 0x01 : 0x00)
            | (sample.horizontalCollision ? 0x02 : 0x00));
}

} // namespace

void MovementReporter::Reset(const MovementSample& sample)
{
    lastSentPosition = sample.position;
    continuousYaw = std::remainder(-sample.cameraYaw, 360.0f);
    lastSentYaw = static_cast<float>(continuousYaw);
    lastSentPitch = -sample.cameraPitch;
    positionReminder = 0;
}

void MovementReporter::ReportInput(const MovementSample& sample,
        PacketSink& sink)
{
    if (sample.inputFlags != reportedInputFlags)
    {
        PacketWriter writer;
        writer.WriteBytes(&sample.inputFlags, 1);
        sink.QueuePacket(PlayC2S::PlayerInput, writer.Data());
        reportedInputFlags = sample.inputFlags;
    }

    if (sample.sprinting != reportedSprinting && sample.entityId >= 0)
    {
        constexpr int32_t START_SPRINTING = 1, STOP_SPRINTING = 2;
        PacketWriter writer;
        writer.WriteVarInt(sample.entityId);
        writer.WriteVarInt(sample.sprinting ? START_SPRINTING
                : STOP_SPRINTING);
        writer.WriteVarInt(0); // jumpBoost
        sink.QueuePacket(PlayC2S::PlayerCommand, writer.Data());
        reportedSprinting = sample.sprinting;
    }
}

void MovementReporter::ReportMovement(const MovementSample& sample,
        PacketSink& sink, bool riding)
{
    // Vanilla's yaw never wraps: turning past 180 sends 181, not -179, which
    // would look like a 358 degree flick (Grim's AimModulo360). So follow the
    // camera by its shortest turns.
    float wrappedYaw = std::remainder(-sample.cameraYaw, 360.0f);
    continuousYaw += std::remainder(
            wrappedYaw - std::remainder(continuousYaw, 360.0), 360.0);
    float yaw = static_cast<float>(continuousYaw);
    float pitch = -sample.cameraPitch;

    glm::dvec3 delta = glm::dvec3(sample.position)
            - glm::dvec3(lastSentPosition);
    positionReminder++;

    bool moved = glm::dot(delta, delta) > MOVE_THRESHOLD_SQUARED
            || positionReminder >= POSITION_REMINDER_TICKS;
    bool rotated = yaw != lastSentYaw || pitch != lastSentPitch;
    uint8_t flags = MovementFlags(sample);

    if (!riding && (moved || rotated))
    {
        PacketWriter writer;
        if (moved)
        {
            writer.WriteDouble(static_cast<double>(sample.position.x));
            writer.WriteDouble(static_cast<double>(sample.position.y));
            writer.WriteDouble(static_cast<double>(sample.position.z));
        }
        if (rotated)
        {
            writer.WriteFloat(yaw);
            writer.WriteFloat(pitch);
        }
        writer.WriteBytes(&flags, 1);

        int32_t packetId = !moved ? PlayC2S::SetPlayerRotation
                : rotated ? PlayC2S::SetPlayerPositionAndRotation
                : PlayC2S::SetPlayerPosition;
        sink.QueuePacket(packetId, writer.Data());
    }
    else if (!riding && (sample.onGround != lastOnGround
            || sample.horizontalCollision != lastHorizontalCollision))
    {
        // Vanilla's StatusOnly: only the flags changed.
        PacketWriter writer;
        writer.WriteBytes(&flags, 1);
        sink.QueuePacket(PlayC2S::SetPlayerMovementFlags, writer.Data());
    }

    if (moved && !riding)
    {
        lastSentPosition = sample.position;
        positionReminder = 0;
    }
    if (rotated)
    {
        lastSentYaw = yaw;
        lastSentPitch = pitch;
    }
    lastOnGround = sample.onGround;
    lastHorizontalCollision = sample.horizontalCollision;
}

} // namespace Volcano
