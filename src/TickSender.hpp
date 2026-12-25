#pragma once
#ifndef VOLCANO_TICK_SENDER_H
#define VOLCANO_TICK_SENDER_H

#include <chrono>
#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "game/MovementReporter.hpp"

namespace Volcano {

// Queues the packets that close each client tick. TickLoop calls it right
// after the tick's physics, on the same thread, so every tick reports exactly
// one step.
class TickSender {
public:
    explicit TickSender(Application* state) : state(state) {}

    // After a simulation step.
    void Send();

    // Instead of Send while there is no world to stand in: keeps the tick
    // marker going at 20 Hz.
    void Idle();

private:
    Application* state;
    MovementReporter reporter;
    bool playerLoadedSent = false;
    std::chrono::steady_clock::time_point nextIdleTick;

    MovementSample Sample() const;
    void ReportHeldSlot(Connection& connection);
};

} // namespace Volcano

#endif
