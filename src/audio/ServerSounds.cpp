#include "ServerSounds.hpp"
#include <algorithm>
#include <fstream>
#include <memory>
#include <mutex>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <nlohmann/json.hpp>
#include "../Logger.hpp"
#include "../resources/ResourceManager.hpp"
#include "SoundRegistry.hpp"

namespace Volcano::ServerSounds {

namespace {

constexpr const char* SOUND_IDS_PATH = "resources/minecraft-data/data/pc/26.1/sounds.json";
constexpr const char* SOUND_DEFINITIONS = "assets/minecraft/sounds.json";
constexpr float BASE_RANGE = 16.0f; // Blocks a volume-1 sound carries.
constexpr int MAX_EVENT_DEPTH = 4;  // Events that name other events.

// One variant of an event: a sound file, or another event, with its own volume, pitch and share.
struct Variant {
    std::string name;     // "minecraft:entity/player/hurt" (a file), or an event name.
    bool isEvent = false;
    float volume = 1.0f;
    float pitch = 1.0f;
    int weight = 1;
};

struct Tables {
    std::vector<std::string> idToName;
    std::unordered_map<std::string, std::vector<Variant>> events; // Keyed without a namespace.
};

std::mutex tablesMutex;
std::shared_ptr<const Tables> tables; // Swapped whole by Reload(); readers keep what they got.

// The server's sound_event registry, in id order, as its Registry Data packet sent it (translated by ViaVersion).
// Empty until one arrives; NameOf then falls back to minecraft-data's table.
std::mutex registryMutex;
std::shared_ptr<const std::vector<SoundEventEntry>> serverRegistry;
std::shared_ptr<const std::unordered_map<std::string, float>> serverRanges; // Keyed without "minecraft:".

std::string WithNamespace(const std::string& name)
{
    return name.find(':') == std::string::npos ? "minecraft:" + name : name;
}

std::string WithoutMinecraft(const std::string& name)
{
    return name.rfind("minecraft:", 0) == 0 ? name.substr(10) : name;
}

std::shared_ptr<const Tables> Load()
{
    auto loaded = std::make_shared<Tables>();

    // The registry order: protocol id -> name. The file numbers from 1, and the protocol's Holder encodes
    // registry id + 1, so the file's id is the protocol id + 1. Checked against the server's own registry report.
    if (std::ifstream file(SOUND_IDS_PATH); file)
    {
        nlohmann::json list = nlohmann::json::parse(file, nullptr, false);
        if (list.is_array())
        {
            for (const nlohmann::json& entry : list)
            {
                if (!entry.contains("id") || !entry.contains("name")) continue;
                const size_t fileId = entry["id"].get<size_t>();
                if (fileId == 0) continue;
                const size_t id = fileId - 1;
                if (id >= loaded->idToName.size()) loaded->idToName.resize(id + 1);
                loaded->idToName[id] = entry["name"].get<std::string>();
            }
        }
    }
    if (loaded->idToName.empty())
    {
        Log::Warn(std::string("[SOUND] No ") + SOUND_IDS_PATH + "; sounds the server names by id stay silent.");
    }

    // What each event plays.
    if (auto bytes = ResourceManager::Instance().ReadBytes(SOUND_DEFINITIONS))
    {
        nlohmann::json root = nlohmann::json::parse(bytes->begin(), bytes->end(), nullptr, false);
        if (root.is_object())
        {
            for (const auto& [event, definition] : root.items())
            {
                if (!definition.is_object() || !definition.contains("sounds") || !definition["sounds"].is_array()) continue;
                std::vector<Variant> variants;
                for (const nlohmann::json& entry : definition["sounds"])
                {
                    Variant variant;
                    if (entry.is_string())
                    {
                        variant.name = WithNamespace(entry.get<std::string>());
                    }
                    else if (entry.is_object() && entry.contains("name") && entry["name"].is_string())
                    {
                        variant.name = WithNamespace(entry["name"].get<std::string>());
                        variant.isEvent = entry.value("type", std::string("sound")) == "event";
                        variant.volume = entry.value("volume", 1.0f);
                        variant.pitch = entry.value("pitch", 1.0f);
                        variant.weight = std::max(1, entry.value("weight", 1));
                    }
                    else
                    {
                        continue;
                    }
                    variants.push_back(std::move(variant));
                }
                // A pack's events add to or replace the vanilla ones; the later source wins as it is read.
                loaded->events[WithoutMinecraft(event)] = std::move(variants);
            }
        }
    }
    else
    {
        Log::Warn(std::string("[SOUND] No ") + SOUND_DEFINITIONS + "; server sounds can't be played.");
    }
    return loaded;
}

std::shared_ptr<const Tables> Get()
{
    std::lock_guard<std::mutex> lock(tablesMutex);
    if (!tables) tables = Load();
    return tables;
}

// Picks a variant by weight, following events that name events, and returns the file to play with the volume and pitch
// multipliers gathered on the way. False when there is nothing to play.
bool Choose(const Tables& all, const std::string& event, int depth, std::mt19937& gen, std::string& file, float& volume, float& pitch)
{
    if (depth > MAX_EVENT_DEPTH) return false;
    auto found = all.events.find(WithoutMinecraft(event));
    if (found == all.events.end() || found->second.empty()) return false;

    int total = 0;
    for (const Variant& variant : found->second) total += variant.weight;
    int roll = std::uniform_int_distribution<int>(0, total - 1)(gen);
    for (const Variant& variant : found->second)
    {
        roll -= variant.weight;
        if (roll >= 0) continue;
        volume *= variant.volume;
        pitch *= variant.pitch;
        if (variant.isEvent) return Choose(all, variant.name, depth + 1, gen, file, volume, pitch);
        file = variant.name;
        return true;
    }
    return false;
}

} // namespace

std::string NameOf(int32_t soundId)
{
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        if (serverRegistry && !serverRegistry->empty())
        {
            if (soundId < 0 || static_cast<size_t>(soundId) >= serverRegistry->size()) return {};
            return (*serverRegistry)[static_cast<size_t>(soundId)].name;
        }
    }
    std::shared_ptr<const Tables> all = Get();
    if (soundId < 0 || static_cast<size_t>(soundId) >= all->idToName.size()) return {};
    return all->idToName[static_cast<size_t>(soundId)];
}

void SetRegistry(const std::vector<SoundEventEntry>& entries)
{
    auto registry = std::make_shared<std::vector<SoundEventEntry>>(entries);
    auto ranges = std::make_shared<std::unordered_map<std::string, float>>();
    for (const SoundEventEntry& entry : *registry)
    {
        if (entry.range >= 0.0f) (*ranges)[WithoutMinecraft(entry.name)] = entry.range;
    }
    std::lock_guard<std::mutex> lock(registryMutex);
    serverRegistry = std::move(registry);
    serverRanges = std::move(ranges);
}

void ClearRegistry()
{
    std::lock_guard<std::mutex> lock(registryMutex);
    serverRegistry.reset();
    serverRanges.reset();
}

float FixedRangeOf(const std::string& event)
{
    std::shared_ptr<const std::unordered_map<std::string, float>> ranges;
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        ranges = serverRanges;
    }
    if (!ranges) return -1.0f;
    auto found = ranges->find(WithoutMinecraft(event));
    return found != ranges->end() ? found->second : -1.0f;
}

bool PlayAt(Application* state, const std::string& event, const glm::dvec3& position, float volume, float pitch,
    SoundCategory category, float fixedRange)
{
    if (state == nullptr || state->soundRegistry == nullptr || state->audioManager == nullptr || event.empty()) return false;

    // Vanilla's range: 16 blocks, more for a volume above 1, and the sound fades out linearly toward the edge.
    // A fixed-range event (fixedRange >= 0) is heard out to that many blocks instead.
    const float range = fixedRange >= 0.0f ? fixedRange : BASE_RANGE * std::max(volume, 1.0f);
    const float distance = static_cast<float>(glm::length(position - glm::dvec3(state->player->GetPosition())));
    if (distance >= range) return false;

    static thread_local std::mt19937 gen{std::random_device{}()};
    std::shared_ptr<const Tables> all = Get();
    std::string file;
    float variantVolume = 1.0f, variantPitch = 1.0f;
    if (!Choose(*all, event, 0, gen, file, variantVolume, variantPitch)) return false;

    const float categoryVolume = SoundCategories::Volume(state->config, category);
    const float gain = std::min(volume, 1.0f) * variantVolume * (1.0f - distance / range) * categoryVolume;
    const bool played = state->soundRegistry->Play(state->audioManager, file, gain, std::clamp(pitch * variantPitch, 0.5f, 2.0f));

    // The first time each event plays, for working out why a server's sound is missing.
    static std::mutex seenMutex;
    static std::unordered_set<std::string> seen;
    std::lock_guard<std::mutex> lock(seenMutex);
    if (seen.insert(event).second)
    {
        Log::Info("[SOUND] Server sound " + event + " -> " + file + (played ? "" : " (not played)"));
    }
    return played;
}

bool PlayUi(Application* state, const std::string& event, float volume, float pitch)
{
    if (state == nullptr || state->soundRegistry == nullptr || state->audioManager == nullptr) return false;

    static thread_local std::mt19937 gen{std::random_device{}()};
    std::string file;
    if (!Choose(*Get(), event, 0, gen, file, volume, pitch)) return false;
    return state->soundRegistry->Play(state->audioManager, file,
        volume * SoundCategories::Volume(state->config, SoundCategory::Master), std::clamp(pitch, 0.5f, 2.0f));
}

void Reload()
{
    std::lock_guard<std::mutex> lock(tablesMutex);
    tables.reset();
}

} // namespace Volcano::ServerSounds
