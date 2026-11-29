#pragma once
#ifndef VOLCANO_WINDOW_DEFAULTS_H
#define VOLCANO_WINDOW_DEFAULTS_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <GLFW/glfw3.h>

namespace Volcano {

// The windowed size used when settings.json has none. 854x480 is for a display at 100%; on one set to 125% it is
// 25% larger, so the window is the same physical size everywhere. Call after glfwInit().
struct WindowDefaults
{
    static constexpr uint32_t WIDTH = 854;
    static constexpr uint32_t HEIGHT = 480;

    // Window sizes are in pixels on Windows and X11, so they follow the display's scale. macOS and Wayland count
    // points, which the system already scales.
    static float Scale()
    {
#ifdef __APPLE__
        return 1.0f;
#else
        if (glfwGetPlatform() == GLFW_PLATFORM_WAYLAND) return 1.0f;
        GLFWmonitor* monitor = glfwGetPrimaryMonitor();
        if (monitor == nullptr) return 1.0f;
        float x = 1.0f, y = 1.0f;
        glfwGetMonitorContentScale(monitor, &x, &y);
        return std::max(1.0f, x);
#endif
    }

    static uint32_t Width() { return static_cast<uint32_t>(std::lround(WIDTH * Scale())); }
    static uint32_t Height() { return static_cast<uint32_t>(std::lround(HEIGHT * Scale())); }
};

} // namespace Volcano

#endif
