#pragma once
#ifndef VOLCANO_ENGINE_RENDER_ENGINE_H
#define VOLCANO_ENGINE_RENDER_ENGINE_H

#include "FrameContext.hpp"
#include "RenderPass.hpp"
#include "SceneView.hpp"
#include "ShaderLibrary.hpp"
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>


namespace Volcano {
struct Application;
class TextureManager;
struct TextureArray;
} // namespace Volcano

namespace Volcano::Engine {

namespace Vulkan {
class VulkanRenderEngine;
}
namespace D3D11 {
class D3D11RenderEngine;
}

// The boundary between the rendering engine and the rest of the client.
// Everything outside src/renderer/engine/ (RenderThread's frame loop,
// VolcanoClient.cpp's startup/shutdown, mods) reaches the renderer through
// this interface
class RenderEngine {
public:
  explicit RenderEngine(Application *application) : state(application) {}
  virtual ~RenderEngine() = default;

  RenderEngine(const RenderEngine &) = delete;
  RenderEngine &operator=(const RenderEngine &) = delete;

  // ---- Lifecycle ----

  // Creates the window, device and swapchain, then registers and creates
  // the built-in passes. Needs state->config loaded (window size, VSync,
  // Graphics.ShaderPack, ...).
  virtual void Init() = 0;

  // Creates the render passes for backends that must wait until the base assets
  // are installed (their passes load Mojang textures). A no-op for backends
  // that create their passes in Init().
  virtual void InitPasses() {}

  // Points the world/non-cubic passes' texture binding at the loaded
  // block/item texture array. Call once TextureManager::LoadResourcePack()
  // has finished.
  virtual void AttachTextures(TextureManager &textures) = 0;

  // The textures last attached, or nullptr before that. Render thread.
  const TextureManager *GetTextures() const { return attachedTextures; }

  // Starts the ImGui backend against this engine's render pass
  virtual void AttachGUI(const TextureManager *textures) = 0;

  // Waits for the GPU, then tears down the GUI and every pass. Call once
  // the frame loop has exited, before stopping threads that still own
  // GPU buffers (MeshingThread) and before Shutdown().
  virtual void StopRendering() = 0;

  // Destroys the device, swapchain and window. Last call on the engine.
  virtual void Shutdown() = 0;

  virtual const char *GetBackendName() const = 0;

  // The Vulkan backend's public handle/factory API (VulkanRenderEngine.hpp),
  // or nullptr on any other backend. Passes and mods that need Vulkan
  // objects go through this instead of reaching for VulkanInit's globals.
  virtual Vulkan::VulkanRenderEngine *GetVulkan() { return nullptr; }

  // Same role for the DX11 backend (D3D11RenderEngine.hpp): raw
  // ID3D11Device/Context/swapchain access for passes and mods, nullptr
  // everywhere else.
  virtual D3D11::D3D11RenderEngine *GetD3D11() { return nullptr; }

  // ---- Frames ----

  // Handles any pending resize/shader reload, then waits for this frame
  // slot to free up and acquires an output image. False means skip this
  // frame (e.g. a stale or minimized swapchain)
  virtual bool BeginFrame() = 0;

  // Records every enabled pass for scene, submits, and presents.
  virtual void SubmitFrame(const SceneView &scene) = 0;

  // Current output size
  virtual RenderExtent GetExtent() const = 0;
  virtual uint32_t GetFramesInFlight() const = 0;

  // Blocks until the GPU has finished everything submitted so far.
  virtual void WaitIdle() = 0;

  // ---- Window ----

  // F11: cycles windowed <-> borderless fullscreen.
  virtual void ToggleWindowMode() = 0;

  // Re-applies Window.Mode/Width/Height/FullscreenMode.* if the config
  // changed since last call (cheap otherwise)
  virtual void ApplyWindowSettings() = 0;

  // F2: saves the next presented frame (HUD included) to screenshots/.
  virtual void RequestScreenshot() = 0;

  // The same capture, handed to `sink` instead of a file: RGBA pixels, row 0 at
  // the top, opaque. The sink runs on the render thread, right after the frame
  // is read back, so keep it short. Callable from any thread.
  using FrameCaptureSink = std::function<void(std::vector<uint8_t> rgba,
                                              uint32_t width, uint32_t height)>;
  void RequestFrameCapture(FrameCaptureSink sink);

  // ---- Passes ----

  // Passes record by stage (RenderPass::GetStage): PRE_MAIN passes first,
  // then MAIN passes inside the main render pass sharing one color + depth
  // target, then OVERLAY passes over the finished frame; list order decides
  // within a stage. Built-in names, in order: "Shadows" (PRE_MAIN),
  // "Skybox", "Terrain", "Entities", "NonCubic", "Clouds", "Selection",
  // "ShaderPackOverlay", "GUI" (all MAIN). There are no built-in OVERLAY
  // passes.
  //
  // Adding a pass after Init() creates it immediately; a pass whose
  // Create() throws is logged and not added (nullptr is returned). Names
  // must be unique
  RenderPass *AddPass(std::unique_ptr<RenderPass> pass);
  RenderPass *InsertPassBefore(const std::string &existingPass,
                               std::unique_ptr<RenderPass> pass);
  RenderPass *InsertPassAfter(const std::string &existingPass,
                              std::unique_ptr<RenderPass> pass);

  // Waits for the GPU, destroys the pass and drops it from the list.
  bool RemovePass(const std::string &passName);

  RenderPass *FindPass(const std::string &passName) const;
  std::vector<std::string> GetPassNames() const;

  // {name, smoothed Record() CPU ms} per pass, in draw order. Values only
  // update while Application::debugHudVisible.
  std::vector<std::pair<std::string, float>> GetPassRecordTimes() const;

  // {name, smoothed GPU ms} per pass, in draw order, then "Other" (what follows
  // the last pass: the Hi-Z build and the like). Empty where the backend has no
  // GPU timers.
  std::vector<std::pair<std::string, float>> GetPassGpuTimes() const;

  // ---- Shaders ----

  ShaderLibrary &GetShaderLibrary() { return shaders; }

  // Switches Graphics.ShaderPack ("" = built-in shaders only), saves it,
  // and reloads every pass's shaders at the start of the next frame.
  void SetShaderPack(const std::string &packName);

  // WaitIdle(), then RenderPass::ReloadTextures() on every pass. Part of a
  // resource reload (see ResourceReloader); render thread, between frames.
  void ReloadPassTextures();

  // Rebuilds every pass's pipelines from the ShaderLibrary at the start
  // of the next frame
  void RequestShaderReload() { shaderReloadRequested.store(true); }

protected:
  // Called right after each pass has recorded while the debug HUD is up, for a
  // backend that times passes on the GPU.
  virtual void AfterPassRecorded(FrameContext & /*frame*/,
                                 RenderPass & /*pass*/) {}
  float otherGpuMs = -1.0f; // GPU time after the last pass; < 0 = not measured.

  // For the backends' screenshot readback: gives the finished frame to the
  // pending capture sink, if there is one. Returns whether a sink took it
  // (otherwise the backend saves a file).
  bool DeliverFrameCapture(std::vector<uint8_t> &rgba, uint32_t width,
                           uint32_t height);

  Application *state;
  const TextureManager *attachedTextures = nullptr;
  ShaderLibrary shaders;
  std::vector<std::unique_ptr<RenderPass>> passes;
  bool passesCreated = false;
  std::atomic<bool> shaderReloadRequested{false};

  // Create()/Destroy() every pass. CreatePasses() falls back to the
  // built-in shaders (dropping the active shader pack) and retries once
  // if a pass fails to build while a pack is active, so a broken pack
  // can't keep the client from starting.
  void CreatePasses();
  void DestroyPasses();

  // WaitIdle(), then ReloadShaders() on every pass
  void ReloadPassShaders();

  // Record() every enabled pass of `stage`, in order. The first call of a
  // frame (PRE_MAIN) also resets the per-frame debug counters.
  void RecordPasses(FrameContext &frame, PassStage stage);

  // Whether any enabled pass records in `stage`
  bool HasEnabledPass(PassStage stage) const;

private:
  std::mutex captureMutex;
  FrameCaptureSink captureSink;

  RenderPass *InsertAt(size_t index, std::unique_ptr<RenderPass> pass);
  size_t IndexOf(const std::string &passName) const;
};

// Creates and initializes the preferred backend, trying the other available
// backend if initialization fails. state->renderEngine points to the
// candidate during initialization and is cleared after failure.
std::unique_ptr<RenderEngine>
CreateAvailableRenderEngine(Application *state,
                            const std::string &preferredBackend);

} // namespace Volcano::Engine

#endif
