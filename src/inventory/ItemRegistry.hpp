#pragma once
#ifndef VOLCANO_ITEM_REGISTRY_H
#define VOLCANO_ITEM_REGISTRY_H

#include <cstdint>
#include <functional>
#include <string>

namespace Volcano {
class TextureManager;
}

namespace Volcano::ItemRegistry {

// One item type's static metadata, from minecraft-data's items.json plus a
// texture-array layer resolved against the already-loaded TextureManager.
struct ItemTypeInfo {
    std::string name;          // e.g. "diamond_sword"
    std::string displayName;   // e.g. "Diamond Sword".
    uint16_t textureLayer = 0; // TextureManager::array layer to sample for this item's icon.
    bool hasTexture = false;   // false if GetLayerIndex() found nothing under this name (see Init()'s own note).
    bool edible = false;       // Listed in minecraft-data's foods.json.
    int32_t foodPoints = 0;    // Hunger restored when eaten (half-drumsticks); 0 if not edible.
    float saturation = 0.0f;   // Saturation restored when eaten.
    int32_t maxDurability = 0; // 0 for items that don't wear out.
    int32_t maxStackSize = 64; // items.json "stackSize" - what a creative pick gives.
};

// Parses minecraft-data's items.json once at startup, keyed by its "id"
// field - the same id sent in a Slot's itemId (see NetworkClient's Set
// Container Content/Slot handlers). Must run after TextureManager::
// LoadResourcePack(), since resolving each item's icon layer needs the
// texture array's name->layer table already built; not thread-safe with
// itself, but read-only (and thread-safe to call from any thread) after it
// returns - same contract as BlockRegistry::Init()/EntityRegistry::Init().
void Init(const TextureManager* textureManager); // Null: no icons.

// Returns the static metadata for a protocol item id, or nullptr if Init()
// hasn't run, the id is 0 ("air" - ItemStack's own "empty slot" convention,
// see ItemStack.hpp), or the id isn't in the loaded table.
const ItemTypeInfo* Lookup(int32_t protocolItemId);

// The protocol id of the item with this bare name ("paper"; a leading "minecraft:" is fine), or 0 if there is none.
int32_t LookupId(const std::string& name);

// Calls `fn(protocolItemId, info)` once for every registered item type.
// Read-only and thread-safe after Init(), like Lookup(). Iteration order is
// unspecified - sort or filter at the call site.
void ForEach(const std::function<void(int32_t, const ItemTypeInfo&)>& fn);

} // namespace Volcano::ItemRegistry

#endif
