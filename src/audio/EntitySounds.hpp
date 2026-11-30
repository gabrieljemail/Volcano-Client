#pragma once
#ifndef VOLCANO_ENTITY_SOUNDS_H
#define VOLCANO_ENTITY_SOUNDS_H

#include <string>
#include "SoundCategory.hpp"
#include "../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "../Application.hpp"
#endif

namespace Volcano {

// Entity voice sounds. The registry indexes raw .ogg files, so an entity's
// hurt sound is found by folder: damage/hit for players, mob/<name>/hurt for mobs.
class EntitySounds {
public:
    explicit EntitySounds(Application* state) : state(state) {}

    // `entityName` is the EntityRegistry name ("player", "zombie", ...).
    // `distance` is from the listener in blocks; sounds fade out by 16.
    // Mobs are Hostile or Neutral by `category`; a player is always Players.
    void PlayHurt(const std::string& entityName, float distance,
        SoundCategory category = SoundCategory::Neutral);

private:
    Application* state;
};

} // namespace Volcano

#endif
