#pragma once
#ifndef VOLCANO_WORLD_INGEST_H
#define VOLCANO_WORLD_INGEST_H

#include <cstddef>
#include <functional>
#include <optional>
#include <utility>
#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif

namespace Volcano {

// Whatever draws the world, told what changed in it. A client with nothing to
// draw uses the defaults.
class WorldListener {
public:
    virtual ~WorldListener() = default;

    // Between these, chunks are written to: nothing may be reading them.
    virtual void HoldReads() {}
    virtual void ReleaseReads() {}

    virtual void ChunkUnloaded(int chunkX, int chunkZ) {}
    virtual void SectionDirty(const SectionKey& key) {}

    // `ready` (may be empty) is to run once the chunk can be shown.
    virtual void ChunkLoaded(int chunkX, int chunkZ,
            std::function<void()> ready)
    {
        if (ready) ready();
    }
};

// Applies what the network thread left in Application::networkInbox to the
// World, and places the player at the spawn. Sets Application::worldReady.
class WorldIngest {
public:
    explicit WorldIngest(Application* state) : state(state) {}

    struct Result {
        bool didWork = false;
        size_t chunksWaiting = 0;
    };

    // One pass over the inbox, taking at most `maxChunks` new chunks.
    Result Run(WorldListener& listener, size_t maxChunks);

private:
    Application* state;
    bool seenSpawn = false;
    std::optional<std::pair<int, int>> spawnChunk;

    void MoveToSpawn(glm::dvec3 position, glm::dvec3 velocity,
            uint8_t relativeVelocity);
};

} // namespace Volcano

#endif
