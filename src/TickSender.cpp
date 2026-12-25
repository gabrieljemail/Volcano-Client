#include "TickSender.hpp"
#include "Logger.hpp"
#include "TickLoop.hpp"
#include "RideController.hpp"
#include "network/Connection.hpp"
#include "network/PacketIds.hpp"
#include "network/VarInt.hpp"

namespace Volcano {

namespace {

// Null outside the play state: login and configuration have no tick packets.
std::shared_ptr<Connection> PlayConnection(const Application& state)
{
    ConnectionPhase phase = state.connectionPhase.load();
    if (phase != ConnectionPhase::LoadingTerrain
            && phase != ConnectionPhase::Playing) return nullptr;
    return state.activeConnection.load();
}

void SendEmpty(Connection& connection, int32_t packetId)
{
    PacketWriter empty;
    connection.QueuePacket(packetId, empty.Data());
}

} // namespace

MovementSample TickSender::Sample() const
{
    TickLoop::MovementSnapshot snapshot =
            state->tickLoop->GetMovementSnapshot();
    MovementSample sample;
    sample.sprinting = snapshot.sprinting;
    sample.inputFlags = state->tickLoop->GetMovementInputFlags();
    sample.entityId = state->localEntityId.load();
    sample.position = state->player->GetPosition();
    sample.cameraYaw = state->player->camera.GetYaw();
    sample.cameraPitch = state->player->camera.GetPitch();
    sample.onGround = state->tickLoop->IsGrounded();
    sample.horizontalCollision = state->tickLoop->HasHorizontalCollision();
    return sample;
}

// A slot the server chose is echoed back, as vanilla does.
void TickSender::ReportHeldSlot(Connection& connection)
{
    uint8_t slot = 0;
    {
        std::lock_guard<std::mutex> lock(state->inventory.mutex);
        slot = state->inventory.selectedHotbarSlot;
    }
    if (state->inventory.reportedHotbarSlot.exchange(slot) == slot) return;
    PacketWriter writer;
    writer.WriteShort(static_cast<int16_t>(slot));
    connection.QueuePacket(PlayC2S::SetHeldItem, writer.Data());
}

void TickSender::Send()
{
    std::shared_ptr<Connection> connection = PlayConnection(*state);
    if (!connection) return;

    if (!playerLoadedSent)
    {
        SendEmpty(*connection, PlayC2S::PlayerLoaded);
        playerLoadedSent = true;
        Log::Info("Sent Player Loaded.");
    }

    // Input and sprint go first, as in vanilla; an anti-cheat would otherwise
    // apply them a tick late. Queued, so they stay after any Attack queued
    // this tick.
    ReportHeldSlot(*connection);
    MovementSample sample = Sample();
    reporter.ReportInput(sample, *connection);

    // Riding: RideController sends this tick's rotation-only move and
    // vehicle_move itself.
    bool riding = state->rideController != nullptr
            && state->rideController->QueueTickPackets(*connection);
    reporter.ReportMovement(sample, *connection, riding);

    SendEmpty(*connection, PlayC2S::ClientTickEnd); // Always last.
}

void TickSender::Idle()
{
    playerLoadedSent = false;
    // Vanilla makes a new player per world, so the first tick in it reports
    // the spawn position.
    reporter = MovementReporter{};
    state->inventory.reportedHotbarSlot.store(0);

    constexpr auto INTERVAL = std::chrono::milliseconds(50);
    auto now = std::chrono::steady_clock::now();
    if (now < nextIdleTick) return;
    nextIdleTick = now - nextIdleTick > INTERVAL ? now + INTERVAL
            : nextIdleTick + INTERVAL;

    if (std::shared_ptr<Connection> connection = PlayConnection(*state))
    {
        SendEmpty(*connection, PlayC2S::ClientTickEnd);
    }
}

} // namespace Volcano
