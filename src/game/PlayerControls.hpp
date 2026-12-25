#pragma once
#ifndef VOLCANO_PLAYER_CONTROLS_H
#define VOLCANO_PLAYER_CONTROLS_H

#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "DropKey.hpp"
#include "PlayerInput.hpp"

namespace Volcano {

// Acts on a PlayerInput: flight, hotbar, dropping, looking, interacting and
// the movement TickLoop simulates.
class PlayerControls {
public:
    explicit PlayerControls(Application* state) : state(state) {}

    void Apply(const PlayerInput& input);

private:
    Application* state;
    DropKeyTracker dropKey;

    void SelectHotbarSlot(const PlayerInput& input);
    void DropHeldItem(const PlayerInput& input);
};

} // namespace Volcano

#endif
