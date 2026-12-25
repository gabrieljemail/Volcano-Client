#include "EntityScene.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <mutex>
#include <glm/gtc/matrix_transform.hpp>
#include "../../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "../../TickLoop.hpp"
#include "../../inventory/ItemRegistry.hpp"
#include "../engine/SceneView.hpp"
#include "../misc/ItemModel.hpp"
#include "../terrain/OcclusionSnapshot.hpp"
#include "../terrain/models/World.hpp"
#include "DroppedItemLook.hpp"
#include "ItemPickups.hpp"
#include "WorldLight.hpp"
#include "models/Entity.hpp"
#include "models/EntityRegistry.hpp"

namespace Volcano::EntityScene {

namespace {

// An item entity as it is drawn, copied out from under entitiesMutex.
struct Drop {
    glm::vec3 position;
    const std::string* item; // Registry name, which outlives the frame.
    int amount;
    int64_t seed;
    float age;
    float bobOffset;
    bool glint;
    bool onFire;
};

struct Thrown {
    glm::vec3 position;
    const char* item;
    float height;
    bool onFire;
};

// An item in an item frame: still, flat against the wall. `facing` is Entity::frameFacing.
struct Framed {
    glm::vec3 position;
    const std::string* item;
    int facing;
};

// The frame's space: x to the picture's right, y up, z out of the wall.
glm::mat4 FramePlacement(const glm::vec3& position, int facing)
{
    static const glm::vec3 FACING[6] = {
        { 0.0f, -1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, { 0.0f, 0.0f, -1.0f },
        { 0.0f, 0.0f, 1.0f }, { -1.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f },
    };
    constexpr float IN_FRONT = 0.03125f;
    const glm::vec3 out = FACING[facing];
    const glm::vec3 up = facing < 2 ? glm::vec3(0.0f, 0.0f, -1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
    return glm::mat4(glm::vec4(glm::cross(up, out), 0.0f), glm::vec4(up, 0.0f), glm::vec4(out, 0.0f),
        glm::vec4(position + out * IN_FRONT, 1.0f));
}

// How much light to take off an item standing in this block; a burning one is lit by its own flames.
float DarknessAt(Application* state, const Engine::SceneView& scene, const glm::vec3& position, float probeHeight, bool onFire)
{
    if (state->world == nullptr) return 0.0f;
    const LightSample light = state->world->GetLightSample(static_cast<int>(std::floor(position.x)),
        static_cast<int>(std::floor(position.y + probeHeight)), static_cast<int>(std::floor(position.z)));
    const float block = std::max(static_cast<float>(onFire ? 15 : light.block),
        scene.dynamicLights.LevelAt(position + glm::vec3(0.0f, probeHeight, 0.0f) - scene.cameraPosition));
    return 1.0f - WorldLight::Brightness(scene, light.sky, block);
}

} // namespace

void CollectWorldItems(Application* state, const Engine::SceneView& scene, const TextureManager* textures,
    std::vector<WorldItemDraw>& out)
{
    constexpr float MAX_DISTANCE = 64.0f;
    constexpr float CULL_RADIUS = 1.0f; // The bob, the model and the scatter of a full stack.
    out.clear();
    if (scene.menuBackground || textures == nullptr) return;

    std::vector<Drop> drops;
    std::vector<Thrown> thrown;
    std::vector<Framed> framed;
    const auto now = std::chrono::steady_clock::now();
    const uint64_t ticks = state->clientTicks.load(std::memory_order_relaxed);
    const float partialTick = state->tickLoop != nullptr ? state->tickLoop->GetPartialTick() : 0.0f;
    const bool occlusionCulling = std::get<bool>(state->config->Get("Graphics.EntityOcclusionCulling", false));
    const std::array<glm::vec4, 4> frustum = ExtractFrustumPlanes(scene.proj * scene.view);

    auto collect = [&](uint32_t id, const Entity& entity)
    {
        const EntityRegistry::EntityTypeInfo* info = EntityRegistry::Lookup(entity.type);
        const char* thrownItem = info != nullptr ? EntityRegistry::ThrownItemName(info->name) : nullptr;
        const bool isDrop = !entity.itemStack.IsEmpty();
        const bool isFramed = entity.itemId != 0 && entity.mapId < 0 && entity.frameFacing >= 0 && entity.frameFacing < 6;
        if ((!isDrop && !isFramed && thrownItem == nullptr) || !entity.visible) return;

        const glm::vec3 position = RenderPositionOf(state, entity, now);
        if (glm::distance(position, scene.cameraPosition) > MAX_DISTANCE) return;
        if (!SphereInFrustum(frustum, position + glm::vec3(0.0f, 0.25f, 0.0f), CULL_RADIUS)) return;
        if (occlusionCulling && occlusionSnapshot.IsEntityOccluded(position, entity.boundingBox.x, entity.boundingBox.y)) return;
        if (thrownItem != nullptr)
        {
            thrown.push_back({ position, thrownItem, entity.boundingBox.y, entity.onFire });
            return;
        }

        if (isFramed)
        {
            const ItemRegistry::ItemTypeInfo* item = ItemRegistry::Lookup(entity.itemId);
            if (item != nullptr) framed.push_back({ position, &item->name, entity.frameFacing });
            return;
        }

        const ItemStack& stack = entity.itemStack;
        const std::string* item = HeldItemName(stack);
        if (item == nullptr) return;
        drops.push_back({ position, item, DroppedItemLook::RenderedAmount(stack.count),
            static_cast<int64_t>(stack.itemId) + std::max<int64_t>(stack.damage, 0),
            entity.AgeTicks(ticks, partialTick), DroppedItemLook::BobOffset(id), stack.glint, entity.onFire });
    };
    {
        std::lock_guard<std::mutex> lock(state->entitiesMutex);
        state->ForEachEntity(collect);
        if (state->itemPickups != nullptr) state->itemPickups->ForEachFlying(collect);
    }

    // Thrown items face the camera: the inverse of the view's rotation turns the sprite to look back down the ray.
    const glm::mat4 facing(glm::transpose(glm::mat3(scene.view)));
    for (const Thrown& item : thrown)
    {
        const glm::vec3 middle(0.0f, item.height * 0.5f, 0.0f);
        out.push_back({ item.item, glm::translate(glm::mat4(1.0f), item.position + middle) * facing,
            DarknessAt(state, scene, item.position, item.height * 0.85f, item.onFire), false });
    }

    for (const Framed& item : framed)
    {
        const ItemModel* model = ItemModel::ForItem(*item.item, *textures);
        if (model == nullptr) continue;
        const ItemModel::GroundBox& box = model->GetGroundBox();
        out.push_back({ *item.item, glm::translate(FramePlacement(item.position, item.facing), (box.low + box.high) * -0.5f),
            DarknessAt(state, scene, item.position, 0.0f, false), false });
    }

    for (const Drop& drop : drops)
    {
        const ItemModel* model = ItemModel::ForItem(*drop.item, *textures);
        if (model == nullptr) continue;
        const ItemModel::GroundBox& box = model->GetGroundBox();
        const glm::mat4 placement = DroppedItemLook::Placement(drop.position, drop.age, drop.bobOffset, box.low.y);
        const DroppedItemLook::Copies copies = DroppedItemLook::CopyOffsets(drop.amount, drop.seed, box.high.z - box.low.z);
        const float darkness = DarknessAt(state, scene, drop.position, DroppedItemLook::LIGHT_PROBE_HEIGHT, drop.onFire);
        for (size_t i = 0; i < copies.count; i++)
        {
            out.push_back({ *drop.item, glm::translate(placement, copies.offsets[i]), darkness, drop.glint });
        }
    }
}

} // namespace Volcano::EntityScene
