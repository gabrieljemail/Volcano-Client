// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/pvp.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_GUI_HUD_PVP_STYLE_H
#define VOLCANO_GUI_HUD_PVP_STYLE_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>
#include "../../../Config.hpp"

namespace Volcano::GUI {

// The colors the PvP options offer. A setting stores an index into the list it offers.
class PvpColor {
public:
    struct Entry { const char* name; uint32_t rgb; };
    static constexpr std::array<Entry, 9> ALL{ {
        { "White", 0xFFFFFF }, { "Red", 0xFF0000 }, { "Orange", 0xFFA020 }, { "Yellow", 0xFFFF40 },
        { "Green", 0x40FF40 }, { "Cyan", 0x40FFFF }, { "Blue", 0x4080FF }, { "Magenta", 0xFF40FF },
        { "Black", 0x000000 },
    } };

    static const Entry& At(uint32_t index) { return ALL[std::min<size_t>(index, ALL.size() - 1)]; }

    // The names, after the ones in `first` (the crosshair's "Inverted").
    static std::vector<std::string> Names(std::vector<std::string> first = {})
    {
        for (const Entry& color : ALL) first.push_back(color.name);
        return first;
    }
};

// How every PvP widget looks: the Hud.Style.* settings.
struct PvpStyle
{
    static constexpr uint32_t DEFAULT_OPACITY = 47;

    bool background = true;
    uint32_t opacity = DEFAULT_OPACITY; // Percent.
    uint32_t textColor = 0;             // Into PvpColor::ALL.
    bool textShadow = true;

    static PvpStyle Read(Config& config)
    {
        PvpStyle style;
        style.background = std::get<bool>(config.Get("Hud.Style.Background", true));
        style.opacity = std::min(std::get<uint32_t>(config.Get("Hud.Style.Opacity", DEFAULT_OPACITY)), 100u);
        style.textColor = std::get<uint32_t>(config.Get("Hud.Style.TextColor", uint32_t{0}));
        style.textShadow = std::get<bool>(config.Get("Hud.Style.TextShadow", true));
        return style;
    }
};

} // namespace Volcano::GUI

#endif
