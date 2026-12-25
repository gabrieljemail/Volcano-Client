// Standalone checks for elytra flight (src/ElytraFlight.hpp) and the wing and body poses. The glide bits are the ones Horizon's
// motion tests hold (a_glide_tick_matches_vanilla_to_the_bit, run on a 26.3 JVM); the wing angles are Horizon's elytra_tests.
// Build without fast-math, as TickLoop.cpp is:
// clang++ -std=c++20 -fno-fast-math -ffp-contract=off -Isrc -Ithird_party tests/ElytraFlightTests.cpp -o ElytraFlightTests && ./ElytraFlightTests
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include "ElytraFlight.hpp"
#include "renderer/entity/models/EntityAnimation.hpp"

using namespace Volcano;

static int failures = 0;
#define CHECK(condition)                                                                \
    do {                                                                                \
        if (!(condition)) {                                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                  \
            failures++;                                                                 \
        }                                                                               \
    } while (0)

static bool Near(double a, double b, double tolerance) { return std::fabs(a - b) < tolerance; }

static bool SameBits(const glm::dvec3& v, uint64_t x, uint64_t y, uint64_t z)
{
    const bool same = std::bit_cast<uint64_t>(v.x) == x && std::bit_cast<uint64_t>(v.y) == y && std::bit_cast<uint64_t>(v.z) == z;
    if (!same) std::printf("  got %016llx %016llx %016llx\n", (unsigned long long)std::bit_cast<uint64_t>(v.x),
        (unsigned long long)std::bit_cast<uint64_t>(v.y), (unsigned long long)std::bit_cast<uint64_t>(v.z));
    return same;
}

int main()
{
    // One glide tick, a climb and a dive, to the bit.
    {
        const glm::dvec3 v(0.4, -0.3, 1.1);
        CHECK(SameBits(ElytraFlight::GlideStep(v, -25.3f, 37.7f, 0.08),
            0x3fd20750bb9c308eull, 0xbfce177aa4768fa8ull, 0x3ff13a5d86548dc8ull));
        CHECK(SameBits(ElytraFlight::GlideStep(v, 12.9f, -118.62f, 0.08),
            0x3fdedb16996e3d53ull, 0xbfd255481a43d31full, 0x3fed2affc5b06151ull));
    }

    // a_server_client_glides_until_the_servers_flag_clears: a jump at landing, then the next glide tick.
    {
        glm::dvec3 v = ElytraFlight::GlideStep(glm::dvec3(0.0, static_cast<double>(0.42f), 1.5), 0.0f, 0.0f, 0.08);
        CHECK(Near(v.y, 0.392, 1e-6));
        v = ElytraFlight::GlideStep(v, 0.0f, 0.0f, 0.08);
        CHECK(Near(v.y, 0.36456, 1e-5));
    }

    // fly_into_wall_damage.
    {
        CHECK(ElytraFlight::WallHitDamage(0.5, 0.5) == -3.0f);
        CHECK(ElytraFlight::WallHitDamage(0.3, 0.0) == 0.0f);
        CHECK(Near(ElytraFlight::WallHitDamage(0.5, 0.1), 1.0, 1e-5));
        CHECK(Near(ElytraFlight::WallHitDamage(1.2, 0.0), 9.0, 1e-5));
    }

    // By hand from the formula: a rocket settles at 1.7 blocks a tick along the look, and half the way there each tick.
    {
        glm::dvec3 v(0.0);
        v = ElytraFlight::RocketBoost(v, 0.0f, 0.0f);
        CHECK(Near(v.z, 0.85, 1e-12) && v.x == 0.0);
        for (int i = 0; i < 60; i++) v = ElytraFlight::RocketBoost(v, 0.0f, 0.0f);
        CHECK(Near(v.z, 1.7, 1e-12));
    }

    // Slow Falling only while falling; tiny movement dropped.
    {
        CHECK(ElytraFlight::EffectiveGravity(0.08, -0.1, true) == 0.01);
        CHECK(ElytraFlight::EffectiveGravity(0.08, 0.1, true) == 0.08);
        CHECK(ElytraFlight::EffectiveGravity(0.08, -0.1, false) == 0.08);
        CHECK(ElytraFlight::DropTinyVelocity(glm::dvec3(0.002, 0.0029, 0.002)) == glm::dvec3(0.0));
        CHECK(ElytraFlight::DropTinyVelocity(glm::dvec3(0.003, 0.003, 0.001)) == glm::dvec3(0.003, 0.003, 0.001));
    }

    // wings_ease_between_ground_flight_and_crouch, resting_wings_are_the_standing_target.
    {
        ElytraWings wings;
        wings.Tick(false, false, glm::vec3(0.0f));
        CHECK(Near(wings.current[0], ElytraWings::PI / 12.0f * 0.3f, 1e-6));
        CHECK(wings.AnglesAt(0.0f) == wings.previous && Near(wings.AnglesAt(1.0f)[0], wings.current[0], 1e-6));
        for (int i = 0; i < 40; i++) wings.Tick(true, false, glm::vec3(1.0f, 0.0f, 0.0f));
        CHECK(wings.glideTicks == 40);
        CHECK(Near(wings.current[2], -ElytraWings::PI / 2.0f, 1e-5));
        for (int i = 0; i < 40; i++) wings.Tick(false, true, glm::vec3(0.0f));
        CHECK(wings.glideTicks == 0);
        CHECK(Near(wings.current[1], 0.08726646, 1e-5));
        for (int i = 0; i < 80; i++) wings.Tick(false, false, glm::vec3(0.0f));
        for (size_t i = 0; i < 3; i++) CHECK(Near(wings.current[i], ElytraWings::RESTING[i], 1e-5));
    }

    // The tilted parts against vanilla's own matrix stack, for a body flying 30 degrees off a look 20 degrees down:
    // RotX(scale * (-90 - pitch)) * RotY(turn) * scale(-1, -1, 1) * translate(0, -24 units), seen from behind (RotY 180).
    {
        EntityAnimation::Inputs in;
        in.posture = EntityAnimation::Posture::Gliding;
        in.headXRot = glm::radians(20.0f);
        const float off = glm::radians(30.0f);
        in.glide = GlidePose::From(20.0f, glm::vec3(std::sin(off), -0.2f, std::cos(off)), in.headXRot, 0.0f);
        CHECK(in.glide.amount == 1.0f);
        CHECK(Near(in.glide.turn, off, 1e-5)); // Vanilla's sign: velocity.x * look.z - velocity.z * look.x > 0.
        in.wings = { 0.3f, 0.2f, -0.7f };

        std::vector<EntityJsonModel::PartInfo> parts(2);
        parts[0].name = "left_wing";
        parts[0].pivotModel = glm::vec3(5.0f, 0.0f, 0.0f);
        parts[1].name = "right_wing";
        parts[1].pivotModel = glm::vec3(-5.0f, 0.0f, 0.0f);
        const EntityAnimation::Pose pose = EntityAnimation::ComputeWingPose(parts, in);

        glm::mat4 vanilla = glm::rotate(glm::mat4(1.0f), glm::pi<float>(), glm::vec3(0, 1, 0));
        vanilla = glm::rotate(vanilla, glm::radians(-90.0f - 20.0f), glm::vec3(1, 0, 0));
        vanilla = glm::rotate(vanilla, in.glide.turn, glm::vec3(0, 1, 0));
        vanilla = glm::scale(vanilla, glm::vec3(-1.0f, -1.0f, 1.0f));
        vanilla = glm::translate(vanilla, glm::vec3(0.0f, -24.0f, 0.0f));
        vanilla = glm::translate(vanilla, glm::vec3(0.0f, 0.0f, 2.0f));

        const glm::vec3 corner(-9.0f, 17.0f, 1.5f); // A point of the wing, about its pivot.
        for (size_t i = 0; i < 2; i++)
        {
            const float side = i == 0 ? 1.0f : -1.0f;
            glm::mat4 part = glm::translate(vanilla, parts[i].pivotModel);
            part = glm::rotate(part, side * -0.7f, glm::vec3(0, 0, 1));
            part = glm::rotate(part, side * 0.2f, glm::vec3(0, 1, 0));
            part = glm::rotate(part, 0.3f, glm::vec3(1, 0, 0));
            const glm::vec3 wanted(part * glm::vec4(corner, 1.0f));

            // As the renderer builds it: PartMatrix in the model frame, then feet at the origin and Y up.
            const glm::vec3 model = glm::vec3(EntityAnimation::PartMatrix(parts[i], pose[i]) * glm::vec4(corner / 16.0f, 1.0f)) * 16.0f;
            const glm::vec3 drawn(model.x, 24.0f - model.y, -model.z);
            CHECK(glm::length(drawn - wanted) < 1e-3f);
        }
    }

    std::printf(failures == 0 ? "All elytra checks passed.\n" : "%d failure(s).\n", failures);
    return failures == 0 ? 0 : 1;
}
