#pragma once
#ifndef VOLCANO_AUDIO_SOUND_CATEGORY_H
#define VOLCANO_AUDIO_SOUND_CATEGORY_H

#include <cstdint>
#include "../Config.hpp"

namespace Volcano {

// Vanilla's SoundSource. The numbers are the ones a server's Sound Effect
// packet uses (Master is never sent).
enum class SoundCategory : uint8_t {
    Master,
    Music,
    Records,
    Weather,
    Blocks,
    Hostile,
    Neutral,
    Players,
    Ambient,
    Voice,
};

// Every sound is scaled by its category's volume and then by the master
// volume (Audio.Volume, Audio.<Category>.Volume; percent, music defaults to
// 40). Read when a sound starts, so a slider moves the next sound.
class SoundCategories {
public:
    static const char* ConfigKey(SoundCategory category)
    {
        switch (category)
        {
        case SoundCategory::Music: return "Audio.Music.Volume";
        case SoundCategory::Records: return "Audio.Records.Volume";
        case SoundCategory::Weather: return "Audio.Weather.Volume";
        case SoundCategory::Blocks: return "Audio.Blocks.Volume";
        case SoundCategory::Hostile: return "Audio.Hostile.Volume";
        case SoundCategory::Neutral: return "Audio.Neutral.Volume";
        case SoundCategory::Players: return "Audio.Players.Volume";
        case SoundCategory::Ambient: return "Audio.Ambient.Volume";
        case SoundCategory::Voice: return "Audio.Voice.Volume";
        default: return "Audio.Volume";
        }
    }

    static uint32_t DefaultPercent(SoundCategory category)
    {
        return category == SoundCategory::Music ? 40u : 100u;
    }

    // A server's category number; anything unknown is Master (no scaling).
    static SoundCategory FromId(int32_t id)
    {
        return id >= 0 && id <= static_cast<int32_t>(SoundCategory::Voice)
            ? static_cast<SoundCategory>(id) : SoundCategory::Master;
    }

    // 0 to 1: the category's volume times the master's.
    static float Volume(Config* config, SoundCategory category)
    {
        float master = Percent(config, SoundCategory::Master);
        if (category == SoundCategory::Master) return master;
        return master * Percent(config, category);
    }

private:
    static float Percent(Config* config, SoundCategory category)
    {
        uint32_t percent = std::get<uint32_t>(config->Get(
            ConfigKey(category), DefaultPercent(category)));
        return static_cast<float>(percent) / 100.0f;
    }
};

} // namespace Volcano

#endif
