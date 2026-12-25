// Standalone checks for the camera's field of view, status effects, fog and zoom (src/renderer/misc).
// Build: clang++ -std=c++20 -Isrc/renderer/misc -I<glm> tests/CameraEffectsTests.cpp src/renderer/misc/FovModifier.cpp
//     src/renderer/misc/VisionEffects.cpp src/renderer/misc/SceneFog.cpp -o CameraEffectsTests && ./CameraEffectsTests
#include <cmath>
#include <cstdio>
#include "CameraZoom.hpp"
#include "FovModifier.hpp"
#include "SceneFog.hpp"
#include "VisionEffects.hpp"

using namespace Volcano;

static int failures = 0;
#define CHECK(condition)                                                                \
    do {                                                                                \
        if (!(condition)) {                                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                  \
            failures++;                                                                 \
        }                                                                               \
    } while (0)

static bool Near(float a, float b, float tolerance = 1e-4f) { return std::abs(a - b) < tolerance; }

static VisionEffect Effect(float remaining, bool infinite = false)
{
    VisionEffect effect;
    effect.active = true;
    effect.infinite = infinite;
    effect.remaining = remaining;
    return effect;
}

static void TestFieldOfView()
{
    FovModifier::Player player;
    CHECK(FovModifier::Target(player, 1.0f) == 1.0f);

    // Sprinting (the attribute x1.3) and Horizon's Speed + sprint case.
    player.movementSpeed = 0.13f;
    CHECK(Near(FovModifier::Target(player, 1.0f), 1.15f));
    player.movementSpeed = 0.26f;
    CHECK(Near(FovModifier::Target(player, 1.0f), 1.8f));
    CHECK(Near(FovModifier::Target(player, 0.5f), 1.4f));
    CHECK(Near(FovModifier::Target(player, 0.0f), 1.0f));

    player.movementSpeed = 0.1f;
    player.flying = true;
    CHECK(Near(FovModifier::Target(player, 1.0f), 1.1f));
    player.flying = false;

    player.drawingBow = true;
    player.useTicks = 10.0f;
    CHECK(Near(FovModifier::Target(player, 1.0f), 0.9625f));
    player.useTicks = 50.0f;
    CHECK(Near(FovModifier::Target(player, 1.0f), 0.85f));
    player.drawingBow = false;

    // The spyglass ignores the setting; no walking speed leaves the speed out.
    player.scoping = true;
    CHECK(FovModifier::Target(player, 1.0f) == 0.1f);
    CHECK(FovModifier::Target(player, 0.0f) == 0.1f);
    player.scoping = false;
    player.walkingSpeed = 0.0f;
    CHECK(FovModifier::Target(player, 1.0f) == 1.0f);

    // Half the way each tick, within 0.1 - 1.5.
    FovModifier fov;
    fov.Tick(0.0f);
    CHECK(fov.current == 0.5f && fov.At(0.5f) == 0.75f);
    fov.Reset();
    fov.Tick(9.0f);
    CHECK(fov.current == 1.5f);

    CHECK(Near(FovModifier::ForDeathOrFluid(70.0f, 1.0f, -1.0f, true), 60.0f));
    CHECK(Near(FovModifier::ForDeathOrFluid(70.0f, 0.0f, -1.0f, true), 70.0f));
    CHECK(Near(FovModifier::ForDeathOrFluid(70.0f, 1.0f, 20.0f, false), 70.0f / (1.0f + 40.0f / 520.0f)));
}

static void TestVision()
{
    VisionEffects vision;
    VisionEffects::Inputs inputs;
    inputs.eyeInWater = true;
    for (int i = 0; i < 100; i++) vision.Tick(inputs);
    CHECK(Near(vision.WaterVision(), 0.6f));
    for (int i = 100; i < 600; i++) vision.Tick(inputs);
    CHECK(vision.WaterVision() == 1.0f);
    inputs.eyeInWater = false;
    vision.Tick(inputs);
    CHECK(vision.WaterVision() == 0.0f);

    vision.Reset();
    inputs.eyeInWater = inputs.spectator = true;
    for (int i = 0; i < 10; i++) vision.Tick(inputs);
    CHECK(Near(vision.WaterVision(), 0.6f));

    CHECK(VisionEffects::NightVision(VisionEffect{}) == 0.0f);
    CHECK(VisionEffects::NightVision(Effect(201.0f)) == 1.0f);
    CHECK(VisionEffects::NightVision(Effect(0.0f, true)) == 1.0f);
    CHECK(Near(VisionEffects::NightVision(Effect(200.0f)), 0.7f));
    CHECK(Near(VisionEffects::NightVision(Effect(2.5f)), 1.0f));
    CHECK(Near(VisionEffects::NightVision(Effect(7.5f)), 0.4f));

    // Nausea: 150 ticks in, and out over 20 once 60 are left.
    vision.Reset();
    inputs = VisionEffects::Inputs{};
    inputs.nausea = Effect(400.0f);
    for (int i = 0; i < 75; i++) vision.Tick(inputs);
    CHECK(Near(vision.nausea.current, 0.5f));
    CHECK(vision.NauseaSpin(1.0f, 0.0f) == glm::mat4(1.0f));
    CHECK(vision.NauseaSpin(1.0f, 1.0f) != glm::mat4(1.0f));
    for (int i = 0; i < 75; i++) vision.Tick(inputs);
    CHECK(Near(vision.nausea.current, 1.0f));
    inputs.nausea.remaining = 60.0f;
    for (int i = 0; i < 10; i++) vision.Tick(inputs);
    CHECK(Near(vision.nausea.current, 0.5f));

    // Darkness: 22 ticks in; an effect sent without blending starts whole.
    vision.Reset();
    inputs = VisionEffects::Inputs{};
    inputs.darkness = Effect(260.0f);
    for (int i = 0; i < 11; i++) vision.Tick(inputs);
    CHECK(Near(vision.darkness.current, 0.5f));
    vision.Reset();
    inputs.darkness.blend = false;
    vision.Tick(inputs);
    CHECK(vision.darkness.current == 1.0f);
    CHECK(vision.DarknessPulse(1.0f, 0.0f) == 0.0f);
    CHECK(Near(vision.DarknessPulse(1.0f, 1.0f), 0.45f));

    // Horizon's spyglass_easing_uses_game_time_delta_ticks.
    vision.UpdateScope(true, 1.0f);
    CHECK(vision.scopeScale == 0.8125f);
    vision.UpdateScope(false, 1.0f);
    CHECK(vision.scopeScale == 0.5f);
}

static void TestFog()
{
    SceneFog::Inputs in;
    in.airColor = glm::vec3(0.5f, 0.6f, 1.0f);
    SceneFog fog = SceneFog::For(in);
    CHECK(fog.start >= SceneFog::NO_FOG && !fog.hidesSky && fog.color == in.airColor);

    in.medium = CameraMedium::Water;
    fog = SceneFog::For(in);
    CHECK(fog.start == -8.0f && fog.end == 24.0f && !fog.hidesSky);
    in.waterVision = 1.0f;
    fog = SceneFog::For(in);
    CHECK(fog.end == 96.0f);
    CHECK(Near(fog.color.b, 1.0f)); // Lifted to its brightest shade.

    in.medium = CameraMedium::Lava;
    fog = SceneFog::For(in);
    CHECK(fog.start == 0.25f && fog.end == 1.0f && fog.hidesSky);
    in.seesThroughLava = true;
    fog = SceneFog::For(in);
    CHECK(fog.start == 0.0f && fog.end == 5.0f);
    in.spectator = true;
    fog = SceneFog::For(in);
    CHECK(fog.start == -8.0f && fog.end == 64.0f);

    in = SceneFog::Inputs{};
    in.medium = CameraMedium::PowderSnow;
    fog = SceneFog::For(in);
    CHECK(fog.start == 0.0f && fog.end == 2.0f && fog.hidesSky);

    in = SceneFog::Inputs{};
    in.airColor = glm::vec3(1.0f);
    in.blindness = Effect(100.0f);
    fog = SceneFog::For(in);
    CHECK(fog.start == 1.25f && fog.end == 5.0f && fog.skyEnd == 4.0f && fog.hidesSky);
    CHECK(fog.color == glm::vec3(0.0f));
    in.blindness.remaining = 10.0f;
    fog = SceneFog::For(in);
    CHECK(Near(fog.end, 66.5f) && Near(fog.color.r, 0.25f));

    in.blindness = VisionEffect{};
    in.hasDarkness = true;
    in.darkness = 1.0f;
    fog = SceneFog::For(in);
    CHECK(fog.start == 11.25f && fog.end == 15.0f);

    // The void: black 32 blocks above the bottom and lower, or 1 in a flat world.
    in = SceneFog::Inputs{};
    in.airColor = glm::vec3(1.0f);
    in.cameraY = -48.0f;
    CHECK(Near(SceneFog::For(in).color.r, 0.25f));
    in.flatWorld = true;
    CHECK(SceneFog::For(in).color.r == 1.0f);
}

static void TestZoom()
{
    CameraZoom zoom;
    CHECK(!zoom.Scroll(1.0f) && zoom.Factor(false) == 1.0f);
    zoom.SetHeld(true, 4.0f);
    CHECK(zoom.Factor(false) == 4.0f && zoom.Factor(true) == 1.0f);
    CHECK(zoom.Scroll(1.0f) && Near(zoom.factor, 5.0f));
    zoom.Scroll(100.0f);
    CHECK(zoom.factor == CameraZoom::MAX);
    zoom.Scroll(-100.0f);
    CHECK(zoom.factor == CameraZoom::MIN);
    zoom.SetHeld(true, 4.0f); // Still down: the wheel's factor stays.
    CHECK(zoom.factor == CameraZoom::MIN);
    zoom.SetHeld(false, 4.0f);
    CHECK(zoom.Factor(false) == 1.0f);
    zoom.SetHeld(true, 4.0f);
    CHECK(zoom.factor == 4.0f);
}

int main()
{
    TestFieldOfView();
    TestVision();
    TestFog();
    TestZoom();
    std::printf(failures == 0 ? "All camera effect checks passed.\n" : "%d checks failed.\n", failures);
    return failures == 0 ? 0 : 1;
}
