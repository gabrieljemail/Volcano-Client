#pragma once
#ifndef VOLCANO_SERVER_SWITCH_TRANSITION_H
#define VOLCANO_SERVER_SWITCH_TRANSITION_H

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>
#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif

namespace Volcano {

// What the player sees while a proxy moves them to another server (Transfer, or Start Configuration): the last frame of
// the old world, blurred, with the connection status over it, and then a fade to the new world once it has loaded,
// instead of the menu panorama. This class holds the state; ServerSwitchScreen draws it.
//
// Threads: Begin runs on NetworkThread and waits (briefly) for the render thread to hand over the frame. NotifyWorldReady and
// Cancel run on the main thread, everything the screen reads is render thread.
class ServerSwitchTransition {
public:
    explicit ServerSwitchTransition(Application* state) : state(state) {}

    // A switch is starting. Captures the world's last frame (a no-op if one is already showing, so a Transfer that
    // follows a Start Configuration keeps the same picture). Call before the world is cleared.
    void Begin();

    // The new world is ready: the overlay fades out.
    void NotifyWorldReady();

    // The switch failed or ended: drop the overlay at once.
    void Cancel();

    // The screen's fade reached zero.
    void Finish();

    bool IsActive() const { return active.load(); }
    bool IsWorldReady() const { return worldReady.load(); }

    // The blurred frame as RGBA, small; the screen stretches it over the window. False if none was captured.
    bool GetSnapshot(std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height) const;

    // Counts up with every Begin, so the screen can tell a new switch from a rebuild.
    uint32_t Generation() const { return generation.load(); }

private:
    void Store(std::vector<uint8_t> rgba, uint32_t width, uint32_t height);

    Application* state;
    std::atomic<bool> active{false};
    std::atomic<bool> worldReady{false};
    std::atomic<bool> captured{false};
    std::atomic<uint32_t> generation{0};

    // Written by the render thread (the capture sink), read by the screen, also on the render thread; Begin only waits on `captured`.
    std::vector<uint8_t> blurred;
    uint32_t blurredWidth = 0;
    uint32_t blurredHeight = 0;
    mutable std::mutex blurredMutex;
};

} // namespace Volcano

#endif
