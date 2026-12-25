// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-pvp-hud/src/pvp_hud.rs and
// crates/horizon-client-render/src/pvp.rs (their tests).
// SPDX-License-Identifier: LGPL-3.0-or-later

// Standalone checks for the PvP widgets' counters, the HUD editor's snapping and the crosshair's shapes.
// Build: clang++ -std=c++20 -Isrc/renderer/gui/hud tests/PvpHudTests.cpp -o PvpHudTests && ./PvpHudTests
#include <cstdio>
#include <string>
#include <vector>
#include "CrosshairShape.hpp"
#include "PvpStats.hpp"

using namespace Volcano::GUI;

static int failures = 0;
#define CHECK(condition)                                                                \
    do {                                                                                \
        if (!(condition)) {                                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                  \
            failures++;                                                                 \
        }                                                                               \
    } while (0)

using Picture = std::vector<std::string>;

// The mask as rows of # and . around its center.
static Picture Draw(const CrosshairMask& mask, int radius)
{
    Picture rows;
    for (int y = -radius; y <= radius; y++)
    {
        std::string row;
        for (int x = -radius; x <= radius; x++) row += mask.Get(x, y) ? '#' : '.';
        rows.push_back(row);
    }
    return rows;
}

static CrosshairShape Shape(CrosshairShape::Kind kind, int size, int gap = 0, int thickness = 1)
{
    CrosshairShape shape;
    shape.kind = kind;
    shape.size = size;
    shape.gap = gap;
    shape.thickness = thickness;
    return shape;
}

static bool Is(PvpStats::Snapped snapped, float start, std::optional<float> line)
{
    return snapped.start == start && snapped.line == line;
}

int main()
{
    using Kind = CrosshairShape::Kind;

    {   // Combos count confirmed hits until this player is hurt.
        PvpStats::Combo c;
        c.Attacked(7, 0.0);
        c.Hurt(7, std::nullopt, 0.1);
        c.Attacked(7, 0.6);
        c.Hurt(7, std::nullopt, 0.7);
        CHECK(c.Count(0.8) == 2);
        // Another entity, or a report too late after the swing.
        c.Attacked(7, 1.0);
        c.Hurt(9, std::nullopt, 1.1);
        c.Hurt(7, std::nullopt, 2.5);
        CHECK(c.Count(2.5) == 2);
        // One report per swing.
        c.Attacked(7, 3.0);
        c.Hurt(7, std::nullopt, 3.1);
        c.Hurt(7, std::nullopt, 3.2);
        CHECK(c.Count(3.2) == 3);
        c.Broken();
        CHECK(c.Count(3.3) == 0);
        c.Attacked(7, 4.0);
        c.Hurt(7, std::nullopt, 4.1);
        CHECK(c.Count(7.0) == 1);
        CHECK(c.Count(7.2) == 0);
        // A report that names who hit decides alone.
        c.Hurt(7, true, 8.0);
        c.Attacked(7, 8.5);
        c.Hurt(7, false, 8.6);
        CHECK(c.Count(8.7) == 1);
    }
    {   // Clicks count the presses of the last second.
        PvpStats::Clicks c;
        for (double t : { 0.0, 0.1, 0.5, 0.9 }) c.Press(t);
        CHECK(c.PerSecond(0.95) == 4);
        CHECK(c.PerSecond(1.0) == 3);
        CHECK(c.PerSecond(1.6) == 1);
        CHECK(c.PerSecond(5.0) == 0);
        for (int i = 0; i < 200; i++) c.Press(10.0 + i * 0.001);
        CHECK(c.PerSecond(10.2) == 64);
    }
    {   // Horizontal blocks per second between samples.
        PvpStats::Speed s;
        CHECK(s.Sample(0.0, 0.0, 0.0) == 0);
        CHECK(s.Sample(0.5, 0.0, 0.1) == 0);
        CHECK(s.Sample(1.403, 0.0, 0.25) == 56);
        CHECK(s.Sample(1.403 + 3.0, 4.0, 1.25) == 50);
        CHECK(s.Sample(1000.0, 4.0, 1.5) == 0); // A teleport.
        CHECK(PvpStats::Tenths(56) == "5.6");
    }
    {   // The last hit stays for three seconds.
        PvpStats::Reach r;
        CHECK(!r.Hundredths(0.0));
        r.Hit(2.954, 1.0);
        CHECK(r.Hundredths(1.5) == 295u);
        CHECK(PvpStats::Hundredths(295) == "2.95");
        CHECK(PvpStats::Hundredths(300) == "3.00");
        CHECK(!r.Hundredths(4.1));
    }
    {   // Clock and facing.
        CHECK(PvpStats::ClockText(14, 5) == "14:05");
        CHECK(PvpStats::ClockText(0, 0) == "00:00");
        const double yaws[] = { 0.0, 44.9, 45.0, 90.0, 180.0, -90.0, 270.0, -180.0, 720.0 };
        const char* names[] = { "South", "South", "West", "West", "North", "East", "East", "North", "South" };
        for (size_t i = 0; i < std::size(yaws); i++) CHECK(std::string(PvpStats::Facing(yaws[i])) == names[i]);
    }
    {   // Fractions keep a box on screen at any size.
        CHECK(PvpStats::FromFraction(PvpStats::ToFraction(100.0f, 80.0f, 480.0f), 80.0f, 480.0f) == 100.0f);
        CHECK(PvpStats::FromFraction(PvpStats::ToFraction(50.0f, 20.0f, 270.0f), 20.0f, 270.0f) == 50.0f);
        CHECK(PvpStats::ToFraction(400.0f, 80.0f, 480.0f) == 1.0f);
        CHECK(PvpStats::FromFraction(1.0f, 80.0f, 960.0f) == 880.0f);
        CHECK(PvpStats::ToFraction(-30.0f, 80.0f, 480.0f) == 0.0f);
        CHECK(PvpStats::ToFraction(900.0f, 20.0f, 270.0f) == 1.0f);
    }
    {   // Snapping to the screen and to another box at 100..160.
        const std::vector<PvpStats::Span> none, other{ { 100.0f, 60.0f } };
        CHECK(Is(PvpStats::Snap(4.5f, 50.0f, 480.0f, none), 2.0f, 0.0f));
        CHECK(Is(PvpStats::Snap(213.0f, 50.0f, 480.0f, none), 215.0f, 240.0f));
        CHECK(Is(PvpStats::Snap(163.0f, 50.0f, 480.0f, other), 160.0f, 160.0f));
        CHECK(Is(PvpStats::Snap(98.0f, 50.0f, 480.0f, other), 100.0f, 100.0f));
        CHECK(Is(PvpStats::Snap(300.0f, 50.0f, 480.0f, other), 300.0f, std::nullopt));
        CHECK(Is(PvpStats::Snap(470.0f, 50.0f, 480.0f, none), 430.0f, std::nullopt));
    }
    {   // The default crosshair covers vanilla's 15x15 sprite.
        CrosshairMask mask = CrosshairShape{}.Mask();
        for (int y = -7; y <= 7; y++)
            for (int x = -7; x <= 7; x++) CHECK(mask.Get(x, y) == (x == 0 || y == 0));
        CHECK(!mask.Get(8, 0) && !mask.Get(0, -8));
        CHECK(mask.Runs().size() == 15);
    }
    {   // Gap, thickness, shape and dot.
        CrosshairShape gapped = Shape(Kind::Cross, 2, 1);
        CHECK(Draw(gapped.Mask(), 3)
            == Picture({ "...#...", "...#...", ".......", "##...##", ".......", "...#...", "...#..." }));
        gapped.dot = true;
        CHECK(gapped.Mask().Get(0, 0));
        CHECK(Draw(Shape(Kind::T, 1, 0, 3).Mask(), 2) == Picture({ ".....", "#####", "#####", "#####", ".###." }));
        CHECK(Draw(Shape(Kind::X, 2).Mask(), 2) == Picture({ "#...#", ".#.#.", "..#..", ".#.#.", "#...#" }));
        CHECK(Draw(Shape(Kind::Square, 2).Mask(), 2) == Picture({ "#####", "#...#", "#...#", "#...#", "#####" }));
        CrosshairMask ring = Shape(Kind::Circle, 3).Mask();
        CHECK(Draw(ring, 3)[3] == "#.....#");
        CHECK(Draw(ring, 3)[0] == "..###..");
        CHECK(!ring.Get(0, 0));
        CHECK(Draw(Shape(Kind::Dot, 7, 0, 2).Mask(), 1) == Picture({ "...", ".##", ".##" }));
    }
    {   // The outline rings the shape without covering it.
        CHECK(Draw(Shape(Kind::Dot, 7).Mask().Rim(), 2) == Picture({ ".....", ".###.", ".#.#.", ".###.", "....." }));
    }

    if (failures == 0) std::printf("All PvP HUD checks passed\n");
    return failures == 0 ? 0 : 1;
}
