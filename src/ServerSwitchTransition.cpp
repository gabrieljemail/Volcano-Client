#include "ServerSwitchTransition.hpp"

#include <algorithm>
#include <chrono>
#include <thread>
#include "Logger.hpp"
#include "renderer/engine/RenderEngine.hpp"

namespace Volcano {

namespace {

constexpr uint32_t BLUR_TARGET_WIDTH = 80;   // The snapshot is reduced to about this many pixels across, then stretched.
constexpr int BLUR_PASSES = 3;
constexpr float DARKEN = 0.7f;
constexpr auto CAPTURE_WAIT = std::chrono::milliseconds(500);

// Averages blocks of pixels down to a small image, then softens it with repeated 3x3 box blurs. Stretched back up
// with bilinear filtering it reads as a heavy blur, at a fraction of the cost of blurring the full frame.
void Blur(const std::vector<uint8_t>& rgba, uint32_t width, uint32_t height,
    std::vector<uint8_t>& out, uint32_t& outWidth, uint32_t& outHeight)
{
    const uint32_t block = std::max<uint32_t>(2, width / BLUR_TARGET_WIDTH);
    outWidth = std::max<uint32_t>(1, width / block);
    outHeight = std::max<uint32_t>(1, height / block);

    std::vector<float> small(static_cast<size_t>(outWidth) * outHeight * 3, 0.0f);
    for (uint32_t y = 0; y < outHeight; y++)
    {
        for (uint32_t x = 0; x < outWidth; x++)
        {
            float sum[3] = { 0.0f, 0.0f, 0.0f };
            uint32_t count = 0;
            for (uint32_t by = 0; by < block; by++)
            {
                for (uint32_t bx = 0; bx < block; bx++)
                {
                    uint32_t sx = x * block + bx, sy = y * block + by;
                    if (sx >= width || sy >= height) continue;
                    const uint8_t* pixel = &rgba[(static_cast<size_t>(sy) * width + sx) * 4];
                    sum[0] += pixel[0]; sum[1] += pixel[1]; sum[2] += pixel[2];
                    count++;
                }
            }
            float* target = &small[(static_cast<size_t>(y) * outWidth + x) * 3];
            for (int c = 0; c < 3; c++) target[c] = count > 0 ? sum[c] / static_cast<float>(count) : 0.0f;
        }
    }

    std::vector<float> scratch(small.size());
    for (int pass = 0; pass < BLUR_PASSES; pass++)
    {
        for (int direction = 0; direction < 2; direction++)
        {
            for (uint32_t y = 0; y < outHeight; y++)
            {
                for (uint32_t x = 0; x < outWidth; x++)
                {
                    for (int c = 0; c < 3; c++)
                    {
                        auto at = [&](int px, int py)
                        {
                            px = std::clamp(px, 0, static_cast<int>(outWidth) - 1);
                            py = std::clamp(py, 0, static_cast<int>(outHeight) - 1);
                            return small[(static_cast<size_t>(py) * outWidth + px) * 3 + c];
                        };
                        int ix = static_cast<int>(x), iy = static_cast<int>(y);
                        float value = direction == 0 ? (at(ix - 1, iy) + at(ix, iy) + at(ix + 1, iy)) / 3.0f
                                                     : (at(ix, iy - 1) + at(ix, iy) + at(ix, iy + 1)) / 3.0f;
                        scratch[(static_cast<size_t>(y) * outWidth + x) * 3 + c] = value;
                    }
                }
            }
            small.swap(scratch);
        }
    }

    out.resize(static_cast<size_t>(outWidth) * outHeight * 4);
    for (size_t i = 0; i < static_cast<size_t>(outWidth) * outHeight; i++)
    {
        for (int c = 0; c < 3; c++) out[i * 4 + c] = static_cast<uint8_t>(std::clamp(small[i * 3 + c] * DARKEN, 0.0f, 255.0f));
        out[i * 4 + 3] = 255;
    }
}

} // namespace

void ServerSwitchTransition::Begin()
{
    if (active.exchange(true)) return; // Already showing: keep the picture of the world we left.
    generation.fetch_add(1);
    worldReady.store(false);
    captured.store(false);
    {
        std::lock_guard<std::mutex> lock(blurredMutex);
        blurred.clear();
    }

    if (state->renderEngine == nullptr) return;
    state->renderEngine->RequestFrameCapture([this](std::vector<uint8_t> rgba, uint32_t width, uint32_t height)
    {
        Store(std::move(rgba), width, height);
    });

    // The render thread hands the frame over within a frame or two; don't hold the world back for long if it doesn't.
    auto deadline = std::chrono::steady_clock::now() + CAPTURE_WAIT;
    while (!captured.load() && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!captured.load()) Log::Warn("Server switch: no frame captured; the overlay will have no snapshot.");
}

void ServerSwitchTransition::Store(std::vector<uint8_t> rgba, uint32_t width, uint32_t height)
{
    std::vector<uint8_t> small;
    uint32_t smallWidth = 0, smallHeight = 0;
    if (!rgba.empty() && width > 0 && height > 0) Blur(rgba, width, height, small, smallWidth, smallHeight);
    {
        std::lock_guard<std::mutex> lock(blurredMutex);
        blurred = std::move(small);
        blurredWidth = smallWidth;
        blurredHeight = smallHeight;
    }
    captured.store(true);
}

void ServerSwitchTransition::NotifyWorldReady()
{
    if (active.load()) worldReady.store(true);
}

void ServerSwitchTransition::Cancel()
{
    active.store(false);
    worldReady.store(false);
}

void ServerSwitchTransition::Finish()
{
    active.store(false);
    worldReady.store(false);
}

bool ServerSwitchTransition::GetSnapshot(std::vector<uint8_t>& rgba, uint32_t& width, uint32_t& height) const
{
    std::lock_guard<std::mutex> lock(blurredMutex);
    if (blurred.empty()) return false;
    rgba = blurred;
    width = blurredWidth;
    height = blurredHeight;
    return true;
}

} // namespace Volcano
