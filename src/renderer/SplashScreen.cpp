#include "SplashScreen.hpp"
#include "VulkanInit.hpp"
#include "engine/RenderEngine.hpp"
#include "gui/ControlRenderer.hpp"
#include "gui/PincelRasterizer.hpp"
#include "../Helpers.hpp"
#include "../Logger.hpp"
#include <GLFW/glfw3.h>
#include <Pincel/Pincel.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <memory>
#include <optional>
#include <stdexcept>

namespace Volcano::SplashScreen {

namespace {

constexpr const char* LAYOUT_PATH = "layouts/SplashScreen.xml";
constexpr const char* DEFAULT_STATE_TEXT = "Loading...";

// The window height one UI scale step takes, so the layout (written in UI units) grows with the window.
constexpr uint32_t HEIGHT_PER_SCALE = 540;

// Redraw at most this often; the event queue is pumped on every call anyway.
constexpr std::chrono::milliseconds MIN_REDRAW_INTERVAL{ 16 };

// Everything the splash keeps alive between Show() and Hide().
struct SplashState
{
    bool active = false;
    std::unique_ptr<Pincel::Canvas> canvas;
    std::unique_ptr<GUI::PincelRasterizer> rasterizer;

    // The layout's elements, by their ids in layouts/SplashScreen.xml.
    std::optional<Pincel::Element> loadingState;
    std::optional<Pincel::Element> loadingBar;

    VkSemaphore acquireSemaphore = VK_NULL_HANDLE;
    VkSemaphore renderFinishedSemaphore = VK_NULL_HANDLE;
    float progress = 0.0f;
    std::string status;
    std::chrono::steady_clock::time_point lastDraw{};
};

SplashState splash;

// Puts the progress and the state text into the layout.
void UpdateLayout(float progress)
{
    splash.progress = progress;
    if (splash.loadingBar)
    {
        int percent = static_cast<int>(std::clamp(progress, 0.0f, 1.0f) * 100.0f + 0.5f);
        splash.loadingBar->Set("width", std::to_string(percent) + "%");
    }
    if (splash.loadingState) splash.loadingState->SetText(splash.status.empty() ? DEFAULT_STATE_TEXT : splash.status);
}

// Draws the layout into the next swapchain image and presents it. A frame that can't be acquired
// (resize, minimize) is just skipped; the next call tries again.
void DrawFrame()
{
    VkDevice dev = GetDevice();
    if (swapchainExtent.width == 0 || swapchainExtent.height == 0) return;

    uint32_t imageIndex = 0;
    VkResult acquired = vkAcquireNextImageKHR(dev, GetSwapchain(), UINT64_MAX, splash.acquireSemaphore, VK_NULL_HANDLE, &imageIndex);
    if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR)
    {
        static bool logged = false;
        if (!logged) Log::Error("[SPLASH] Couldn't acquire a swapchain image (VkResult " + std::to_string(static_cast<int>(acquired)) + "); frames are skipped.");
        logged = true;
        return;
    }

    splash.canvas->SetSize(swapchainExtent.width, swapchainExtent.height);
    splash.canvas->SetScale(static_cast<float>(std::max(1u, swapchainExtent.height / HEIGHT_PER_SCALE)));
    splash.canvas->SetInput(Pincel::MouseInput{}, Pincel::KeyboardInput{});
    splash.rasterizer->Upload(splash.canvas->BuildDrawData());

    VkCommandBuffer cmd = BeginOneShotCommands();

    VkRenderPassBeginInfo renderPassInfo{};
    renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    renderPassInfo.renderPass = renderPass;
    renderPassInfo.framebuffer = framebuffers[imageIndex];
    renderPassInfo.renderArea.extent = swapchainExtent;

    std::array<VkClearValue, 2> clearValues{};
    clearValues[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    clearValues[1].depthStencil = {1.0f, 0};
    renderPassInfo.clearValueCount = static_cast<uint32_t>(clearValues.size());
    renderPassInfo.pClearValues = clearValues.data();

    vkCmdBeginRenderPass(cmd, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);
    Engine::FrameContext frame;
    frame.commandBuffer = cmd;
    frame.extent = { swapchainExtent.width, swapchainExtent.height };
    splash.rasterizer->Record(frame);
    vkCmdEndRenderPass(cmd);
    vkEndCommandBuffer(cmd);

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = &splash.acquireSemaphore;
    submitInfo.pWaitDstStageMask = &waitStage;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &cmd;
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = &splash.renderFinishedSemaphore;
    vkQueueSubmit(graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);

    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = &splash.renderFinishedSemaphore;
    VkSwapchainKHR swapchains[] = { GetSwapchain() };
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = swapchains;
    presentInfo.pImageIndices = &imageIndex;
    VkResult presented = vkQueuePresentKHR(presentQueue, &presentInfo);
    static bool presentLogged = false;
    if (presented != VK_SUCCESS && presented != VK_SUBOPTIMAL_KHR && !presentLogged)
    {
        presentLogged = true;
        Log::Error("[SPLASH] Presenting failed (VkResult " + std::to_string(static_cast<int>(presented)) + ").");
    }

    // The semaphores are reused next frame, so wait for the GPU to finish.
    vkQueueWaitIdle(graphicsQueue);
    vkFreeCommandBuffers(dev, commandPool, 1, &cmd);

    splash.lastDraw = std::chrono::steady_clock::now();
}

} // namespace

void Show(Engine::RenderEngine& engine)
{
    // Let the window actually realize itself before drawing into it.
    glfwPollEvents();

    try
    {
        // Pincel and its canvas come up first, before anything slow is loaded.
        Pincel::Init();
        splash.rasterizer = GUI::CreatePincelRasterizer(engine);
        if (!splash.rasterizer || !splash.rasterizer->Create(engine))
        {
            splash.rasterizer.reset();
            throw std::runtime_error("Pincel's renderer didn't start");
        }

        splash.canvas = std::make_unique<Pincel::Canvas>();
        splash.canvas->SetBackground(Pincel::Color{ 0, 0, 0, 0.0f });
        splash.canvas->Root().SetFontFamily(GUI::ControlRenderer::UiFont());
        if (!splash.canvas->LoadFrom(LAYOUT_PATH))
        {
            throw std::runtime_error(std::string("couldn't load ") + LAYOUT_PATH + ": " + std::string(Pincel::LastError()));
        }
        splash.canvas->Root().SetFontFamily(GUI::ControlRenderer::UiFont());
        splash.loadingState = splash.canvas->Find("loadingState");
        splash.loadingBar = splash.canvas->Find("loadingBar");

        VkSemaphoreCreateInfo semaphoreInfo{};
        semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (vkCreateSemaphore(GetDevice(), &semaphoreInfo, nullptr, &splash.acquireSemaphore) != VK_SUCCESS
            || vkCreateSemaphore(GetDevice(), &semaphoreInfo, nullptr, &splash.renderFinishedSemaphore) != VK_SUCCESS)
        {
            throw std::runtime_error("failed to create the semaphores");
        }

        splash.active = true;
        UpdateLayout(0.0f);
        DrawFrame();
        Log::Info("Splash screen shown.");
    }
    catch (const std::exception& e)
    {
        Log::Error(std::string("[ERROR] SplashScreen::Show failed, continuing without it: ") + e.what());
        Hide();
    }
}

void SetProgress(float progress)
{
    // Always pump, even with no splash: keeps the window responsive (no
    // "Not Responding") through the blocking init steps.
    glfwPollEvents();

    if (!splash.active) return;

    // The per-asset callers can fire thousands of times; only redraw at
    // ~60 Hz, but never skip the final 100%.
    bool finished = progress >= 1.0f;
    if (!finished && std::chrono::steady_clock::now() - splash.lastDraw < MIN_REDRAW_INTERVAL) return;

    UpdateLayout(progress);
    DrawFrame();
}

void SetStatus(const std::string& status)
{
    static std::string current;
    static std::chrono::steady_clock::time_point lastChange{};
    if (status == current) return;

    // Downloads report many times a second; the clearing call always goes through.
    auto now = std::chrono::steady_clock::now();
    if (!status.empty() && now - lastChange < std::chrono::milliseconds(100)) return;
    lastChange = now;
    current = status;

    if (splash.active)
    {
        splash.status = status; // Drawn with the next progress update.
        return;
    }
    // No splash (another backend, or its layout is missing): the window title is all there is.
    if (window != nullptr) glfwSetWindowTitle(window, status.empty() ? APP_NAME : (std::string(APP_NAME) + " - " + status).c_str());
}

void Hide()
{
    VkDevice dev = GetDevice();
    if (splash.rasterizer || splash.acquireSemaphore != VK_NULL_HANDLE) vkDeviceWaitIdle(dev);

    if (splash.rasterizer) splash.rasterizer->Destroy();
    if (splash.renderFinishedSemaphore != VK_NULL_HANDLE) vkDestroySemaphore(dev, splash.renderFinishedSemaphore, nullptr);
    if (splash.acquireSemaphore != VK_NULL_HANDLE) vkDestroySemaphore(dev, splash.acquireSemaphore, nullptr);

    splash.loadingState.reset();
    splash.loadingBar.reset();
    splash.canvas.reset();
    splash = SplashState{};
}

} // namespace Volcano::SplashScreen
