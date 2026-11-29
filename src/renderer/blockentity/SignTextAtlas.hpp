#pragma once
#ifndef VOLCANO_BLOCKENTITY_SIGN_TEXT_ATLAS_H
#define VOLCANO_BLOCKENTITY_SIGN_TEXT_ATLAS_H

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>
#include <glm/glm.hpp>
#include "../entity/EntityRenderer.hpp"
#include "../entity/models/EntityJsonModel.hpp"

namespace Pincel {
class Canvas;
}

namespace Volcano {

// Sign text as a texture, for both backends. Each sign face's four lines are
// a small Pincel canvas (a "fake text object": the real text layout and
// font), rasterized once into a slot of one CPU atlas; the backend uploads
// the atlas when Version() changes and draws each face as a quad sampling its
// slot. One quad mesh holds every slot, so a face is just an index range.
// Render thread only (Pincel canvases aren't shared across threads).
class SignTextAtlas
{
public:
    // A slot is vanilla's 90 x 40 font pixels at twice the size, so the font (8 pixels tall, drawn at 16) lands on whole
    // pixels. At 128 x 56 with size 11 the strokes came out thin and uneven.
    static constexpr int SLOT_WIDTH = 180;
    static constexpr int SLOT_HEIGHT = 80;
    static constexpr int COLUMNS = 8;
    static constexpr int ROWS = 12;
    static constexpr int SLOTS = COLUMNS * ROWS;
    static constexpr int WIDTH = COLUMNS * SLOT_WIDTH;
    static constexpr int HEIGHT = ROWS * SLOT_HEIGHT;
    static constexpr int MAX_RENDERS_PER_FRAME = 4;

    // One text quad to draw: a block of text on a sign face. `position` is
    // its centre in the world, `yaw` the entity-shader yaw that turns the
    // mesh's +Z normal to face outward, indices are into BuildMesh()'s mesh.
    struct Quad
    {
        glm::vec3 position;
        float yaw;
        uint32_t firstIndex;
        bool glowing;
    };

    SignTextAtlas();
    ~SignTextAtlas();

    // The shared quad mesh (6 indices per quad): slots 0..SLOTS-1 are the
    // standing/wall board's text size, SLOTS..2*SLOTS-1 the hanging sign's.
    static void BuildMesh(std::vector<EntityJsonModel::Vertex>& vertices, std::vector<uint32_t>& indices);

    // Starts a frame: slots a face doesn't ask for this frame may be reused.
    void BeginFrame();

    // Adds the quads for every sign in `draws` that has text. Renders text
    // that isn't in the atlas yet, a few faces a frame; the rest show up in
    // the following frames.
    void Collect(const std::vector<EntityRenderer::ModeledBEDraw>& draws, std::vector<Quad>& out);

    // RGBA8, straight alpha, WIDTH x HEIGHT. Changes when Version() does.
    const uint8_t* Pixels() const { return pixels.data(); }
    uint64_t Version() const { return version; }

private:
    struct Key
    {
        glm::ivec3 block;
        bool back;
        bool operator==(const Key&) const = default;
    };
    struct KeyHash
    {
        size_t operator()(const Key& key) const
        {
            return static_cast<size_t>(key.block.x) * 73856093u ^ static_cast<size_t>(key.block.y) * 19349663u
                ^ static_cast<size_t>(key.block.z) * 83492791u ^ (key.back ? 0x9E3779B9u : 0u);
        }
    };
    struct Entry
    {
        int slot;
        uint64_t textVersion;
    };
    struct SlotInfo
    {
        bool assigned = false;
        Key key{};
        uint64_t lastFrame = 0;
    };

    int Acquire(const Key& key, const SignSide& side, uint64_t textVersion);
    void RenderSlot(int slot, const SignSide& side);

    std::unique_ptr<Pincel::Canvas> canvas;
    std::vector<uint8_t> pixels;
    std::unordered_map<Key, Entry, KeyHash> entries;
    std::vector<SlotInfo> slots;
    uint64_t frame = 0;
    uint64_t version = 1;
    int rendersThisFrame = 0;
};

} // namespace Volcano

#endif
