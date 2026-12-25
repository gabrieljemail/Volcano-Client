#include "ItemTemplate.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>
#include "../inventory/ItemRegistry.hpp"
#include "SlotSkipper.hpp"

namespace Volcano {

ItemStack ReadItemTemplate(PacketReader& reader)
{
    ItemStack item;
    item.itemId = reader.ReadVarInt();
    item.count = static_cast<uint8_t>(std::clamp(reader.ReadVarInt(), 0, 255));
    const int32_t added = reader.ReadVarInt();
    const int32_t removed = reader.ReadVarInt();
    if (added == 0 && removed == 0) return item;

    SlotComponentValues values;
    if (!SlotSkipper::Instance().SkipComponents(reader, added, removed, values))
    {
        throw std::runtime_error("unreadable components on item " + std::to_string(item.itemId));
    }
    item.damage = values.damage;
    item.maxDamage = values.maxDamage;
    item.glint = values.glintOverride >= 0 ? values.glintOverride == 1 : values.enchanted;
    item.mapId = values.mapId;
    if (!values.itemModel.empty())
    {
        const int32_t model = ItemRegistry::LookupId(values.itemModel);
        if (model > 0 && model != item.itemId) item.modelItemId = model;
    }
    item.customName = std::move(values.customName);
    item.itemName = std::move(values.itemName);
    item.lore = std::move(values.lore);
    return item;
}

} // namespace Volcano
