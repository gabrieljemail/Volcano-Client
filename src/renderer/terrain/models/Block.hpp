#pragma once
#ifndef BLOCK_H
#define BLOCK_H

#include <cstdint>

namespace Volcano {

struct Block {
    // Index into BlockRegistry's interned BlockVisual table. 0 is reserved
    // for both true air and any block BlockRegistry couldn't (yet) resolve
    // to a full-cube visual (non-cube shapes, fluids, multipart blockstates,
    // etc.) - those either render as nothing or go through nonCubeVisualId
    // below instead.
    uint16_t visualId = 0;

    // Index into BlockRegistry's interned NonCubeVisual table (see
    // BlockRegistry.hpp) - set only when visualId is 0 and the block
    // resolved to a transparent full cube (glass, slime, ...), a
    // partial-volume shape (slabs, carpets, ...), or a cross-shaped plant
    // (grass, flowers, ...). 0 means nothing to draw here via that path
    // either. Meshed separately by NonCubicMesher, not ChunkMesher.
    uint16_t nonCubeVisualId = 0;

    // Sentinel for collisionShapeId: this Block wasn't built from a protocol
    // state id (e.g. the offline debug world's Chunk::setBlock(visualId)
    // overload), or the collision data failed to load. GetCollisionBoxes
    // falls back to "opaque full cube or nothing" for these.
    static constexpr uint16_t UNKNOWN_COLLISION_SHAPE = 0xFFFF;

    // Index into BlockRegistry's collision-shape table (minecraft-data's
    // blockCollisionShapes.json), resolved per protocol state id - 0 means no
    // collision at all (air, plants, fluids). Deliberately independent of
    // the two visual ids above: collision used to be derived from the render
    // model, which gave every block without drawable model geometry (shulker
    // boxes, chests, beds, signs, ...
    uint16_t collisionShapeId = UNKNOWN_COLLISION_SHAPE;

    // Index into BlockRegistry's BreakInfo table (hardness, tool class,
    // which tools can harvest it) - what InteractionManager scales
    // breakTicks by when a tool is held. 0 = no info (hand time only).
    uint16_t breakInfoId = 0;

    // Ticks (1/20s) to hand-mine this block, resolved per state id at parse
    // time - see BlockRegistry::MapStateIdBreakTicks. -1 (the default) also
    // covers a Block never built from a real state id, same fail-safe
    // direction as UNKNOWN_COLLISION_SHAPE.
    int32_t breakTicks = -1;

    bool isCraftingTable = false;

    // A block that isn't a fluid but has water in its cell: waterlogged=true
    // states, and seagrass and kelp (always in water). The mesher draws the
    // water through the block's own model, and neighbors treat the cell as
    // water.
    bool holdsWater = false;

    // An opaque cube with holes cut out of it (leaves). It still hides its own
    // faces against solid neighbors, but doesn't hide theirs: a neighbor's face
    // toward it is drawn, or the holes would show the inside of the ground.
    bool cutout = false;

    // From blocks.json's emitLight/filterLight. filterLight is 255 when the
    // Block wasn't built from a state id (opacity then comes from visualId).
    uint8_t lightEmission = 0;
    uint8_t lightFilter = 255;

    // Chest family drawn by ModeledBERenderer: kind 0 none, 1 chest, 2 trapped,
    // 3 ender. Data: facing (0 north, 1 south, 2 west, 3 east) in bits 0-1,
    // type (0 single, 1 left, 2 right) in bits 2-3.
    // Signs: kinds 4-15 (one per wood, oak first) with data rotation (bits 0-3,
    // 0 south, 4 west, 8 north, 12 east, 22.5 degrees each), variant (bits 4-5:
    // standing, wall, hanging, wall hanging) and attached (bit 6). Sugar cane:
    // kind 16, data = age.
    static constexpr uint8_t FIRST_SIGN_ENTITY_KIND = 4;
    static constexpr uint8_t SUGAR_CANE_ENTITY_KIND = 16;
    uint8_t blockEntityKind = 0;
    uint8_t blockEntityData = 0;

    // moving_piston only: the piston's facing as direction index + 1
    // (0 down, 1 up, 2 north, 3 south, 4 west, 5 east), 0 for every other block.
    uint8_t movingPistonFacing : 4 = 0;

    // How a body in this cell climbs (see ClimbableQuery): 0 not at all, 1 always, 2 always except while gliding
    // (vines). 4-7 is a ladder and 8-11 an open trapdoor, plus its facing (0 north, 1 south, 2 west, 3 east).
    static constexpr uint8_t CLIMB_ALWAYS = 1, CLIMB_VINE = 2, CLIMB_LADDER = 4, CLIMB_TRAPDOOR = 8;
    uint8_t climb : 4 = 0;

    bool operator==(const Block&) const = default;

    // How much light this block absorbs: 15 blocks it entirely.
    int LightOpacity() const {
        if (lightFilter != 255) return lightFilter;
        return visualId != 0 ? 15 : 0;
    }

    bool isOpaque() const {
        return visualId != 0;
    }

    // True air
    bool isAir() const {
        return visualId == 0 && nonCubeVisualId == 0;
    }

    // Solid for collision purposes, per the real collision shape
    bool hasCollision() const {
        return collisionShapeId == UNKNOWN_COLLISION_SHAPE ? isOpaque() : collisionShapeId != 0;
    }
};

} // namespace Volcano

#endif
