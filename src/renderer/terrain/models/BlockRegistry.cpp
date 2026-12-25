#include "BlockRegistry.hpp"
#include "Logger.hpp"
#include "resources/ResourceManager.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace Volcano::BlockRegistry {

namespace {

// Matches PROTOCOL_VERSION (NetworkClient.hpp) exactly
constexpr const char* MC_DATA_VERSION = "26.1";
const std::string BLOCKS_JSON_PATH = std::string("resources/minecraft-data/data/pc/") + MC_DATA_VERSION + "/blocks.json";
const std::string COLLISION_SHAPES_JSON_PATH = std::string("resources/minecraft-data/data/pc/") + MC_DATA_VERSION + "/blockCollisionShapes.json";
const std::string ASSETS_ROOT = "assets/minecraft"; // Logical ResourceManager path.

// One property declared on a block in blocks.json's "states" array.
struct StateProp {
    std::string name;
    std::string type; // "enum", "bool", "int", ...
    int32_t numValues = 0;
    std::vector<std::string> values; // populated for "enum"; "bool" has no explicit values array.
};

struct BlockDef {
    std::string name;
    int32_t id = -1; // Block registry id (not a state id), as in Block Action packets.
    int32_t minStateId = 0;
    int32_t maxStateId = 0;
    int32_t defaultState = 0;
    std::vector<StateProp> states;

    // Mining-time inputs (blocks.json's own fields)
    float hardness = 0.0f;
    bool diggable = true;
    bool requiresTool = false; // harvestTools present and non-empty.
    ToolClass toolClass = ToolClass::None;
    std::vector<uint16_t> harvestToolIds;

    uint8_t emitLight = 0;
    uint8_t filterLight = 0;
};

// A block's decoded property values for one specific state id, always kept
// sorted by property name (std::map) so it can be compared directly against
// a blockstate JSON variant key's parsed property set.
using DecodedProps = std::map<std::string, std::string>;

// One fully-resolved block/model, after walking its "parent" chain: textures
// merged child-over-parent (values may still be "#variable" references into
// this same map), and elements taken from this model if it defines any,
// else inherited from the nearest ancestor that does.
struct ResolvedModel {
    std::unordered_map<std::string, std::string> textures;
    json elements = json::array();
    bool hasElements = false;
};

// Interned face-texture-name tuples, ChunkMesher's face order: 0=Up, 1=Down,
// 2=North, 3=South, 4=East, 5=West. Index 0 is reserved for "nothing to
// draw" (all-empty tuple)
using FaceNames = std::array<std::string, 6>;

std::vector<FaceNames> g_visualFaceNames;
std::map<FaceNames, uint16_t> g_visualIntern;
std::vector<uint16_t> g_stateIdToVisual;
std::unordered_map<std::string, uint16_t> g_nameToVisual;
int32_t g_maxLoadedStateId = -1;

// Non-cube visuals aren't deduplicated/interned the way full-cube visuals
// are above (NonCubeVisual holds vectors/strings, not a small fixed-size
// key) - every resolved state just appends a new table entry.
std::vector<uint16_t> g_stateIdToNonCubeVisual;
std::vector<NonCubeVisual> g_nonCubeVisualTable;

std::unordered_map<std::string, ResolvedModel> g_modelCache;

// Collision data from blockCollisionShapes.json
std::vector<uint16_t> g_stateIdToCollisionShape;
std::vector<CollisionBoxes> g_collisionShapes;

// Break-time table
std::vector<int32_t> g_stateIdToBreakTicks;
std::vector<uint16_t> g_stateIdToBreakInfo;
std::vector<BreakInfo> g_breakInfos; // Index 0 is the empty default.
std::vector<uint8_t> g_stateIdIsCraftingTable;
std::vector<uint8_t> g_stateIdHoldsWater; // See Block::holdsWater.
std::vector<uint8_t> g_stateIdCutout;     // See Block::cutout.
std::vector<uint8_t> g_stateIdEmitLight;
std::vector<uint8_t> g_stateIdFilterLight;
std::vector<uint8_t> g_stateIdBlockEntityKind; // 0 none, 1-3 chests, 4-15 signs by wood, 16 sugar cane (see Block.hpp).
std::vector<uint8_t> g_stateIdBlockEntityData; // Chests: facing, type. Signs: rotation, variant, attached. Cane: age.
std::vector<uint8_t> g_stateIdMovingPiston;    // See Block::movingPistonFacing.
std::vector<uint8_t> g_stateIdClimb;           // See Block::climb.
std::unordered_set<int32_t> g_pistonBlockIds;  // piston and sticky_piston registry ids.

std::unordered_map<std::string, int32_t> g_nameToDefaultState;
std::unordered_map<std::string, BlockDef> g_nameToBlockDef; // For PlacementStateIdForName.

std::shared_mutex g_reloadMutex;
std::mutex g_loggedMutex;
std::unordered_set<int32_t> g_loggedOutOfRangeIds;

std::string StripNamespace(const std::string& id) {
    size_t colon = id.find(':');
    return colon == std::string::npos ? id : id.substr(colon + 1);
}

// Reduces a texture reference ("minecraft:block/stone", "block/stone", or a
// bare "stone") to the bare stem TextureManager's PNG-stem-keyed lookup
// expects.
std::string TextureStem(const std::string& ref) {
    std::string value = StripNamespace(ref);
    size_t slash = value.find_last_of('/');
    return slash == std::string::npos ? value : value.substr(slash + 1);
}

// Follows a chain of "#variable" references through a model's merged
// textures map until it hits a concrete path, or the chain breaks/loops.
bool ResolveTextureRef(const std::unordered_map<std::string, std::string>& textures,
        std::string ref, std::string& outStem) {
    for (int depth = 0; depth < 8; depth++) {
        if (ref.empty() || ref[0] != '#') {
            outStem = TextureStem(ref);
            return true;
        }
        auto it = textures.find(ref.substr(1));
        if (it == textures.end()) return false;
        ref = it->second;
    }
    return false; // Cyclic or too-deep reference chain
}

// Loads and resolves a model's full parent chain (cached by stripped model
// id, e.g. "block/cube_column"). Recursion resolves the parent entirely
// before this frame's own emplace() runs, so the returned reference stays
// valid even though other entries get inserted afterward (unordered_map
// only invalidates iterators on insert/rehash, never existing references).
const ResolvedModel& ResolveModel(const std::string& modelIdRaw, int depth = 0) {
    std::string modelId = StripNamespace(modelIdRaw);

    auto cached = g_modelCache.find(modelId);
    if (cached != g_modelCache.end()) return cached->second;

    ResolvedModel result;

    if (depth < 16) { // Guards against a malformed/cyclic parent chain.
        auto fileBytes = ResourceManager::Instance().ReadBytes(ASSETS_ROOT + "/models/" + modelId + ".json");
        if (fileBytes) {
            try {
                json j = json::parse(fileBytes->begin(), fileBytes->end());

                if (j.contains("parent") && j["parent"].is_string()) {
                    const ResolvedModel& parent = ResolveModel(j["parent"].get<std::string>(), depth + 1);
                    result.textures = parent.textures;
                    result.elements = parent.elements;
                    result.hasElements = parent.hasElements;
                }

                if (j.contains("textures") && j["textures"].is_object()) {
                    for (const auto& [key, value] : j["textures"].items()) {
                        if (value.is_string()) {
                            result.textures[key] = value.get<std::string>();
                        } else if (value.is_object() && value.contains("sprite") && value["sprite"].is_string()) {
                            // Newer texture-reference form glass/stained glass use for
                            // translucency-sort metadata ({"sprite": "...",
                            // "force_translucent": true}) - the metadata doesn't matter
                            // here, only the sprite path. Silently dropping this whole
                            // entry (the previous behavior) broke every #variable chain
                            // through it, which is why glass rendered/collided as nothing.
                            result.textures[key] = value["sprite"].get<std::string>();
                        }
                    }
                }

                if (j.contains("elements") && j["elements"].is_array()) {
                    result.elements = j["elements"];
                    result.hasElements = true;
                }
            } catch (const std::exception& e) {
                Log::Error("BlockRegistry: failed to parse model " + modelId + ": " + e.what());
            }
        }
    }

    auto [inserted, _] = g_modelCache.emplace(std::move(modelId), std::move(result));
    return inserted->second;
}

// Whether one element (not the whole model) spans the full block (0,0,0) to
// (16,16,16) with all six faces present
bool IsFullCubeElement(const json& elem) {
    if (!elem.contains("from") || !elem.contains("to") || !elem.contains("faces")) return false;

    auto isCorner = [](const json& v, double x, double y, double z) {
        if (!v.is_array() || v.size() != 3) return false;
        return std::abs(v[0].get<double>() - x) < 0.001
            && std::abs(v[1].get<double>() - y) < 0.001
            && std::abs(v[2].get<double>() - z) < 0.001;
    };
    if (!isCorner(elem["from"], 0, 0, 0) || !isCorner(elem["to"], 16, 16, 16)) return false;

    const json& faces = elem["faces"];
    if (!faces.is_object()) return false;
    for (const char* dir : { "down", "up", "north", "south", "east", "west" }) {
        if (!faces.contains(dir) || !faces[dir].contains("texture")) return false;
    }
    return true;
}

// A model is renderable by the current (cube-only) greedy mesher exactly
// when it resolves to a single element spanning the full block. Stairs/
// slabs/fences/plants/etc. either have multiple elements or a partial
// extent and fail this
bool IsFullCube(const json& elements) {
    return elements.is_array() && elements.size() == 1 && IsFullCubeElement(elements[0]);
}

// Finds the first full-cube-shaped element in a model with MULTIPLE
// elements
const json* FindOpaqueCubeElement(const json& elements) {
    if (!elements.is_array()) return nullptr;
    for (const json& elem : elements) {
        if (IsFullCubeElement(elem)) return &elem;
    }
    return nullptr;
}

// Decodes a state id's offset within its block's [minStateId, maxStateId]
// range into concrete property values. Properties pack with the
// last-declared one varying fastest (verified against grass_block's single
// "snowy" bool: offset 0 -> snowy=true, offset 1 -> snowy=false, matching
// defaultState == maxStateId == snowy=false) - so states are walked in
// reverse, mixed-radix style. "bool" properties have no explicit "values"
// array in blocks.json; their implicit order is [true, false].
DecodedProps DecodeProps(const std::vector<StateProp>& states, int32_t offset) {
    DecodedProps result;
    int32_t remaining = offset;
    for (auto it = states.rbegin(); it != states.rend(); ++it) {
        const StateProp& prop = *it;
        int32_t divisor = prop.numValues > 0 ? prop.numValues : 1;
        int32_t index = remaining % divisor;
        remaining /= divisor;

        std::string value;
        if (prop.type == "bool") {
            value = (index == 0) ? "true" : "false";
        } else if (index < static_cast<int32_t>(prop.values.size())) {
            value = prop.values[static_cast<size_t>(index)];
        } else {
            value = std::to_string(index);
        }
        result[prop.name] = value;
    }
    return result;
}

// Parses a blockstate variant key ("" or "prop=val,prop2=val2", in any
// order) into the same shape DecodeProps produces, for direct comparison.
DecodedProps ParseVariantKey(const std::string& key) {
    DecodedProps result;
    size_t pos = 0;
    while (pos < key.size()) {
        size_t comma = key.find(',', pos);
        std::string part = key.substr(pos, comma == std::string::npos ? std::string::npos : comma - pos);
        size_t eq = part.find('=');
        if (eq != std::string::npos) result[part.substr(0, eq)] = part.substr(eq + 1);
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return result;
}

// True when every property named in `variantProps` (parsed from one variant
// key) matches the corresponding value in `props` (the block's full decoded
// state) - NOT full map equality. Vanilla blockstate JSON only lists the
// properties that actually change which model is picked: stairs/slabs/
// fences/... all have a real "waterlogged" state (it's in blocks.json, so
// DecodeProps always includes it in `props`), but no variant key ever
// mentions "waterlogged"
bool VariantKeyMatches(const DecodedProps& variantProps, const DecodedProps& props) {
    for (const auto& [key, value] : variantProps) {
        auto it = props.find(key);
        if (it == props.end() || it->second != value) return false;
    }
    return true;
}

// Finds the model id for the variant matching `props` in a "variants"-style
// blockstate JSON, plus that variant's model-space rotation (degrees, always
// a multiple of 90 in vanilla data) - "y" turns a stair/etc.'s baked-in
// facing into the other three (e.g. polished_deepslate_stairs.json's base
// model faces east; y=90/180/270 give south/west/north), "x" flips it
// (half=top uses x=180 to turn a bottom stair upside down). Ignores
// "multipart" blockstates entirely
bool FindVariantModel(const json& blockstateJson, const DecodedProps& props, std::string& outModelId,
        int& outXDeg, int& outYDeg) {
    outXDeg = 0;
    outYDeg = 0;
    if (!blockstateJson.contains("variants") || !blockstateJson["variants"].is_object()) return false;

    for (const auto& [key, value] : blockstateJson["variants"].items()) {
        if (!VariantKeyMatches(ParseVariantKey(key), props)) continue;

        const json& chosen = value.is_array() ? value[0] : value;
        if (!chosen.contains("model") || !chosen["model"].is_string()) return false;
        outModelId = chosen["model"].get<std::string>();
        if (chosen.contains("x") && chosen["x"].is_number_integer()) outXDeg = chosen["x"].get<int>();
        if (chosen.contains("y") && chosen["y"].is_number_integer()) outYDeg = chosen["y"].get<int>();
        return true;
    }
    return false;
}

// cos/sin for a rotation restricted to a multiple of 90 degrees, as exact
// integers
void SinCos90(int deg, int& outCos, int& outSin) {
    switch (((deg % 360) + 360) % 360) {
        case 90:  outCos = 0;  outSin = 1;  break;
        case 180: outCos = -1; outSin = 0;  break;
        case 270: outCos = 0;  outSin = -1; break;
        default:  outCos = 1;  outSin = 0;  break; // 0, or anything non-90-aligned (shouldn't appear in vanilla data)
    }
}

// Rotates a direction (no translation) by xDeg around the X axis, then yDeg
// around the Y axis
glm::vec3 RotateDirection(glm::vec3 v, int xDeg, int yDeg) {
    if (xDeg != 0) {
        int cs, sn;
        SinCos90(xDeg, cs, sn);
        // Vanilla's positive X turns north toward down (observer facing=down is x=90).
        float y = v.y * static_cast<float>(cs) + v.z * static_cast<float>(sn);
        float z = -v.y * static_cast<float>(sn) + v.z * static_cast<float>(cs);
        v.y = y;
        v.z = z;
    }
    if (yDeg != 0) {
        int cs, sn;
        SinCos90(yDeg, cs, sn);
        float x = v.x * static_cast<float>(cs) - v.z * static_cast<float>(sn);
        float z = v.x * static_cast<float>(sn) + v.z * static_cast<float>(cs);
        v.x = x;
        v.z = z;
    }
    return v;
}

// Rotates a model-space point (0..16 units) around the block's center
// (8,8,8) - used for element box corners.
glm::vec3 RotatePoint(const glm::vec3& p, int xDeg, int yDeg) {
    const glm::vec3 center(8.0f, 8.0f, 8.0f);
    return RotateDirection(p - center, xDeg, yDeg) + center;
}

// ChunkMesher's face order/normals: 0=Up, 1=Down, 2=North(-Z), 3=South(+Z),
// 4=East(+X), 5=West(-X).
constexpr glm::vec3 FACE_NORMALS[6] = {
    {0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, {0.0f, 0.0f, -1.0f},
    {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f},
};

int FaceIndexFromNormal(const glm::vec3& n) {
    for (int i = 0; i < 6; i++) {
        if (glm::dot(n, FACE_NORMALS[static_cast<size_t>(i)]) > 0.5f) return i;
    }
    return -1; // Shouldn't happen for an axis-aligned normal rotated by a multiple of 90 degrees.
}

// Rotates one already-built element in place by the variant's x/y (see
// FindVariantModel) - both the box itself and which physical direction each
// of its faces now points, so e.g. a stair's "north" face (as baked into the
// unrotated model file) ends up keyed under NonCubeElement::faceTextures[2]
// (North) only when the rotation actually still leaves it facing north;
// otherwise the texture moves to whichever face index it's rotated onto.
// No-op (skipped entirely by the caller) when both are 0, which is by far
// the common case (most non-cube blocks - slabs, snow layers, ... - don't
// rotate at all).
void ApplyElementRotation(NonCubeElement& element, int xDeg, int yDeg) {
    element.rotX = xDeg;
    element.rotY = yDeg;
    glm::vec3 c0 = RotatePoint(element.from, xDeg, yDeg);
    glm::vec3 c1 = RotatePoint(element.to, xDeg, yDeg);
    element.from = glm::min(c0, c1);
    element.to = glm::max(c0, c1);

    std::array<std::string, 6> oldTextures = element.faceTextures;
    std::array<glm::vec4, 6> oldUVs = element.faceUVs;
    element.faceTextures = {};
    element.faceUVs = {};
    for (int f = 0; f < 6; f++) {
        if (oldTextures[static_cast<size_t>(f)].empty()) continue;
        glm::vec3 newNormal = RotateDirection(FACE_NORMALS[static_cast<size_t>(f)], xDeg, yDeg);
        int newFace = FaceIndexFromNormal(newNormal);
        if (newFace < 0) continue;
        element.faceTextures[static_cast<size_t>(newFace)] = oldTextures[static_cast<size_t>(f)];
        element.faceUVs[static_cast<size_t>(newFace)] = oldUVs[static_cast<size_t>(f)];
    }
}

uint16_t InternVisual(const FaceNames& faces) {
    auto it = g_visualIntern.find(faces);
    if (it != g_visualIntern.end()) return it->second;

    uint16_t id = static_cast<uint16_t>(g_visualFaceNames.size());
    g_visualFaceNames.push_back(faces);
    g_visualIntern.emplace(faces, id);
    return id;
}

// Vanilla has no per-block "is this translucent" field in minecraft-data or
// the blockstate/model JSON we already parse
bool IsTransparentCubeName(const std::string& name) {
    if (name.find("glass") != std::string::npos) return true;
    static const std::unordered_set<std::string> named = {
        "slime_block", "honey_block", "ice", "frosted_ice",
    };
    return named.contains(name);
}

// True for real fences/walls - every vanilla fence/wall name ends in
// "_fence"/"_wall" (fence gates end in "_fence_gate", excluded by suffix
// mismatch). Other multipart blockstates (redstone dust, panes, ...) stay excluded.
bool IsFenceOrWallName(const std::string& name) {
    auto endsWith = [](const std::string& s, const std::string& suffix) {
        return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
    };
    return endsWith(name, "_fence") || endsWith(name, "_wall");
}

// Vanilla fluid rendering is code-driven, not model-JSON-driven (water.json's
// model resolves to zero elements) - see ResolveWaterVisual.
bool IsWaterName(const std::string& name) {
    return name == "water" || name == "bubble_column";
}

bool IsFluidName(const std::string& name) {
    return IsWaterName(name) || name == "lava";
}

// Resolves one state id to a visual id, or 0 if the variant/model/texture
// chain doesn't fully resolve to a renderable full cube. Any unexpected
// shape in the resource-pack JSON (a "texture" value that isn't a string,
// etc.) is treated the same as "doesn't resolve" rather than thrown -
// callers must never have a single odd block's data take down Init() for
// every other block.
uint16_t ResolveStateVisual(const BlockDef& def, const json& blockstateJson, int32_t stateId) {
    try {
        // Known-translucent full cubes (glass, slime, honey, ice, ...) are
        // deliberately excluded here even though they'd otherwise resolve
        // fine - they need ResolveStateNonCubeVisual's alpha-blended,
        // no-backface-cull path below instead, not the opaque one. Water's
        // model has no elements at all (see ResolveWaterVisual) so it would
        // fall through to 0 here regardless; excluded explicitly anyway to
        // say so, rather than relying on that being true incidentally.
        if (IsTransparentCubeName(def.name) || IsFluidName(def.name)) return 0;

        DecodedProps props = DecodeProps(def.states, stateId - def.minStateId);

        std::string modelId;
        int xDeg, yDeg; // Unused here
        if (!FindVariantModel(blockstateJson, props, modelId, xDeg, yDeg)) return 0;

        const ResolvedModel& model = ResolveModel(modelId);
        if (!model.hasElements) return 0;
        const json* cubeElement = FindOpaqueCubeElement(model.elements);
        if (!cubeElement) return 0;

        static const char* dirs[6] = { "up", "down", "north", "south", "east", "west" }; // ChunkMesher's 0..5 order.
        const json& faces = (*cubeElement)["faces"];

        FaceNames faceNames;
        for (int f = 0; f < 6; f++) {
            const json& texField = faces[dirs[f]]["texture"];
            if (!texField.is_string()) return 0;
            if (!ResolveTextureRef(model.textures, texField.get<std::string>(), faceNames[static_cast<size_t>(f)])) return 0;
        }

        return InternVisual(faceNames);
    } catch (const std::exception& e) {
        Log::Error("BlockRegistry: failed to resolve " + def.name + " state " + std::to_string(stateId)
            + ": " + e.what());
        return 0;
    }
}

uint16_t InternNonCubeVisual(NonCubeVisual&& visual) {
    uint16_t id = static_cast<uint16_t>(g_nonCubeVisualTable.size());
    g_nonCubeVisualTable.push_back(std::move(visual));
    return id;
}

// Converts one resolved model's "elements" into NonCubeElements, applying
// the variant/part's x/y rotation (see ApplyElementRotation) if either is
// non-zero, and appends them to outElements. Shared by the single-model
// "variants" path (ResolveStateNonCubeVisual) and the multi-part "multipart"
// path (ResolveMultipartNonCubeVisual) below, which builds one visual out of
// several models' elements unioned together (a fence/wall's post plus
// whichever arm models matched this state's connections).
void AppendModelElements(const ResolvedModel& model, int xDeg, int yDeg, std::vector<NonCubeElement>& outElements) {
    static const char* dirs[6] = { "up", "down", "north", "south", "east", "west" }; // ChunkMesher's 0..5 order.

    for (const json& elem : model.elements) {
        if (!elem.contains("from") || !elem.contains("to") || !elem.contains("faces")) continue;
        const json& from = elem["from"];
        const json& to = elem["to"];
        if (!from.is_array() || from.size() != 3 || !to.is_array() || to.size() != 3) continue;

        NonCubeElement element;
        element.from = glm::vec3(from[0].get<double>(), from[1].get<double>(), from[2].get<double>());
        element.to = glm::vec3(to[0].get<double>(), to[1].get<double>(), to[2].get<double>());

        const json& faces = elem["faces"];
        if (faces.is_object()) {
            for (int f = 0; f < 6; f++) {
                if (!faces.contains(dirs[f]) || !faces[dirs[f]].contains("texture")) continue;
                const json& texField = faces[dirs[f]]["texture"];
                if (!texField.is_string()) continue;
                std::string stem;
                if (ResolveTextureRef(model.textures, texField.get<std::string>(), stem)) {
                    element.faceTextures[static_cast<size_t>(f)] = stem;

                    // Defaults to the full texture when this face doesn't
                    // specify its own "uv"
                    glm::vec4 uv(0.0f, 0.0f, 16.0f, 16.0f);
                    const json& faceJson = faces[dirs[f]];
                    if (faceJson.contains("uv") && faceJson["uv"].is_array() && faceJson["uv"].size() == 4) {
                        uv = glm::vec4(
                            faceJson["uv"][0].get<double>(), faceJson["uv"][1].get<double>(),
                            faceJson["uv"][2].get<double>(), faceJson["uv"][3].get<double>());
                    }
                    element.faceUVs[static_cast<size_t>(f)] = uv;
                }
            }
        }

        // Stairs (and anything else a variant/part rotates - see
        // FindVariantModel) bake their model file for one fixed orientation
        // ("facing=east" for vanilla stairs, "north" for a fence/wall arm);
        // the variant/part's x/y turn that into the other facings. Skipped
        // entirely when both are 0 (the common case) rather than running an
        // identity transform through float math for no reason.
        if (xDeg != 0 || yDeg != 0) ApplyElementRotation(element, xDeg, yDeg);

        outElements.push_back(std::move(element));
    }
}

// Builds water's flat-topped box for one state id, from vanilla's "level"
// property (0-15: bit 3 is a falling flag, the low 3 bits are a 0(source)-7
// (thinnest flowing) height stage
uint16_t ResolveWaterVisual(const BlockDef& def, int32_t stateId) {
    DecodedProps props = DecodeProps(def.states, stateId - def.minStateId);
    auto levelIt = props.find("level");
    int level = (levelIt != props.end()) ? std::atoi(levelIt->second.c_str()) : 0;
    int stage = level & 7;
    bool falling = level >= 8;
    bool lava = def.name == "lava";
    float amount = (falling || stage == 0) ? 8.0f : 8.0f - static_cast<float>(stage);
    float topY = amount / 9.0f * 16.0f;

    NonCubeElement element;
    element.from = glm::vec3(0.0f, 0.0f, 0.0f);
    element.to = glm::vec3(16.0f, topY, 16.0f);
    for (int f = 0; f < 6; f++) {
        element.faceTextures[static_cast<size_t>(f)] = lava ? "lava_still" : "water_still";
        element.faceUVs[static_cast<size_t>(f)] = glm::vec4(0.0f, 0.0f, 16.0f, 16.0f);
    }

    NonCubeVisual visual;
    visual.shape = NonCubeShape::Liquid;
    visual.fluidKind = lava ? 2 : 1;
    visual.fluidHeight = amount / 9.0f;
    visual.elements.push_back(std::move(element));
    return InternNonCubeVisual(std::move(visual));
}

// Resolves one state id to a non-cube visual, for any state that
// ResolveStateVisual above couldn't place on the opaque full-cube path.
// Shares FindVariantModel/ResolveModel with the opaque path so both read the
// exact same resolved textures/elements - only the classification differs.
// Water is intercepted before any of that generic parsing
uint16_t ResolveStateNonCubeVisual(const BlockDef& def, const json& blockstateJson, int32_t stateId) {
    try {
        if (IsFluidName(def.name)) return ResolveWaterVisual(def, stateId);

        DecodedProps props = DecodeProps(def.states, stateId - def.minStateId);

        std::string modelId;
        int xDeg, yDeg;
        if (!FindVariantModel(blockstateJson, props, modelId, xDeg, yDeg)) return 0;

        const ResolvedModel& model = ResolveModel(modelId);
        if (!model.hasElements) return 0;

        // Vanilla's block/cross template model leaves a "cross" texture
        // variable unresolved in its own file; only a child model (grass,
        // flowers, saplings, ...) that extends it defines what "#cross"
        // actually points to
        auto crossTex = model.textures.find("cross");
        if (crossTex != model.textures.end()) {
            std::string stem;
            if (!ResolveTextureRef(model.textures, "#cross", stem)) return 0;

            NonCubeVisual visual;
            visual.shape = NonCubeShape::Cross;
            visual.crossTexture = stem;
            return InternNonCubeVisual(std::move(visual));
        }

        bool fullCubeShape = IsFullCube(model.elements);
        bool transparentCube = fullCubeShape && IsTransparentCubeName(def.name);
        // A full cube that ISN'T one of the known translucent names already
        // resolved via the opaque path (or failed for an unrelated reason,
        // e.g. a missing texture) - either way, not this function's job.
        if (fullCubeShape && !transparentCube) return 0;

        NonCubeVisual visual;
        visual.shape = transparentCube ? NonCubeShape::TransparentCube : NonCubeShape::Partial;
        AppendModelElements(model, xDeg, yDeg, visual.elements);

        if (visual.elements.empty()) return 0;
        return InternNonCubeVisual(std::move(visual));
    } catch (const std::exception& e) {
        Log::Error("[ERROR] BlockRegistry: failed to resolve non-cube visual for " + def.name
            + " state " + std::to_string(stateId) + ": " + e.what());
        return 0;
    }
}

// Resolves one state id of a "multipart" blockstate to a non-cube visual by
// unioning the elements of every part whose "when" matches this state's
// decoded properties
uint16_t ResolveMultipartNonCubeVisual(const BlockDef& def, const json& blockstateJson, int32_t stateId) {
    try {
        DecodedProps props = DecodeProps(def.states, stateId - def.minStateId);

        NonCubeVisual visual;
        visual.shape = NonCubeShape::Partial;

        for (const json& part : blockstateJson["multipart"]) {
            if (!part.contains("apply")) continue;

            if (part.contains("when")) {
                const json& when = part["when"];
                // "OR"-style conditions never appear in any real fence/wall
                // blockstate (every "when" here is a flat property match -
                // verified against oak_fence.json/cobblestone_wall.json) -
                // skip rather than mis-render if one ever shows up.
                if (!when.is_object() || when.contains("OR")) continue;

                DecodedProps whenProps;
                for (const auto& [key, value] : when.items()) {
                    whenProps[key] = value.is_string() ? value.get<std::string>() : value.dump();
                }
                if (!VariantKeyMatches(whenProps, props)) continue;
            }

            const json& applyVal = part["apply"];
            const json& chosen = applyVal.is_array() ? applyVal[0] : applyVal;
            if (!chosen.contains("model") || !chosen["model"].is_string()) continue;

            const ResolvedModel& model = ResolveModel(chosen["model"].get<std::string>());
            if (!model.hasElements) continue;

            int xDeg = 0, yDeg = 0;
            if (chosen.contains("x") && chosen["x"].is_number_integer()) xDeg = chosen["x"].get<int>();
            if (chosen.contains("y") && chosen["y"].is_number_integer()) yDeg = chosen["y"].get<int>();

            AppendModelElements(model, xDeg, yDeg, visual.elements);
        }

        if (visual.elements.empty()) return 0;
        return InternNonCubeVisual(std::move(visual));
    } catch (const std::exception& e) {
        Log::Error("BlockRegistry: failed to resolve multipart visual for " + def.name
            + " state " + std::to_string(stateId) + ": " + e.what());
        return 0;
    }
}

// The real body of Init(), split out so the public entry point below can
// wrap it in one last catch-all
void LoadCollisionShapes(const std::vector<BlockDef>& blockDefs, int32_t maxStateId) {
    std::ifstream file(COLLISION_SHAPES_JSON_PATH);
    if (!file) {
        Log::Error("BlockRegistry: couldn't open " + COLLISION_SHAPES_JSON_PATH
            + " - collision falls back to full cubes only (shulker boxes, chests, slabs, ... won't be solid).");
        return;
    }

    json data;
    try {
        file >> data;
    } catch (const std::exception& e) {
        Log::Error(std::string("[ERROR] BlockRegistry: failed to parse blockCollisionShapes.json: ") + e.what());
        return;
    }
    if (!data.contains("shapes") || !data["shapes"].is_object() || !data.contains("blocks") || !data["blocks"].is_object()) {
        Log::Error("BlockRegistry: blockCollisionShapes.json is missing \"shapes\"/\"blocks\".");
        return;
    }

    std::vector<CollisionBoxes> shapes;
    int truncatedShapes = 0;
    for (auto it = data["shapes"].begin(); it != data["shapes"].end(); ++it) {
        int shapeId = std::stoi(it.key());
        if (shapeId < 0 || shapeId >= Block::UNKNOWN_COLLISION_SHAPE) continue;
        if (static_cast<size_t>(shapeId) >= shapes.size()) shapes.resize(static_cast<size_t>(shapeId) + 1);

        CollisionBoxes& boxes = shapes[static_cast<size_t>(shapeId)];
        for (const json& b : it.value()) {
            if (!b.is_array() || b.size() != 6) continue;
            if (boxes.count >= CollisionBoxes::MAX_BOXES) { truncatedShapes++; break; }
            boxes.boxes[static_cast<size_t>(boxes.count++)] = AABB{
                glm::vec3(b[0].get<float>(), b[1].get<float>(), b[2].get<float>()),
                glm::vec3(b[3].get<float>(), b[4].get<float>(), b[5].get<float>()) };
        }
    }
    if (truncatedShapes > 0) {
        Log::Error("BlockRegistry: " + std::to_string(truncatedShapes) + " collision shape(s) had more than "
            + std::to_string(CollisionBoxes::MAX_BOXES) + " boxes; extra boxes dropped.");
    }

    std::vector<uint16_t> stateToShape(static_cast<size_t>(maxStateId) + 1, 0);
    const json& blocks = data["blocks"];
    int missingBlocks = 0;
    for (const BlockDef& def : blockDefs) {
        auto entry = blocks.find(def.name);
        if (entry == blocks.end()) { missingBlocks++; continue; }

        for (int32_t stateId = def.minStateId; stateId <= def.maxStateId; stateId++) {
            int shapeId = 0;
            if (entry->is_number_integer()) {
                shapeId = entry->get<int>();
            } else if (entry->is_array()) {
                size_t index = static_cast<size_t>(stateId - def.minStateId);
                if (index < entry->size() && (*entry)[index].is_number_integer()) shapeId = (*entry)[index].get<int>();
            }
            if (shapeId < 0 || static_cast<size_t>(shapeId) >= shapes.size()) shapeId = 0;
            stateToShape[static_cast<size_t>(stateId)] = static_cast<uint16_t>(shapeId);
        }
    }
    if (missingBlocks > 0) {
        Log::Error("BlockRegistry: " + std::to_string(missingBlocks)
            + " block(s) have no entry in blockCollisionShapes.json; treating them as non-solid.");
    }

    g_collisionShapes = std::move(shapes);
    g_stateIdToCollisionShape = std::move(stateToShape);
    Log::Info("BlockRegistry: loaded " + std::to_string(g_collisionShapes.size()) + " collision shapes.");
}

void InitImpl() {
    g_stateIdToCollisionShape.clear();
    g_collisionShapes.clear();
    g_visualFaceNames.clear();
    g_visualIntern.clear();
    g_nameToVisual.clear();
    g_stateIdToVisual.clear();
    g_stateIdToNonCubeVisual.clear();
    g_nonCubeVisualTable.clear();
    g_modelCache.clear();
    g_stateIdToBreakTicks.clear();
    g_stateIdToBreakInfo.clear();
    g_breakInfos.clear();
    g_breakInfos.push_back(BreakInfo{});
    g_stateIdIsCraftingTable.clear();
    g_stateIdHoldsWater.clear();
    g_stateIdCutout.clear();
    g_nameToDefaultState.clear();
    g_nameToBlockDef.clear();
    g_maxLoadedStateId = -1;

    g_visualFaceNames.push_back(FaceNames{}); // Visual id 0: nothing to draw.
    g_nonCubeVisualTable.push_back(NonCubeVisual{}); // Non-cube visual id 0: nothing to draw.

    Log::Info("BlockRegistry: reading " + BLOCKS_JSON_PATH
        + " (cwd: " + fs::current_path().string() + ")");

    if (!ResourceManager::Instance().Exists(ASSETS_ROOT + "/blockstates/stone.json")) {
        Log::Error("BlockRegistry: resource-pack assets not found: " + ASSETS_ROOT
            + " - every block will render as nothing this run.");
    }

    std::ifstream blocksFile(BLOCKS_JSON_PATH);
    if (!blocksFile) {
        Log::Error("BlockRegistry: couldn't open " + BLOCKS_JSON_PATH
            + " - every block will render as nothing this run.");
        return;
    }

    json blocksJson;
    try {
        blocksFile >> blocksJson;
    } catch (const std::exception& e) {
        Log::Error(std::string("[ERROR] BlockRegistry: failed to parse blocks.json: ") + e.what());
        return;
    }

    Log::Info("BlockRegistry: parsed " + std::to_string(blocksJson.size())
        + " block definitions, resolving textures against " + ASSETS_ROOT + "...");

    std::vector<BlockDef> blockDefs;
    blockDefs.reserve(blocksJson.size());
    int32_t maxStateId = 0;

    for (const json& b : blocksJson) {
        try {
            BlockDef def;
            def.name = b.value("name", std::string());
            def.id = b.value("id", -1);
            def.minStateId = b.value("minStateId", 0);
            def.maxStateId = b.value("maxStateId", def.minStateId);
            def.defaultState = b.value("defaultState", def.minStateId);
            def.hardness = b.value("hardness", 0.0f);
            def.emitLight = static_cast<uint8_t>(std::clamp(b.value("emitLight", 0), 0, 15));
            def.filterLight = static_cast<uint8_t>(std::clamp(b.value("filterLight", 0), 0, 15));
            def.diggable = b.value("diggable", true);
            def.requiresTool = b.contains("harvestTools") && b["harvestTools"].is_object() && !b["harvestTools"].empty();
            if (def.requiresTool) {
                for (auto& [toolId, allowed] : b["harvestTools"].items()) {
                    if (allowed.is_boolean() && allowed.get<bool>()) {
                        def.harvestToolIds.push_back(static_cast<uint16_t>(std::stoi(toolId)));
                    }
                }
            }

            // "mineable/pickaxe", ... Blocks that need a tool but aren't
            // tagged mineable (obsidian, ancient debris) are all pickaxe blocks.
            std::string material = b.value("material", std::string());
            if (material.find("mineable/pickaxe") != std::string::npos) def.toolClass = ToolClass::Pickaxe;
            else if (material.find("mineable/axe") != std::string::npos) def.toolClass = ToolClass::Axe;
            else if (material.find("mineable/shovel") != std::string::npos) def.toolClass = ToolClass::Shovel;
            else if (material.find("mineable/hoe") != std::string::npos) def.toolClass = ToolClass::Hoe;
            else if (def.requiresTool) def.toolClass = ToolClass::Pickaxe;

            if (b.contains("states") && b["states"].is_array()) {
                for (const json& s : b["states"]) {
                    StateProp prop;
                    prop.name = s.value("name", std::string());
                    prop.type = s.value("type", std::string());
                    prop.numValues = s.value("num_values", 0);
                    if (s.contains("values") && s["values"].is_array()) {
                        for (const json& v : s["values"]) {
                            prop.values.push_back(v.is_string() ? v.get<std::string>() : v.dump());
                        }
                    }
                    def.states.push_back(std::move(prop));
                }
            }

            maxStateId = std::max(maxStateId, def.maxStateId);
            g_nameToDefaultState[def.name] = def.defaultState;
            if (!def.states.empty()) g_nameToBlockDef[def.name] = def;
            blockDefs.push_back(std::move(def));
        } catch (const std::exception& e) {
            Log::Error(std::string("[ERROR] BlockRegistry: skipping a malformed block entry in blocks.json: ") + e.what());
        }
    }

    g_stateIdToVisual.assign(static_cast<size_t>(maxStateId) + 1, 0);
    g_stateIdToNonCubeVisual.assign(static_cast<size_t>(maxStateId) + 1, 0);
    g_stateIdIsCraftingTable.assign(static_cast<size_t>(maxStateId) + 1, 0);
    g_stateIdHoldsWater.assign(static_cast<size_t>(maxStateId) + 1, 0);
    g_stateIdCutout.assign(static_cast<size_t>(maxStateId) + 1, 0);
    g_maxLoadedStateId = maxStateId;

    // Leaves are drawn with the transparent texels cut out.
    for (const BlockDef& def : blockDefs)
    {
        if (def.name.size() < 7 || def.name.compare(def.name.size() - 7, 7, "_leaves") != 0) continue;
        for (int32_t stateId = def.minStateId; stateId <= def.maxStateId; stateId++)
        {
            g_stateIdCutout[static_cast<size_t>(stateId)] = 1;
        }
    }

    // Blocks that hold water without being a fluid: waterlogged states, and the plants that only grow in it.
    for (const BlockDef& def : blockDefs)
    {
        bool alwaysWet = def.name == "seagrass" || def.name == "tall_seagrass"
            || def.name == "kelp" || def.name == "kelp_plant";
        bool waterlogging = std::any_of(def.states.begin(), def.states.end(),
            [](const StateProp& prop) { return prop.name == "waterlogged"; });
        if (!alwaysWet && !waterlogging) continue;
        for (int32_t stateId = def.minStateId; stateId <= def.maxStateId; stateId++)
        {
            bool wet = alwaysWet
                || DecodeProps(def.states, stateId - def.minStateId)["waterlogged"] == "true";
            if (wet) g_stateIdHoldsWater[static_cast<size_t>(stateId)] = 1;
        }
    }

    for (const BlockDef& def : blockDefs)
    {
        if (def.name != "crafting_table") continue;
        for (int32_t stateId = def.minStateId; stateId <= def.maxStateId; stateId++)
            g_stateIdIsCraftingTable[static_cast<size_t>(stateId)] = 1;
    }

    // The climbable tag, and the open trapdoors that carry a ladder on.
    g_stateIdClimb.assign(static_cast<size_t>(maxStateId) + 1, 0);
    for (const BlockDef& def : blockDefs)
    {
        static const std::unordered_set<std::string> VINES = { "vine", "weeping_vines", "weeping_vines_plant",
            "twisting_vines", "twisting_vines_plant", "cave_vines", "cave_vines_plant" };
        const bool ladder = def.name == "ladder", vine = VINES.contains(def.name);
        const bool trapdoor = def.name.ends_with("_trapdoor");
        if (!ladder && !vine && !trapdoor && def.name != "scaffolding") continue;
        for (int32_t stateId = def.minStateId; stateId <= def.maxStateId; stateId++)
        {
            uint8_t climb = vine ? Block::CLIMB_VINE : Block::CLIMB_ALWAYS;
            if (ladder || trapdoor)
            {
                DecodedProps props = DecodeProps(def.states, stateId - def.minStateId);
                const std::string& facing = props["facing"];
                const int side = facing == "south" ? 1 : facing == "west" ? 2 : facing == "east" ? 3 : 0;
                climb = static_cast<uint8_t>((ladder ? Block::CLIMB_LADDER : Block::CLIMB_TRAPDOOR) + side);
                if (trapdoor && props["open"] != "true") climb = 0;
            }
            g_stateIdClimb[static_cast<size_t>(stateId)] = climb;
        }
    }

    // Independent of the visual resolution below
    try {
        LoadCollisionShapes(blockDefs, maxStateId);
    } catch (const std::exception& e) {
        g_stateIdToCollisionShape.clear();
        g_collisionShapes.clear();
        Log::Error(std::string("[ERROR] BlockRegistry: failed loading collision shapes: ") + e.what());
    }

    // See MapStateIdBreakTicks
    g_stateIdToBreakTicks.assign(static_cast<size_t>(maxStateId) + 1, -1);
    g_stateIdToBreakInfo.assign(static_cast<size_t>(maxStateId) + 1, 0);
    g_stateIdEmitLight.assign(static_cast<size_t>(maxStateId) + 1, 0);
    g_stateIdFilterLight.assign(static_cast<size_t>(maxStateId) + 1, 0);
    g_stateIdBlockEntityKind.assign(static_cast<size_t>(maxStateId) + 1, 0);
    g_stateIdBlockEntityData.assign(static_cast<size_t>(maxStateId) + 1, 0);
    g_stateIdMovingPiston.assign(static_cast<size_t>(maxStateId) + 1, 0);
    g_pistonBlockIds.clear();
    for (const BlockDef& def : blockDefs) {
        if (def.name == "piston" || def.name == "sticky_piston") g_pistonBlockIds.insert(def.id);
        if (def.name == "moving_piston") {
            static const char* directions[6] = { "down", "up", "north", "south", "west", "east" };
            for (int32_t stateId = def.minStateId; stateId <= def.maxStateId; stateId++) {
                if (stateId < 0 || static_cast<size_t>(stateId) >= g_stateIdMovingPiston.size()) continue;
                DecodedProps props = DecodeProps(def.states, stateId - def.minStateId);
                for (int d = 0; d < 6; d++)
                    if (props["facing"] == directions[d]) g_stateIdMovingPiston[static_cast<size_t>(stateId)] = static_cast<uint8_t>(d + 1);
            }
        }

        uint16_t breakInfoId = 0;
        if (g_breakInfos.size() < 0xFFFF) {
            BreakInfo info;
            info.hardness = def.hardness;
            info.toolClass = def.toolClass;
            info.requiresTool = def.requiresTool;
            info.harvestToolIds = def.harvestToolIds;
            breakInfoId = static_cast<uint16_t>(g_breakInfos.size());
            g_breakInfos.push_back(std::move(info));
        }

        int32_t ticks;
        if (!def.diggable || def.hardness < 0.0f) {
            ticks = -1; // Unbreakable (bedrock, ...).
        } else if (def.hardness == 0.0f) {
            ticks = 0; // Instant, same as creative
        } else {
            int divisor = def.requiresTool ? 100 : 30; // See MapStateIdBreakTicks' own comment.
            ticks = std::max(1, static_cast<int32_t>(std::ceil(def.hardness * static_cast<float>(divisor))));
        }
        for (int32_t stateId = def.minStateId; stateId <= def.maxStateId; stateId++) {
            if (stateId < 0 || static_cast<size_t>(stateId) >= g_stateIdToBreakTicks.size()) continue;
            g_stateIdToBreakTicks[static_cast<size_t>(stateId)] = ticks;
            g_stateIdToBreakInfo[static_cast<size_t>(stateId)] = breakInfoId;
            g_stateIdEmitLight[static_cast<size_t>(stateId)] = def.emitLight;
            g_stateIdFilterLight[static_cast<size_t>(stateId)] = def.filterLight;
        }

        uint8_t entityKind = def.name == "chest" ? 1 : def.name == "trapped_chest" ? 2 : def.name == "ender_chest" ? 3 : 0;
        int signVariant = -1; // 0 standing, 1 wall, 2 hanging, 3 wall hanging.
        if (entityKind == 0) {
            if (def.name == "sugar_cane") {
                entityKind = Block::SUGAR_CANE_ENTITY_KIND;
            } else {
                static const char* woods[] = { "oak", "spruce", "birch", "jungle", "acacia", "dark_oak", "mangrove", "cherry",
                    "bamboo", "crimson", "warped", "pale_oak" };
                static const char* suffixes[] = { "_sign", "_wall_sign", "_hanging_sign", "_wall_hanging_sign" };
                for (int wood = 0; wood < 12 && entityKind == 0; wood++) {
                    for (int variant = 0; variant < 4; variant++) {
                        if (def.name == std::string(woods[wood]) + suffixes[variant]) {
                            entityKind = static_cast<uint8_t>(Block::FIRST_SIGN_ENTITY_KIND + wood);
                            signVariant = variant;
                            break;
                        }
                    }
                }
            }
        }
        if (signVariant >= 0) {
            for (int32_t stateId = def.minStateId; stateId <= def.maxStateId; stateId++) {
                if (stateId < 0 || static_cast<size_t>(stateId) >= g_stateIdBlockEntityKind.size()) continue;
                DecodedProps props = DecodeProps(def.states, stateId - def.minStateId);
                int rotation = 0;
                if (signVariant == 0 || signVariant == 2) {
                    rotation = std::atoi(props["rotation"].c_str()) & 15;
                } else {
                    const std::string& facing = props["facing"]; // The text faces this way: south 0, west 4, north 8, east 12.
                    rotation = facing == "west" ? 4 : facing == "north" ? 8 : facing == "east" ? 12 : 0;
                }
                uint8_t data = static_cast<uint8_t>(rotation | (signVariant << 4) | (props["attached"] == "true" ? 1 << 6 : 0));
                g_stateIdBlockEntityKind[static_cast<size_t>(stateId)] = entityKind;
                g_stateIdBlockEntityData[static_cast<size_t>(stateId)] = data;
            }
        } else if (entityKind == Block::SUGAR_CANE_ENTITY_KIND) {
            for (int32_t stateId = def.minStateId; stateId <= def.maxStateId; stateId++) {
                if (stateId < 0 || static_cast<size_t>(stateId) >= g_stateIdBlockEntityKind.size()) continue;
                DecodedProps props = DecodeProps(def.states, stateId - def.minStateId);
                g_stateIdBlockEntityKind[static_cast<size_t>(stateId)] = entityKind;
                g_stateIdBlockEntityData[static_cast<size_t>(stateId)] = static_cast<uint8_t>(std::atoi(props["age"].c_str()) & 15);
            }
        } else if (entityKind != 0) {
            for (int32_t stateId = def.minStateId; stateId <= def.maxStateId; stateId++) {
                if (stateId < 0 || static_cast<size_t>(stateId) >= g_stateIdBlockEntityKind.size()) continue;
                DecodedProps props = DecodeProps(def.states, stateId - def.minStateId);
                const std::string& facing = props["facing"];
                uint8_t data = facing == "south" ? 1 : facing == "west" ? 2 : facing == "east" ? 3 : 0;
                const std::string& type = props["type"];
                if (type == "left") data |= 1 << 2;
                else if (type == "right") data |= 2 << 2;
                g_stateIdBlockEntityKind[static_cast<size_t>(stateId)] = entityKind;
                g_stateIdBlockEntityData[static_cast<size_t>(stateId)] = data;
            }
        }
    }

    int resolvedBlocks = 0, excludedBlocks = 0, nonCubeResolvedBlocks = 0;

    for (const BlockDef& def : blockDefs) {
        try {
            auto bsBytes = ResourceManager::Instance().ReadBytes(ASSETS_ROOT + "/blockstates/" + def.name + ".json");

            json bsJson;
            bool hasVariants = false;
            bool hasMultipart = false;
            if (bsBytes) {
                try {
                    bsJson = json::parse(bsBytes->begin(), bsBytes->end());
                    hasVariants = bsJson.contains("variants") && bsJson["variants"].is_object();
                    hasMultipart = !hasVariants && bsJson.contains("multipart") && bsJson["multipart"].is_array();
                } catch (const std::exception&) {
                    hasVariants = false;
                    hasMultipart = false;
                }
            }

            // Fences/walls are the one "multipart" shape resolved this pass
            // (see IsFenceOrWallName/ResolveMultipartNonCubeVisual) - every
            // other multipart block still falls through to the exclusion
            // below, same as before.
            bool isFenceOrWall = hasMultipart && IsFenceOrWallName(def.name);

            if (!hasVariants && !isFenceOrWall) {
                // No blockstate file (fluids, cave_air/void_air, ...), or an
                // unhandled "multipart" blockstate (redstone dust, tripwire,
                // vines, glass panes, iron bars, ...) - non-cube by
                // construction. Whole range stays visual 0.
                excludedBlocks++;
                continue;
            }

            bool anyResolved = false;
            bool anyNonCubeResolved = false;
            for (int32_t stateId = def.minStateId; stateId <= def.maxStateId; stateId++) {
                uint16_t visual = 0;
                if (hasVariants) {
                    visual = ResolveStateVisual(def, bsJson, stateId);
                    g_stateIdToVisual[static_cast<size_t>(stateId)] = visual;
                }

                if (visual == 0) {
                    uint16_t nonCubeVisual = isFenceOrWall
                        ? ResolveMultipartNonCubeVisual(def, bsJson, stateId)
                        : ResolveStateNonCubeVisual(def, bsJson, stateId);
                    g_stateIdToNonCubeVisual[static_cast<size_t>(stateId)] = nonCubeVisual;
                    anyNonCubeResolved |= (nonCubeVisual != 0);
                }

                anyResolved |= (visual != 0);
            }
            if (anyNonCubeResolved) nonCubeResolvedBlocks++;

            if (anyResolved) {
                resolvedBlocks++;
                uint16_t defaultVisual = (def.defaultState >= def.minStateId && def.defaultState <= def.maxStateId)
                    ? g_stateIdToVisual[static_cast<size_t>(def.defaultState)] : 0;
                if (defaultVisual == 0) {
                    for (int32_t stateId = def.minStateId; stateId <= def.maxStateId; stateId++) {
                        if (g_stateIdToVisual[static_cast<size_t>(stateId)] != 0) {
                            defaultVisual = g_stateIdToVisual[static_cast<size_t>(stateId)];
                            break;
                        }
                    }
                }
                g_nameToVisual[def.name] = defaultVisual;
            } else {
                excludedBlocks++;
            }
        } catch (const std::exception& e) {
            Log::Error("BlockRegistry: skipping block \"" + def.name + "\": " + e.what());
            excludedBlocks++;
        }
    }

    Log::Info("BlockRegistry: loaded minecraft-data " + std::string(MC_DATA_VERSION) + " - "
        + std::to_string(resolvedBlocks) + " blocks textured as full cubes, "
        + std::to_string(nonCubeResolvedBlocks) + " textured as cross/partial/transparent-cube visuals, "
        + std::to_string(excludedBlocks) + " excluded this pass (fluid/multipart/unresolvable), "
        + std::to_string(g_visualFaceNames.size() - 1) + " distinct full-cube visuals, "
        + std::to_string(g_nonCubeVisualTable.size() - 1) + " distinct non-cube visuals.");
}

} // namespace

void Init() {
    try {
        InitImpl();
    } catch (const std::exception& e) {
        Log::Error(std::string("[ERROR] BlockRegistry: Init() failed unexpectedly, every block will render "
            "as nothing this run: ") + e.what());
    }
}

std::shared_lock<std::shared_mutex> ReadLock() {
    return std::shared_lock<std::shared_mutex>(g_reloadMutex);
}

Block VisualRemap::Apply(const Block& block) const {
    auto it = pairs.find((static_cast<uint32_t>(block.visualId) << 16) | block.nonCubeVisualId);
    if (it == pairs.end()) return block;
    Block result = block;
    result.visualId = static_cast<uint16_t>(it->second >> 16);
    result.nonCubeVisualId = static_cast<uint16_t>(it->second & 0xFFFF);
    return result;
}

VisualRemap Reload() {
    std::unique_lock lock(g_reloadMutex);

    std::vector<uint16_t> oldVisual = g_stateIdToVisual;
    std::vector<uint16_t> oldNonCube = g_stateIdToNonCubeVisual;

    Init();

    VisualRemap remap;
    size_t count = std::min(oldVisual.size(), g_stateIdToVisual.size());
    for (size_t stateId = 0; stateId < count; stateId++) {
        uint32_t oldKey = (static_cast<uint32_t>(oldVisual[stateId]) << 16) | oldNonCube[stateId];
        if (oldKey == 0) continue; // Ambiguous: air or unresolved.
        uint32_t newKey = (static_cast<uint32_t>(g_stateIdToVisual[stateId]) << 16) | g_stateIdToNonCubeVisual[stateId];
        remap.pairs.emplace(oldKey, newKey); // First state wins.
    }
    return remap;
}

uint16_t MapStateId(int32_t stateId) {
    if (stateId >= 0 && stateId <= g_maxLoadedStateId) {
        return g_stateIdToVisual[static_cast<size_t>(stateId)];
    }

    {
        std::lock_guard lock(g_loggedMutex);
        if (g_loggedOutOfRangeIds.insert(stateId).second) {
            Log::Info("Block state id " + std::to_string(stateId)
                + " is outside the loaded block registry's range (0.." + std::to_string(g_maxLoadedStateId)
                + ") - possible protocol/minecraft-data version mismatch. Rendering as nothing.");
        }
    }
    return 0;
}

const std::string& GetFaceTextureName(uint16_t visualId, int faceIndex) {
    static const std::string fallback = "stone";
    if (visualId >= g_visualFaceNames.size() || faceIndex < 0 || faceIndex > 5) return fallback;

    const std::string& name = g_visualFaceNames[visualId][static_cast<size_t>(faceIndex)];
    return name.empty() ? fallback : name;
}

uint16_t VisualIdForName(const std::string& blockName) {
    auto it = g_nameToVisual.find(blockName);
    return it != g_nameToVisual.end() ? it->second : 0;
}

uint16_t MapStateIdNonCube(int32_t stateId) {
    if (stateId >= 0 && stateId <= g_maxLoadedStateId) {
        return g_stateIdToNonCubeVisual[static_cast<size_t>(stateId)];
    }
    return 0; // Out-of-range ids are already logged once by MapStateId for the same state id.
}

const NonCubeVisual& GetNonCubeVisual(uint16_t nonCubeVisualId) {
    static const NonCubeVisual empty{};
    if (nonCubeVisualId == 0 || nonCubeVisualId >= g_nonCubeVisualTable.size()) return empty;
    return g_nonCubeVisualTable[nonCubeVisualId];
}

uint16_t MapStateIdCollisionShape(int32_t stateId) {
    if (stateId >= 0 && static_cast<size_t>(stateId) < g_stateIdToCollisionShape.size()) {
        return g_stateIdToCollisionShape[static_cast<size_t>(stateId)];
    }
    return Block::UNKNOWN_COLLISION_SHAPE;
}

int32_t MapStateIdBreakTicks(int32_t stateId) {
    if (stateId >= 0 && static_cast<size_t>(stateId) < g_stateIdToBreakTicks.size()) {
        return g_stateIdToBreakTicks[static_cast<size_t>(stateId)];
    }
    return -1; // Out-of-range id
}

const BreakInfo& GetBreakInfo(uint16_t breakInfoId) {
    static const BreakInfo empty;
    return breakInfoId < g_breakInfos.size() ? g_breakInfos[breakInfoId] : empty;
}

Block ResolveStateId(int32_t stateId) {
    std::shared_lock lock(g_reloadMutex);
    return ResolveStateIdUnlocked(stateId);
}

Block ResolveStateIdUnlocked(int32_t stateId) {
    Block block;
    block.visualId = MapStateId(stateId);
    if (block.visualId == 0) block.nonCubeVisualId = MapStateIdNonCube(stateId);
    block.collisionShapeId = MapStateIdCollisionShape(stateId);
    block.breakTicks = MapStateIdBreakTicks(stateId);
    if (stateId >= 0 && static_cast<size_t>(stateId) < g_stateIdToBreakInfo.size())
        block.breakInfoId = g_stateIdToBreakInfo[static_cast<size_t>(stateId)];
    if (stateId >= 0 && static_cast<size_t>(stateId) < g_stateIdIsCraftingTable.size())
        block.isCraftingTable = g_stateIdIsCraftingTable[static_cast<size_t>(stateId)] != 0;
    if (stateId >= 0 && static_cast<size_t>(stateId) < g_stateIdHoldsWater.size())
        block.holdsWater = g_stateIdHoldsWater[static_cast<size_t>(stateId)] != 0;
    if (stateId >= 0 && static_cast<size_t>(stateId) < g_stateIdCutout.size())
        block.cutout = g_stateIdCutout[static_cast<size_t>(stateId)] != 0;
    if (stateId >= 0 && static_cast<size_t>(stateId) < g_stateIdEmitLight.size()) {
        block.lightEmission = g_stateIdEmitLight[static_cast<size_t>(stateId)];
        block.lightFilter = g_stateIdFilterLight[static_cast<size_t>(stateId)];
    }
    if (stateId >= 0 && static_cast<size_t>(stateId) < g_stateIdBlockEntityKind.size()) {
        block.blockEntityKind = g_stateIdBlockEntityKind[static_cast<size_t>(stateId)];
        block.blockEntityData = g_stateIdBlockEntityData[static_cast<size_t>(stateId)];
    }
    if (stateId >= 0 && static_cast<size_t>(stateId) < g_stateIdMovingPiston.size())
        block.movingPistonFacing = g_stateIdMovingPiston[static_cast<size_t>(stateId)] & 0x0F;
    if (stateId >= 0 && static_cast<size_t>(stateId) < g_stateIdClimb.size())
        block.climb = g_stateIdClimb[static_cast<size_t>(stateId)] & 0x0F;
    return block;
}

bool IsPistonBlockId(int32_t blockId) {
    std::shared_lock lock(g_reloadMutex);
    return g_pistonBlockIds.contains(blockId);
}

int32_t DefaultStateIdForName(const std::string& blockName) {
    std::shared_lock lock(g_reloadMutex);
    auto it = g_nameToDefaultState.find(blockName);
    return it != g_nameToDefaultState.end() ? it->second : -1;
}

namespace
{
const char* DirectionName(const glm::ivec3& direction)
{
    if (direction.y > 0) return "up";
    if (direction.y < 0) return "down";
    if (direction.x > 0) return "east";
    if (direction.x < 0) return "west";
    return direction.z > 0 ? "south" : "north";
}

// The axis a vector points along the most, as a unit step.
glm::ivec3 NearestDirection(const glm::vec3& vector)
{
    glm::vec3 magnitude = glm::abs(vector);
    if (magnitude.y > magnitude.x && magnitude.y > magnitude.z)
    {
        return glm::ivec3(0, vector.y > 0.0f ? 1 : -1, 0);
    }
    if (magnitude.x > magnitude.z) return glm::ivec3(vector.x > 0.0f ? 1 : -1, 0, 0);
    return glm::ivec3(0, 0, vector.z > 0.0f ? 1 : -1);
}

bool EndsWith(const std::string& text, const char* suffix)
{
    std::string end(suffix);
    return text.size() >= end.size()
        && text.compare(text.size() - end.size(), end.size(), end) == 0;
}

bool OneOf(const std::string& name, std::initializer_list<const char*> names)
{
    for (const char* candidate : names)
    {
        if (name == candidate) return true;
    }
    return false;
}

// Sets `property` to `value` if the block has that property and value.
void SetProperty(const BlockDef& def, DecodedProps& props,
    const std::string& property, const std::string& value)
{
    for (const StateProp& prop : def.states)
    {
        if (prop.name != property) continue;
        if (std::find(prop.values.begin(), prop.values.end(), value) != prop.values.end())
        {
            props[property] = value;
        }
        return;
    }
}

// The state id for `props`: the inverse of DecodeProps.
int32_t EncodeProps(const BlockDef& def, const DecodedProps& props)
{
    int32_t offset = 0;
    int32_t multiplier = 1;
    for (auto it = def.states.rbegin(); it != def.states.rend(); ++it)
    {
        const StateProp& prop = *it;
        int32_t index = 0;
        auto value = props.find(prop.name);
        if (value != props.end())
        {
            if (prop.type == "bool") index = value->second == "true" ? 0 : 1;
            else
            {
                auto found = std::find(prop.values.begin(), prop.values.end(), value->second);
                if (found != prop.values.end()) index = static_cast<int32_t>(found - prop.values.begin());
                else index = std::atoi(value->second.c_str());
            }
        }
        offset += index * multiplier;
        multiplier *= prop.numValues > 0 ? prop.numValues : 1;
    }
    return def.minStateId + offset;
}
} // namespace

int32_t PlacementStateIdForName(const std::string& blockName,
    const PlacementContext& context)
{
    std::shared_lock lock(g_reloadMutex);
    auto found = g_nameToBlockDef.find(blockName);
    if (found == g_nameToBlockDef.end())
    {
        auto plain = g_nameToDefaultState.find(blockName);
        return plain != g_nameToDefaultState.end() ? plain->second : -1;
    }
    const BlockDef& def = found->second;
    DecodedProps props = DecodeProps(def.states, def.defaultState - def.minStateId);

    glm::ivec3 face = context.face;
    glm::ivec3 look = NearestDirection(context.look);
    glm::ivec3 horizontal = NearestDirection(glm::vec3(context.look.x, 0.0f, context.look.z));
    glm::ivec3 towardPlayer = -horizontal;
    // Vanilla's rule for slabs, stairs and trapdoors: against a floor it is
    // the bottom half, against a ceiling the top, and on a wall it follows
    // which half of the face was clicked.
    const char* half = face.y > 0 ? "bottom"
        : face.y < 0 ? "top"
        : context.cursor.y > 0.5f ? "top" : "bottom";

    if (props.count("axis") != 0)
    {
        SetProperty(def, props, "axis",
            face.x != 0 ? "x" : face.z != 0 ? "z" : "y");
    }
    else if (EndsWith(blockName, "_slab"))
    {
        SetProperty(def, props, "type", half);
    }
    else if (EndsWith(blockName, "_stairs"))
    {
        SetProperty(def, props, "facing", DirectionName(horizontal));
        SetProperty(def, props, "half", half);
    }
    else if (EndsWith(blockName, "_trapdoor"))
    {
        if (face.y == 0)
        {
            SetProperty(def, props, "facing", DirectionName(face));
            SetProperty(def, props, "half", context.cursor.y > 0.5f ? "top" : "bottom");
        }
        else
        {
            SetProperty(def, props, "facing", DirectionName(towardPlayer));
            SetProperty(def, props, "half", face.y > 0 ? "bottom" : "top");
        }
    }
    else if (EndsWith(blockName, "_fence_gate"))
    {
        SetProperty(def, props, "facing", DirectionName(horizontal));
    }
    else if (EndsWith(blockName, "anvil"))
    {
        glm::ivec3 clockwise(-horizontal.z, 0, horizontal.x);
        SetProperty(def, props, "facing", DirectionName(clockwise));
    }
    else if (OneOf(blockName, { "furnace", "blast_furnace", "smoker", "chest",
        "trapped_chest", "ender_chest", "carved_pumpkin", "jack_o_lantern",
        "loom", "stonecutter", "lectern", "beehive", "bee_nest", "repeater",
        "comparator" }) || EndsWith(blockName, "glazed_terracotta"))
    {
        SetProperty(def, props, "facing", DirectionName(towardPlayer));
    }
    else if (OneOf(blockName, { "piston", "sticky_piston", "dispenser",
        "dropper", "barrel" }))
    {
        SetProperty(def, props, "facing", DirectionName(-look));
    }
    else if (OneOf(blockName, { "end_rod", "lightning_rod" }))
    {
        SetProperty(def, props, "facing", DirectionName(face));
    }
    else if (blockName == "ladder")
    {
        if (face.y == 0) SetProperty(def, props, "facing", DirectionName(face));
    }
    else if (blockName == "hopper")
    {
        SetProperty(def, props, "facing", face.y != 0 ? "down" : DirectionName(-face));
    }

    return EncodeProps(def, props);
}

CollisionBoxes GetCollisionBoxes(const Block& block) {
    if (block.collisionShapeId != Block::UNKNOWN_COLLISION_SHAPE) {
        if (block.collisionShapeId < g_collisionShapes.size()) return g_collisionShapes[block.collisionShapeId];
        return CollisionBoxes{};
    }

    // Fallback
    CollisionBoxes result;
    if (block.visualId != 0) {
        result.boxes[0] = AABB{ glm::vec3(0.0f), glm::vec3(1.0f) };
        result.count = 1;
    }
    return result;
}

CollisionBoxes GetSelectionBoxes(const Block& block) {
    CollisionBoxes boxes = GetCollisionBoxes(block);
    if (boxes.count > 0) return boxes;

    if (block.nonCubeVisualId != 0) {
        const NonCubeVisual& visual = GetNonCubeVisual(block.nonCubeVisualId);
        for (const NonCubeElement& element : visual.elements) {
            if (boxes.count >= CollisionBoxes::MAX_BOXES) break;
            boxes.boxes[static_cast<size_t>(boxes.count++)] = AABB{
                element.from / 16.0f,
                element.to / 16.0f
            };
        }

        if (boxes.count == 0 && visual.shape == NonCubeShape::Cross) {
            boxes.boxes[0] = AABB{ glm::vec3(0.375f, 0.0f, 0.375f), glm::vec3(0.625f, 1.0f, 0.625f) };
            boxes.count = 1;
        }
    }

    return boxes;
}

} // namespace Volcano::BlockRegistry
