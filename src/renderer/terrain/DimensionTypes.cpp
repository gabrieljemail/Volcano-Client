#include "DimensionTypes.hpp"
#include "../../Logger.hpp"
#include <mutex>
#include <vector>

namespace Volcano {

namespace {

struct Entry {
    std::string name;
    DimensionExtent extent;
};

std::mutex mutex;
std::vector<Entry> entries;
DimensionExtent current;

} // namespace

bool DimensionTypes::Valid(const DimensionExtent& extent)
{
    return extent.height >= 16 && extent.height <= 4064 && extent.height % 16 == 0 && extent.minY % 16 == 0
        && extent.minY >= -2032 && extent.minY <= 2016;
}

DimensionExtent DimensionTypes::VanillaExtent(const std::string& name)
{
    if (name == "minecraft:the_nether" || name == "minecraft:the_end") return { 0, 256 };
    return {}; // minecraft:overworld, minecraft:overworld_caves and anything unknown.
}

void DimensionTypes::Begin()
{
    std::lock_guard<std::mutex> lock(mutex);
    entries.clear();
    current = DimensionExtent{};
}

void DimensionTypes::Add(const std::string& name, std::optional<DimensionExtent> data)
{
    DimensionExtent extent = data.value_or(VanillaExtent(name));
    if (!Valid(extent)) {
        Log::Warn("[NET] Dimension type " + name + " has an unusable size (min_y " + std::to_string(extent.minY)
            + ", height " + std::to_string(extent.height) + "); using the overworld's");
        extent = DimensionExtent{};
    }
    std::lock_guard<std::mutex> lock(mutex);
    entries.push_back({ name, extent });
}

void DimensionTypes::Select(int32_t typeId)
{
    DimensionExtent chosen;
    std::string name;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (typeId < 0 || static_cast<size_t>(typeId) >= entries.size()) {
            Log::Warn("[NET] Dimension type id " + std::to_string(typeId) + " is not in the server's registry ("
                + std::to_string(entries.size()) + " entries); chunks keep the previous dimension's height");
            return;
        }
        current = entries[static_cast<size_t>(typeId)].extent;
        chosen = current;
        name = entries[static_cast<size_t>(typeId)].name;
    }
    Log::Info("[NET] Dimension type " + name + ": world Y " + std::to_string(chosen.minY) + ".."
        + std::to_string(chosen.minY + chosen.height - 1) + " (" + std::to_string(chosen.SectionCount()) + " sections)");
}

DimensionExtent DimensionTypes::Current()
{
    std::lock_guard<std::mutex> lock(mutex);
    return current;
}

} // namespace Volcano
