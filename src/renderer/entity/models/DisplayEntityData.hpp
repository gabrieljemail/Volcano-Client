#pragma once
#ifndef VOLCANO_ENTITY_MODELS_DISPLAY_ENTITY_DATA_H
#define VOLCANO_ENTITY_MODELS_DISPLAY_ENTITY_DATA_H

#include <cstdint>
#include <string>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include "../../misc/BillboardScene.hpp"

namespace Volcano {

// What a display entity shows and how: the Display fields every kind has, plus the kind's own (its item, block or
// text). Filled from Spawn Entity and Set Entity Data. Defaults are vanilla's for an entity the server hasn't set yet.
struct DisplayEntityData {
    enum class Kind : uint8_t { Item, Block, Text };
    Kind kind = Kind::Item;

    // The transformation: translation, then left rotation, scale, right rotation, in that order around the origin.
    glm::vec3 translation{ 0.0f };
    glm::quat leftRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
    glm::vec3 scale{ 1.0f };
    glm::quat rightRotation{ 1.0f, 0.0f, 0.0f, 0.0f };

    // Ticks over which a new transformation blends in, and the teleport (position) blend.
    int32_t interpolationDelayTicks = 0;
    int32_t interpolationDurationTicks = 0;
    int32_t teleportDurationTicks = 0;

    BillboardConstraint billboard = BillboardConstraint::Fixed;
    int32_t brightnessOverride = -1; // -1: follows the world's light.
    float viewRange = 1.0f;          // Multiplies the distance the entity is drawn at.
    float shadowRadius = 0.0f;
    float shadowStrength = 1.0f;
    float width = 0.0f;              // Bounds for culling.
    float height = 0.0f;
    int32_t glowColorOverride = -1;  // ARGB, -1 for none.

    // Kind Item: the item (its registry id) and how it's shown (the ItemDisplayContext byte).
    int32_t itemId = 0;
    uint8_t itemDisplayContext = 0;

    // Kind Block: the block state id.
    int32_t blockStateId = 0;

    // Kind Text: the text (plain, styling dropped) and its layout.
    std::string text;
    int32_t lineWidth = 200;
    int32_t backgroundColor = 0x40000000; // ARGB.
    uint8_t textOpacity = 255;
    uint8_t styleFlags = 0;
};

} // namespace Volcano

#endif
