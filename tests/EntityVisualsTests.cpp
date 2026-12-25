// Standalone checks for the dropped item, XP orb, pickup and flame math (src/renderer/entity/*Look.hpp, PickupFlight.hpp).
// Build: clang++ -std=c++20 -Isrc/renderer/entity -isystem <Vulkan SDK>/include tests/EntityVisualsTests.cpp -o EntityVisualsTests && ./EntityVisualsTests
#include <bit>
#include <cmath>
#include <cstdio>
#include "DroppedItemLook.hpp"
#include "ExperienceOrbLook.hpp"
#include "FlameLook.hpp"
#include "PickupFlight.hpp"

using namespace Volcano;

static int failures = 0;
#define CHECK(condition)                                                                \
    do {                                                                                \
        if (!(condition)) {                                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                  \
            failures++;                                                                 \
        }                                                                               \
    } while (0)

static bool Near(float a, float b, float epsilon = 1e-5f) { return std::fabs(a - b) <= epsilon; }
static bool Near(const glm::vec3& a, const glm::vec3& b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z); }

static void TestItems()
{
    const int counts[] = { 0, 1, 2, 16, 17, 32, 33, 48, 49, 64 };
    const int amounts[] = { 1, 1, 2, 2, 3, 3, 4, 4, 5, 5 };
    for (int i = 0; i < 10; i++) CHECK(DroppedItemLook::RenderedAmount(counts[i]) == amounts[i]);

    // The bob runs 0 to 0.2 once per 20 pi ticks; the spin is a radian every 20 ticks.
    const float pi = glm::pi<float>();
    CHECK(Near(DroppedItemLook::Bob(0.0f, 0.0f), 0.1f));
    CHECK(Near(DroppedItemLook::Bob(5.0f * pi, 0.0f), 0.2f));
    CHECK(Near(DroppedItemLook::Bob(0.0f, 1.5f * pi), 0.0f));
    CHECK(Near(DroppedItemLook::Spin(30.0f, 1.0f), 2.5f));
    for (uint32_t id = 0; id < 1000; id++)
    {
        const float offset = DroppedItemLook::BobOffset(id);
        CHECK(offset >= 0.0f && offset < 2.0f * pi + 1e-4f);
        CHECK(offset == DroppedItemLook::BobOffset(id));
    }
    CHECK(DroppedItemLook::BobOffset(100) != DroppedItemLook::BobOffset(101));

    // A model whose lowest point is at -0.125 floats a sixteenth above the ground at the bottom of its bob.
    const glm::mat4 pose = DroppedItemLook::Placement(glm::vec3(1.0f, 64.0f, 2.0f), 0.0f, 1.5f * pi, -0.125f);
    CHECK(Near(glm::vec3(pose[3]), glm::vec3(1.0f, 64.1875f, 2.0f)));

    // Horizon's expected bits for three copies with seed 7: a flat model, then a deep one.
    const uint32_t flat[3][3] = { { 0, 0, 3175088128u }, { 1024310737u, 1017789485u, 0 }, { 1025054461u, 3180766298u, 1027604480u } };
    const uint32_t deep[3][3] = { { 0, 0, 0 }, { 1032699345u, 1026178093u, 1033443069u }, { 3189154906u, 3174720933u, 3141056154u } };
    const auto flatCopies = DroppedItemLook::CopyOffsets(3, 7, 0.03125f);
    const auto deepCopies = DroppedItemLook::CopyOffsets(3, 7, 0.25f);
    CHECK(flatCopies.count == 3 && deepCopies.count == 3);
    for (size_t i = 0; i < 3; i++)
    {
        for (int axis = 0; axis < 3; axis++)
        {
            CHECK(Near(flatCopies.offsets[i][axis], std::bit_cast<float>(flat[i][axis]), 1e-7f));
            CHECK(Near(deepCopies.offsets[i][axis], std::bit_cast<float>(deep[i][axis]), 1e-7f));
        }
    }
    CHECK(DroppedItemLook::CopyOffsets(0, 7, 0.25f).count == 0);
}

static void TestOrbs()
{
    const int steps[] = { 3, 7, 17, 37, 73, 149, 307, 617, 1237, 2477 };
    CHECK(ExperienceOrbLook::Icon(0) == 0 && ExperienceOrbLook::Icon(1) == 0);
    for (int i = 0; i < 10; i++)
    {
        CHECK(ExperienceOrbLook::Icon(steps[i] - 1) == i);
        CHECK(ExperienceOrbLook::Icon(steps[i]) == i + 1);
    }
    CHECK(ExperienceOrbLook::Icon(32767) == 10);
    CHECK(ExperienceOrbLook::IconUv(10) == glm::vec4(0.5f, 0.5f, 0.75f, 0.75f));

    const glm::vec4 color = ExperienceOrbLook::Color(0.0f) * 255.0f;
    CHECK(Near(color.r, 127.0f, 1e-3f) && Near(color.g, 255.0f, 1e-3f) && Near(color.b, 3.0f, 1e-3f)
        && Near(color.a, 128.0f, 1e-3f));

    CHECK(ExperienceOrbLook::BlockLight(0) == 7);
    CHECK(ExperienceOrbLook::BlockLight(9) == 15);
    CHECK(ExperienceOrbLook::BlockLight(15) == 15);
}

static void TestPickup()
{
    PickupFlight flight(glm::vec3(0.0f, 64.0f, 0.0f), glm::vec3(3.0f, 65.0f, 0.0f));
    CHECK(Near(flight.Position(0.0f), glm::vec3(0.0f, 64.0f, 0.0f)));
    CHECK(Near(flight.Position(0.5f).x, 3.0f * (0.5f / 3.0f) * (0.5f / 3.0f)));
    CHECK(flight.Step(glm::vec3(3.0f, 65.0f, 0.0f)));
    CHECK(flight.Step(glm::vec3(4.0f, 65.0f, 0.0f)));
    CHECK(flight.life == 2);
    CHECK(Near(flight.Position(1.0f), glm::vec3(4.0f, 65.0f, 0.0f)));
    CHECK(!flight.Step(glm::vec3(4.0f, 65.0f, 0.0f)));
    CHECK(Near(PickupFlight::TargetOn(glm::vec3(1.0f, 64.0f, 2.0f), 1.62f), glm::vec3(1.0f, 64.81f, 2.0f)));
}

static void TestFlames()
{
    std::vector<FlameLook::Layer> layers;
    FlameLook::Layers(0.6f, 1.8f, layers);
    CHECK(layers.size() == 5);
    float top = 0.0f;
    for (size_t i = 0; i < layers.size(); i++)
    {
        CHECK(layers[i].secondTexture == (i % 2 == 1));
        CHECK(layers[i].mirrored == ((i / 2) % 2 == 1));
        if (i > 0) CHECK(layers[i].width < layers[i - 1].width && layers[i].toCamera < layers[i - 1].toCamera);
        top = std::max(top, layers[i].bottom + layers[i].height);
    }
    CHECK(top >= 1.8f);
    CHECK(Near(layers[0].width, 0.84f) && Near(layers[0].height, 1.176f) && Near(layers[0].toCamera, 0.26f * 0.84f));
    FlameLook::Layers(0.0f, 1.0f, layers);
    CHECK(layers.empty());
}

int main()
{
    TestItems();
    TestOrbs();
    TestPickup();
    TestFlames();
    if (failures == 0) std::printf("All entity visual checks passed.\n");
    return failures == 0 ? 0 : 1;
}
