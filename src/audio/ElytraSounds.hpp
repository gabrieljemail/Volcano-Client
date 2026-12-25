// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/sound_engine.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_ELYTRA_SOUNDS_H
#define VOLCANO_ELYTRA_SOUNDS_H

#include <string>
#include <glm/glm.hpp>

namespace Volcano {

struct Application;

// The wind of the local player's own glide (vanilla's ElytraOnPlayerSoundInstance) and the thud of flying into a
// wall. Owned by TickLoop and used on its thread only.
class ElytraSounds {
public:
    explicit ElytraSounds(Application* state) : state(state) {}

    // Once per tick, with the velocity in blocks per tick.
    void Tick(bool gliding, const glm::dvec3& velocity);
    void Stop();

    // `damage` as ElytraFlight::WallHitDamage; nothing is heard at 0 or below.
    void PlayWallHit(float damage);

    // The loop's volume `ticks` after its start, before the settings' volumes.
    static float LoopVolume(int ticks, double speedSquared);
    static float LoopPitch(float volume);

private:
    Application* state;
    bool playing = false;
    bool wasGliding = false;
    int ticks = 0;

    void Play(const std::string& name, float volume, bool loop);
    float CategoryVolume() const;
};

} // namespace Volcano

#endif
