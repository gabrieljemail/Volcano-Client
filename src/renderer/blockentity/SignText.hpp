#pragma once
#ifndef VOLCANO_BLOCKENTITY_SIGN_TEXT_H
#define VOLCANO_BLOCKENTITY_SIGN_TEXT_H

#include <array>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>
#include <glm/glm.hpp>
#include "../../network/NBT.hpp"
#include "../../network/TextComponent.hpp"

namespace Volcano {

class PacketReader;

// One face of a sign: four lines of styled text, the dye color and the glow.
struct SignSide
{
    std::array<std::vector<ChatSegment>, 4> lines;
    uint32_t dyeColor = 0x000000; // Packed 0xRRGGBB, what an unstyled run is drawn in.
    bool glowing = false;

    bool IsBlank() const;
};

struct SignText
{
    SignSide front;
    SignSide back;
    uint64_t version = 0; // Changes on every Set, so a renderer knows when to redraw.
};

// Sign text received from the server (chunk packets and Block Entity Data),
// keyed by block position. Written by the network and chunk-parse threads,
// read by the render thread.
class SignTextStore
{
public:
    static SignTextStore& Instance();

    // Reads a sign's NBT compound; false if it isn't one (no front_text).
    static bool ParseNbt(const NBT::Tag& tag, SignText& out);

    // Stores the sign at `position` from its NBT; ignores tags that aren't signs.
    void SetFromNbt(glm::ivec3 position, const NBT::Tag& tag);

    // Block Entity Data's tail: network NBT, nameless. Leaves `reader` after it.
    void SetFromPacket(glm::ivec3 position, PacketReader& reader);

    // The sign at `position`, or null. The text itself is immutable; a change replaces it.
    std::shared_ptr<const SignText> Get(glm::ivec3 position) const;
    void RemoveChunk(int chunkX, int chunkZ);
    void Clear();

private:
    struct KeyHash
    {
        size_t operator()(const glm::ivec3& key) const
        {
            return static_cast<size_t>(key.x) * 73856093u ^ static_cast<size_t>(key.y) * 19349663u ^ static_cast<size_t>(key.z) * 83492791u;
        }
    };

    mutable std::mutex mutex;
    std::unordered_map<glm::ivec3, std::shared_ptr<const SignText>, KeyHash> signs;
    uint64_t nextVersion = 1;
};

} // namespace Volcano

#endif
