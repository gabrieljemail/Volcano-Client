#include "ItemRegistry.hpp"
#include "Logger.hpp"
#include "renderer/TextureManager.hpp"
#include <nlohmann/json.hpp>
#include <fstream>
#include <unordered_map>

using json = nlohmann::json;

namespace Volcano::ItemRegistry {

namespace {

// Kept in sync with BlockRegistry/EntityRegistry's pinned minecraft-data
// version and PROTOCOL_VERSION (NetworkClient.hpp) - all must agree.
constexpr const char* MC_DATA_VERSION = "26.1";
const std::string ITEMS_JSON_PATH = std::string("resources/minecraft-data/data/pc/") + MC_DATA_VERSION + "/items.json";
const std::string FOODS_JSON_PATH = std::string("resources/minecraft-data/data/pc/") + MC_DATA_VERSION + "/foods.json";

std::unordered_map<int32_t, ItemTypeInfo> g_itemsById;

// Split out so the public Init() below can wrap it in a catch-all - a
// single malformed item entry must never be able to crash the whole app.
void InitImpl(const TextureManager* textureManager) {
    g_itemsById.clear();

    Log::Info("ItemRegistry: reading " + ITEMS_JSON_PATH);

    std::ifstream file(ITEMS_JSON_PATH);
    if (!file) {
        Log::Error("ItemRegistry: couldn't open " + ITEMS_JSON_PATH
            + " - item lookups will find nothing this run.");
        return;
    }

    json itemsJson;
    try {
        file >> itemsJson;
    } catch (const std::exception& e) {
        Log::Error(std::string("[ERROR] ItemRegistry: failed to parse items.json: ") + e.what());
        return;
    }

    Log::Info("ItemRegistry: parsed " + std::to_string(itemsJson.size()) + " item entries.");

    int resolvedIcons = 0;
    for (const json& i : itemsJson) {
        try {
            if (!i.contains("id") || !i["id"].is_number()) continue;
            int32_t id = i["id"].get<int32_t>();
            if (id == 0) continue; // "air" - ItemStack's own empty-slot id, see Lookup()'s comment; nothing to resolve.

            ItemTypeInfo info;
            info.name = i.value("name", std::string());
            info.displayName = i.value("displayName", std::string());
            info.maxDurability = i.value("maxDurability", 0);
            info.maxStackSize = i.value("stackSize", 64);

            // TextureManager's layerLookup is a single flat, bare-stem-keyed
            // table spanning both textures/block/ and textures/item/ (see
            // TextureManager::LoadResourcePack) - vanilla's own item/block
            // registry names don't collide between those two folders, so
            // looking the item's own name up directly (no item-model JSON
            // parsing to chase down which block texture a block-item
            // secretly reuses) resolves the common case correctly. A miss
            // just means this particular item has no exact-name 16x16
            // texture (an unusual icon shape, a name that doesn't match its
            // texture file, ...) - GetLayerIndex() already logs that case,
            // hasTexture just lets a caller skip drawing an icon instead of
            // drawing whatever GetLayerIndex()'s own fallback layer 0 is.
            info.hasTexture = textureManager != nullptr && textureManager->HasLayer(info.name);
            if (info.hasTexture) {
                info.textureLayer = textureManager->GetLayerIndex(info.name);
                resolvedIcons++;
            }

            g_itemsById.emplace(id, std::move(info));
        } catch (const std::exception& e2) {
            Log::Error(std::string("[ERROR] ItemRegistry: skipping a malformed item entry: ") + e2.what());
        }
    }

    // Optional: without foods.json nothing is edible client-side.
    std::ifstream foodsFile(FOODS_JSON_PATH);
    if (foodsFile) {
        try {
            json foodsJson;
            foodsFile >> foodsJson;
            for (const json& f : foodsJson) {
                auto it = g_itemsById.find(f.value("id", 0));
                if (it == g_itemsById.end()) continue;
                it->second.edible = true;
                it->second.foodPoints = static_cast<int32_t>(f.value("foodPoints", 0.0));
                it->second.saturation = static_cast<float>(f.value("saturation", 0.0));
            }
        } catch (const std::exception& e) {
            Log::Error(std::string("ItemRegistry: failed to parse foods.json: ") + e.what());
        }
    }

    Log::Info("ItemRegistry: loaded minecraft-data " + std::string(MC_DATA_VERSION) + " - "
        + std::to_string(g_itemsById.size()) + " item types, " + std::to_string(resolvedIcons)
        + " with a resolved icon texture.");
}

} // namespace

void Init(const TextureManager* textureManager) {
    try {
        InitImpl(textureManager);
    } catch (const std::exception& e) {
        Log::Error(std::string("[ERROR] ItemRegistry: Init() failed unexpectedly, item lookups will find "
            "nothing this run: ") + e.what());
    }
}

int32_t LookupId(const std::string& name) {
    // Built on the first call, which comes after Init(): the names don't change.
    static const std::unordered_map<std::string, int32_t> byName = [] {
        std::unordered_map<std::string, int32_t> map;
        for (const auto& [id, info] : g_itemsById) map.emplace(info.name, id);
        return map;
    }();
    auto it = byName.find(name.starts_with("minecraft:") ? name.substr(10) : name);
    return it != byName.end() ? it->second : 0;
}

const ItemTypeInfo* Lookup(int32_t protocolItemId) {
    auto it = g_itemsById.find(protocolItemId);
    return it != g_itemsById.end() ? &it->second : nullptr;
}

void ForEach(const std::function<void(int32_t, const ItemTypeInfo&)>& fn) {
    for (const auto& [id, info] : g_itemsById) fn(id, info);
}

} // namespace Volcano::ItemRegistry
