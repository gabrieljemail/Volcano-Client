// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/toasts.rs and crates/horizon-client/src/game/interface/advancements/mod.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_GUI_TOAST_SLIDE_H
#define VOLCANO_GUI_TOAST_SLIDE_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace Volcano::GUI {

// Slides a toast in and out, eased by the square, and counts how long it has been fully shown. Times are milliseconds.
struct ToastSlide {
    static constexpr int64_t SLIDE_MS = 600;

    float portion = 0.0f;  // 0 off screen, 1 fully in.
    int64_t fullyFor = 0;  // How long it has been fully in.

    struct Step
    {
        std::optional<bool> switched; // The visibility it changed to: the sound to play.
        bool finished = false;        // It has slid out.
    };

    // `wantsShow(fullyFor)` is the toast's own say on whether it stays.
    template <typename WantsShow>
    Step Update(int64_t now, WantsShow&& wantsShow)
    {
        const bool was = show;
        if (!begun)
        {
            begun = true;
            start = now;
            show = true;
        }
        if (show && now - start <= SLIDE_MS) fullyAt = now;
        fullyFor = now - fullyAt;

        float progress = std::clamp(static_cast<float>(now - start) / static_cast<float>(SLIDE_MS), 0.0f, 1.0f);
        progress *= progress;
        portion = show ? progress : 1.0f - progress;

        const bool wanted = wantsShow(fullyFor);
        if (wanted != show)
        {
            // Turning around half way carries on from where it is.
            start = now - static_cast<int64_t>((1.0f - portion) * static_cast<float>(SLIDE_MS));
            show = wanted;
        }

        Step step;
        if (show != was) step.switched = show;
        step.finished = !show && now - start > SLIDE_MS;
        return step;
    }

private:
    bool begun = false;
    bool show = false;
    int64_t start = 0;
    int64_t fullyAt = 0;
};

// How long a toast stays: its display time since it was last changed, or until it is hidden.
struct ToastTimer {
    static constexpr int64_t DISPLAY_MS = 5000;

    int64_t displayMs = DISPLAY_MS;
    bool hidden = false;

    void Restart() { changed = true; }
    bool WantsShow(int64_t fullyFor)
    {
        if (changed)
        {
            changed = false;
            lastChanged = fullyFor;
        }
        return !hidden && fullyFor - lastChanged < displayMs;
    }

private:
    bool changed = false;
    int64_t lastChanged = 0;
};

// Vanilla's toast geometry, in GUI pixels, and the fades of a long advancement title.
namespace ToastRules {

constexpr int SLOT_COUNT = 5;
constexpr int SLOT_HEIGHT = 32;
constexpr int WIDTH = 160;
constexpr int TITLE_WRAP = 125;        // An advancement's title.
constexpr int SYSTEM_WRAP = 200;       // A system toast's title and message.
constexpr int SYSTEM_LINE = 12;
constexpr int SYSTEM_MARGIN = 10;
constexpr int64_t LABEL_MS = 1500;     // How long the label shows before a wrapped title replaces it.
constexpr int64_t FADE_MS = 300;

inline float LabelAlpha(int64_t fullyFor)
{
    if (fullyFor >= LABEL_MS) return 0.0f;
    return std::min(static_cast<float>(LABEL_MS - fullyFor) / static_cast<float>(FADE_MS), 1.0f);
}

inline float TitleAlpha(int64_t fullyFor)
{
    if (fullyFor < LABEL_MS) return 0.0f;
    return std::min(static_cast<float>(fullyFor - LABEL_MS) / static_cast<float>(FADE_MS), 1.0f) * 252.0f / 255.0f;
}

// Which of a recipe toast's `count` recipes shows: each gets an equal share of the display time.
inline size_t DisplayedRecipe(int64_t fullyFor, size_t count, double multiplier = 1.0)
{
    if (count == 0) return 0;
    const double each = std::max(static_cast<double>(ToastTimer::DISPLAY_MS) * multiplier / static_cast<double>(count), 1.0);
    return static_cast<size_t>(static_cast<double>(fullyFor) / each) % count;
}

inline int SystemHeight(int titleRows, int messageRows)
{
    return 2 * SYSTEM_MARGIN + (titleRows - 1) * SYSTEM_LINE + std::max(messageRows, 1) * SYSTEM_LINE;
}

inline int SystemWidth(float widestLine)
{
    return std::max(WIDTH, static_cast<int>(std::ceil(widestLine))) + 30;
}

inline int SlotsFor(int height)
{
    return std::max(1, (height + SLOT_HEIGHT - 1) / SLOT_HEIGHT);
}

// The first of `count` free slots in a row, or -1. `used` has a bit per slot.
inline int FreeSlot(uint32_t used, int count)
{
    for (int first = 0; first + count <= SLOT_COUNT; first++)
    {
        const uint32_t wanted = ((1u << count) - 1u) << first;
        if ((used & wanted) == 0) return first;
    }
    return -1;
}

} // namespace ToastRules

} // namespace Volcano::GUI

#endif
