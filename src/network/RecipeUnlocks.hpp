#pragma once
#ifndef VOLCANO_RECIPE_UNLOCKS_H
#define VOLCANO_RECIPE_UNLOCKS_H

#include <vector>
#include "../inventory/ItemStack.hpp"
#include "VarInt.hpp"

namespace Volcano {

// The recipes a Recipe Book Add packet asks to be announced (the recipe book itself is not kept).
class RecipeUnlocks {
public:
    // Where a recipe is made and what it makes; empty when the packet only names a tag.
    struct Recipe
    {
        ItemStack station;
        ItemStack result;
    };

    // Throws when the packet is malformed.
    static std::vector<Recipe> Read(PacketReader& reader);
};

} // namespace Volcano

#endif
