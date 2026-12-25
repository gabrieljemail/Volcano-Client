#pragma once
#ifndef VOLCANO_TICK_LOOP_H
#define VOLCANO_TICK_LOOP_H

#include <atomic>
#include <chrono>
#include <glm/glm.hpp>
#include <mutex>
#include <optional>
#include "ApplicationDeps.hpp"
#include "audio/ElytraSounds.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif

namespace Volcano {

// How the local player is moving this tick. Ride is set by the vehicle code.
enum class MoveMode : uint8_t { Walk, Swim, SwimSprint, Ride, Fly, Glide };

class TickLoop {
public:
    static constexpr float FIXED_DT = 1.0f / 20.0f;

    explicit TickLoop(Application* state);

    // Called once per RenderThread frame, right after input is sampled.
    // Self-timed (see lastTickTime), runs zero or more fixed FixedStep()s to
    // catch up. Gravity/collision/teleports run regardless of screen state;
    // only WASD/jump/look are gated behind inputAllowed.
    void Tick();

    // This frame's input, published right before Tick() consumes it. Kept
    // atomic mainly to keep PublishInput/Tick() as separate calls, not for
    // cross-thread safety
    void PublishInput(bool inputAllowed, float moveForward, float moveRight,
                       bool sneaking, bool sprinting, bool jumpHeld);

    // Grounded state from the last FixedStep(), for TickThread's movement
    // packets - genuinely cross-thread now, hence atomic.
    bool IsGrounded() const { return grounded.load(std::memory_order_relaxed); }

    // Same cross-thread reasoning as IsGrounded
    bool HasHorizontalCollision() const { return horizontalCollision.load(std::memory_order_relaxed); }

    // Current sneak state, as last published by PublishInput
    bool IsSneaking() const { return sneakActive.load(std::memory_order_relaxed); }

    // Which movement keys are held, as PlayC2S::PlayerInput's bitflags -
    // forward, backward, left, right, jump, shift, sprint from bit 0 up;
    // shift is how the server learns we're sneaking. Backed entirely by
    // atomics (the published-input fields below), so safe to call cross-
    // thread - TickThread reports this whenever it changes.
    uint8_t GetMovementInputFlags() const;

    // Cross-thread snapshot of the movement state vanilla's attack logic
    // reads to decide what kind of hit a swing is (see InteractionManager::
    // ClassifyAttack), and that TickThread reports to the server for
    // PlayC2S::PlayerCommand start/stop_sprinting (the server's sprint flag
    // is what turns a full-strength hit into a knockback hit): sprinting,
    // on the ground, how far the current fall has gone, and horizontal
    // distance covered last tick. Written at the end of every Tick() on
    // RenderThread, read from other threads under movementSnapshotMutex.
    struct MovementSnapshot {
        bool sprinting = false;
        bool grounded = false;
        float fallDistance = 0.0f;       // Blocks fallen since last leaving the ground.
        float horizontalSpeed = 0.0f;    // Blocks moved horizontally in the last fixed step.
        glm::vec2 intendedDirection{0.0f}; // World X/Z direction the movement keys ask for; zero with no input.
        MoveMode mode = MoveMode::Walk;
        float swimAmount = 0.0f;         // 0-1, eased 0.09 per tick toward 1 in Swim/SwimSprint, else 0.
        bool eyeInWater = false;         // Camera is under water (for fog/tint).
        bool gliding = false;            // Elytra open (vanilla's isFallFlying); also set on the way into water.
        glm::vec3 velocity{0.0f};        // Blocks per tick.
    };
    MovementSnapshot GetMovementSnapshot() const;

    // Edge-triggered jump request
    void RequestJump() { jumpRequested.store(true); }

    bool IsFlying() { return flying.load(); }
    void SetFlying(bool value) { flying.store(value); }

    // Elytra flight (vanilla's isFallFlying). Opened here by a jump in mid-air; closed only by the server, through
    // the local player's shared flags, or by a ladder. Any thread.
    bool IsGliding() const { return gliding.load(); }
    void SetGliding(bool value) { gliding.store(value); }

    // Flight speed boost (sprint key or Move.FlyBoost), published alongside
    // PublishInput - only read while `flying` is set.
    void SetFlyBoost(bool value) { flyBoostActive.store(value); }

    // Interpolated render-frame position
    glm::vec3 GetRenderPosition() const;

    // 0..1 fraction of the current fixed tick elapsed (same alpha
    // GetRenderPosition mixes by), for render-side interpolation.
    float GetPartialTick() const;

    // View bobbing as vanilla's player tracks it: how far it has walked, and a
    // bob that eases toward the walking speed while on the ground.
    struct ViewBob {
        float walkDistance = 0.0f;
        float bob = 0.0f;
    };

    // Between the last two ticks, like GetRenderPosition (the walk is carried
    // on past the last tick, as vanilla's bobView does).
    ViewBob GetViewBob() const;

    // Re-caches position from state->player after MeshingThread applies the
    // server's spawn, resets velocity/grounded, re-arms lastTickTime. Only
    // valid while Application::worldReady is still false.
    void SyncToPlayerPosition();

    // Thread-safe counterpart to SyncToPlayerPosition for later teleports -
    // parks the position for the next Tick() to apply instead of writing
    // simulation state across threads directly.
    void QueueTeleport(glm::vec3 position);

private:
    Application* state;
    float accumulator = 0.0f;

    // Wall-clock source for Tick()'s self-timed dt. Re-armed by
    // SyncToPlayerPosition() to avoid one huge catch-up dt on world load.
    std::chrono::steady_clock::time_point lastTickTime = std::chrono::steady_clock::now();

    // Latches a jump request across the gap between input frames (render
    // rate) and simulation frames (fixed 20Hz ticks) - see RequestJump's
    // comment for how it's set (the one-shot PRESS edge) and Tick() for how
    // it's consumed alongside jumpHeld (the HOLD repeat).
    bool jumpQueued = false;
    std::atomic<bool> jumpRequested{false};

    // Published by PublishInput() - level-triggered last-write-wins.
    std::atomic<bool> inputAllowed{true};
    std::atomic<float> moveForwardInput{0.0f};
    std::atomic<float> moveRightInput{0.0f};
    std::atomic<bool> sneakActive{false};
    std::atomic<bool> sprintActive{false};
    std::atomic<bool> jumpHeldActive{false};
    std::atomic<bool> flying{false};
    std::atomic<bool> flyBoostActive{false};
    std::atomic<bool> gliding{false};

    // Raw pair + timestamp GetRenderPosition() mixes fresh each call.
    mutable std::mutex renderPositionMutex;
    glm::vec3 renderPreviousPosition{0.0f};
    glm::vec3 renderCurrentPosition{0.0f};
    std::chrono::steady_clock::time_point lastFixedStepTime = std::chrono::steady_clock::now();
    ViewBob renderBobPrevious;
    ViewBob renderBobCurrent;

    // Stepped once per FixedStep; published under renderPositionMutex.
    ViewBob bobPrevious;
    ViewBob bobCurrent;
    void StepViewBob();

    std::mutex teleportMutex;
    std::optional<glm::vec3> pendingTeleport;

    glm::vec3 previousPosition;
    glm::vec3 currentPosition;
    glm::vec3 velocity{0.0f};

    // Read cross-thread via IsGrounded()/HasHorizontalCollision(), hence
    // atomic - unlike previousPosition/currentPosition/velocity above.
    std::atomic<bool> grounded{false};
    std::atomic<bool> horizontalCollision{false};

    // Sprint state (see UpdateSprinting), fall distance (for crits - see
    // MovementSnapshot), and which horizontal axes (bit 0 = X, bit 2 = Z)
    // were blocked by a wall in the last fixed step. RenderThread-only,
    // same as previousPosition/currentPosition/velocity above
    bool sprinting = false;
    float fallDistance = 0.0f;
    uint8_t horizontalCollisionAxes = 0;
    // Whether the last wall hit blocked a meaningful part of the intended
    // movement, as opposed to grazing a wall at a shallow angle
    bool majorHorizontalCollision = false;
    glm::vec3 lastHorizontalDir{0.0f};

    // Water state (RenderThread-only, published via MovementSnapshot). The
    // *Last flags are the previous tick's, for edge-triggered sounds.
    MoveMode moveMode = MoveMode::Walk;
    float swimAmount = 0.0f;
    bool swimming = false;      // Vanilla's isSwimming: sprint-swim.
    bool inWaterLast = false;
    bool eyeInWaterLast = false;
    bool eyeInWater = false;
    float collisionHeight = Player::HEIGHT; // Shrinks to 0.6 while sprint-swimming.
    float swimStrideDistance = 0.0f;

    // Elytra state (RenderThread-only). The *Last flags give the jump key's edge.
    bool jumpingLast = false;
    bool flyingLast = false;
    bool glidePose = false;          // Vanilla's FALL_FLYING pose: set at the end of a tick, so it lags one behind.
    glm::dvec3 preciseVelocity{0.0}; // `velocity` before rounding; stale whenever the two disagree.
    ElytraSounds elytraSounds;

    mutable std::mutex movementSnapshotMutex;
    MovementSnapshot movementSnapshot;

    // Applies everything queued on Application::localMotion since the last
    // call, in order
    void DrainLocalMotion();

    // Vanilla's sprint rules (LocalPlayer.aiStep): start while the sprint
    // key is held, moving forward, not sneaking, with more than 6 food;
    // once started, keep going even after the key is let go, until forward
    // movement stops, sneaking starts, food runs low, or the player runs
    // head-on into a wall.
    void UpdateSprinting(bool inputAllowedNow, float forwardInput, bool sneaking);

    // One fixed 1/20s simulation step
    void FixedStep(bool inputAllowedNow);

    // The flying branch of FixedStep: vanilla creative-style movement -
    // yaw-relative X/Y only (pitch ignored), jump rises, sneak descends,
    // velocity set directly each tick rather than accelerated.
    void FixedStepFly(float forwardInput, float rightInput, bool inputAllowedNow);

    // Vanilla's tryToStartFallFlying on the jump key's press edge; tells the server when the elytra opens.
    void TryStartGliding(bool jumpPressed, bool inWater);

    // The gliding branch of FixedStep (LivingEntity.travelFallFlying).
    void FixedStepGlide(glm::vec3 horizontalDir);

    // What every step does last: rocket boosts, the glide's pose, sounds and the eye height.
    void FinishStep(bool sneaking);

    // Vanilla's attached FireworkRocketEntity.tick, which runs after the player's own.
    void ApplyRocketBoosts();

    // An elytra in the chest slot with durability left.
    bool WearsUsableElytra();

    // The look angles in vanilla's convention, degrees.
    float VanillaPitch() const;
    float VanillaYaw() const;

    // `velocity` in full precision, kept from step to step while nothing else writes it.
    glm::dvec3 PreciseVelocity() const;
    void SetPreciseVelocity(const glm::dvec3& value);

    // The gravity attribute, softened by Slow Falling for a body moving at `velocityY`.
    double EffectiveGravity(double velocityY) const;

    // Plays the footstep for the block under the player's feet. Called from
    // FixedStep once enough distance and time have passed since the last one.
    void PlayStepSound();

    // Splash, underwater enter/exit, ambience loop and swim strokes, from
    // this tick's water edges. `enterVelocity` is the velocity before the move.
    void UpdateWaterSounds(bool inWater, glm::vec3 enterVelocity);

    // Falls dropped items one tick under vanilla's item physics. The server
    // only updates them about once a second; this fills the gap, and its
    // next position update corrects any drift.
    void StepDroppedItems();

    // Advances Application's crosshair indicator prev/current pair one tick.
    void UpdateCrosshairProgress();

    // Mainhand item seen by the previous tick, for vanilla's reset of the
    // attack indicator when the held item changes.
    int32_t lastMainhandItemId = 0;
    int ticksSinceStepSound = 0;
    void MoveAxis(glm::vec3& position, glm::vec3& vel, int axis, float delta);

    // How far a move of `delta` along `axis` (0/1/2) can go before the
    // player's AABB hits a collision box
    double SweepAxis(glm::vec3 position, int axis, double delta) const;

    // Whether a player-width box `height` tall at `position` overlaps any
    // collision box (strictly, like SweepAxis).
    bool IntersectsCollision(glm::vec3 position, float height) const;

    // Sneaking on the ground keeps the player from walking off an edge: cuts the horizontal velocity back.
    void BackOffFromEdge(glm::vec3 position, glm::vec3& velocity) const;

    // Float rounding of a double contact coordinate that never ends up past
    // the contact surface. See the definition.
    static float RoundTowardOrigin(double target, bool movingPositive);
};

} // namespace Volcano

#endif
