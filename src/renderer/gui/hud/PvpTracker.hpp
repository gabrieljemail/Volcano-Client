#pragma once
#ifndef VOLCANO_GUI_HUD_PVP_TRACKER_H
#define VOLCANO_GUI_HUD_PVP_TRACKER_H

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include "PvpStats.hpp"

namespace Volcano::GUI {

// What the PvP widgets show of the fight and the server. The network thread reports what packets say, the render
// thread the player's own attacks, and the widgets read it on the render thread. Everything here is something the
// client was told or did anyway: nothing is asked of the server.
// Header-only, so NetworkClient builds without the GUI.
class PvpTracker {
public:
    // ---- Network thread ----

    // A new world: the server says the rest again.
    void Reset()
    {
        std::lock_guard<std::mutex> lock(mutex);
        combo = PvpStats::Combo{};
        reach = PvpStats::Reach{};
        ping.store(0, std::memory_order_relaxed);
    }

    // The server reports `entity` hurt. `direct` is the entity that dealt the damage itself, if it named one.
    void OnHurt(int32_t entity, std::optional<int32_t> direct, int32_t localEntity)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (entity == localEntity)
        {
            combo.Broken();
            return;
        }
        std::optional<bool> byMe;
        if (direct) byMe = *direct == localEntity;
        combo.Hurt(entity, byMe, Now());
    }

    void SetPing(int32_t milliseconds) { ping.store(milliseconds, std::memory_order_relaxed); }
    // The server asks the client to hide coordinates.
    void SetReducedDebugInfo(bool reduced) { reducedDebugInfo.store(reduced, std::memory_order_relaxed); }

    // What the player joined, as they typed it. Empty for a world of their own.
    void SetServer(std::string address)
    {
        std::lock_guard<std::mutex> lock(mutex);
        server = std::move(address);
    }

    // ---- Render thread ----

    // The player attacked `entity`, which the crosshair's ray met `distance` blocks from the eyes.
    void OnAttack(int32_t entity, double distance)
    {
        std::lock_guard<std::mutex> lock(mutex);
        combo.Attacked(entity, Now());
        reach.Hit(distance, Now());
    }

    uint32_t Combo()
    {
        std::lock_guard<std::mutex> lock(mutex);
        return combo.Count(Now());
    }
    // Hundredths of a block, for a few seconds after a hit.
    std::optional<uint32_t> Reach() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return reach.Hundredths(Now());
    }
    int32_t Ping() const { return ping.load(std::memory_order_relaxed); } // 0 until the server measured it.
    bool ReducedDebugInfo() const { return reducedDebugInfo.load(std::memory_order_relaxed); }
    std::string Server() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return server;
    }

    static double Now()
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

private:
    mutable std::mutex mutex;
    PvpStats::Combo combo;
    PvpStats::Reach reach;
    std::string server;
    std::atomic<int32_t> ping{0};
    std::atomic<bool> reducedDebugInfo{false};
};

} // namespace Volcano::GUI

#endif
