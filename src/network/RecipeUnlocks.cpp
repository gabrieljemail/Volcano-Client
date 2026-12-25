#include "RecipeUnlocks.hpp"
#include <stdexcept>
#include <string>
#include "ItemTemplate.hpp"
#include "TextComponent.hpp"

namespace Volcano {

namespace {

constexpr uint8_t FLAG_NOTIFICATION = 0x1;
constexpr int MAX_DEPTH = 16; // Slot displays inside slot displays.

int32_t ReadCount(PacketReader& reader)
{
    const int32_t count = reader.ReadVarInt();
    if (count < 0 || static_cast<size_t>(count) > reader.Remaining()) throw std::runtime_error("bad list length");
    return count;
}

ItemStack ReadSlotDisplay(PacketReader& reader, int depth = 0);

void SkipSlotDisplays(PacketReader& reader, int32_t count, int depth = 0)
{
    for (; count > 0; count--) ReadSlotDisplay(reader, depth);
}

// The first item a slot display shows. Fuels and tags have none here: the item tags aren't kept.
ItemStack ReadSlotDisplay(PacketReader& reader, int depth)
{
    if (depth > MAX_DEPTH) throw std::runtime_error("slot displays nested too deep");
    const int32_t type = reader.ReadVarInt();
    switch (type)
    {
        case 0: // empty
        case 1: // any_fuel
            return {};
        case 2: // with_any_potion
            return ReadSlotDisplay(reader, depth + 1);
        case 3: // only_with_component
        {
            ItemStack item = ReadSlotDisplay(reader, depth + 1);
            reader.ReadVarInt();
            return item;
        }
        case 4: // item
        {
            ItemStack item;
            item.itemId = reader.ReadVarInt();
            item.count = 1;
            return item;
        }
        case 5: // item_stack
            return ReadItemTemplate(reader);
        case 6: // tag
            reader.ReadString();
            return {};
        case 7: // dyed: the dye, then what it colours
            ReadSlotDisplay(reader, depth + 1);
            return ReadSlotDisplay(reader, depth + 1);
        case 8: // smithing_trim: base, material, pattern
        {
            ItemStack base = ReadSlotDisplay(reader, depth + 1);
            ReadSlotDisplay(reader, depth + 1);
            if (reader.ReadVarInt() == 0) // The pattern itself instead of its registry id.
            {
                reader.ReadString();
                ReadTextComponent(reader);
                reader.ReadBool();
            }
            return base;
        }
        case 9: // with_remainder
        {
            ItemStack input = ReadSlotDisplay(reader, depth + 1);
            ReadSlotDisplay(reader, depth + 1);
            return input;
        }
        case 10: // composite
        {
            ItemStack first;
            for (int32_t left = ReadCount(reader); left > 0; left--)
            {
                ItemStack item = ReadSlotDisplay(reader, depth + 1);
                if (first.IsEmpty()) first = std::move(item);
            }
            return first;
        }
        default:
            throw std::runtime_error("unknown slot display " + std::to_string(type));
    }
}

RecipeUnlocks::Recipe ReadRecipeDisplay(PacketReader& reader)
{
    const int32_t type = reader.ReadVarInt();
    switch (type)
    {
        case 1: // shaped: also its width and height
            reader.ReadVarInt();
            reader.ReadVarInt();
            [[fallthrough]];
        case 0: // shapeless
            SkipSlotDisplays(reader, ReadCount(reader));
            break;
        case 2: // furnace: ingredient, fuel
            SkipSlotDisplays(reader, 2);
            break;
        case 3: // stonecutter
            SkipSlotDisplays(reader, 1);
            break;
        case 4: // smithing: template, base, addition
            SkipSlotDisplays(reader, 3);
            break;
        default:
            throw std::runtime_error("unknown recipe display " + std::to_string(type));
    }

    RecipeUnlocks::Recipe recipe;
    recipe.result = ReadSlotDisplay(reader);
    recipe.station = ReadSlotDisplay(reader);
    if (type == 2)
    {
        reader.ReadVarInt(); // Duration.
        reader.ReadFloat();  // Experience.
    }
    return recipe;
}

// Either a tag or a list of ids.
void SkipIdSet(PacketReader& reader)
{
    const int32_t size = reader.ReadVarInt();
    if (size == 0) reader.ReadString();
    for (int32_t i = 1; i < size; i++) reader.ReadVarInt();
}

} // namespace

std::vector<RecipeUnlocks::Recipe> RecipeUnlocks::Read(PacketReader& reader)
{
    std::vector<Recipe> announced;
    for (int32_t left = ReadCount(reader); left > 0; left--)
    {
        reader.ReadVarInt(); // Display id.
        Recipe recipe = ReadRecipeDisplay(reader);
        reader.ReadVarInt(); // Group.
        reader.ReadVarInt(); // Category.
        if (reader.ReadBool())
        {
            for (int32_t set = ReadCount(reader); set > 0; set--) SkipIdSet(reader);
        }
        if (reader.ReadByte() & FLAG_NOTIFICATION) announced.push_back(std::move(recipe));
    }
    return announced;
}

} // namespace Volcano
