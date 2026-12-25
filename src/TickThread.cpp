#include "TickThread.hpp"
#include "CrashReporter.hpp"
#include "Logger.hpp"
#include "TickLoop.hpp"
#include "RideController.hpp"
#include "game/MovementReporter.hpp"
#include "network/Connection.hpp"
#include "network/PacketIds.hpp"
#include "network/VarInt.hpp"
#include <chrono>

namespace Volcano {

namespace {

MovementSample SampleMovement(const Application& state)
{
    TickLoop::MovementSnapshot snapshot =
            state.tickLoop->GetMovementSnapshot();
    MovementSample sample;
    sample.sprinting = snapshot.sprinting;
    sample.inputFlags = state.tickLoop->GetMovementInputFlags();
    sample.entityId = state.localEntityId.load();
    sample.position = state.player->GetPosition();
    sample.cameraYaw = state.player->camera.GetYaw();
    sample.cameraPitch = state.player->camera.GetPitch();
    sample.onGround = state.tickLoop->IsGrounded();
    sample.horizontalCollision = state.tickLoop->HasHorizontalCollision();
    return sample;
}

} // namespace

TickThread::~TickThread() = default; // jthread's own dtor requests stop + joins

void TickThread::Start()
{
    worker = std::jthread([this](std::stop_token st) { CrashReporter::InstallForThread(); ThreadEntry(st); });
}

void TickThread::ThreadEntry(std::stop_token stopToken)
{
    Log::Info("Tick thread created.");

    constexpr auto kTickInterval = std::chrono::milliseconds(50); // 1/20s, matching TickLoop::FIXED_DT.

    // Edge-triggered off worldReady exactly like the block this replaced in
    // NetworkClient::RunPlayLoop
    bool playerLoadedSent = false;

    MovementReporter reporter;

    auto nextTick = std::chrono::steady_clock::now();

    while (!stopToken.stop_requested() && !state->shouldClose)
    {
        nextTick += kTickInterval;

        // No TickLoop::Tick() call here
        bool worldReady = state->worldReady.load();

        // Loaded via activeConnection rather than a member of this class:
        // the connection is owned by whichever NetworkClient is running this
        // session and can be replaced (reconnect) or vanish (disconnect) at
        // any time
        std::shared_ptr<Connection> connection = state->activeConnection.load();
        ConnectionPhase phase = state->connectionPhase.load();
        bool inPlay = phase == ConnectionPhase::LoadingTerrain
                || phase == ConnectionPhase::Playing;
        // Not while logging in or configuring: those states have no tick
        // packets.
        if (connection && inPlay)
        {
            // worldReady gates the MOVEMENT packet only, never the tick
            // marker below it
            if (!worldReady)
            {
                playerLoadedSent = false;
                reporter.ResetPositionReminder();
            }
            else
            {
                if (!playerLoadedSent)
                {
                    PacketWriter empty;
                    connection->QueuePacket(PlayC2S::PlayerLoaded,
                            empty.Data());
                    playerLoadedSent = true;
                    Log::Info("Sent Player Loaded.");

                    // Compare the first tick against this spawn, not (0,0,0).
                    reporter.Reset(SampleMovement(*state));
                }

                // Input and sprint go first, as in vanilla; an anti-cheat
                // would otherwise apply them a tick late. Queued, so they
                // stay after any Attack the render thread queued this tick.
                MovementSample sample = SampleMovement(*state);
                reporter.ReportInput(sample, *connection);

                // Riding: RideController sends this tick's rotation-only move
                // and vehicle_move itself.
                bool riding = state->rideController != nullptr
                        && state->rideController->QueueTickPackets(*connection);
                reporter.ReportMovement(sample, *connection, riding);
            }

            // Always last, and always sent
            PacketWriter tickEnd;
            connection->QueuePacket(PlayC2S::ClientTickEnd, tickEnd.Data());
        }

        // After a stall (loading, a long frame) the missed ticks are dropped past two, not sent back to back: a burst of
        // movement packets in a few milliseconds is what Grim's TimerLimit flags.
        auto now = std::chrono::steady_clock::now();
        if (now - nextTick > kTickInterval * 2) nextTick = now;

        std::this_thread::sleep_until(nextTick);
    }
}

} // namespace Volcano
