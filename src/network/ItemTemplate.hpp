#pragma once
#ifndef VOLCANO_ITEM_TEMPLATE_H
#define VOLCANO_ITEM_TEMPLATE_H

#include "../inventory/ItemStack.hpp"
#include "VarInt.hpp"

namespace Volcano {

// Reads an ItemStackTemplate (an advancement's icon, a recipe display's stack): a slot with the item before the count.
// Throws when its components can't be skipped, since the reader is lost then.
ItemStack ReadItemTemplate(PacketReader& reader);

} // namespace Volcano

#endif
