#pragma once
#ifndef VOLCANO_GUI_GUI_SCALE_H
#define VOLCANO_GUI_GUI_SCALE_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>
#include <GLFW/glfw3.h>
#include "../../Config.hpp"

namespace Volcano::GUI {

// Graphics.GUIScale, the size of menus and the HUD. 0 is Auto: the display's own scale (125% on a display set to
// 125%), so the UI is the same physical size on every display. Anything else is a percentage (125 = 1.25x). Older
// settings files hold a whole multiplier (1 to 4), which still means that many times.
struct GUIScale
{
    // What the setting offers, in order; 0 is Auto.
    static constexpr std::array<uint32_t, 9> PRESETS{ 0, 100, 125, 150, 175, 200, 250, 300, 400 };

    static std::vector<std::string> Labels()
    {
        std::vector<std::string> labels;
        for (uint32_t percent : PRESETS) labels.push_back(percent == 0 ? "Auto" : std::to_string(percent) + "%");
        return labels;
    }

    // A stored value as a percentage; 0 for Auto.
    static uint32_t Percent(uint32_t stored) { return stored <= 10 ? stored * 100 : stored; }

    // The preset closest to a stored value.
    static size_t IndexOf(uint32_t stored)
    {
        uint32_t percent = Percent(stored);
        size_t best = 0;
        for (size_t i = 0; i < PRESETS.size(); i++)
        {
            auto distance = [percent](uint32_t preset) { return preset > percent ? preset - percent : percent - preset; };
            if (distance(PRESETS[i]) < distance(PRESETS[best])) best = i;
        }
        return best;
    }

    static size_t Index(Config* config)
    {
        return IndexOf(std::get<uint32_t>(config->Get("Graphics.GUIScale", uint32_t{0})));
    }

    static void SetIndex(Config* config, size_t index)
    {
        config->Set("Graphics.GUIScale", PRESETS[std::min(index, PRESETS.size() - 1)]);
    }

    // Window pixels (Pincel's pixels, or ImGui's DisplaySize) per UI unit for `window`. Auto uses the display's scale
    // over the window's own pixel density (macOS already counts points), kept to quarters and to a layout of at
    // least 640x360 units.
    static float Resolve(Config* config, GLFWwindow* window)
    {
        uint32_t percent = Percent(std::get<uint32_t>(config->Get("Graphics.GUIScale", uint32_t{0})));
        if (percent != 0) return std::max(1.0f, static_cast<float>(percent) / 100.0f);
        if (window == nullptr) return 1.0f;

        int windowWidth = 0, windowHeight = 0, framebufferWidth = 0, framebufferHeight = 0;
        glfwGetWindowSize(window, &windowWidth, &windowHeight);
        glfwGetFramebufferSize(window, &framebufferWidth, &framebufferHeight);
        if (windowWidth <= 0 || windowHeight <= 0) return 1.0f;

        float contentX = 1.0f, contentY = 1.0f;
        glfwGetWindowContentScale(window, &contentX, &contentY);
        float density = static_cast<float>(framebufferWidth) / static_cast<float>(windowWidth);
        float scale = std::round(contentX / std::max(density, 0.01f) * 4.0f) / 4.0f;
        float fits = std::min(static_cast<float>(windowWidth) / 640.0f, static_cast<float>(windowHeight) / 360.0f);
        return std::max(1.0f, std::min(scale, fits));
    }
};

} // namespace Volcano::GUI

#endif
