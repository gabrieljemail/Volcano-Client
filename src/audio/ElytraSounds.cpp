// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/sound_engine.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "ElytraSounds.hpp"
#include <algorithm>
#include "../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "../Application.hpp"
#endif
#include "AudioManager.hpp"
#include "SoundCategory.hpp"
#include "SoundRegistry.hpp"

namespace Volcano {

namespace {
    const std::string LOOP_NAME = "minecraft:item/elytra/elytra_loop";
    constexpr float LOOP_FILE_VOLUME = 0.6f; // The sound's own volume in vanilla's sounds.json.
    constexpr int SILENT_TICKS = 20;         // Silent this long, then as long again to fade in.
}

float ElytraSounds::LoopVolume(int ticks, double speedSquared)
{
    const float speed = static_cast<float>(speedSquared);
    float volume = speed >= 1.0e-7f ? std::clamp(speed / 4.0f, 0.0f, 1.0f) : 0.0f;
    if (ticks < SILENT_TICKS) volume = 0.0f;
    else if (ticks < SILENT_TICKS * 2) volume *= static_cast<float>(ticks - SILENT_TICKS) / 20.0f;
    return volume;
}

float ElytraSounds::LoopPitch(float volume)
{
    return volume > 0.8f ? 1.0f + (volume - 0.8f) : 1.0f;
}

void ElytraSounds::Tick(bool gliding, const glm::dvec3& velocity)
{
    if (state->audioManager == nullptr) return;

    if (gliding && !wasGliding)
    {
        ticks = 0;
        if (!playing) Play(LOOP_NAME, 0.0f, true);
        playing = true;
    }
    wasGliding = gliding;
    if (!playing) return;

    ticks++;
    if (ticks > SILENT_TICKS && !gliding)
    {
        Stop();
        return;
    }

    const double speedSquared = velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z;
    const float volume = LoopVolume(ticks, speedSquared);
    state->audioManager->SetSoundVolume(LOOP_NAME, volume * LOOP_FILE_VOLUME * CategoryVolume());
    state->audioManager->SetSoundPitch(LOOP_NAME, LoopPitch(volume));
}

void ElytraSounds::Stop()
{
    wasGliding = false;
    if (!playing) return;
    playing = false;
    if (state->audioManager != nullptr) state->audioManager->StopSound(LOOP_NAME);
}

void ElytraSounds::PlayWallHit(float damage)
{
    if (damage <= 0.0f) return;
    Play(static_cast<int>(damage) > 4 ? "minecraft:damage/fallbig" : "minecraft:damage/fallsmall", CategoryVolume(), false);
}

void ElytraSounds::Play(const std::string& name, float volume, bool loop)
{
    if (state->audioManager == nullptr || state->soundRegistry == nullptr) return;
    state->soundRegistry->Play(state->audioManager, name, volume, 1.0f, loop);
}

float ElytraSounds::CategoryVolume() const
{
    return SoundCategories::Volume(state->config, SoundCategory::Players);
}

} // namespace Volcano
