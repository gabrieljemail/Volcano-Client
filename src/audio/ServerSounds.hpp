#pragma once
#ifndef VOLCANO_SERVER_SOUNDS_H
#define VOLCANO_SERVER_SOUNDS_H

#include <cstdint>
#include <string>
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

// The event name for a registry id ("entity.player.hurt"), or empty for an id that isn't known (minecraft-data has no
// sounds.json for this version, or it is newer than the table).
std::string NameOf(int32_t soundId);

// Plays `event` ("entity.player.hurt" or "minecraft:entity.player.hurt") at `position`, quieter with distance from the
// listener (volume above 1 carries further, as in vanilla); `volume` and `pitch` are the packet's. The sound is not
// panned; it is scaled by the volume of the packet's `category`. False if the event is unknown or out of earshot.
bool PlayAt(Application* state, const std::string& event, const glm::dvec3& position, float volume, float pitch,
    SoundCategory category);

// Forgets the event tables so the next sound reads them again (after a resource reload: a pack can add events).
void Reload();

} // namespace Volcano::ServerSounds

#endif
