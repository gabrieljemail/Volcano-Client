#include "EntityBillboards.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <mutex>
#include <vector>
#include "../../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "../../TickLoop.hpp"
#include "../TextureManager.hpp"
#include "../engine/SceneView.hpp"
#include "../misc/BillboardScene.hpp"
#include "../terrain/OcclusionSnapshot.hpp"
#include "../terrain/models/World.hpp"
#include "EntityScene.hpp"
#include "ExperienceOrbLook.hpp"
#include "FlameLook.hpp"
#include "ItemPickups.hpp"
#include "WorldLight.hpp"
#include "models/Entity.hpp"

namespace Volcano {

namespace {

constexpr float MAX_ORB_DISTANCE = 64.0f;

// One frame's quads, gathered before they are sorted.
class Collector {
public:
    Collector(Application* application, const Engine::SceneView& sceneView, const TextureManager& textures)
        : state(application), scene(sceneView), ticks(application->clientTicks.load(std::memory_order_relaxed)),
          partialTick(application->tickLoop != nullptr ? application->tickLoop->GetPartialTick() : 0.0f),
          orbLayer(textures.GetBillboardLayer("experience_orb")),
          fireLayers{ textures.GetBillboardLayer("fire_0", ticks), textures.GetBillboardLayer("fire_1", ticks) },
          frustum(EntityScene::ExtractFrustumPlanes(sceneView.proj * sceneView.view)),
          occlusionCulling(std::get<bool>(application->config->Get("Graphics.EntityOcclusionCulling", false)))
    {
        const glm::vec3 right(scene.view[0][0], 0.0f, scene.view[2][0]);
        const float length = glm::length(right);
        toCamera = glm::cross(length > 1e-4f ? right / length : glm::vec3(1.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        cameraUp = glm::vec3(scene.view[0][1], scene.view[1][1], scene.view[2][1]);
    }

    void AddOrb(const Entity& entity, const glm::vec3& position)
    {
        const float distance = glm::distance(position, scene.cameraPosition);
        if (!orbLayer || distance > MAX_ORB_DISTANCE) return;
        if (!EntityScene::SphereInFrustum(frustum, position + glm::vec3(0.0f, 0.2f, 0.0f), 0.5f)) return;

        LightSample light;
        if (state->world != nullptr)
        {
            light = state->world->GetLightSample(static_cast<int>(std::floor(position.x)),
                static_cast<int>(std::floor(position.y + ExperienceOrbLook::LIGHT_PROBE_HEIGHT)),
                static_cast<int>(std::floor(position.z)));
        }
        const float block = (std::max)(static_cast<float>(entity.onFire ? 15 : ExperienceOrbLook::BlockLight(light.block)),
            scene.dynamicLights.LevelAt(position - scene.cameraPosition));
        const glm::vec4 pulse = ExperienceOrbLook::Color(entity.AgeTicks(ticks, partialTick));

        Billboard orb;
        orb.position = position + glm::vec3(0.0f, ExperienceOrbLook::LIFT, 0.0f) + cameraUp * ExperienceOrbLook::CENTRE;
        orb.size = ExperienceOrbLook::SIZE;
        orb.color = glm::vec4(glm::vec3(pulse) * WorldLight::Brightness(scene, light.sky, block), pulse.a);
        orb.uv = ExperienceOrbLook::IconUv(ExperienceOrbLook::Icon(entity.experienceValue));
        orb.fog = FogOver(position);
        orb.layer = *orbLayer;
        quads.push_back({ distance, orb });
    }

    void AddFlames(const glm::vec3& position, float width, float height)
    {
        if (!fireLayers[0] || !fireLayers[1]) return;
        const glm::vec3 center = position + glm::vec3(0.0f, height * 0.5f, 0.0f);
        if (!EntityScene::SphereInFrustum(frustum, center, height * 0.5f + width * 2.0f)) return;

        const float distance = glm::distance(position, scene.cameraPosition);
        FlameLook::Layers(width, height, layers);
        for (auto layer = layers.rbegin(); layer != layers.rend(); ++layer) // Each layer is behind the one before it.
        {
            Billboard flame;
            flame.position = position + toCamera * layer->toCamera
                + glm::vec3(0.0f, layer->bottom + layer->height * 0.5f, 0.0f);
            flame.size = layer->width;
            flame.height = layer->height;
            if (layer->mirrored) flame.uv = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
            flame.layer = *fireLayers[layer->secondTexture ? 1 : 0];
            flame.fog = FogOver(position);
            flame.constraint = BillboardConstraint::Vertical;
            quads.push_back({ distance, flame });
        }
    }

    void AddEntity(uint32_t id, const Entity& entity, std::chrono::steady_clock::time_point now)
    {
        if (!entity.visible || (!entity.onFire && !entity.IsExperienceOrb())) return;
        const PlayerEntity* player = state->FindPlayerEntity(id);
        if (player != nullptr && player->IsSpectator()) return;

        const glm::vec3 position = EntityScene::RenderPositionOf(state, entity, now);
        const float height = player != nullptr
            ? PlayerHeight(player->IsCrouching(), player->IsSwimming() || player->IsGliding()) : entity.boundingBox.y;
        if (player == nullptr && occlusionCulling
            && occlusionSnapshot.IsEntityOccluded(position, entity.boundingBox.x, entity.boundingBox.y)) return;

        if (entity.IsExperienceOrb()) AddOrb(entity, position);
        if (entity.onFire) AddFlames(position, entity.boundingBox.x, height);
    }

    // The local player has no entity of their own. Their flames show in third person only.
    void AddLocalPlayer()
    {
        if (!state->localOnFire.load(std::memory_order_relaxed) || !state->worldReady.load()) return;
        if (state->player == nullptr || state->tickLoop == nullptr) return;
        if (state->player->camera.IsFirstPerson() || state->localGameMode.load() == 3) return;
        const TickLoop::MovementSnapshot movement = state->tickLoop->GetMovementSnapshot();
        const bool lying = movement.mode == MoveMode::SwimSprint || movement.gliding;
        AddFlames(state->tickLoop->GetRenderPosition(), Player::HALF_WIDTH * 2.0f,
            PlayerHeight(state->tickLoop->IsSneaking(), lying));
    }

    void Submit(BillboardScene& out)
    {
        std::stable_sort(quads.begin(), quads.end(),
            [](const Quad& a, const Quad& b) { return a.distance > b.distance; });
        const size_t skipped = quads.size() > BillboardScene::MAX_BILLBOARDS ? quads.size() - BillboardScene::MAX_BILLBOARDS : 0;
        for (size_t i = skipped; i < quads.size(); i++) out.Add(quads[i].billboard, scene.cameraPosition);
    }

private:
    struct Quad {
        float distance;
        Billboard billboard;
    };

    glm::vec4 FogOver(const glm::vec3& position) const
    {
        return glm::vec4(scene.skyColor, scene.FogAt(position - scene.cameraPosition));
    }

    // Vanilla's box for a player standing, crouching, or swimming and gliding.
    static float PlayerHeight(bool crouching, bool lying) { return lying ? 0.6f : crouching ? 1.5f : Player::HEIGHT; }

    Application* state;
    const Engine::SceneView& scene;
    uint64_t ticks;
    float partialTick;
    std::optional<uint16_t> orbLayer;
    std::array<std::optional<uint16_t>, 2> fireLayers;
    std::array<glm::vec4, 4> frustum;
    bool occlusionCulling;
    glm::vec3 toCamera; // Horizontal.
    glm::vec3 cameraUp;
    std::vector<FlameLook::Layer> layers;
    std::vector<Quad> quads;
};

} // namespace

void EntityBillboards::Collect(Application* state, const Engine::SceneView& scene, const TextureManager* textures,
    BillboardScene& out)
{
    if (scene.menuBackground || textures == nullptr) return;

    Collector collector(state, scene, *textures);
    const auto now = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(state->entitiesMutex);
        const uint32_t localId = static_cast<uint32_t>(state->localEntityId.load());
        state->ForEachEntity([&](uint32_t id, const Entity& entity)
        {
            if (id != localId) collector.AddEntity(id, entity, now);
        });
        if (state->itemPickups != nullptr)
        {
            state->itemPickups->ForEachFlying([&](uint32_t id, const Entity& entity) { collector.AddEntity(id, entity, now); });
        }
    }
    collector.AddLocalPlayer();
    collector.Submit(out);
}

} // namespace Volcano
