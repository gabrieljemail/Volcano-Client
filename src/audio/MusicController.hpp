#pragma once
#ifndef VOLCANO_MUSIC_CONTROLLER_H
#define VOLCANO_MUSIC_CONTROLLER_H

#include <algorithm>
#include <chrono>
#include <fstream>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>
#include <unordered_map>
#include <ranges>
#include <random>
#include <string_view>
#include <nlohmann/json.hpp>
#include "../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "../Application.hpp"
#endif
#include "../Logger.hpp"
#include "SoundRegistry.hpp"

namespace Volcano {

// Where the songs of each context (MainMenu, GenericSurvival, Creative, Nether, TheEnd) are listed, with the
// gap between them.
constexpr const char* SONGS_FILE = "resources/volcano/songs.json";

class MusicController {
public:
    MusicController(Application* application, SoundRegistry* soundRegistry)
        : state(application), registry(soundRegistry)
    {
        LoadSongs();
    }
    ~MusicController() = default;

    void Tick()
    {
        std::string context = IdentifyContext();

        // Cut the song short when the context changes (e.g. entering the Nether).
        bool contextChanged = context != currentContext;
        if (!currentSong.empty() && contextChanged)
        {
            state->audioManager->StopSound(currentSong);
            currentSong.clear();
            wasIdle = false; // The gap starts over, under the new context's delays.
        }
        currentContext = context;

        // Only count the gap between songs while nothing is playing.
        if (!currentSong.empty() && state->audioManager->IsSoundPlaying(currentSong))
        {
            // Keeps the volume sliders live mid-song.
            state->audioManager->SetSoundVolume(currentSong, CurrentVolume());
            return;
        }
        currentSong.clear();

        // Wall-clock gap, since this runs every frame rather than every tick.
        auto now = std::chrono::steady_clock::now();
        if (!wasIdle)
        {
            // As vanilla's MusicManager: the first song of a run waits at most 100 ticks, and a later gap is a random
            // time within the context's delays.
            std::chrono::milliseconds picked = PickGap(context);
            gap = playedAny ? picked : std::min(picked, FIRST_SONG_DELAY);
            idleSince = now;
            wasIdle = true;
        }
        else if (contextChanged)
        {
            // Waiting out a gap when the context changes (joining a world from the menu): keep what is left of it,
            // unless the new context's gap is shorter.
            std::chrono::milliseconds left = std::max(gap - std::chrono::duration_cast<std::chrono::milliseconds>(now - idleSince),
                std::chrono::milliseconds(0));
            gap = std::min(left, PickGap(context));
            idleSince = now;
        }
        if (now - idleSince < gap) return;
        wasIdle = false;

        const std::vector<std::string>& songs = music[context].songs;
        if (songs.empty()) return;

        // Never repeat the previous song when there is a choice.
        std::uniform_int_distribution<size_t> dist(0, songs.size() - 1);
        std::string song = songs[dist(gen)];
        for (int tries = 0; tries < 8 && songs.size() > 1 && song == lastSong; tries++)
        {
            song = songs[dist(gen)];
        }
        lastSong = song;

        if (registry->Play(state->audioManager, song, CurrentVolume(), 1.0f))
        {
            currentSong = song;
            playedAny = true;
        }
    }

private:
    Application* state;
    SoundRegistry* registry;
    // The first song of a run starts within this long (vanilla: 100 ticks).
    static constexpr std::chrono::milliseconds FIRST_SONG_DELAY{5000};
    // The wait before the next song, counted from idleSince.
    std::chrono::milliseconds gap{0};
    std::chrono::steady_clock::time_point idleSince{};
    bool wasIdle = false;
    bool playedAny = false;
    // Mix in the clock in case random_device is deterministic on this runtime.
    std::mt19937 gen{static_cast<std::mt19937::result_type>(
        std::random_device{}() ^
        static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count()))};
    std::string currentSong;
    std::string lastSong;
    std::string currentContext;
    // One context's songs (registry names) and the random gap between them, in ticks (20 per second) as vanilla's
    // Music has it.
    struct MusicContext
    {
        std::vector<std::string> songs;
        int minDelayTicks = 12000;
        int maxDelayTicks = 24000;
    };
    // Keyed by context name: MainMenu, GenericSurvival, Creative, Nether, TheEnd.
    std::unordered_map<std::string, MusicContext> music;

    // Reads SONGS_FILE. A song is a registry name; "music/game/ebb" means "minecraft:music/game/ebb".
    void LoadSongs()
    {
        std::ifstream stream(SONGS_FILE);
        if (!stream.is_open())
        {
            Log::Error(std::string("Music: could not open ") + SONGS_FILE);
            return;
        }

        try
        {
            nlohmann::json parsed = nlohmann::json::parse(stream);
            for (const auto& [contextName, entry] : parsed.at("contexts").items())
            {
                MusicContext context;
                context.minDelayTicks = entry.value("minDelay", context.minDelayTicks);
                context.maxDelayTicks = std::max(entry.value("maxDelay", context.maxDelayTicks), context.minDelayTicks);
                for (const nlohmann::json& song : entry.value("songs", nlohmann::json::array()))
                {
                    std::string name = song.get<std::string>();
                    if (name.find(':') == std::string::npos) name = "minecraft:" + name;
                    if (!registry->Has(name))
                    {
                        Log::Error("Music: could not find song " + name);
                        continue;
                    }
                    context.songs.push_back(name);
                }
                music[contextName] = std::move(context);
            }
        }
        catch (const std::exception& e)
        {
            Log::Error(std::string("Music: failed to read ") + SONGS_FILE + ": " + e.what());
        }
    }

    // A random wait between two songs of `context`.
    std::chrono::milliseconds PickGap(const std::string& context)
    {
        const MusicContext& entry = music[context];
        std::uniform_int_distribution<int> dist(entry.minDelayTicks, entry.maxDelayTicks);
        return std::chrono::milliseconds(dist(gen) * 50);
    }

    float CurrentVolume()
    {
        float musicVolume = static_cast<float>(std::get<uint32_t>(state->config->Get("Audio.Music.Volume", 40u))) / 100.0f;
        float masterVolume = static_cast<float>(std::get<uint32_t>(state->config->Get("Audio.Volume", 100u))) / 100.0f;
        return musicVolume * masterVolume;
    }

    std::string IdentifyContext()
    {
        // Anything but an active session counts as the main menu.
        if (state->connectionPhase.load() != ConnectionPhase::Playing) return "MainMenu";

        std::string dimension;
        {
            std::lock_guard<std::mutex> lock(state->currentDimensionMutex);
            dimension = state->currentDimension;
        }
        if (dimension == "minecraft:the_nether") return "Nether";
        if (dimension == "minecraft:the_end") return "TheEnd";

        if (state->localGameMode.load() == 1) return "Creative";
        return "GenericSurvival";
    }
};

} // namespace Volcano

#endif
