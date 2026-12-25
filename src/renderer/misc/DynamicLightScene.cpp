// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/interface/dynamic_lights.rs, crates/horizon-client-render/src/dynamic_light.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "DynamicLightScene.hpp"
#include <algorithm>
#include <chrono>
#include <mutex>
#include "../../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "../../TickLoop.hpp"
#include "../../inventory/ItemRegistry.hpp"
#include "../engine/SceneView.hpp"
#include "../entity/EntityScene.hpp"
#include "../entity/models/Entity.hpp"
#include "../terrain/models/BlockRegistry.hpp"

namespace Volcano {

int DynamicLightScene::ItemLevel(const ItemStack& stack)
{
    if (stack.IsEmpty()) return 0;
    const ItemRegistry::ItemTypeInfo* item = ItemRegistry::Lookup(stack.itemId);
    if (item == nullptr) return 0;
    if (item->name == "lava_bucket") return 15; // Glows as lava does.

    // Looked up each time, so a resource reload needs no cache to clear.
    const int32_t stateId = BlockRegistry::DefaultStateIdForName(item->name);
    return stateId < 0 ? 0 : BlockRegistry::ResolveStateId(stateId).lightEmission;
}

void DynamicLightScene::Collect(Application* state, Engine::SceneView& scene)
{
    scene.dynamicLights = {};
    if (scene.menuBackground || !std::get<bool>(state->config->Get("Graphics.DynamicLights", false))) return;

    DynamicLightSet& lights = scene.dynamicLights;
    const glm::vec3 camera = scene.cameraPosition;

    // The local player has no entity of their own.
    if (state->tickLoop != nullptr && state->localGameMode.load() != 3)
    {
        int level = state->localOnFire.load(std::memory_order_relaxed) ? DynamicLightSet::BURNING : 0;
        {
            std::lock_guard<std::mutex> lock(state->inventory.mutex);
            level = (std::max)({ level,
                ItemLevel(state->inventory.hotbar.Get(state->inventory.selectedHotbarSlot)),
                ItemLevel(state->inventory.offhand.Get(0)) });
        }
        lights.Add(state->tickLoop->GetRenderPosition() + glm::vec3(0.0f, 1.2f, 0.0f), camera, level);
    }

    const auto now = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(state->entitiesMutex);
    state->ForEachEntity([&](uint32_t id, const Entity& entity)
    {
        const PlayerEntity* player = state->FindPlayerEntity(id);
        if (player != nullptr && player->IsSpectator()) return;

        const bool dropped = !entity.itemStack.IsEmpty();
        int level = entity.onFire ? DynamicLightSet::BURNING : 0;
        level = (std::max)({ level, ItemLevel(entity.itemStack),
            ItemLevel(entity.GetEquipment(EquipmentSlot::MainHand)),
            ItemLevel(entity.GetEquipment(EquipmentSlot::OffHand)) });
        if (level == 0) return;

        const float height = dropped ? 0.25f : entity.boundingBox.y * 0.6f;
        const glm::vec3 position = EntityScene::RenderPositionOf(state, entity, now);
        lights.Add(position + glm::vec3(0.0f, height, 0.0f), camera, level);
    });
}

} // namespace Volcano
