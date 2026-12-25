#include "BiomeRegistry.hpp"
#include "../resources/ImageLoad.hpp"
#include "../Logger.hpp"
#include <algorithm>
#include <atomic>
#include <mutex>

namespace Volcano {

namespace {

std::mutex registryMutex;
std::shared_ptr<const BiomeRegistry::Snapshot> current = std::make_shared<const BiomeRegistry::Snapshot>();
std::atomic<uint32_t> generation{ 0 };

// A 256x256 colormap from the resource pack, looked up by temperature and downfall the way vanilla does.
struct ColorMap {
    std::vector<uint8_t> pixels; // RGBA; empty when the image is missing.
    int width = 0, height = 0;

    void Load(const char* logicalPath)
    {
        int w = 0, h = 0;
        uint8_t* data = LoadImageRGBA(logicalPath, w, h);
        if (data == nullptr || w < 1 || h < 1)
        {
            if (data != nullptr) stbi_image_free(data);
            Log::Warn(std::string("Biome colors: couldn't load ") + logicalPath + "; using plains colors.");
            return;
        }
        pixels.assign(data, data + static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        width = w;
        height = h;
        stbi_image_free(data);
    }

    bool Valid() const { return !pixels.empty(); }

    // Vanilla's ColorMapColor: x runs with (1 - temperature), y with (1 - downfall * temperature).
    uint32_t Sample(float temperature, float downfall) const
    {
        float t = std::clamp(temperature, 0.0f, 1.0f);
        float d = std::clamp(downfall, 0.0f, 1.0f) * t;
        int x = std::clamp(static_cast<int>((1.0f - t) * static_cast<float>(width - 1)), 0, width - 1);
        int y = std::clamp(static_cast<int>((1.0f - d) * static_cast<float>(height - 1)), 0, height - 1);
        const uint8_t* p = &pixels[(static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)) * 4];
        return (static_cast<uint32_t>(p[0]) << 16) | (static_cast<uint32_t>(p[1]) << 8) | p[2];
    }
};

uint32_t Rgb(int32_t color) { return static_cast<uint32_t>(color) & 0xFFFFFFu; }

BiomeColorSet ColorsFor(const BiomeInfo& info, const ColorMap& grassMap, const ColorMap& foliageMap, const ColorMap& dryMap)
{
    BiomeColorSet colors;

    if (info.grassColor) colors.grass = Rgb(*info.grassColor);
    else if (grassMap.Valid()) colors.grass = grassMap.Sample(info.temperature, info.downfall);

    // The modifiers act on the finished color. The swamp one is noise in vanilla (one of two fixed colors by
    // position); the lighter of the two stands in for it.
    if (info.grassModifier == "dark_forest") colors.grass = ((colors.grass & 0xFEFEFEu) + 0x28340Au) >> 1;
    else if (info.grassModifier == "swamp") colors.grass = 0x6A7039;

    if (info.foliageColor) colors.foliage = Rgb(*info.foliageColor);
    else if (foliageMap.Valid()) colors.foliage = foliageMap.Sample(info.temperature, info.downfall);

    if (info.dryFoliageColor) colors.dryFoliage = Rgb(*info.dryFoliageColor);
    else if (dryMap.Valid()) colors.dryFoliage = dryMap.Sample(info.temperature, info.downfall);

    colors.water = Rgb(info.waterColor);
    return colors;
}

} // namespace

namespace {

// The vanilla biomes whose JSON says has_precipitation: false.
bool IsDryBiome(const std::string& name)
{
    static const char* const dry[] = {
        "desert", "badlands", "eroded_badlands", "wooded_badlands", "savanna", "savanna_plateau", "windswept_savanna",
        "nether_wastes", "crimson_forest", "warped_forest", "soul_sand_valley", "basalt_deltas",
        "the_end", "small_end_islands", "end_midlands", "end_highlands", "end_barrens", "the_void",
    };
    for (const char* entry : dry)
    {
        if (name == entry) return true;
    }
    return false;
}

// The vanilla biomes whose JSON sets the fog under water.
WaterFog VanillaWaterFog(const std::string& name)
{
    struct Entry { const char* name; WaterFog fog; };
    static const Entry table[] = {
        { "cherry_grove", { 0x5DB7EF, 1.0f } },
        { "deep_lukewarm_ocean", { 0x041633, 1.0f } },
        { "lukewarm_ocean", { 0x041633, 1.0f } },
        { "mangrove_swamp", { 0x4D7A60, 0.85f } },
        { "pale_garden", { 0x556980, 1.0f } },
        { "sulfur_caves", { 0x17543C, 1.0f } },
        { "swamp", { 0x232317, 0.85f } },
        { "warm_ocean", { 0x041F33, 1.0f } },
    };
    for (const Entry& entry : table)
    {
        if (name == entry.name) return entry.fog;
    }
    return {};
}

} // namespace

bool FillVanillaBiome(BiomeInfo& info)
{
    struct Vanilla {
        const char* name;
        float temperature;
        float downfall;
        int32_t water;        // -1: the default water color.
        int32_t grass;        // -1: from the colormap.
        int32_t foliage;      // -1: from the colormap.
        const char* modifier; // grass_color_modifier
    };
    // Climate from the biome JSONs, overrides as in resources/maps/tints.json.
    static const Vanilla table[] = {
        { "badlands", 2.0f, 0.0f, -1, 0x90814D, 0x9E814D, "" },
        { "eroded_badlands", 2.0f, 0.0f, -1, 0x90814D, 0x9E814D, "" },
        { "wooded_badlands", 2.0f, 0.0f, -1, 0x90814D, 0x9E814D, "" },
        { "bamboo_jungle", 0.95f, 0.9f, -1, -1, -1, "" },
        { "beach", 0.8f, 0.4f, -1, -1, -1, "" },
        { "birch_forest", 0.6f, 0.6f, -1, -1, -1, "" },
        { "cherry_grove", 0.5f, 0.8f, 0x5DB7EF, 0xB6DB61, 0xB6DB61, "" },
        { "cold_ocean", 0.5f, 0.5f, 0x3D57D6, -1, -1, "" },
        { "dark_forest", 0.7f, 0.8f, -1, -1, -1, "dark_forest" },
        { "deep_cold_ocean", 0.5f, 0.5f, 0x3D57D6, -1, -1, "" },
        { "deep_dark", 0.8f, 0.4f, -1, -1, -1, "" },
        { "deep_frozen_ocean", 0.5f, 0.5f, 0x3938C9, -1, -1, "" },
        { "deep_lukewarm_ocean", 0.5f, 0.5f, 0x45ADF2, -1, -1, "" },
        { "deep_ocean", 0.5f, 0.5f, -1, -1, -1, "" },
        { "desert", 2.0f, 0.0f, -1, -1, -1, "" },
        { "dripstone_caves", 0.8f, 0.4f, -1, -1, -1, "" },
        { "flower_forest", 0.7f, 0.8f, -1, -1, -1, "" },
        { "forest", 0.7f, 0.8f, -1, -1, -1, "" },
        { "frozen_ocean", 0.0f, 0.5f, 0x3938C9, -1, -1, "" },
        { "frozen_peaks", -0.7f, 0.9f, -1, -1, -1, "" },
        { "frozen_river", 0.0f, 0.5f, 0x3938C9, -1, -1, "" },
        { "grove", -0.2f, 0.8f, -1, -1, -1, "" },
        { "ice_spikes", 0.0f, 0.5f, -1, -1, -1, "" },
        { "jagged_peaks", -0.7f, 0.9f, -1, -1, -1, "" },
        { "jungle", 0.95f, 0.9f, -1, -1, -1, "" },
        { "lukewarm_ocean", 0.5f, 0.5f, 0x45ADF2, -1, -1, "" },
        { "lush_caves", 0.5f, 0.5f, -1, -1, -1, "" },
        { "mangrove_swamp", 0.8f, 0.9f, 0x3A7A6A, -1, 0x8DB127, "swamp" },
        { "meadow", 0.5f, 0.8f, 0x0E4ECF, -1, -1, "" },
        { "mushroom_fields", 0.9f, 1.0f, -1, -1, -1, "" },
        { "ocean", 0.5f, 0.5f, -1, -1, -1, "" },
        { "old_growth_birch_forest", 0.6f, 0.6f, -1, -1, -1, "" },
        { "old_growth_pine_taiga", 0.3f, 0.8f, -1, -1, -1, "" },
        { "old_growth_spruce_taiga", 0.25f, 0.8f, -1, -1, -1, "" },
        { "pale_garden", 0.7f, 0.8f, 0x76889D, 0x778272, 0x878D76, "" },
        { "plains", 0.8f, 0.4f, -1, -1, -1, "" },
        { "river", 0.5f, 0.5f, -1, -1, -1, "" },
        { "savanna", 1.2f, 0.0f, -1, -1, -1, "" },
        { "savanna_plateau", 1.0f, 0.0f, -1, -1, -1, "" },
        { "snowy_beach", 0.05f, 0.3f, 0x3D57D6, -1, -1, "" },
        { "snowy_plains", 0.0f, 0.5f, -1, -1, -1, "" },
        { "snowy_slopes", -0.3f, 0.9f, -1, -1, -1, "" },
        { "snowy_taiga", -0.5f, 0.4f, 0x3D57D6, -1, -1, "" },
        { "sparse_jungle", 0.95f, 0.8f, -1, -1, -1, "" },
        { "stony_peaks", 1.0f, 0.3f, -1, -1, -1, "" },
        { "stony_shore", 0.2f, 0.3f, -1, -1, -1, "" },
        { "sunflower_plains", 0.8f, 0.4f, -1, -1, -1, "" },
        { "swamp", 0.8f, 0.9f, 0x617B64, -1, 0x6A7039, "swamp" },
        { "taiga", 0.25f, 0.8f, -1, -1, -1, "" },
        { "warm_ocean", 0.5f, 0.5f, 0x43D5EE, -1, -1, "" },
        { "windswept_forest", 0.2f, 0.3f, -1, -1, -1, "" },
        { "windswept_gravelly_hills", 0.2f, 0.3f, -1, -1, -1, "" },
        { "windswept_hills", 0.2f, 0.3f, -1, -1, -1, "" },
        { "windswept_savanna", 2.0f, 0.0f, -1, -1, -1, "" },
        { "nether_wastes", 2.0f, 0.0f, -1, -1, -1, "" },
        { "crimson_forest", 2.0f, 0.0f, -1, -1, -1, "" },
        { "warped_forest", 2.0f, 0.0f, -1, -1, -1, "" },
        { "soul_sand_valley", 2.0f, 0.0f, -1, -1, -1, "" },
        { "basalt_deltas", 2.0f, 0.0f, -1, -1, -1, "" },
        { "the_end", 0.5f, 0.5f, -1, -1, -1, "" },
        { "small_end_islands", 0.5f, 0.5f, -1, -1, -1, "" },
        { "end_midlands", 0.5f, 0.5f, -1, -1, -1, "" },
        { "end_highlands", 0.5f, 0.5f, -1, -1, -1, "" },
        { "end_barrens", 0.5f, 0.5f, -1, -1, -1, "" },
        { "the_void", 0.5f, 0.5f, -1, -1, -1, "" },
    };

    static const std::string prefix = "minecraft:";
    std::string shortName = info.name.rfind(prefix, 0) == 0 ? info.name.substr(prefix.size()) : info.name;
    if (shortName.find(':') != std::string::npos) return false; // Another namespace: its data comes from the server.
    info.waterFog = VanillaWaterFog(shortName);
    for (const Vanilla& biome : table)
    {
        if (shortName != biome.name) continue;
        info.temperature = biome.temperature;
        info.downfall = biome.downfall;
        info.hasPrecipitation = !IsDryBiome(shortName);
        if (biome.water >= 0) info.waterColor = biome.water;
        if (biome.grass >= 0) info.grassColor = biome.grass;
        if (biome.foliage >= 0) info.foliageColor = biome.foliage;
        info.grassModifier = biome.modifier;
        return true;
    }
    return false;
}

void BiomeRegistry::Set(const std::vector<BiomeInfo>& biomes)
{
    ColorMap grassMap, foliageMap, dryMap;
    grassMap.Load("assets/minecraft/textures/colormap/grass.png");
    foliageMap.Load("assets/minecraft/textures/colormap/foliage.png");
    dryMap.Load("assets/minecraft/textures/colormap/dry_foliage.png");

    auto snapshot = std::make_shared<Snapshot>();
    snapshot->biomes.reserve(biomes.size());
    BiomeInfo plains;
    snapshot->fallback = ColorsFor(plains, grassMap, foliageMap, dryMap);
    snapshot->fallbackClimate = { plains.temperature, plains.hasPrecipitation };
    for (const BiomeInfo& info : biomes)
    {
        snapshot->biomes.push_back(ColorsFor(info, grassMap, foliageMap, dryMap));
        snapshot->climates.push_back({ info.temperature, info.hasPrecipitation });
        snapshot->waterFogs.push_back(info.waterFog);
    }

    {
        std::lock_guard<std::mutex> lock(registryMutex);
        current = std::move(snapshot);
    }
    generation.fetch_add(1);
    Log::Info("Biome registry: " + std::to_string(biomes.size()) + " biomes.");
}

void BiomeRegistry::Clear()
{
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        current = std::make_shared<const Snapshot>();
    }
    generation.fetch_add(1);
}

std::shared_ptr<const BiomeRegistry::Snapshot> BiomeRegistry::Get()
{
    std::lock_guard<std::mutex> lock(registryMutex);
    return current;
}

uint32_t BiomeRegistry::Generation() { return generation.load(); }

} // namespace Volcano
