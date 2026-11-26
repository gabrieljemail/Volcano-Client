#pragma once
#ifndef VOLCANO_DISPLAY_SCALE_H
#define VOLCANO_DISPLAY_SCALE_H

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <GLFW/glfw3.h>

// How dense the display is: 1 on a plain one, 2 on a Retina one, 1.5 at Windows' 150%. The windowed size and the GUI
// scale follow it, so the client looks the same size on every screen instead of filling it.
namespace Volcano::DisplayScale {

// The base windowed size: 480p.
constexpr uint32_t BASE_WIDTH = 854;
constexpr uint32_t BASE_HEIGHT = 480;

// The primary monitor's content scale (its DPI over 96, or the backing scale on a Mac). Main thread only.
inline float PrimaryMonitor()
{
    // The settings are read before the window code starts GLFW, and starting it twice does no harm.
    if (!glfwInit()) return 1.0f;
    GLFWmonitor* monitor = glfwGetPrimaryMonitor();
    if (monitor == nullptr) return 1.0f;
    float x = 1.0f, y = 1.0f;
    glfwGetMonitorContentScale(monitor, &x, &y);
    return std::max(1.0f, std::max(x, y));
}

// What the window's own content scale is now, for the GUI. Set by the main thread whenever the window is created
// or moves to another monitor, and read by the render thread, which can't ask GLFW itself.
inline std::atomic<float> windowScale{ 1.0f };

inline void UpdateFromWindow(GLFWwindow* window)
{
    if (window == nullptr) return;
    float x = 1.0f, y = 1.0f;
    glfwGetWindowContentScale(window, &x, &y);
    windowScale.store(std::max(1.0f, std::max(x, y)));
}

// The default windowed size, 480p times the DPI. A Mac's window is measured in points, which the OS already makes
// bigger on a Retina screen, so there it stays 480p.
inline uint32_t DefaultWidth()
{
#ifdef __APPLE__
    return BASE_WIDTH;
#else
    return static_cast<uint32_t>(std::lround(static_cast<float>(BASE_WIDTH) * PrimaryMonitor()));
#endif
}

inline uint32_t DefaultHeight()
{
#ifdef __APPLE__
    return BASE_HEIGHT;
#else
    return static_cast<uint32_t>(std::lround(static_cast<float>(BASE_HEIGHT) * PrimaryMonitor()));
#endif
}

} // namespace Volcano::DisplayScale

#endif
