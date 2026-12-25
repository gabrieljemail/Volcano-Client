#pragma once
#ifndef VOLCANO_CLIMBABLE_QUERY_H
#define VOLCANO_CLIMBABLE_QUERY_H

#include <cmath>
#include <glm/glm.hpp>
#include "renderer/terrain/models/World.hpp"

namespace Volcano {

// Vanilla's LivingEntity.onClimbable. The client has no climbing physics yet; an elytra can't open on a climbable
// and folds on one. Reads World, so call from any thread World::GetBlock is safe on.
class ClimbableQuery {
public:
    explicit ClimbableQuery(const World* world) : world(world) {}

    bool At(glm::vec3 feet, bool gliding) const
    {
        const int x = static_cast<int>(std::floor(feet.x));
        const int y = static_cast<int>(std::floor(feet.y));
        const int z = static_cast<int>(std::floor(feet.z));
        const uint8_t climb = world->GetBlock(x, y, z).climb;
        if (climb == Block::CLIMB_VINE) return !gliding;
        if (climb < Block::CLIMB_TRAPDOOR) return climb != 0;

        // An open trapdoor carries on the ladder below it that faces the same way.
        const int side = climb - Block::CLIMB_TRAPDOOR;
        return world->GetBlock(x, y - 1, z).climb == Block::CLIMB_LADDER + side;
    }

private:
    const World* world;
};

} // namespace Volcano

#endif
