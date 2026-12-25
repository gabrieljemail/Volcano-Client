// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/entities/pickups.rs, crates/horizon-client/src/game/network/remote/apply_packet.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "ItemPickups.hpp"
#include <algorithm>
#include <chrono>
#include <mutex>
#include <random>
#include <string>
#include "../../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "../../TickLoop.hpp"
#include "../../audio/ServerSounds.hpp"
#include "EntityScene.hpp"
#include "PickupFlight.hpp"
#include "models/EntityRegistry.hpp"
#include "models/TakenEntity.hpp"

namespace Volcano {

namespace {

constexpr auto ONE_TICK = std::chrono::milliseconds(50);

// Eye heights vanilla sets by hand for the mobs that pick things up; the rest have 0.85 of their height.
float EyeHeightOf(const std::string& name, float height)
{
    if (name == "villager" || name == "wandering_trader") return 1.62f;
    if (name == "zombie" || name == "husk" || name == "drowned" || name == "zombie_villager") return 1.74f;
    if (name == "skeleton" || name == "stray" || name == "bogged") return 1.74f;
    if (name == "wither_skeleton") return 2.1f;
    if (name == "piglin" || name == "piglin_brute" || name == "zombified_piglin") return 1.79f;
    if (name == "fox") return 0.4f;
    if (name == "allay") return 0.36f;
    if (name == "dolphin") return 0.3f;
    return height * 0.85f;
}

float EyeHeightOf(const PlayerEntity& player)
{
    if (player.IsSwimming()) return 0.4f;
    return player.IsCrouching() ? 1.27f : 1.62f;
}

} // namespace

void ItemPickups::Take(uint32_t takenId, uint32_t collectorId, int32_t amount)
{
    glm::vec3 position;
    bool isOrb = false;
    {
        std::lock_guard<std::mutex> lock(state->entitiesMutex);
        auto found = state->entities.find(takenId);
        if (found == state->entities.end()) return;
        Entity& entity = found->second;
        position = entity.position;
        isOrb = entity.IsExperienceOrb();

        // The flight shows the entity as it was: the whole stack, at the end of this tick, its bob and spin stopped.
        TakenEntity taken;
        taken.entity = entity;
        taken.entity.frozenAge = entity.AgeTicks(state->clientTicks.load(std::memory_order_relaxed), 1.0f);
        taken.entity.correction = glm::vec3(0.0f);
        taken.entity.vehicleId = -1;
        taken.entity.passengers.clear();
        taken.collectorId = collectorId;
        const glm::vec3 start = EntityScene::RenderPositionOf(state, entity, std::chrono::steady_clock::now() + ONE_TICK);
        taken.flight = PickupFlight(start, CollectorTarget(collectorId, start));
        state->takenEntities.push_back(std::move(taken));

        // An orb stays: the server may still hold merged ones in it. A stack stays with what is left of it.
        const EntityRegistry::EntityTypeInfo* info = EntityRegistry::Lookup(entity.type);
        bool remove = !isOrb;
        if (info != nullptr && info->name == "item")
        {
            const int32_t left = static_cast<int32_t>(entity.itemStack.count) - amount;
            entity.itemStack.count = static_cast<uint8_t>(std::clamp(left, 0, 255));
            remove = entity.itemStack.IsEmpty();
        }
        if (remove)
        {
            Entity* vehicle = entity.IsPassenger() ? state->FindEntity(static_cast<uint32_t>(entity.vehicleId)) : nullptr;
            if (vehicle != nullptr) std::erase(vehicle->passengers, takenId);
            state->entities.erase(found);
        }
    }
    PlaySound(position, isOrb);
}

void ItemPickups::Tick()
{
    std::lock_guard<std::mutex> lock(state->entitiesMutex);
    std::vector<TakenEntity>& flying = state->takenEntities;
    for (size_t i = 0; i < flying.size();)
    {
        TakenEntity& taken = flying[i];
        if (!taken.started) taken.started = true;
        else if (!taken.flight.Step(CollectorTarget(taken.collectorId, taken.flight.target)))
        {
            flying.erase(flying.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        i++;
    }
}

void ItemPickups::ForEachFlying(const std::function<void(uint32_t id, const Entity& entity)>& visit)
{
    if (state->takenEntities.empty()) return;
    const float partialTick = state->tickLoop != nullptr ? state->tickLoop->GetPartialTick() : 0.0f;
    for (TakenEntity& taken : state->takenEntities)
    {
        if (!taken.started) continue;
        taken.entity.position = taken.entity.previousPosition = taken.flight.Position(partialTick);
        visit(taken.entity.id, taken.entity);
    }
}

// Us for our own id and, as vanilla does, for a collector this client doesn't know. `fallback` keeps the last target
// of a collector that has since left.
glm::vec3 ItemPickups::CollectorTarget(uint32_t collectorId, const glm::vec3& fallback) const
{
    const bool local = static_cast<int32_t>(collectorId) == state->localEntityId.load();
    if (const PlayerEntity* player = local ? nullptr : state->FindPlayerEntity(collectorId))
    {
        return PickupFlight::TargetOn(player->InterpolatedPosition(std::chrono::steady_clock::now()), EyeHeightOf(*player));
    }
    if (const Entity* mob = local ? nullptr : state->FindEntity(collectorId))
    {
        const EntityRegistry::EntityTypeInfo* info = EntityRegistry::Lookup(mob->type);
        const float eye = info != nullptr ? EyeHeightOf(info->name, mob->boundingBox.y) : mob->boundingBox.y * 0.85f;
        return PickupFlight::TargetOn(mob->InterpolatedPosition(std::chrono::steady_clock::now()), eye);
    }
    if (state->player == nullptr) return fallback;
    return PickupFlight::TargetOn(state->player->GetPosition(),
        state->player->camera.eyeHeight.load(std::memory_order_relaxed));
}

void ItemPickups::PlaySound(const glm::vec3& position, bool isOrb) const
{
    static thread_local std::mt19937 generator{ std::random_device{}() };
    std::uniform_real_distribution<float> roll(0.0f, 1.0f);
    const float spread = roll(generator) - roll(generator);
    if (isOrb)
    {
        ServerSounds::PlayAt(state, "entity.experience_orb.pickup", position, 0.1f, spread * 0.35f + 0.9f,
            SoundCategory::Players);
        return;
    }
    ServerSounds::PlayAt(state, "entity.item.pickup", position, 0.2f, spread * 1.4f + 2.0f, SoundCategory::Players);
}

} // namespace Volcano
