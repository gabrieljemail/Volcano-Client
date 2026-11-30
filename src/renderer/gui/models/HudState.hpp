#pragma once
#ifndef VOLCANO_GUI_HUD_STATE_H
#define VOLCANO_GUI_HUD_STATE_H

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>
#include "../../../network/TextComponent.hpp"

namespace Volcano::GUI {

// What the server has put on the HUD with packets: the action bar, titles, the scoreboard and the local player's
// status effects. The network thread writes it and the widgets read copies on the render thread, so every access takes
// the mutex. A process-wide singleton like Chat, for the same reason: the writers have no Application to hand.
//
// Times are kept as the moment a packet arrived; the widgets turn them into ticks (20 per second) and do the fading,
// as vanilla's Gui does with its countdowns.
class HudState {
public:
    using Clock = std::chrono::steady_clock;

    static HudState& Get()
    {
        static HudState instance;
        return instance;
    }

    // Goes up on every change, so a widget can tell when what it built is stale.
    uint64_t Revision() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return revision;
    }

    // Forgets everything: a new world or a disconnect.
    void Reset()
    {
        std::lock_guard<std::mutex> lock(mutex);
        actionBar.reset();
        titles = TitleState{};
        effects.clear();
        objectives.clear();
        displaySlots.fill(std::string());
        scores.clear();
        revision++;
    }

    // ---- Action bar ----

    struct ActionBarMessage {
        std::vector<ChatSegment> text;
        Clock::time_point shownAt;
        uint64_t id = 0; // Different for each message, even when the text repeats.
    };

    void SetActionBar(std::vector<ChatSegment> text)
    {
        std::lock_guard<std::mutex> lock(mutex);
        ActionBarMessage message;
        message.text = std::move(text);
        message.shownAt = Clock::now();
        message.id = ++counter;
        actionBar = std::move(message);
        revision++;
    }

    std::optional<ActionBarMessage> ActionBar() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return actionBar;
    }

    // ---- Titles ----

    struct TitleState {
        std::vector<ChatSegment> title;
        std::vector<ChatSegment> subtitle;
        int fadeIn = 10;  // Ticks, vanilla's defaults.
        int stay = 70;
        int fadeOut = 20;
        Clock::time_point shownAt;
        bool active = false;
        uint64_t id = 0;
    };

    // The title starts the countdown. The subtitle only waits for it, as in vanilla: servers send it first.
    void SetTitle(std::vector<ChatSegment> text)
    {
        std::lock_guard<std::mutex> lock(mutex);
        titles.title = std::move(text);
        titles.shownAt = Clock::now();
        titles.active = true;
        titles.id = ++counter;
        revision++;
    }

    void SetSubtitle(std::vector<ChatSegment> text)
    {
        std::lock_guard<std::mutex> lock(mutex);
        titles.subtitle = std::move(text);
        titles.id = ++counter;
        revision++;
    }

    void SetTitleTimes(int fadeIn, int stay, int fadeOut)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (fadeIn >= 0) titles.fadeIn = fadeIn;
        if (stay >= 0) titles.stay = stay;
        if (fadeOut >= 0) titles.fadeOut = fadeOut;
        if (titles.active) titles.shownAt = Clock::now(); // Vanilla restarts the countdown.
        revision++;
    }

    // `reset` also puts the times back to the defaults.
    void ClearTitles(bool reset)
    {
        std::lock_guard<std::mutex> lock(mutex);
        titles.title.clear();
        titles.subtitle.clear();
        titles.active = false;
        if (reset)
        {
            titles.fadeIn = 10;
            titles.stay = 70;
            titles.fadeOut = 20;
        }
        revision++;
    }

    TitleState Titles() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return titles;
    }

    // ---- Status effects of the local player ----

    struct Effect {
        int32_t id = 0;
        int32_t amplifier = 0;
        int32_t durationTicks = 0; // -1 for no end.
        int32_t totalTicks = 0;    // The longest duration seen since it was applied, for a progress bar.
        uint8_t flags = 0;         // 1 ambient, 2 show particles, 4 show icon, 8 blend.
        Clock::time_point receivedAt;

        bool Ambient() const { return (flags & 0x01) != 0; }
        bool ShowIcon() const { return (flags & 0x04) != 0; }

        // Ticks left as of `now`, or -1 for an effect without an end.
        int RemainingTicks(Clock::time_point now) const
        {
            if (durationTicks < 0) return -1;
            double elapsed = std::chrono::duration<double>(now - receivedAt).count() * 20.0;
            return std::max(0, durationTicks - static_cast<int>(elapsed));
        }
    };

    void SetEffect(int32_t id, int32_t amplifier, int32_t durationTicks, uint8_t flags)
    {
        std::lock_guard<std::mutex> lock(mutex);
        Effect effect;
        effect.id = id;
        effect.amplifier = amplifier;
        effect.durationTicks = durationTicks;
        effect.flags = flags;
        effect.receivedAt = Clock::now();
        // A server that tops an effect up (a beacon every few seconds) keeps the bar full-scale instead of
        // restarting it each time.
        effect.totalTicks = durationTicks;
        auto existing = effects.find(id);
        if (existing != effects.end() && durationTicks >= 0)
        {
            int remaining = existing->second.RemainingTicks(effect.receivedAt);
            if (remaining > 0) effect.totalTicks = std::max(durationTicks, existing->second.totalTicks);
        }
        effects[id] = effect;
        revision++;
    }

    void RemoveEffect(int32_t id)
    {
        std::lock_guard<std::mutex> lock(mutex);
        effects.erase(id);
        revision++;
    }

    std::vector<Effect> Effects() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        std::vector<Effect> list;
        list.reserve(effects.size());
        for (const auto& [id, effect] : effects) list.push_back(effect);
        return list; // Ordered by id.
    }

    // ---- Scoreboard ----

    struct Objective {
        std::string name;
        std::vector<ChatSegment> title;
        int renderType = 0; // 0 integer, 1 hearts.
    };

    struct ScoreEntry {
        std::string owner;
        int32_t value = 0;
        std::vector<ChatSegment> displayName; // What to show instead of the owner, when hasDisplayName.
        bool hasDisplayName = false;
        bool blank = false;                   // The number format says to show no number.
        std::vector<ChatSegment> fixed;       // The number format says to show this instead of the number.
        bool hasFixed = false;
    };

    struct Sidebar {
        bool present = false;
        Objective objective;
        std::vector<ScoreEntry> entries; // In vanilla's order: highest score first, then by name; at most `limit`.
    };

    // Display slots: 0 tab list, 1 sidebar, 2 below the name, 3 to 18 the sidebar of the team with that color.
    static constexpr int SLOT_COUNT = 19;
    static constexpr int SLOT_SIDEBAR = 1;
    static constexpr int SLOT_TEAM_SIDEBAR = 3;

    // Objective packet: 0 add, 1 remove, 2 change.
    void UpdateObjective(int action, const std::string& name, std::vector<ChatSegment> title, int renderType)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (action == 1)
        {
            objectives.erase(name);
            scores.erase(name);
            for (std::string& slot : displaySlots)
            {
                if (slot == name) slot.clear();
            }
        }
        else
        {
            Objective& objective = objectives[name];
            objective.name = name;
            objective.title = std::move(title);
            objective.renderType = renderType;
        }
        revision++;
    }

    // An empty name takes the objective off the slot.
    void SetDisplaySlot(int slot, const std::string& objectiveName)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (slot < 0 || slot >= SLOT_COUNT) return;
        displaySlots[static_cast<size_t>(slot)] = objectiveName;
        revision++;
    }

    void SetScore(const std::string& objectiveName, ScoreEntry entry)
    {
        std::lock_guard<std::mutex> lock(mutex);
        scores[objectiveName][entry.owner] = std::move(entry);
        revision++;
    }

    // With no objective, the owner's score is removed from all of them.
    void ResetScore(const std::string& owner, const std::optional<std::string>& objectiveName)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (objectiveName)
        {
            auto found = scores.find(*objectiveName);
            if (found != scores.end()) found->second.erase(owner);
        }
        else
        {
            for (auto& [name, owners] : scores) owners.erase(owner);
        }
        revision++;
    }

    Sidebar GetSidebar(int slot, size_t limit) const
    {
        std::lock_guard<std::mutex> lock(mutex);
        Sidebar sidebar;
        if (slot < 0 || slot >= SLOT_COUNT) return sidebar;

        const std::string& name = displaySlots[static_cast<size_t>(slot)];
        auto objective = objectives.find(name);
        if (name.empty() || objective == objectives.end()) return sidebar;

        sidebar.present = true;
        sidebar.objective = objective->second;
        auto owners = scores.find(name);
        if (owners != scores.end())
        {
            for (const auto& [owner, entry] : owners->second)
            {
                if (!owner.empty() && owner[0] == '#') continue; // Hidden by convention.
                sidebar.entries.push_back(entry);
            }
        }

        // Scoreboard.SCORE_DISPLAY_ORDER: the score, highest first, then the name without regard to case.
        std::sort(sidebar.entries.begin(), sidebar.entries.end(), [](const ScoreEntry& a, const ScoreEntry& b)
        {
            if (a.value != b.value) return a.value > b.value;
            return LowerCase(a.owner) < LowerCase(b.owner);
        });
        if (sidebar.entries.size() > limit) sidebar.entries.resize(limit);
        return sidebar;
    }

private:
    HudState() = default;

    static std::string LowerCase(std::string text)
    {
        for (char& c : text)
        {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        return text;
    }

    mutable std::mutex mutex;
    uint64_t revision = 0;
    uint64_t counter = 0;
    std::optional<ActionBarMessage> actionBar;
    TitleState titles;
    std::map<int32_t, Effect> effects;
    std::map<std::string, Objective> objectives;
    std::array<std::string, SLOT_COUNT> displaySlots;
    std::map<std::string, std::map<std::string, ScoreEntry>> scores; // Objective name, then the owner.
};

} // namespace Volcano::GUI

#endif
