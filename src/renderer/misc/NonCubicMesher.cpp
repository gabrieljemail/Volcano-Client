#include "NonCubicMesher.hpp"
#include "MiscVertex.hpp"
#include "../terrain/models/BlockRegistry.hpp"
#include "../terrain/models/ChunkSection.hpp"
#include "../models/SlabBuffer.hpp"
#include "../BiomeColors.hpp"
#include "../BiomeRegistry.hpp"
#include "../BiomeTintGrid.hpp"
#include "../models/PackedVertex.hpp"
#include "../../Logger.hpp"
#include "../../Config.hpp"
#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/constants.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>

namespace Volcano {

// Same "one slab pair, bump-allocated per chunk mesh" scheme ChunkMesher
// uses - see its own comment for why (streamed-in chunks, avoiding a
// GPU buffer/allocation per chunk). Kept entirely separate from
// ChunkMesher's slabs since this mesh is bound by different pipelines
// (nonCubicPipeline/translucentPipeline) with a different vertex format
// (MiscVertex). Two pairs
static std::unique_ptr<SlabBuffer> vertexSlab;
static std::unique_ptr<SlabBuffer> indexSlab;
static std::unique_ptr<SlabBuffer> translucentVertexSlab;
static std::unique_ptr<SlabBuffer> translucentIndexSlab;
static bool slabsInitialized = false;

// How far the scaling below may take a slab past its base size, in percent. A slab only commits memory as meshes need
// it (and stops while the system is low on RAM), so this is a ceiling, not an allocation: 6400% covers the 52x of a render
// distance of 32 against the reference of 4. At 100 (the old default) the scaling never did anything, and the slab
// ran out of room at any large render distance.
static constexpr uint32_t DEFAULT_MAX_SCALE_PERCENT = 6400;

// Scales this mesher's base slab size by how many chunk columns
// Graphics.RenderDistance actually loads - (2*RD+1)^2, the same square-view
// accounting vanilla's own simulation distance uses
static uint64_t SlabSizeForRenderDistance(const std::string& baseSizeMBKey, uint32_t defaultBaseSizeMB) {
    Config* config = Config::Active();
    uint64_t baseSize = (config
        ? std::get<uint32_t>(config->Get(baseSizeMBKey, uint32_t{defaultBaseSizeMB}))
        : defaultBaseSizeMB) * 1024ull * 1024ull;
    uint32_t renderDistance = config
        ? std::get<uint32_t>(config->Get("Graphics.RenderDistance", uint32_t{8}))
        : 8;
    uint32_t referenceRenderDistance = config
        ? std::get<uint32_t>(config->Get("Graphics.SlabSize.ReferenceRenderDistance", uint32_t{4}))
        : 4;
    uint32_t maxScalePercent = config
        ? std::get<uint32_t>(config->Get("Graphics.SlabSize.MaxScalePercent", uint32_t{DEFAULT_MAX_SCALE_PERCENT}))
        : DEFAULT_MAX_SCALE_PERCENT;

    double columns = (2.0 * renderDistance + 1.0) * (2.0 * renderDistance + 1.0);
    double referenceColumns = (2.0 * referenceRenderDistance + 1.0) * (2.0 * referenceRenderDistance + 1.0);
    double scale = std::min(columns / referenceColumns, static_cast<double>(maxScalePercent) / 100.0);
    double scaled = static_cast<double>(baseSize) * scale;
    return std::max<uint64_t>(baseSize, static_cast<uint64_t>(scaled));
}

static void EnsureSlabsInitialized() {
    if (slabsInitialized) return;

    uint64_t slabSize = SlabSizeForRenderDistance("Graphics.SlabSize.NonCubicMB",
        static_cast<uint32_t>(NonCubicMesher::DEFAULT_SLAB_SIZE / (1024ull * 1024ull)));
    vertexSlab = CreateSlabBuffer();
    vertexSlab->Init(slabSize, SlabUsageVertex);
    indexSlab = CreateSlabBuffer();
    indexSlab->Init(slabSize, SlabUsageIndex);
    translucentVertexSlab = CreateSlabBuffer();
    translucentVertexSlab->Init(slabSize, SlabUsageVertex);
    translucentIndexSlab = CreateSlabBuffer();
    translucentIndexSlab->Init(slabSize, SlabUsageIndex);
    slabsInitialized = true;
}

void NonCubicMesher::PrepareSlabs() {
    EnsureSlabsInitialized();
}

void NonCubicMesher::Shutdown() {
    if (!slabsInitialized) return;

    vertexSlab->Destroy();
    vertexSlab.reset();
    indexSlab->Destroy();
    indexSlab.reset();
    translucentVertexSlab->Destroy();
    translucentVertexSlab.reset();
    translucentIndexSlab->Destroy();
    translucentIndexSlab.reset();
    slabsInitialized = false;
}

bool NonCubicMesher::ReleaseMesh(const Mesh& mesh) {
    if (!slabsInitialized) return false;
    bool owned = false;
    for (SlabBuffer* slab : { vertexSlab.get(), translucentVertexSlab.get() }) {
        if (mesh.vertexBytes > 0 && slab->Owns(mesh.vertexBuffer)) {
            slab->Free(mesh.vertexBuffer, mesh.vertexOffset, mesh.vertexBytes);
            owned = true;
        }
    }
    for (SlabBuffer* slab : { indexSlab.get(), translucentIndexSlab.get() }) {
        if (mesh.indexBytes > 0 && slab->Owns(mesh.indexBuffer)) {
            slab->Free(mesh.indexBuffer, mesh.indexOffset, mesh.indexBytes);
            owned = true;
        }
    }
    return owned;
}

SlabStats NonCubicMesher::GetSlabStats() {
    if (!vertexSlab || !indexSlab || !translucentVertexSlab || !translucentIndexSlab) return {};
    return SlabStats{
        vertexSlab->GetUsed() + indexSlab->GetUsed()
            + translucentVertexSlab->GetUsed() + translucentIndexSlab->GetUsed(),
        vertexSlab->GetCapacity() + indexSlab->GetCapacity()
            + translucentVertexSlab->GetCapacity() + translucentIndexSlab->GetCapacity(),
        vertexSlab->GetLimit() + indexSlab->GetLimit()
            + translucentVertexSlab->GetLimit() + translucentIndexSlab->GetLimit(),
        vertexSlab->GetBlockCount() + indexSlab->GetBlockCount()
            + translucentVertexSlab->GetBlockCount() + translucentIndexSlab->GetBlockCount()
    };
}

// Neighbor offset for each of ChunkMesher's 6 face indices
static constexpr int FACE_DX[6] = { 0, 0, 0, 0, 1, -1 };
static constexpr int FACE_DY[6] = { 1, -1, 0, 0, 0, 0 };
static constexpr int FACE_DZ[6] = { 0, 0, -1, 1, 0, 0 };

// Reads a block that may be outside this chunk's own 0..CHUNK_SIZE_X-1 /
// 0..CHUNK_SIZE_Z-1 horizontal range by falling back to World for anything
// that crosses into a neighboring chunk
static Block GetBlockAcrossChunks(const Chunk& chunk, const World& world, int lx, int ly, int lz) {
    if (lx >= 0 && lx < CHUNK_SIZE_X && lz >= 0 && lz < CHUNK_SIZE_Z) {
        return chunk.getBlock(lx, ly, lz);
    }

    int worldX = chunk.getX() * CHUNK_SIZE_X + lx;
    int worldZ = chunk.getZ() * CHUNK_SIZE_Z + lz;
    return world.GetBlock(worldX, ly + WORLD_MIN_Y, worldZ);
}

// Same cross-chunk fallback, for the light sample at the block a face is
// exposed to (see ChunkMesher's own GetLightAcrossChunks). Both channels
// from one lookup
static LightSample GetLightAcrossChunks(const Chunk& chunk, const World& world, int lx, int ly, int lz) {
    if (lx >= 0 && lx < CHUNK_SIZE_X && lz >= 0 && lz < CHUNK_SIZE_Z) {
        return chunk.getLightSample(lx, ly, lz);
    }

    int worldX = chunk.getX() * CHUNK_SIZE_X + lx;
    int worldZ = chunk.getZ() * CHUNK_SIZE_Z + lz;
    return world.GetLightSample(worldX, ly + WORLD_MIN_Y, worldZ);
}

// Four corners of one face of an axis-aligned box, in some consistent
// (not necessarily outward-CCW) winding
static std::array<glm::vec3, 4> FaceCorners(const glm::vec3& min, const glm::vec3& max, int faceIndex) {
    switch (faceIndex) {
        case 0: return { glm::vec3(min.x, max.y, min.z), glm::vec3(max.x, max.y, min.z),
                          glm::vec3(max.x, max.y, max.z), glm::vec3(min.x, max.y, max.z) }; // Up
        case 1: return { glm::vec3(min.x, min.y, min.z), glm::vec3(min.x, min.y, max.z),
                          glm::vec3(max.x, min.y, max.z), glm::vec3(max.x, min.y, min.z) }; // Down
        case 2: return { glm::vec3(max.x, min.y, min.z), glm::vec3(min.x, min.y, min.z),
                          glm::vec3(min.x, max.y, min.z), glm::vec3(max.x, max.y, min.z) }; // North (-Z)
        case 3: return { glm::vec3(min.x, min.y, max.z), glm::vec3(max.x, min.y, max.z),
                          glm::vec3(max.x, max.y, max.z), glm::vec3(min.x, max.y, max.z) }; // South (+Z)
        case 4: return { glm::vec3(max.x, min.y, max.z), glm::vec3(max.x, min.y, min.z),
                          glm::vec3(max.x, max.y, min.z), glm::vec3(max.x, max.y, max.z) }; // East (+X)
        default: return { glm::vec3(min.x, min.y, min.z), glm::vec3(min.x, min.y, max.z),
                          glm::vec3(min.x, max.y, max.z), glm::vec3(min.x, max.y, min.z) }; // West (-X)
    }
}

// What a quad's vertices carry for tinting: the shader kind (BiomeColors.hpp's BiomeTint) and the baked RGB565 color.
struct MiscTint {
    uint8_t kind = 0;
    uint32_t color = 0;
};

// The biome colors of the section being meshed, shared by every quad it emits (MeshChunkSection sets it up; the
// grid is only built once a tinted quad asks for it).
struct TintScope {
    const Chunk& chunk;
    const World& world;
    int sectionY;
    int blendRadius;
    std::shared_ptr<const BiomeRegistry::Snapshot> biomes = BiomeRegistry::Get();
    std::optional<BiomeTintGrid> grid;
};
static thread_local TintScope* g_tintScope = nullptr;

// The tint of a face with this texture on the block at chunk-local (bx, by, bz).
static MiscTint TintFor(const std::string& textureName, int bx, int by, int bz) {
    TextureTint tint = ClassifyTint(textureName);
    if (tint.source == TintSource::None || g_tintScope == nullptr) return {};

    uint32_t rgb = tint.constant;
    if (tint.source != TintSource::Constant) {
        TintScope& scope = *g_tintScope;
        if (!scope.grid) {
            scope.grid.emplace(*scope.biomes, scope.blendRadius, scope.sectionY, [&scope](int x, int y, int z) -> int {
                if (x >= 0 && x < CHUNK_SIZE_X && z >= 0 && z < CHUNK_SIZE_Z) return scope.chunk.getBiome(x, y, z);
                return scope.world.GetBiome(scope.chunk.getX() * CHUNK_SIZE_X + x, y + WORLD_MIN_Y,
                    scope.chunk.getZ() * CHUNK_SIZE_Z + z);
            });
        }
        rgb = scope.grid->Color(tint.source, bx, by, bz);
    }
    return { static_cast<uint8_t>(ShaderKind(tint.source)), PackedVertex::PackColor565(rgb) };
}

// uvRect is (u1,v1,u2,v2) in 0..16 model-space texture units (matching the
// model JSON's own "uv"
static std::array<glm::vec2, 4> CornerUVs(const glm::vec4& uvRect, bool verticalFace) {
    glm::vec2 uvMin = glm::vec2(uvRect.x, uvRect.y) / 16.0f;
    glm::vec2 uvMax = glm::vec2(uvRect.z, uvRect.w) / 16.0f;
    float vBottom = verticalFace ? uvMax.y : uvMin.y;
    float vTop = verticalFace ? uvMin.y : uvMax.y;
    return {
        glm::vec2(uvMin.x, vBottom), glm::vec2(uvMax.x, vBottom),
        glm::vec2(uvMax.x, vTop), glm::vec2(uvMin.x, vTop)
    };
}

// The texture coordinates of one face's corners. A blockstate x/y turns the element's geometry and its textures
// along with it (vanilla's uvlock off), so each corner takes the texture of the unturned corner it now sits on.
static std::array<glm::vec2, 4> ElementCornerUVs(const BlockRegistry::NonCubeElement& element, int face,
        const glm::vec3& blockOrigin, const std::array<glm::vec3, 4>& corners) {
    if (element.rotX == 0 && element.rotY == 0) return CornerUVs(element.faceUVs[static_cast<size_t>(face)], face >= 2);

    // BlockRegistry turns X, then Y, about the block's center; this undoes it, Y first.
    const glm::vec3 center = blockOrigin + glm::vec3(0.5f);
    const glm::mat4 undo = glm::rotate(glm::mat4(1.0f), glm::radians(static_cast<float>(element.rotX)), glm::vec3(1, 0, 0))
        * glm::rotate(glm::mat4(1.0f), glm::radians(static_cast<float>(element.rotY)), glm::vec3(0, 1, 0));
    auto unturn = [&](const glm::vec3& p) { return glm::vec3(undo * glm::vec4(p - center, 1.0f)) + center; };

    // The unturned box: the turned one's corners, undone, bound it.
    const glm::vec3 turnedMin = blockOrigin + element.from / 16.0f;
    const glm::vec3 turnedMax = blockOrigin + element.to / 16.0f;
    glm::vec3 boxMin(1e30f), boxMax(-1e30f);
    for (int c = 0; c < 8; c++) {
        glm::vec3 corner((c & 1) ? turnedMax.x : turnedMin.x, (c & 2) ? turnedMax.y : turnedMin.y,
            (c & 4) ? turnedMax.z : turnedMin.z);
        glm::vec3 unturned = unturn(corner);
        boxMin = glm::min(boxMin, unturned);
        boxMax = glm::max(boxMax, unturned);
    }

    // The unturned face this one came from, by its normal.
    static constexpr glm::vec3 NORMALS[6] = { {0, 1, 0}, {0, -1, 0}, {0, 0, -1}, {0, 0, 1}, {1, 0, 0}, {-1, 0, 0} };
    glm::vec3 turnedNormal = glm::vec3(undo * glm::vec4(NORMALS[face], 0.0f));
    int source = face;
    for (int f = 0; f < 6; f++) {
        if (glm::dot(turnedNormal, NORMALS[f]) > 0.5f) source = f;
    }

    const std::array<glm::vec3, 4> sourceCorners = FaceCorners(boxMin, boxMax, source);
    const std::array<glm::vec2, 4> sourceUVs = CornerUVs(element.faceUVs[static_cast<size_t>(face)], source >= 2);
    std::array<glm::vec2, 4> uvs{};
    for (size_t i = 0; i < 4; i++) {
        glm::vec3 unturned = unturn(corners[i]);
        float best = 1e30f;
        for (size_t j = 0; j < 4; j++) {
            glm::vec3 d = unturned - sourceCorners[j];
            float distance = glm::dot(d, d);
            if (distance < best) {
                best = distance;
                uvs[i] = sourceUVs[j];
            }
        }
    }
    return uvs;
}

static void EmitQuad(std::vector<MiscVertex>& vertices, std::vector<uint32_t>& indices,
        const std::array<glm::vec3, 4>& corners, const std::array<glm::vec2, 4>& uvs,
        uint16_t textureLayer, const MiscTint& tint, LightSample light) {
    uint32_t base = static_cast<uint32_t>(vertices.size());
    uint32_t packed = MiscVertex::Pack(textureLayer, light.sky, light.block, tint.kind);

    for (int i = 0; i < 4; i++) {
        vertices.push_back(MiscVertex{ corners[static_cast<size_t>(i)], uvs[static_cast<size_t>(i)], packed, tint.color });
    }

    indices.insert(indices.end(), { base, base + 1, base + 2, base + 2, base + 3, base });
}

// True when element's face f lies exactly on the block's 0..16 boundary
// along the axis its normal points
static bool IsFaceFlush(const BlockRegistry::NonCubeElement& element, int face) {
    constexpr float EPS = 0.01f;
    switch (face) {
        case 0: return element.to.y > 16.0f - EPS;   // Up
        case 1: return element.from.y < EPS;         // Down
        case 2: return element.from.z < EPS;         // North
        case 3: return element.to.z > 16.0f - EPS;   // South
        case 4: return element.to.x > 16.0f - EPS;   // East
        default: return element.from.x < EPS;        // West
    }
}

// Emits every present face of one model element (a box in 0..16 model-space
// units), skipping any face IsFaceFlush() above says is fully hidden behind
// a solid neighbor
static void MeshElementFaces(const BlockRegistry::NonCubeElement& element, const Chunk& chunk, const World& world,
        int bx, int by, int bz, const glm::vec3& blockOrigin, const TextureManager& textureManager,
        std::vector<MiscVertex>& vertices, std::vector<uint32_t>& indices) {
    glm::vec3 boxMin = blockOrigin + element.from / 16.0f;
    glm::vec3 boxMax = blockOrigin + element.to / 16.0f;

    for (int f = 0; f < 6; f++) {
        const std::string& textureName = element.faceTextures[static_cast<size_t>(f)];
        if (textureName.empty()) continue;

        if (IsFaceFlush(element, f)) {
            Block neighbor = GetBlockAcrossChunks(chunk, world, bx + FACE_DX[f], by + FACE_DY[f], bz + FACE_DZ[f]);
            if (neighbor.isOpaque()) continue;
        }

        uint16_t layer = textureManager.GetBlockLayerIndex(textureName);
        LightSample light = GetLightAcrossChunks(chunk, world, bx + FACE_DX[f], by + FACE_DY[f], bz + FACE_DZ[f]);
        std::array<glm::vec3, 4> corners = FaceCorners(boxMin, boxMax, f);
        EmitQuad(vertices, indices, corners, ElementCornerUVs(element, f, blockOrigin, corners),
            layer, TintFor(textureName, bx, by, bz), light);
    }
}

// Transparent full cubes (glass, slime, ice, ...) skip a face when the
// immediate neighbor shares the exact same non-cube visual (same-type glass
// panes don't show their shared internal face) OR is a fully opaque block
// (every face of a full cube is flush by construction, so an opaque neighbor
// there is the exact same coplanar-face flicker IsFaceFlush/MeshElementFaces
// above fixes for partial shapes
static void MeshTransparentCube(const BlockRegistry::NonCubeElement& element, uint16_t visualId,
        const Chunk& chunk, const World& world, int bx, int by, int bz, const glm::vec3& blockOrigin,
        const TextureManager& textureManager, std::vector<MiscVertex>& vertices, std::vector<uint32_t>& indices) {
    glm::vec3 boxMin = blockOrigin + element.from / 16.0f;
    glm::vec3 boxMax = blockOrigin + element.to / 16.0f;

    for (int f = 0; f < 6; f++) {
        const std::string& textureName = element.faceTextures[static_cast<size_t>(f)];
        if (textureName.empty()) continue;

        Block neighbor = GetBlockAcrossChunks(chunk, world, bx + FACE_DX[f], by + FACE_DY[f], bz + FACE_DZ[f]);
        if (neighbor.nonCubeVisualId == visualId || neighbor.isOpaque()) continue;

        uint16_t layer = textureManager.GetBlockLayerIndex(textureName);
        LightSample light = GetLightAcrossChunks(chunk, world, bx + FACE_DX[f], by + FACE_DY[f], bz + FACE_DZ[f]);
        std::array<glm::vec3, 4> corners = FaceCorners(boxMin, boxMax, f);
        EmitQuad(vertices, indices, corners, ElementCornerUVs(element, f, blockOrigin, corners),
            layer, TintFor(textureName, bx, by, bz), light);
    }
}

// Fluids, drawn the way vanilla's FluidRenderer does. Each top corner takes
// the weighted average of the four cells around it (full-height neighbors
// dominate, solids don't count), and the fluid reads as full height under
// more of itself, so neighboring surfaces join into one slope. Side faces
// span the two corner heights beside them.
struct FluidCell {
    uint8_t kind = 0;   // 0 = not a fluid, 1 = water, 2 = lava.
    float height = 0.0f;
    bool solid = false;
};

// The water in a block that holds it (waterlogged, seagrass, kelp): a still source, like vanilla's 8/9 surface.
static constexpr float HELD_WATER_HEIGHT = 8.0f / 9.0f;

static const BlockRegistry::NonCubeVisual& HeldWaterVisual() {
    static const BlockRegistry::NonCubeVisual visual = [] {
        BlockRegistry::NonCubeVisual water;
        water.shape = BlockRegistry::NonCubeShape::Liquid;
        water.fluidKind = 1;
        water.fluidHeight = HELD_WATER_HEIGHT;
        return water;
    }();
    return visual;
}

static FluidCell FluidAt(const Chunk& chunk, const World& world, int x, int y, int z) {
    Block block = GetBlockAcrossChunks(chunk, world, x, y, z);
    FluidCell cell;
    if (block.holdsWater) {
        cell.kind = 1;
        cell.height = HELD_WATER_HEIGHT;
        return cell;
    }
    if (block.nonCubeVisualId != 0) {
        const BlockRegistry::NonCubeVisual& visual = BlockRegistry::GetNonCubeVisual(block.nonCubeVisualId);
        if (visual.shape == BlockRegistry::NonCubeShape::Liquid) {
            cell.kind = visual.fluidKind;
            cell.height = visual.fluidHeight;
            return cell;
        }
    }
    cell.solid = block.hasCollision();
    return cell;
}

// -1 for a solid cell, 0 for open air, otherwise the fluid's surface height.
static float FluidHeightAt(uint8_t kind, const Chunk& chunk, const World& world, int x, int y, int z) {
    if (FluidAt(chunk, world, x, y + 1, z).kind == kind) return 1.0f;
    FluidCell cell = FluidAt(chunk, world, x, y, z);
    if (cell.kind == kind) return cell.height;
    return cell.solid ? -1.0f : 0.0f;
}

static float FluidCornerHeight(uint8_t kind, const Chunk& chunk, const World& world,
        float own, float sideA, float sideB, int diagonalX, int diagonalY, int diagonalZ) {
    if (sideA >= 1.0f || sideB >= 1.0f) return 1.0f;

    float total = 0.0f, weight = 0.0f;
    auto add = [&](float height) {
        if (height >= 0.8f) { total += height * 10.0f; weight += 10.0f; }
        else if (height >= 0.0f) { total += height; weight += 1.0f; }
    };
    if (sideA > 0.0f || sideB > 0.0f) {
        float diagonal = FluidHeightAt(kind, chunk, world, diagonalX, diagonalY, diagonalZ);
        if (diagonal >= 1.0f) return 1.0f;
        add(diagonal);
    }
    add(own);
    add(sideA);
    add(sideB);
    return weight > 0.0f ? total / weight : 0.0f;
}

// Which layer(s) a fluid sprite is drawn from, and its frames (see TextureManager::GetAnimation).
struct FluidSprite {
    uint16_t layer = 0;
    uint32_t animation = 0; // MiscVertex::PackAnimation, or 0 for a static texture.
};

static FluidSprite FluidSpriteFor(const TextureManager& textureManager, const char* name) {
    FluidSprite sprite;
    sprite.layer = textureManager.GetLayerIndex(name);
    if (const TextureAnimation* animation = textureManager.GetAnimation(name)) {
        sprite.animation = MiscVertex::PackAnimation(animation->frameCount, animation->frameTicks);
    }
    return sprite;
}

// A fluid quad with a texture coordinate (0..1 across the sprite's frame) on every corner.
static void EmitFluidQuad(std::vector<MiscVertex>& vertices, std::vector<uint32_t>& indices,
        const std::array<glm::vec3, 4>& corners, const std::array<glm::vec2, 4>& uvs,
        const FluidSprite& sprite, const MiscTint& tint, LightSample light) {
    uint32_t base = static_cast<uint32_t>(vertices.size());
    uint32_t packed = MiscVertex::Pack(sprite.layer, light.sky, light.block, tint.kind);
    for (size_t i = 0; i < 4; i++) {
        vertices.push_back(MiscVertex{ corners[i], uvs[i], packed, tint.color | sprite.animation });
    }
    indices.insert(indices.end(), { base, base + 1, base + 2, base + 2, base + 3, base });
}

// Which way the fluid in this block runs, horizontally (vanilla's FlowingFluid.getFlow): toward each lower
// neighbour, or down a step beside it, weighted by the drop. Zero for a still pool.
static glm::vec2 FluidFlow(const BlockRegistry::NonCubeVisual& visual, const Chunk& chunk, const World& world,
        int bx, int by, int bz) {
    const uint8_t kind = visual.fluidKind;
    const float ownHeight = visual.fluidHeight;
    constexpr int STEP_X[4] = { 0, 1, 0, -1 };
    constexpr int STEP_Z[4] = { -1, 0, 1, 0 };

    glm::vec2 flow(0.0f);
    for (int i = 0; i < 4; i++) {
        int x = bx + STEP_X[i], z = bz + STEP_Z[i];
        FluidCell neighbor = FluidAt(chunk, world, x, by, z);
        if (neighbor.kind != 0 && neighbor.kind != kind) continue; // Another fluid doesn't pull this one.

        float height = neighbor.kind == kind ? neighbor.height : 0.0f;
        float pull = 0.0f;
        if (height == 0.0f) {
            if (neighbor.solid) continue;
            FluidCell below = FluidAt(chunk, world, x, by - 1, z);
            if (below.kind != 0 && below.kind != kind) continue;
            height = below.kind == kind ? below.height : 0.0f;
            if (height > 0.0f) pull = ownHeight - (height - 0.8888889f);
        } else {
            pull = ownHeight - height;
        }
        flow += glm::vec2(static_cast<float>(STEP_X[i]), static_cast<float>(STEP_Z[i])) * pull;
    }
    return flow;
}

// A still, flat fluid surface (every corner at one height, no current) waiting to be merged with the cells beside it:
// a lake or an ocean is thousands of these and each used to be a quad of its own.
struct FlatFluidTop {
    bool used = false;
    bool merged = false;
    float height = 0.0f;
    uint8_t sky = 0, block = 0;
    uint8_t tintKind = 0;
    uint32_t tintColor = 0;

    bool SameAs(const FlatFluidTop& other) const {
        return used && other.used && !other.merged && std::fabs(height - other.height) < 1e-4f && sky == other.sky
            && block == other.block && tintKind == other.tintKind && tintColor == other.tintColor;
    }
};

struct FlatFluidTops {
    std::array<FlatFluidTop, CHUNK_SIZE_X * CHUNK_SIZE_Z> cells;
    bool any = false;

    void Add(int x, int z, float height, LightSample light, const MiscTint& tint) {
        FlatFluidTop& cell = cells[static_cast<size_t>(z) * CHUNK_SIZE_X + static_cast<size_t>(x)];
        cell = { true, false, height, light.sky, light.block, tint.kind, tint.color };
        any = true;
    }
};

// Emits the collected tops of one layer (blocks `y` above the section's floor) as the fewest rectangles the greedy
// sweep finds, the sprite repeating across each (the texture array's sampler wraps), and empties the set.
static void FlushFlatFluidTops(FlatFluidTops& tops, uint8_t kind, int y, const TextureManager& textureManager,
        std::vector<MiscVertex>& vertices, std::vector<uint32_t>& indices) {
    if (!tops.any) return;
    const FluidSprite still = FluidSpriteFor(textureManager, kind == 2 ? "lava_still" : "water_still");

    for (int z = 0; z < CHUNK_SIZE_Z; z++) {
        for (int x = 0; x < CHUNK_SIZE_X; x++) {
            FlatFluidTop& first = tops.cells[static_cast<size_t>(z) * CHUNK_SIZE_X + static_cast<size_t>(x)];
            if (!first.used || first.merged) continue;

            int width = 1;
            while (x + width < CHUNK_SIZE_X
                   && first.SameAs(tops.cells[static_cast<size_t>(z) * CHUNK_SIZE_X + static_cast<size_t>(x + width)])) width++;
            int depth = 1;
            for (; z + depth < CHUNK_SIZE_Z; depth++) {
                bool rowMatches = true;
                for (int i = 0; i < width && rowMatches; i++) {
                    rowMatches = first.SameAs(tops.cells[static_cast<size_t>(z + depth) * CHUNK_SIZE_X + static_cast<size_t>(x + i)]);
                }
                if (!rowMatches) break;
            }
            for (int dz = 0; dz < depth; dz++) {
                for (int dx = 0; dx < width; dx++) {
                    tops.cells[static_cast<size_t>(z + dz) * CHUNK_SIZE_X + static_cast<size_t>(x + dx)].merged = true;
                }
            }

            const float top = static_cast<float>(y) + first.height;
            const float fx = static_cast<float>(x), fz = static_cast<float>(z);
            const float fw = static_cast<float>(width), fd = static_cast<float>(depth);
            const std::array<glm::vec3, 4> corners = {
                glm::vec3(fx, top, fz), glm::vec3(fx + fw, top, fz),
                glm::vec3(fx + fw, top, fz + fd), glm::vec3(fx, top, fz + fd) };
            const std::array<glm::vec2, 4> uvs = { glm::vec2(0.0f, 0.0f), glm::vec2(fw, 0.0f),
                glm::vec2(fw, fd), glm::vec2(0.0f, fd) };
            EmitFluidQuad(vertices, indices, corners, uvs, still, MiscTint{ first.tintKind, first.tintColor },
                LightSample{ first.sky, first.block });
        }
    }
    tops = FlatFluidTops{};
}

static void MeshFluid(const BlockRegistry::NonCubeVisual& visual, const Chunk& chunk, const World& world,
        int bx, int by, int bz, const glm::vec3& blockOrigin, const TextureManager& textureManager,
        std::vector<MiscVertex>& vertices, std::vector<uint32_t>& indices, FlatFluidTops& flatTops) {
    const uint8_t kind = visual.fluidKind;
    const bool lava = kind == 2;
    const FluidSprite still = FluidSpriteFor(textureManager, lava ? "lava_still" : "water_still");
    const FluidSprite flowing = FluidSpriteFor(textureManager, lava ? "lava_flow" : "water_flow");
    MiscTint tint = lava ? MiscTint{} : TintFor("water_still", bx, by, bz);
    auto lightAt = [&](int x, int y, int z) {
        if (lava) return LightSample{ 15, 15 }; // Lava glows at full brightness.
        return GetLightAcrossChunks(chunk, world, x, y, z);
    };
    auto hidden = [&](int x, int y, int z) {
        Block block = GetBlockAcrossChunks(chunk, world, x, y, z);
        if (block.isOpaque()) return true;
        return FluidAt(chunk, world, x, y, z).kind == kind;
    };

    float own = FluidHeightAt(kind, chunk, world, bx, by, bz);
    float north = FluidHeightAt(kind, chunk, world, bx, by, bz - 1);
    float south = FluidHeightAt(kind, chunk, world, bx, by, bz + 1);
    float east = FluidHeightAt(kind, chunk, world, bx + 1, by, bz);
    float west = FluidHeightAt(kind, chunk, world, bx - 1, by, bz);

    // Same fluid above: this cell is full height with no visible top.
    const bool submerged = FluidAt(chunk, world, bx, by + 1, bz).kind == kind;
    float hNW = 1.0f, hSW = 1.0f, hSE = 1.0f, hNE = 1.0f;
    if (!submerged)
    {
        hNW = FluidCornerHeight(kind, chunk, world, own, north, west, bx - 1, by, bz - 1);
        hSW = FluidCornerHeight(kind, chunk, world, own, south, west, bx - 1, by, bz + 1);
        hSE = FluidCornerHeight(kind, chunk, world, own, south, east, bx + 1, by, bz + 1);
        hNE = FluidCornerHeight(kind, chunk, world, own, north, east, bx + 1, by, bz - 1);
    }

    const glm::vec3 min = blockOrigin, max = blockOrigin + glm::vec3(1.0f);
    float y0 = min.y;

    if (!hidden(bx, by + 1, bz)) {
        std::array<glm::vec3, 4> top = {
            glm::vec3(min.x, y0 + hNW, min.z), glm::vec3(max.x, y0 + hNE, min.z),
            glm::vec3(max.x, y0 + hSE, max.z), glm::vec3(min.x, y0 + hSW, max.z) };

        // Still: the whole sprite. Flowing: the flow sprite turned to run along the current, over about 0.7 of
        // its width, the way vanilla's FluidRenderer draws it. Corners go NW, NE, SE, SW.
        glm::vec2 flow = submerged ? glm::vec2(0.0f) : FluidFlow(visual, chunk, world, bx, by, bz);
        if (glm::dot(flow, flow) < 1e-10f) {
            const bool flat = hNW == hNE && hNE == hSE && hSE == hSW;
            if (flat) {
                // Joined with its neighbours later (FlushFlatFluidTops).
                flatTops.Add(bx, bz, hNW, lightAt(bx, by + 1, bz), tint);
            } else {
                const std::array<glm::vec2, 4> uvs = { glm::vec2(0.0f, 0.0f), glm::vec2(1.0f, 0.0f),
                    glm::vec2(1.0f, 1.0f), glm::vec2(0.0f, 1.0f) };
                EmitFluidQuad(vertices, indices, top, uvs, still, tint, lightAt(bx, by + 1, bz));
            }
        } else {
            float angle = std::atan2(flow.y, flow.x) - glm::half_pi<float>();
            float s = std::sin(angle) * 0.25f, c = std::cos(angle) * 0.25f;
            const std::array<glm::vec2, 4> uvs = {
                glm::vec2(0.5f + (-c - s), 0.5f + (-c + s)), // NW
                glm::vec2(0.5f + (c - s), 0.5f + (-c - s)),  // NE
                glm::vec2(0.5f + (c + s), 0.5f + (c - s)),   // SE
                glm::vec2(0.5f + (-c + s), 0.5f + (c + s)) };// SW
            EmitFluidQuad(vertices, indices, top, uvs, flowing, tint, lightAt(bx, by + 1, bz));
        }
    }
    if (!hidden(bx, by - 1, bz)) {
        const std::array<glm::vec2, 4> uvs = { glm::vec2(0.0f, 0.0f), glm::vec2(1.0f, 0.0f),
            glm::vec2(1.0f, 1.0f), glm::vec2(0.0f, 1.0f) };
        EmitFluidQuad(vertices, indices, FaceCorners(min, glm::vec3(max.x, min.y, max.z), 1), uvs, still, tint,
            lightAt(bx, by - 1, bz));
    }

    // Corners run bottom A, bottom B, top B, top A; hA and hB are the surface heights above A and B.
    struct Side { int dx, dz; std::array<glm::vec3, 4> corners; float hA, hB; };
    Side sides[4] = {
        { 0, -1, { glm::vec3(max.x, y0, min.z), glm::vec3(min.x, y0, min.z),
                   glm::vec3(min.x, y0 + hNW, min.z), glm::vec3(max.x, y0 + hNE, min.z) }, hNE, hNW },
        { 0, 1, { glm::vec3(min.x, y0, max.z), glm::vec3(max.x, y0, max.z),
                  glm::vec3(max.x, y0 + hSE, max.z), glm::vec3(min.x, y0 + hSW, max.z) }, hSW, hSE },
        { 1, 0, { glm::vec3(max.x, y0, max.z), glm::vec3(max.x, y0, min.z),
                  glm::vec3(max.x, y0 + hNE, min.z), glm::vec3(max.x, y0 + hSE, max.z) }, hSE, hNE },
        { -1, 0, { glm::vec3(min.x, y0, min.z), glm::vec3(min.x, y0, max.z),
                   glm::vec3(min.x, y0 + hSW, max.z), glm::vec3(min.x, y0 + hNW, min.z) }, hNW, hSW },
    };
    for (const Side& side : sides) {
        if (hidden(bx + side.dx, by, bz + side.dz)) continue;

        // Always the flow sprite, a block wide and tall in its top-left quarter, hung from the surface down.
        const std::array<glm::vec2, 4> uvs = {
            glm::vec2(0.0f, 0.5f), glm::vec2(0.5f, 0.5f),
            glm::vec2(0.5f, (1.0f - side.hB) * 0.5f), glm::vec2(0.0f, (1.0f - side.hA) * 0.5f) };
        EmitFluidQuad(vertices, indices, side.corners, uvs, flowing, tint, lightAt(bx + side.dx, by, bz + side.dz));
    }
}

// N billboard planes through the block's center, evenly spaced across 180°
// (each plane is visible from both sides - the non-cubic pipeline disables
// backface culling
static void MeshCross(const BlockRegistry::NonCubeVisual& visual, const Chunk& chunk,
        int bx, int by, int bz, const glm::vec3& blockOrigin, const TextureManager& textureManager,
        std::vector<MiscVertex>& vertices, std::vector<uint32_t>& indices) {
    uint16_t layer = textureManager.GetBlockLayerIndex(visual.crossTexture);
    MiscTint tint = TintFor(visual.crossTexture, bx, by, bz);
    // Flat - a billboard has no single well-defined face normal to sample a neighbor by; use the block's own light.
    LightSample light = chunk.getLightSample(bx, by, bz);

    glm::vec3 center = blockOrigin + glm::vec3(0.5f, 0.0f, 0.5f);
    int planeCount = CROSS_BILLBOARD_COUNT > 0 ? CROSS_BILLBOARD_COUNT : 1;

    for (int i = 0; i < planeCount; i++) {
        float angle = glm::radians(45.0f + 180.0f * static_cast<float>(i) / static_cast<float>(planeCount));
        glm::vec3 half = glm::vec3(std::cos(angle), 0.0f, std::sin(angle)) * 0.5f;

        glm::vec3 p0 = center - half;
        glm::vec3 p1 = center + half;

        std::array<glm::vec3, 4> corners = {
            glm::vec3(p0.x, blockOrigin.y, p0.z),
            glm::vec3(p1.x, blockOrigin.y, p1.z),
            glm::vec3(p1.x, blockOrigin.y + 1.0f, p1.z),
            glm::vec3(p0.x, blockOrigin.y + 1.0f, p0.z),
        };
        EmitQuad(vertices, indices, corners, CornerUVs(glm::vec4(0.0f, 0.0f, 16.0f, 16.0f), true), layer, tint, light);
    }
}

// Bump-allocates one Mesh's vertices/indices into the given slab pair -
// shared by MeshChunk's two outputs (cutout and translucent) below so the
// allocate-or-fall-back-to-empty logic only exists once.
static Mesh BuildMesh(const std::vector<MiscVertex>& vertices, const std::vector<uint32_t>& indices,
        const glm::mat4& modelMatrix, SlabBuffer* targetVertexSlab, SlabBuffer* targetIndexSlab) {
    Mesh mesh{};
    mesh.vertexCount = static_cast<uint32_t>(vertices.size());
    mesh.indexCount = static_cast<uint32_t>(indices.size());
    mesh.modelMatrix = modelMatrix;

    if (mesh.vertexCount > 0) {
        EnsureSlabsInitialized();

        uint64_t vertexBufferSize = sizeof(MiscVertex) * vertices.size();
        uint64_t vertexOffset = 0;
        bool vertexOk = targetVertexSlab->Allocate(vertices.data(), vertexBufferSize, sizeof(MiscVertex), mesh.vertexBuffer, vertexOffset);
        if (vertexOk) {
            mesh.vertexOffset = vertexOffset;
            mesh.vertexBytes = vertexBufferSize;
        }

        uint64_t indexBufferSize = sizeof(uint32_t) * indices.size();
        uint64_t indexOffset = 0;
        bool indexOk = targetIndexSlab->Allocate(indices.data(), indexBufferSize, sizeof(uint32_t), mesh.indexBuffer, indexOffset);
        if (indexOk) {
            mesh.indexOffset = indexOffset;
            mesh.indexBytes = indexBufferSize;
        }

        // Half a mesh is useless
        if (!vertexOk || !indexOk) {
            NonCubicMesher::ReleaseMesh(mesh);
            mesh = Mesh{};
            mesh.allocationFailed = true;
        }
    }

    return mesh;
}

NonCubicMesher::ChunkMeshes NonCubicMesher::MeshChunkSection(const Chunk& chunk, const World& world, const TextureManager& textureManager, int sectionY) {
    std::vector<MiscVertex> cutoutVertices;
    std::vector<uint32_t> cutoutIndices;
    std::vector<MiscVertex> translucentVertices;
    std::vector<uint32_t> translucentIndices;
    // Plants are collected apart and appended to the cutout mesh last, so a far section can draw without them (see
    // Mesh::plantIndexCount).
    std::vector<MiscVertex> plantVertices;
    std::vector<uint32_t> plantIndices;

    int yMin = sectionY * SECTION_SIZE_Y;
    int yMax = yMin + SECTION_SIZE_Y;

    Config* config = Config::Active();
    int blendRadius = config ? static_cast<int>(std::get<uint32_t>(config->Get("Graphics.BiomeBlend", uint32_t{2}))) : 2;
    TintScope tintScope{ chunk, world, sectionY, blendRadius };
    struct ScopeGuard {
        explicit ScopeGuard(TintScope* scope) { g_tintScope = scope; }
        ~ScopeGuard() { g_tintScope = nullptr; }
    } scopeGuard(&tintScope);

    FlatFluidTops flatWater, flatLava;
    for (int y = yMin; y < yMax; y++) {
        for (int z = 0; z < CHUNK_SIZE_Z; z++) {
            for (int x = 0; x < CHUNK_SIZE_X; x++) {
                Block block = chunk.getBlock(x, y, z);
                // blockOrigin.y is section-relative (0-15), matching the
                // model matrix's own translation to this section's Y origin
                // below - bx/by/bz passed to the Mesh* helpers below stay
                // absolute chunk-local (their own neighbor lookups need the
                // real coordinate), only the vertex-position base changes.
                glm::vec3 blockOrigin(static_cast<float>(x), static_cast<float>(y - yMin), static_cast<float>(z));

                // The water in a waterlogged block, seagrass or kelp passes through its model.
                if (block.holdsWater) {
                    MeshFluid(HeldWaterVisual(), chunk, world, x, y, z, blockOrigin, textureManager, translucentVertices,
                        translucentIndices, flatWater);
                }
                if (block.nonCubeVisualId == 0) continue;

                const BlockRegistry::NonCubeVisual& visual = BlockRegistry::GetNonCubeVisual(block.nonCubeVisualId);

                if (visual.shape == BlockRegistry::NonCubeShape::Cross) {
                    MeshCross(visual, chunk, x, y, z, blockOrigin, textureManager, plantVertices, plantIndices);
                    continue;
                }

                if (visual.shape == BlockRegistry::NonCubeShape::Liquid) {
                    // Lava is opaque; water alpha-blends.
                    if (visual.fluidKind == 2) MeshFluid(visual, chunk, world, x, y, z, blockOrigin, textureManager, cutoutVertices, cutoutIndices, flatLava);
                    else MeshFluid(visual, chunk, world, x, y, z, blockOrigin, textureManager, translucentVertices, translucentIndices, flatWater);
                    continue;
                }

                for (const BlockRegistry::NonCubeElement& element : visual.elements) {
                    if (visual.shape == BlockRegistry::NonCubeShape::TransparentCube) {
                        MeshTransparentCube(element, block.nonCubeVisualId, chunk, world, x, y, z, blockOrigin,
                            textureManager, cutoutVertices, cutoutIndices);
                    } else {
                        MeshElementFaces(element, chunk, world, x, y, z, blockOrigin, textureManager, cutoutVertices, cutoutIndices);
                    }
                }
            }
        }
        FlushFlatFluidTops(flatWater, 1, y - yMin, textureManager, translucentVertices, translucentIndices);
        FlushFlatFluidTops(flatLava, 2, y - yMin, textureManager, cutoutVertices, cutoutIndices);
    }

    glm::mat4 modelMatrix = glm::translate(glm::mat4(1.0f),
        glm::vec3(chunk.getX() * CHUNK_SIZE_X, WORLD_MIN_Y + yMin, chunk.getZ() * CHUNK_SIZE_Z));

    // The plants go after everything else in the cutout mesh.
    const uint32_t plantIndexCount = static_cast<uint32_t>(plantIndices.size());
    {
        const uint32_t base = static_cast<uint32_t>(cutoutVertices.size());
        cutoutVertices.insert(cutoutVertices.end(), plantVertices.begin(), plantVertices.end());
        for (uint32_t index : plantIndices) cutoutIndices.push_back(base + index);
    }

    // The slabs are unique_ptrs, null until created: initialize before taking
    // .get() below (BuildMesh's own call runs too late for these arguments).
    EnsureSlabsInitialized();

    ChunkMeshes result;
    result.cutout = BuildMesh(cutoutVertices, cutoutIndices, modelMatrix, vertexSlab.get(), indexSlab.get());
    if (result.cutout.indexCount > 0) result.cutout.plantIndexCount = plantIndexCount;
    result.translucent = BuildMesh(translucentVertices, translucentIndices, modelMatrix,
        translucentVertexSlab.get(), translucentIndexSlab.get());
    return result;
}

} // namespace Volcano
