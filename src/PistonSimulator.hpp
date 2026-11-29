#pragma once
#ifndef VOLCANO_PISTON_SIMULATOR_H
#define VOLCANO_PISTON_SIMULATOR_H

#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>
#include <glm/glm.hpp>
#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif

namespace Volcano {

// Client-side piston pushing, as vanilla's PistonMovingBlockEntity does it:
// a Block Action packet starts a two-tick motion, and each tick every
// moving_piston block in it shoves the player along the motion. Which cells
// move comes from the world (the server's moving_piston blocks); the moved
// block itself is approximated by a full cube, and slime launching is not done.
//
// Threads: OnBlockEvent runs on NetworkThread, Step on RenderThread (from
// TickLoop::FixedStep). Both only touch the motion list under motionsMutex.
class PistonSimulator {
public:
    explicit PistonSimulator(Application* state) : state(state) {}

    // Block Action for a piston. `action` 0 extends, 1 and 2 retract;
    // `direction` is 0-5 as down, up, north, south, west, east.
    void OnBlockEvent(glm::ivec3 position, uint8_t action, uint8_t direction);

    // Advances every motion one tick and pushes the box (min/max corners)
    // out of the way of what moves. `move(axis, amount)` applies a push to the
    // player, clamped by the world, and returns how far it really went.
    void Step(glm::dvec3 boxMin, glm::dvec3 boxMax, const std::function<double(int axis, double amount)>& move);

private:
    struct Motion
    {
        glm::ivec3 pistonPosition{0};
        int facing = 0;        // Index into the direction order above.
        bool extending = true;
        int age = 0;           // Ticks stepped so far; the motion lasts two.
    };

    Application* state;

    // Written by NetworkThread (OnBlockEvent), read and aged by RenderThread (Step).
    std::vector<Motion> motions;
    std::mutex motionsMutex;
};

} // namespace Volcano

#endif
