#pragma once
#ifndef VOLCANO_SERVER_SOUNDS_H
#define VOLCANO_SERVER_SOUNDS_H

#include <cstdint>
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include "SoundCategory.hpp"
#include "../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "../Application.hpp"
#endif

namespace Volcano::ServerSounds {

// The sound events a server asks the client to play (Sound Effect and Entity Sound Effect). A server names one by its
// registry id or inline by name; the id is turned into a name with minecraft-data's sounds.json, and the name into
// the resource pack's sound files with assets/minecraft/sounds.json (several variants, each with its own volume and
// pitch, chosen by weight).

// The event name for a registry id ("entity.player.hurt"), or empty for an id that isn't known. The server's own
// sound_event registry (synced in Configuration, translated by ViaVersion for older backends) is preferred; the
// bundled minecraft-data table is the fallback when the server sent none.
std::string NameOf(int32_t soundId);

// One entry of the server's minecraft:sound_event registry, in registry order. `range` is the fixed audible range in
// blocks, or negative when the event attenuates with volume (vanilla's getRange: fixed range, else 16 * volume).
struct SoundEventEntry {
    std::string name;
    float range = -1.0f;
};

// Replaces the server's sound_event registry with what its Registry Data packet listed. Called on each connection.
void SetRegistry(const std::vector<SoundEventEntry>& entries);
void ClearRegistry();

// The fixed range of `event` in blocks, or negative when it attenuates with volume or is unknown.
float FixedRangeOf(const std::string& event);

// Plays `event` ("entity.player.hurt" or "minecraft:entity.player.hurt") at `position`, quieter with distance from the
// listener (volume above 1 carries further, as in vanilla); `volume` and `pitch` are the packet's. `fixedRange`, when
// not negative, replaces the volume-scaled range (vanilla's fixed-range sound events). The sound is not panned; it is
// scaled by the volume of the packet's `category`. False if the event is unknown or out of earshot.
bool PlayAt(Application* state, const std::string& event, const glm::dvec3& position, float volume, float pitch,
    SoundCategory category, float fixedRange = -1.0f);

// Plays `event` ("ui.toast.in") as the interface's own sound: not positioned, scaled by the master volume only.
bool PlayUi(Application* state, const std::string& event, float volume = 1.0f, float pitch = 1.0f);

// Forgets the event tables so the next sound reads them again (after a resource reload: a pack can add events).
void Reload();

} // namespace Volcano::ServerSounds

#endif
