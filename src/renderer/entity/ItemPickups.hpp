// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/entities/pickups.rs, crates/horizon-client/src/game/network/remote/apply_packet.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_ITEM_PICKUPS_H
#define VOLCANO_ITEM_PICKUPS_H

#include <cstdint>
#include <functional>
#include <glm/glm.hpp>

namespace Volcano {

struct Application;
struct Entity;

// Take Item Entity: the sound and the three-tick flight into whoever took it. Holds nothing itself; the flights live in
// Application::takenEntities, under entitiesMutex.
class ItemPickups {
public:
    explicit ItemPickups(Application* application) : state(application) {}

    // Handles the packet (network thread). Takes entitiesMutex.
    void Take(uint32_t takenId, uint32_t collectorId, int32_t amount);

    // One client tick, after the player has moved. Takes entitiesMutex.
    void Tick();

    // Every entity in flight, placed where it is this frame. Caller holds entitiesMutex.
    void ForEachFlying(const std::function<void(uint32_t id, const Entity& entity)>& visit);

private:
    glm::vec3 CollectorTarget(uint32_t collectorId, const glm::vec3& fallback) const;
    void PlaySound(const glm::vec3& position, bool isOrb) const;

    Application* state;
};

} // namespace Volcano

#endif
