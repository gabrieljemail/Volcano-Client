#include <algorithm>
#include <cmath>
#include <map>
#include <vector>
#include <GLFW/glfw3.h>
#include <stb_image.h>
#include <stb_image_resize2.h>
#include "OS.hpp"
#include "../Logger.hpp"

namespace Volcano::Platform {

namespace
{
// The arrow's drawn part fills about this much of a system cursor's square (the stock arrow is ~12x21 in 32x32).
constexpr float ArrowHeightFraction = 0.66f;

// One cursor per window; GLFW destroys it with the window if we never get to.
GLFWcursor* customCursor = nullptr;
}

bool OS::SetWindowCursor(GLFWwindow* window, const std::string& path, int hotspotX, int hotspotY)
{
    if (window == nullptr) return false;

    int width = 0, height = 0, channels = 0;
    stbi_uc* source = stbi_load(path.c_str(), &width, &height, &channels, STBI_rgb_alpha);
    if (source == nullptr || width <= 0 || height <= 0)
    {
        Log::Warn("Cursor image '" + path + "' failed to load; using the system cursor");
        if (source != nullptr) stbi_image_free(source);
        return false;
    }

    // Scale by height to the user's cursor size, keeping aspect, on a square transparent canvas so the cursor
    // matches what their OS would draw.
    int canvas = GetSystemCursorSize(window);
    int scaledHeight = std::max(1, static_cast<int>(std::lround(canvas * ArrowHeightFraction)));
    int scaledWidth = std::max(1, static_cast<int>(std::lround(static_cast<double>(width) * scaledHeight / height)));
    scaledWidth = std::min(scaledWidth, canvas);

    std::vector<unsigned char> scaled(static_cast<size_t>(scaledWidth) * scaledHeight * 4);
    unsigned char* resized = stbir_resize_uint8_srgb(source, width, height, 0, scaled.data(), scaledWidth, scaledHeight, 0, STBIR_RGBA);
    stbi_image_free(source);
    if (resized == nullptr)
    {
        Log::Warn("Cursor image '" + path + "' failed to scale; using the system cursor");
        return false;
    }

    std::vector<unsigned char> pixels(static_cast<size_t>(canvas) * canvas * 4, 0);
    for (int row = 0; row < scaledHeight; ++row)
    {
        std::copy_n(scaled.data() + static_cast<size_t>(row) * scaledWidth * 4, static_cast<size_t>(scaledWidth) * 4,
            pixels.data() + static_cast<size_t>(row) * canvas * 4);
    }

    GLFWimage image{ canvas, canvas, pixels.data() };
    int hotX = std::clamp(static_cast<int>(std::lround(static_cast<double>(hotspotX) * scaledWidth / width)), 0, canvas - 1);
    int hotY = std::clamp(static_cast<int>(std::lround(static_cast<double>(hotspotY) * scaledHeight / height)), 0, canvas - 1);
    GLFWcursor* cursor = glfwCreateCursor(&image, hotX, hotY);
    if (cursor == nullptr)
    {
        Log::Warn("The OS refused the custom cursor; using the system cursor");
        return false;
    }

    glfwSetCursor(window, cursor);
    if (customCursor != nullptr) glfwDestroyCursor(customCursor);
    customCursor = cursor;
    return true;
}

void OS::SetStandardCursor(GLFWwindow* window, int glfwShape)
{
    if (window == nullptr) return;
    if (glfwShape == 0)
    {
        glfwSetCursor(window, customCursor); // The system arrow if there is no custom one.
        return;
    }

    static std::map<int, GLFWcursor*> standardCursors;
    GLFWcursor*& cursor = standardCursors[glfwShape];
    if (cursor == nullptr) cursor = glfwCreateStandardCursor(glfwShape);
    glfwSetCursor(window, cursor != nullptr ? cursor : customCursor);
}

} // namespace Volcano::Platform
