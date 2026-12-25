// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/pvp.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_GUI_HUD_CROSSHAIR_SHAPE_H
#define VOLCANO_GUI_HUD_CROSSHAIR_SHAPE_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace Volcano::GUI {

// The crosshair's pixels, on a 64x64 grid around the middle pixel of vanilla's 15x15 sprite.
// Checked by tests/PvpHudTests.cpp.
class CrosshairMask {
public:
    static constexpr int SIZE = 64;
    static constexpr int CENTER = 32;

    struct Run { int x0, y, x1; }; // Set pixels of a row, from the center; `x1` is past the last.

    void Set(int x, int y)
    {
        x += CENTER;
        y += CENTER;
        if (x >= 0 && x < SIZE && y >= 0 && y < SIZE) rows[static_cast<size_t>(y)] |= uint64_t{1} << x;
    }
    bool Get(int x, int y) const
    {
        x += CENTER;
        y += CENTER;
        return x >= 0 && x < SIZE && y >= 0 && y < SIZE && (rows[static_cast<size_t>(y)] >> x & 1) != 0;
    }
    // Both corners are included.
    void Fill(int x0, int y0, int x1, int y1)
    {
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) Set(x, y);
    }

    // The pixels around these ones that aren't among them.
    CrosshairMask Rim() const
    {
        CrosshairMask rim;
        for (int y = 0; y < SIZE; y++)
        {
            uint64_t row = rows[static_cast<size_t>(y)];
            uint64_t spread = row | row << 1 | row >> 1;
            for (int beside = std::max(0, y - 1); beside <= std::min(SIZE - 1, y + 1); beside++)
            {
                rim.rows[static_cast<size_t>(beside)] |= spread;
            }
        }
        for (size_t y = 0; y < rows.size(); y++) rim.rows[y] &= ~rows[y];
        return rim;
    }

    std::vector<Run> Runs() const
    {
        std::vector<Run> runs;
        for (int y = -CENTER; y < SIZE - CENTER; y++)
        {
            for (int x = -CENTER; x < SIZE - CENTER; x++)
            {
                if (!Get(x, y)) continue;
                int start = x;
                while (Get(x, y)) x++;
                runs.push_back({ start, y, x });
            }
        }
        return runs;
    }

private:
    std::array<uint64_t, SIZE> rows{};
};

// The crosshair's geometry, in GUI pixels. The defaults cover vanilla's sprite.
struct CrosshairShape
{
    enum class Kind : uint8_t { Cross, T, X, Circle, Square, Dot };

    static constexpr int MIN_SIZE = 1, MAX_SIZE = 12;
    static constexpr int MAX_GAP = 8;
    static constexpr int MIN_THICKNESS = 1, MAX_THICKNESS = 4;

    Kind kind = Kind::Cross;
    int size = 7;      // An arm's length, or the circle's and square's radius past the gap.
    int gap = 0;
    int thickness = 1;
    bool dot = false;  // A dot in the middle.

    bool operator==(const CrosshairShape&) const = default;

    CrosshairMask Mask() const
    {
        CrosshairMask mask;
        const int thick = std::clamp(thickness, MIN_THICKNESS, MAX_THICKNESS);
        const int length = std::clamp(size, MIN_SIZE, MAX_SIZE);
        const int space = std::clamp(gap, 0, MAX_GAP);
        // The band around the middle pixel; an even one's extra pixel goes right and down.
        const int low = -(thick - 1) / 2;
        const int high = low + thick - 1;

        switch (kind)
        {
        case Kind::Cross:
        case Kind::T:
            mask.Fill(high + 1 + space, low, high + space + length, high);
            mask.Fill(low - space - length, low, low - 1 - space, high);
            mask.Fill(low, high + 1 + space, high, high + space + length);
            if (kind == Kind::Cross) mask.Fill(low, low - space - length, high, low - 1 - space);
            if (space == 0) mask.Fill(low, low, high, high);
            break;
        case Kind::X:
            for (int d = space + 1; d <= space + length; d++)
            {
                for (int x : { -d, d })
                    for (int y : { -d, d }) mask.Fill(x + low, y + low, x + high, y + high);
            }
            if (space == 0) mask.Fill(low, low, high, high);
            break;
        case Kind::Circle:
        case Kind::Square:
        {
            const int outer = space + length;
            const int inner = outer - thick;
            for (int y = -outer; y <= outer; y++)
                for (int x = -outer; x <= outer; x++)
                    if (Inside(x, y, outer) && !Inside(x, y, inner)) mask.Set(x, y);
            break;
        }
        case Kind::Dot:
            break;
        }
        if (dot || kind == Kind::Dot) mask.Fill(low, low, high, high);
        return mask;
    }

private:
    bool Inside(int x, int y, int radius) const
    {
        if (kind == Kind::Square) return std::max(std::abs(x), std::abs(y)) <= radius;
        return std::sqrt(static_cast<float>(x * x + y * y)) <= static_cast<float>(radius) + 0.5f;
    }
};

} // namespace Volcano::GUI

#endif
