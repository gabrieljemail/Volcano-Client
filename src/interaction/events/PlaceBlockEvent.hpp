#pragma once
#ifndef VOLCANO_PLACE_BLOCK_EVENT_H
#define VOLCANO_PLACE_BLOCK_EVENT_H

#include <mutex>
#include <vector>
#include <glm/glm.hpp>
#include "../../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "../../Application.hpp"
#endif
#include "../../audio/BlockSounds.hpp"
#include "../../renderer/terrain/LightEngine.hpp"
#include "../../network/NetworkClient.hpp"
#include "../../renderer/terrain/models/BlockRegistry.hpp"
#include "../InteractionTypes.hpp"

namespace Volcano {

// A secondary-trigger click that landed on a block while holding something
// placeable (see InteractionManager::SecondaryTriggerStart)
struct PlaceBlockEvent {
    glm::ivec3 position;
    glm::ivec3 face;
    Hand hand;
    int32_t predictedStateId = -1;
    // Where on the clicked block the ray hit, 0..1 on each axis (the
    // server picks top or bottom slabs and stairs from it).
    glm::vec3 cursor{0.5f};

    void Dispatch(Application* state) const
    {
        SendBlockPlace(state, hand, position, face, cursor);
        SendArmAnimation(state, hand);

        if (predictedStateId >= 0) PredictLocally(state);
    }

private:
    void PredictLocally(Application* state) const
    {
        glm::ivec3 target = position + face;
        if (!state->world->GetBlock(target.x, target.y, target.z).isAir()) return;

        Block block = BlockRegistry::ResolveStateId(predictedStateId);

        // The server refuses a solid block placed inside the player; don't
        // predict one either, or the client would collide with a ghost.
        if (block.hasCollision())
        {
            glm::vec3 feet = state->player->GetPosition();
            glm::vec3 playerMin(feet.x - Player::HALF_WIDTH, feet.y, feet.z - Player::HALF_WIDTH);
            glm::vec3 playerMax(feet.x + Player::HALF_WIDTH, feet.y + Player::HEIGHT, feet.z + Player::HALF_WIDTH);
            glm::vec3 blockMin(target);
            glm::vec3 blockMax = blockMin + glm::vec3(1.0f);
            if (glm::all(glm::lessThan(playerMin, blockMax)) && glm::all(glm::greaterThan(playerMax, blockMin))) return;
        }

        std::vector<SectionKey> dirty = state->world->SetBlock(target, block);
        if (state->lightEngine != nullptr)
        {
            for (const SectionKey& key : state->lightEngine->OnBlockChanged(target, Block{}, block)) dirty.push_back(key);
        }
        if (!dirty.empty())
        {
            std::lock_guard<std::mutex> lock(state->networkInbox.mutex);
            for (const SectionKey& key : dirty) state->networkInbox.dirtySections.push_back(key);
        }
        if (state->blockSounds != nullptr) state->blockSounds->PlayPlace(block);
    }
};

} // namespace Volcano

#endif
