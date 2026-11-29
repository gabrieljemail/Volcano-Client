#pragma once
#ifndef VOLCANO_ITEM_STACK_H
#define VOLCANO_ITEM_STACK_H

#include <cstdint>
#include <string>
#include <vector>

namespace Volcano {

// One inventory slot's contents
struct ItemStack {
    int32_t itemId = 0;
    uint8_t count = 0;
    // From the damage / max_damage components; -1 when the stack carried none.
    int32_t damage = -1;
    int32_t maxDamage = -1;
    // Draws the enchantment glint: enchanted, or forced on/off by the glint override component.
    bool glint = false;
    // The filled map's id (the map_id component), -1 when the stack has none. See MapManager.
    int32_t mapId = -1;
    // The custom_name, item_name and lore components, one string per line, each run of text led by `§#RRGGBB` for
    // its colour (what ItemTooltip.hpp reads). Empty when the stack carried none.
    std::string customName;
    std::string itemName;
    std::vector<std::string> lore;
    // The item whose model the item_model component names (a server gives a paper the model of a sword, say), or -1
    // when the stack uses its own item's model. Drawing uses DisplayItemId(); everything else, itemId.
    int32_t modelItemId = -1;
    int32_t DisplayItemId() const { return modelItemId > 0 ? modelItemId : itemId; }

    bool IsEmpty() const { return itemId == 0 || count == 0; }
};

} // namespace Volcano

#endif
