// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/interface/fov.rs, crates/horizon-client-render/src/camera.rs, crates/horizon-client-render/src/fog.rs, crates/horizon-client-render/src/screen_effects.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "CameraEffects.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>
#include <variant>
#include "../../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "../../Application.hpp"
#endif
#include "../../FluidQuery.hpp"
#include "../../TickLoop.hpp"
#include "../../inventory/ItemBehavior.hpp"
#include "../../inventory/ItemRegistry.hpp"
#include "../BiomeRegistry.hpp"
#include "../gui/models/HudState.hpp"
#include "../terrain/DimensionTypes.hpp"

namespace Volcano {

namespace {

constexpr float TICK_SECONDS = 0.05f;
constexpr float NEAR_PLANE = 0.05f;
constexpr uint8_t SPECTATOR = 3;

// The mob effect registry's ids (HudWidgets' EffectTable has the whole list).
enum EffectId : int32_t { NAUSEA = 8, FIRE_RESISTANCE = 11, BLINDNESS = 14, NIGHT_VISION = 15, CONDUIT_POWER = 28, DARKNESS = 32 };

float TicksSince(int64_t startNs)
{
    int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    return static_cast<float>(static_cast<double>(now - startNs) * 1e-9 / TICK_SECONDS);
}

glm::ivec3 BlockAt(const glm::vec3& point) { return glm::ivec3(glm::floor(point)); }

} // namespace

float CameraEffects::Percent(const char* key, uint32_t fallback) const
{
    return static_cast<float>(std::get<uint32_t>(state->config->Get(key, fallback))) / 100.0f;
}

bool CameraEffects::Toggle(const char* key, bool fallback) const
{
    return std::get<bool>(state->config->Get(key, fallback));
}

// Graphics.FOVEffects used to be the degrees a sprint added, 10 by default, which is what vanilla's full effect adds.
float CameraEffects::FovEffectScale() const { return Percent("Graphics.FOVEffects", 10) * 10.0f; }

glm::vec3 CameraEffects::Eye() const
{
    return state->player->camera.GetEyePosition(state->tickLoop->GetRenderPosition());
}

bool CameraEffects::HoldsUse(uint8_t action) const
{
    return state->usingItem.load(std::memory_order_relaxed)
        && state->usingItemAction.load(std::memory_order_relaxed) == action;
}

float CameraEffects::DeathTicks() const
{
    int64_t deathNs = state->localDeathNs.load();
    return deathNs != 0 ? TicksSince(deathNs) : -1.0f;
}

void CameraEffects::ReadEffects()
{
    effects = Effects{};
    const auto now = GUI::HudState::Clock::now();
    for (const GUI::HudState::Effect& effect : GUI::HudState::Get().Effects())
    {
        VisionEffect* target = nullptr;
        switch (effect.id)
        {
        case NAUSEA: target = &effects.nausea; break;
        case FIRE_RESISTANCE: target = &effects.fireResistance; break;
        case BLINDNESS: target = &effects.blindness; break;
        case NIGHT_VISION: target = &effects.nightVision; break;
        case CONDUIT_POWER: target = &effects.conduitPower; break;
        case DARKNESS: target = &effects.darkness; break;
        default: continue;
        }
        target->active = true;
        target->infinite = effect.durationTicks < 0;
        target->blend = (effect.flags & 0x08) != 0;
        float elapsed = std::chrono::duration<float>(now - effect.receivedAt).count() / TICK_SECONDS;
        target->remaining = std::max(static_cast<float>(effect.durationTicks) - elapsed, 0.0f);
    }
}

void CameraEffects::Update(float deltaTime)
{
    if (state->connectionPhase.load() != ConnectionPhase::Playing)
    {
        fov.Reset();
        vision.Reset();
        effects = Effects{};
        medium = CameraMedium::Air;
        zoom.held = scoping = eyeInWater = false;
        accumulator = partialTick = 0.0f;
        return;
    }

    ReadEffects();
    firstPerson = state->player->camera.IsFirstPerson();
    scoping = firstPerson && HoldsUse(static_cast<uint8_t>(UseAction::Spyglass));
    spectator = state->localGameMode.load() == SPECTATOR;
    eyeInWater = FluidQuery(state->world).Contains(Eye(), FluidQuery::WATER);
    distortionScale = std::min(Percent("Graphics.DistortionEffects", 100), 1.0f);
    darknessScale = std::min(Percent("Graphics.DarknessPulsing", 100), 1.0f);

    accumulator = std::min(accumulator + deltaTime, 0.5f); // A long hitch isn't replayed.
    while (accumulator >= TICK_SECONDS)
    {
        accumulator -= TICK_SECONDS;
        Tick();
    }
    partialTick = accumulator / TICK_SECONDS;
    vision.UpdateScope(scoping, deltaTime / TICK_SECONDS);
}

void CameraEffects::Tick()
{
    const TickLoop::MovementSnapshot movement = state->tickLoop->GetMovementSnapshot();

    FovModifier::Player player;
    player.flying = movement.mode == MoveMode::Fly;
    player.movementSpeed = static_cast<float>(state->attributes->GetDouble("generic.movement_speed", 0.1));
    if (movement.sprinting || (player.flying && flyBoost)) player.movementSpeed *= 1.3f;
    player.walkingSpeed = state->abilityWalkingSpeed.load(std::memory_order_relaxed);
    player.drawingBow = HoldsUse(static_cast<uint8_t>(UseAction::Bow));
    player.useTicks = TicksSince(state->useStartNs.load(std::memory_order_relaxed));
    player.scoping = scoping;

    float target = FovModifier::Target(player, FovEffectScale());
    if (Toggle("Graphics.Zoom.Smooth", true)) target /= zoom.Factor(scoping);
    fov.Tick(target);

    VisionEffects::Inputs inputs;
    inputs.nausea = effects.nausea;
    inputs.darkness = effects.darkness;
    inputs.eyeInWater = eyeInWater;
    inputs.spectator = spectator;
    inputs.eyeBrightness = EyeBrightness();
    vision.Tick(inputs);
}

void CameraEffects::SetZoomHeld(bool held)
{
    zoom.SetHeld(held, static_cast<float>(std::get<uint32_t>(state->config->Get("Graphics.Zoom.Level", uint32_t{4}))));
}

float CameraEffects::FieldOfView() const
{
    float degrees = static_cast<float>(std::get<uint32_t>(state->config->Get("Graphics.FOV", uint32_t{80})));
    degrees *= fov.At(partialTick);
    bool inFluid = medium == CameraMedium::Water || medium == CameraMedium::Lava;
    degrees = FovModifier::ForDeathOrFluid(degrees, FovEffectScale(), DeathTicks(), inFluid);
    if (!Toggle("Graphics.Zoom.Smooth", true)) degrees /= zoom.Factor(scoping);
    return std::clamp(degrees, 1.0f, 170.0f);
}

float CameraEffects::TurnScale() const
{
    if (scoping) return 0.125f; // MouseHandler.turnPlayer drops its factor of 8.
    return Toggle("Graphics.Zoom.LowerSensitivity", true) ? 1.0f / zoom.Factor(scoping) : 1.0f;
}

float CameraEffects::EyeBrightness() const
{
    glm::ivec3 block = BlockAt(Eye());
    LightSample sample = state->world->GetLightSample(block.x, block.y, block.z);
    float sky = static_cast<float>(sample.sky) - (1.0f - dayBrightness) * 11.0f;
    float level = std::max(sky, static_cast<float>(sample.block)) / 15.0f;
    level = std::clamp(level, 0.0f, 1.0f);
    return level / (4.0f - 3.0f * level);
}

bool CameraEffects::IsPowderSnow(const glm::ivec3& block) const
{
    Block found = state->world->GetBlock(block.x, block.y, block.z);
    if (found.nonCubeVisualId == 0) return false;
    return found.nonCubeVisualId == BlockRegistry::ResolveStateId(
        BlockRegistry::DefaultStateIdForName("powder_snow")).nonCubeVisualId;
}

// Camera.getFluidInCamera: water by the camera's own position, lava and powder snow by the near plane's middle and
// corners.
CameraMedium CameraEffects::FindMedium(const Engine::SceneView& scene) const
{
    const glm::vec3 camera = scene.cameraPosition;
    const FluidQuery fluids(state->world);
    if (fluids.Contains(camera, FluidQuery::WATER)) return CameraMedium::Water;

    const glm::mat4& view = scene.view;
    const glm::vec3 right(view[0][0], view[1][0], view[2][0]);
    const glm::vec3 up(view[0][1], view[1][1], view[2][1]);
    const glm::vec3 forward(-view[0][2], -view[1][2], -view[2][2]);
    const float halfWidth = NEAR_PLANE / std::max(std::abs(scene.proj[0][0]), 0.001f);
    const float halfHeight = NEAR_PLANE / std::max(std::abs(scene.proj[1][1]), 0.001f);

    const glm::vec2 corners[] = { { 0, 0 }, { -1, 1 }, { 1, 1 }, { -1, -1 }, { 1, -1 } };
    for (const glm::vec2& corner : corners)
    {
        glm::vec3 point = camera + forward * NEAR_PLANE + right * (corner.x * halfWidth) + up * (corner.y * halfHeight);
        if (fluids.Contains(point, FluidQuery::LAVA)) return CameraMedium::Lava;
        if (IsPowderSnow(BlockAt(point))) return CameraMedium::PowderSnow;
    }
    return CameraMedium::Air;
}

// ScreenEffectRenderer.getViewBlockingState: eight points around the player's head.
uint16_t CameraEffects::FindWall() const
{
    if (spectator) return 0;
    constexpr float WIDTH = 0.6f;
    const glm::vec3 eye = Eye();
    for (int i = 0; i < 8; i++)
    {
        glm::vec3 offset(static_cast<float>((i >> 0) & 1) - 0.5f, static_cast<float>((i >> 1) & 1) - 0.5f,
            static_cast<float>((i >> 2) & 1) - 0.5f);
        glm::ivec3 at = BlockAt(eye + offset * glm::vec3(WIDTH * 0.8f, 0.1f, WIDTH * 0.8f));
        Block block = state->world->GetBlock(at.x, at.y, at.z);
        if (block.visualId == 0 || block.cutout) continue;

        BlockRegistry::CollisionBoxes shape = BlockRegistry::GetCollisionBoxes(block);
        bool full = shape.count == 1 && shape.boxes[0].min == glm::vec3(0.0f) && shape.boxes[0].max == glm::vec3(1.0f);
        if (full) return block.visualId;
    }
    return 0;
}

bool CameraEffects::WearsPumpkin() const
{
    int32_t helmet = 0;
    {
        std::lock_guard<std::mutex> lock(state->inventory.mutex);
        const ItemStack& stack = state->inventory.armor.Get(0);
        if (!stack.IsEmpty()) helmet = stack.itemId;
    }
    const ItemRegistry::ItemTypeInfo* item = helmet != 0 ? ItemRegistry::Lookup(helmet) : nullptr;
    return item != nullptr && item->name == "carved_pumpkin";
}

void CameraEffects::Apply(Engine::SceneView& scene)
{
    dayBrightness = scene.dayBrightness;
    if (state->connectionPhase.load() != ConnectionPhase::Playing) return;

    medium = FindMedium(scene);
    ApplyFog(scene);
    ApplyOverlays(scene);
}

void CameraEffects::ApplyFog(Engine::SceneView& scene)
{
    float nightVision = VisionEffects::NightVision(effects.nightVision);
    float waterVision = vision.WaterVision();
    if (eyeInWater && Toggle("Graphics.ClearWater", false)) waterVision = 1.0f;

    // LightTexture: conduit power lights the water up like night vision, as far as the eyes have got used to it.
    scene.nightVision = nightVision > 0.0f ? nightVision : (effects.conduitPower.active ? waterVision : 0.0f);
    scene.darknessPulse = vision.DarknessPulse(partialTick, darknessScale);
    scene.brightnessFactor = std::max(scene.brightnessFactor - vision.DarknessModifier(partialTick, darknessScale), 0.0f);

    SceneFog::Inputs in;
    in.medium = medium;
    in.airColor = scene.skyColor;
    in.renderDistance = scene.fogEnd;
    in.cameraY = scene.cameraPosition.y;
    in.minY = static_cast<float>(DimensionTypes::Current().minY);
    in.flatWorld = state->flatWorld.load(std::memory_order_relaxed);
    in.spectator = spectator;
    in.seesThroughLava = effects.fireResistance.active || Toggle("Graphics.ClearLava", false);
    in.blindness = effects.blindness;
    in.hasDarkness = effects.darkness.active;
    in.darkness = vision.darkness.At(partialTick);
    in.nightVision = effects.darkness.active ? 0.0f : nightVision;
    in.waterVision = waterVision;
    if (medium == CameraMedium::Water)
    {
        glm::ivec3 at = BlockAt(scene.cameraPosition);
        WaterFog water = BiomeRegistry::Get()->WaterFogAt(state->world->GetBiome(at.x, at.y, at.z));
        in.waterColor = water.color;
        in.waterDistanceScale = water.distanceScale;
    }

    const SceneFog fog = SceneFog::For(in);
    scene.skyColor = fog.color;
    scene.mediumFogStart = fog.start;
    scene.mediumFogEnd = fog.end;
    scene.cloudFogEnd = fog.cloudEnd;
    scene.skyHidden = fog.hidesSky;

    // Vanilla's sky disc hangs 16 blocks up, so near fog reaches it too.
    constexpr float SKY_HEIGHT = 16.0f;
    float skyFog = fog.hidesSky ? 1.0f : std::clamp(SKY_HEIGHT / fog.skyEnd, 0.0f, 1.0f);
    scene.skyTopColor = glm::mix(scene.skyTopColor, fog.color, skyFog);
}

void CameraEffects::ApplyOverlays(Engine::SceneView& scene)
{
    Engine::ScreenOverlays& overlays = scene.overlays;
    overlays.wallVisualId = firstPerson ? FindWall() : 0;
    if (firstPerson && !spectator && eyeInWater)
    {
        overlays.underwater = true;
        overlays.underwaterLight = EyeBrightness();
        // Vanilla's yaw and pitch are this camera's, negated.
        overlays.underwaterScroll = glm::vec2(state->player->camera.GetYaw(), -state->player->camera.GetPitch()) / 64.0f;
    }
    overlays.fire = firstPerson && !spectator && state->localOnFire.load(std::memory_order_relaxed);
    overlays.fireDrop = std::min(Percent("Graphics.LowerFire", 0), 0.8f);

    if (Toggle("Graphics.Vignette", true)) overlays.vignette = std::clamp(vision.vignette, 0.0f, 1.0f);
    overlays.scopeScale = scoping ? vision.scopeScale : 0.0f;
    overlays.pumpkin = firstPerson && !scoping && WearsPumpkin();

    constexpr float TICKS_TO_FREEZE = 140.0f;
    overlays.frost = std::clamp(static_cast<float>(state->localTicksFrozen.load()) / TICKS_TO_FREEZE, 0.0f, 1.0f);
    overlays.nausea = vision.nausea.At(partialTick) * (1.0f - distortionScale);
}

} // namespace Volcano
