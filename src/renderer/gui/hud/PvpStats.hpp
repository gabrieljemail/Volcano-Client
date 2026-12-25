// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-pvp-hud/src/pvp_hud.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_GUI_HUD_PVP_STATS_H
#define VOLCANO_GUI_HUD_PVP_STATS_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace Volcano::GUI {

// What the PvP widgets count, and the editor's geometry. Pure: every time is
// passed in, in seconds. Checked by tests/PvpHudTests.cpp.
class PvpStats {
public:
    // Hits in a row. A hit counts when the server reports the entity hurt.
    class Combo {
    public:
        static constexpr double CONFIRM = 1.0; // How long after an attack a report still answers it.
        static constexpr double EXPIRE = 3.0;

        void Attacked(int32_t entity, double now) { target = std::make_pair(entity, now); }

        // `byMe`: whether the report names this player, when it names anyone.
        void Hurt(int32_t entity, std::optional<bool> byMe, double now)
        {
            bool answers = target && target->first == entity && now - target->second <= CONFIRM;
            if (!byMe.value_or(answers)) return;
            target.reset();
            count++;
            lastHit = now;
        }

        // This player was hurt.
        void Broken()
        {
            count = 0;
            target.reset();
        }

        uint32_t Count(double now)
        {
            if (now - lastHit > EXPIRE) count = 0;
            return count;
        }

    private:
        uint32_t count = 0;
        std::optional<std::pair<int32_t, double>> target;
        double lastHit = 0.0;
    };

    // The presses of the last second.
    class Clicks {
    public:
        static constexpr size_t KEEP = 64;

        void Press(double now)
        {
            if (times.size() == KEEP) times.pop_front();
            times.push_back(now);
        }

        uint32_t PerSecond(double now)
        {
            while (!times.empty() && now - times.front() >= 1.0) times.pop_front();
            return static_cast<uint32_t>(times.size());
        }

    private:
        std::deque<double> times;
    };

    // Horizontal speed in tenths of a block per second.
    class Speed {
    public:
        static constexpr double SAMPLE = 0.25;
        static constexpr double TELEPORT = 200.0; // Faster than this isn't movement.

        uint32_t Sample(double x, double z, double now)
        {
            if (!sampled)
            {
                Remember(x, z, now);
            }
            else if (now - lastTime >= SAMPLE)
            {
                double speed = std::hypot(x - lastX, z - lastZ) / (now - lastTime);
                shown = speed > TELEPORT ? 0u : static_cast<uint32_t>(std::lround(speed * 10.0));
                Remember(x, z, now);
            }
            return shown;
        }

    private:
        void Remember(double x, double z, double now)
        {
            lastX = x;
            lastZ = z;
            lastTime = now;
            sampled = true;
        }

        double lastX = 0.0, lastZ = 0.0, lastTime = 0.0;
        bool sampled = false;
        uint32_t shown = 0;
    };

    // How far away the last hit was, in hundredths of a block.
    class Reach {
    public:
        static constexpr double SHOWN = 3.0;

        void Hit(double distance, double now) { last = std::make_pair(distance, now); }

        std::optional<uint32_t> Hundredths(double now) const
        {
            if (!last || now - last->second > SHOWN) return std::nullopt;
            return static_cast<uint32_t>(std::lround(last->first * 100.0));
        }

    private:
        std::optional<std::pair<double, double>> last;
    };

    // ---- Texts ----

    static std::string Hundredths(uint32_t n) { return Format("%u.%02u", n / 100, n % 100); }
    static std::string Tenths(uint32_t n) { return Format("%u.%u", n / 10, n % 10); }
    static std::string ClockText(int hour, int minute) { return Format("%02d:%02d", hour, minute); }

    // The direction a Minecraft yaw faces: 0 is south, and it turns right.
    static const char* Facing(double yaw)
    {
        static constexpr const char* NAMES[] = { "South", "West", "North", "East" };
        return NAMES[static_cast<int64_t>(std::floor(yaw / 90.0 + 0.5)) & 3];
    }

    // ---- Editor geometry, one axis at a time ----

    static constexpr float SNAP = 4.0f;   // How near an edge must come to snap.
    static constexpr float MARGIN = 2.0f; // Left free at the screen's edges.

    struct Span { float start = 0.0f; float length = 0.0f; };
    struct Snapped { float start = 0.0f; std::optional<float> line; };

    // Snaps a box to the screen's edges and middle and to the other boxes' edges. `line` is what it snapped to.
    static Snapped Snap(float start, float length, float screen, const std::vector<Span>& others)
    {
        Snapped best;
        best.start = start;
        float nearest = SNAP;
        auto consider = [&](float candidate, float line)
        {
            float distance = std::fabs(candidate - start);
            if (distance > SNAP || (best.line && distance >= nearest)) return;
            nearest = distance;
            best.start = candidate;
            best.line = line;
        };

        consider(MARGIN, 0.0f);
        consider(screen - MARGIN - length, screen);
        consider((screen - length) / 2.0f, screen / 2.0f);
        for (const Span& other : others)
        {
            float end = other.start + other.length;
            consider(end, end);                         // Side by side.
            consider(other.start - length, other.start);
            consider(other.start, other.start);         // Lined up.
            consider(end - length, end);
        }
        best.start = std::clamp(best.start, 0.0f, std::max(0.0f, screen - length));
        return best;
    }

    // How far along the free room a box is: 0 against the left or top edge, 1 against the other.
    static float ToFraction(float start, float length, float screen)
    {
        float room = screen - length;
        return room > 0.0f ? std::clamp(start / room, 0.0f, 1.0f) : 0.0f;
    }
    static float FromFraction(float fraction, float length, float screen)
    {
        return std::round(fraction * std::max(0.0f, screen - length));
    }

private:
    template <typename... Args>
    static std::string Format(const char* format, Args... args)
    {
        char text[32];
        std::snprintf(text, sizeof(text), format, args...);
        return text;
    }
};

} // namespace Volcano::GUI

#endif
