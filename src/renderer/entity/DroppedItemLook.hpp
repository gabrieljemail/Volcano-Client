// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/item_render.rs, crates/horizon-client/src/game/interface/item_draw.rs, crates/horizon-core/src/random.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_DROPPED_ITEM_LOOK_H
#define VOLCANO_DROPPED_ITEM_LOOK_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace Volcano {

// java.util.Random as vanilla's LegacyRandomSource draws it.
class LegacyRandom {
public:
    explicit LegacyRandom(int64_t seed) : state((static_cast<uint64_t>(seed) ^ MULTIPLIER) & MASK) {}

    float NextFloat()
    {
        state = (state * MULTIPLIER + 11) & MASK;
        return static_cast<float>(state >> 24) * 5.9604645e-8f;
    }

private:
    static constexpr uint64_t MULTIPLIER = 0x5DEECE66Dull;
    static constexpr uint64_t MASK = (1ull << 48) - 1;
    uint64_t state;
};

// How vanilla's ItemEntityRenderer moves and stacks a dropped item. Ages are in ticks. No game state in here.
class DroppedItemLook {
public:
    static constexpr size_t MAX_COPIES = 5;
    static constexpr float GROUND_CLEARANCE = 0.0625f; // The model's lowest point sits this far above the entity.
    static constexpr float FLAT_DEPTH = 0.0625f;       // Models no deeper than this fan out instead of scattering.
    static constexpr float LIGHT_PROBE_HEIGHT = 0.2125f; // The item entity's eye height, where its light is read.

    // Where the copies of a stack sit, in the item's own turned frame.
    struct Copies {
        std::array<glm::vec3, MAX_COPIES> offsets{};
        size_t count = 0;
    };

    // ItemEntity.bobOffs is a random angle; here it follows from the id, so an item keeps its phase.
    static float BobOffset(uint32_t entityId)
    {
        const uint64_t mixed = (static_cast<uint64_t>(entityId) + 1) * 0x9E3779B97F4A7C15ull;
        return LegacyRandom(static_cast<int64_t>(mixed ^ (mixed >> 32))).NextFloat() * glm::two_pi<float>();
    }

    static float Bob(float age, float bobOffset) { return std::sin(age / 10.0f + bobOffset) * 0.1f + 0.1f; }
    static float Spin(float age, float bobOffset) { return age / 20.0f + bobOffset; }

    // ItemClusterRenderState.getRenderedAmount.
    static int RenderedAmount(int count)
    {
        if (count <= 1) return 1;
        if (count <= 16) return 2;
        if (count <= 32) return 3;
        if (count <= 48) return 4;
        return 5;
    }

    // `seed` is the item's id plus its damage, `modelDepth` the Z size of the model in its "ground" transform.
    static Copies CopyOffsets(int amount, int64_t seed, float modelDepth)
    {
        Copies copies;
        copies.count = static_cast<size_t>(std::clamp(amount, 0, static_cast<int>(MAX_COPIES)));
        const bool flat = modelDepth <= FLAT_DEPTH;
        const float step = modelDepth * 1.5f;
        const float jitter = flat ? 0.15f * 0.5f : 0.15f;
        float z = flat && copies.count > 0 ? -(step * static_cast<float>(copies.count - 1) / 2.0f) : 0.0f;

        LegacyRandom random(seed);
        auto next = [&] { return (random.NextFloat() * 2.0f - 1.0f) * jitter; };
        for (size_t i = 0; i < copies.count; i++)
        {
            glm::vec3& offset = copies.offsets[i];
            if (i > 0)
            {
                offset.x = next();
                offset.y = next();
                if (!flat) offset.z = next();
            }
            if (flat)
            {
                offset.z = z;
                z += step;
            }
        }
        return copies;
    }

    // The frame of the whole stack, before each copy's offset and the model's own transform.
    static glm::mat4 Placement(const glm::vec3& position, float age, float bobOffset, float modelMinY)
    {
        const float lift = Bob(age, bobOffset) - modelMinY + GROUND_CLEARANCE;
        glm::mat4 placement = glm::translate(glm::mat4(1.0f), position + glm::vec3(0.0f, lift, 0.0f));
        return glm::rotate(placement, Spin(age, bobOffset), glm::vec3(0.0f, 1.0f, 0.0f));
    }
};

} // namespace Volcano

#endif
