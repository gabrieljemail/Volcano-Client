#include <atomic>
#include <cstring>
#include <exception>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <chrono>
#include <stop_token>
#include <GLFW/glfw3.h>
#include "CrashReporter.hpp"
#include "UpdateChecker.hpp"
#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "RideController.hpp"
#include "PistonSimulator.hpp"
#include "ServerSwitchTransition.hpp"
#include "MapManager.hpp"
#include "network/AdvancementTracker.hpp"
#include "network/AutoReconnect.hpp"
#include "renderer/gui/ToastQueue.hpp"
#include "renderer/gui/screens/DisconnectedScreen.hpp"
#include "renderer/entity/ItemPickups.hpp"
#include "renderer/gui/screens/ServerSwitchScreen.hpp"
#include "ModLoader.hpp"
#include "InputHandler.hpp"
#include "Logger.hpp"
#include "resources/BaseAssets.hpp"
#include "resources/ResourceManager.hpp"
#include "resources/ResourceReloader.hpp"
#include "resources/ServerPacks.hpp"
#include "platform/OS.hpp"
#include "audio/SoundRegistry.hpp"
#include "audio/BlockSounds.hpp"
#include "audio/EntitySounds.hpp"
#include "renderer/terrain/LightEngine.hpp"
#include "audio/MusicController.hpp"
#include "renderer/misc/ItemRenderer.hpp"
#include "renderer/particle/ParticleSystem.hpp"
#include "LaunchOptions.hpp"
#include "renderer/RenderThread.hpp"
#include "renderer/engine/RenderEngine.hpp"
#include "renderer/SplashScreen.hpp"
#include "renderer/TextureManager.hpp"
#include "renderer/terrain/models/Chunk.hpp"
#include "renderer/terrain/models/World.hpp"
#include "renderer/terrain/models/BlockRegistry.hpp"
#include "renderer/entity/models/EntityRegistry.hpp"
#include "renderer/entity/EntityRenderer.hpp"
#include "inventory/ItemRegistry.hpp"
#include "renderer/terrain/ChunkMesher.hpp"
#include "renderer/terrain/MeshingThread.hpp"
#include "renderer/gui/GUIController.hpp"
#include "renderer/gui/models/Screen.hpp"
#include "renderer/gui/hud/PvpTracker.hpp"
#include "KeyBindings.hpp"
#include "Onboarding.hpp"
#include "renderer/gui/screens/LoadingScreen.hpp"
#include "renderer/gui/screens/MainMenuScreen.hpp"
#include "renderer/gui/screens/PauseScreen.hpp"
#include "renderer/gui/screens/ServerList.hpp"
#include "network/SkinFetcher.hpp"
#include "network/SecureChat.hpp"
#include "network/microsoft/MSAccountManager.hpp"
#include "network/microsoft/ProfileKeys.hpp"
#include "renderer/gui/screens/WorldManager.hpp"
#include "renderer/gui/screens/SettingsScreen.hpp"
#include "renderer/gui/models/TextInput.hpp"
#include "renderer/gui/models/Button.hpp"
#include "network/NetworkThread.hpp"
#include "network/ServerPing.hpp"
#include "PlayerAttributes.hpp"
#include "TickLoop.hpp"
#include "TickThread.hpp"
#include "interaction/InteractionManager.hpp"
#include "interaction/CombatSounds.hpp"
#include "audio/AudioManager.hpp"
#include <filesystem>
#include <vector>
#ifdef _WIN32
#include "renderer/engine/d3d11/D3D11ItemRendererFactory.hpp"
#endif
using namespace std;

// Defaults for the connect screen's fields are read from Network.DevServerHost/
// Network.DevServerPort/Network.DevUsername (settings.json) - this is the
// developer's own test server, prefilled purely for convenience; both
// fields stay editable in the UI.

int main(int argc, char** argv)
{
    // Everything below addresses resources/ relative to the working
    // directory, and shortcuts/file associations don't guarantee it is the
    // exe's folder - anchor it once, up front.
    std::string launchDirectory;
    {
        std::error_code ignored;
        launchDirectory = std::filesystem::current_path(ignored).string(); // A relative -s is relative to this.
        std::filesystem::path exeDir = std::filesystem::path(Volcano::Platform::OS::GetExecutablePath()).parent_path();
        if (!exeDir.empty()) std::filesystem::current_path(exeDir);
    }

    // Logs go to logs/latest.log. --stdout also mirrors them to the terminal that launched the client.
    bool standardOut = false;
    for (int i = 1; i < argc; i++)
    {
        if (std::strcmp(argv[i], "--stdout") == 0) standardOut = true;
    }
    if (standardOut)
    {
        Volcano::Platform::OS::AttachParentConsole();
        Volcano::Log::EnableStandardOut();
    }
    Volcano::CrashReporter::Install();
    if (Volcano::CrashReporter::HandleReportMode(argc, argv)) return 0;

    // Let's keep this just for fun.
    Volcano::Log::Info("Hello, World!");

    Volcano::LaunchOptions launchOptions = Volcano::LaunchOptions::Parse(argc, argv, launchDirectory);
    for (const std::string& problem : launchOptions.problems) Volcano::Log::Error("[ARGS] " + problem);

    if (standardOut)
    {
        // Cool terminal effects.
        std::cout << "\x1b[2J\x1b[H"; // Clear the screen and reset the cursor.
        std::cout << "\x1b]0;Volcano Client Log\x07"; // Title.
        std::cout.flush();
    }

    // Initialize global state.
    Volcano::Application state{};
    state.LoadSettings(launchOptions.settingsFile, launchOptions.overrides);

    // Resource packs must exist before any asset read.
    Volcano::ResourceManager resourceManager(&state);
    state.resourceManager = &resourceManager;

    // Microsoft accounts (the switcher in the menus' top right) and the skin downloader.
    Volcano::MSAccountManager accountManager(state.config);
    accountManager.Load();
    state.accountManager = &accountManager;
    Volcano::SkinFetcher skinFetcher(state.config);
    state.skinFetcher = &skinFetcher;
    Volcano::ProfileKeys profileKeys(&accountManager);
    state.profileKeys = &profileKeys;
    Volcano::SecureChat secureChat;
    state.secureChat = &secureChat;

    // Performance.HighPriority: run one step above normal so other apps
    // compete less with the render thread on low-core machines. Set before
    // any thread is created so every thread inherits it.
    if (std::get<bool>(state.config->Get("Performance.HighPriority", true)))
    {
        if (!Volcano::Platform::OS::SetAboveNormalPriority())
        {
            Volcano::Log::Info("Couldn't raise process priority; running at normal priority.");
        }
    }

    // Performance.MemoryPriority: 1 (trimmed first) to 5 (the system default). Lower values let the system page this
    // process out sooner when RAM is tight; 5 leaves it alone.
    {
        int memoryPriority = static_cast<int>(std::get<uint32_t>(state.config->Get("Performance.MemoryPriority", uint32_t{5})));
        if (memoryPriority != 5 && !Volcano::Platform::OS::SetMemoryPriority(memoryPriority))
        {
            Volcano::Log::Info("Couldn't set the memory priority; leaving it at the default.");
        }
    }

    // Performance.GPUPriority: 2 (normal) leaves the GPU scheduler alone; 3 and 4 (above normal, high) ask it to favour
    // this process's work over other apps'. It only matters when something else is using the GPU, and the system may
    // refuse without the right to raise priorities.
    {
        int gpuPriority = static_cast<int>(std::get<uint32_t>(state.config->Get("Performance.GPUPriority", uint32_t{2})));
        if (gpuPriority != 2)
        {
            long status = 0;
            bool applied = Volcano::Platform::OS::SetGpuPriority(gpuPriority, &status);
            char code[16];
            std::snprintf(code, sizeof(code), "0x%08lX", static_cast<unsigned long>(status));
            Volcano::Log::Info(applied ? "GPU priority set to " + std::to_string(gpuPriority) + "."
                                       : "Couldn't set the GPU priority to " + std::to_string(gpuPriority) + " (status " + code + ").");
        }
    }

    Volcano::ModLoader modLoader(&state);
    state.modLoader = &modLoader;
    modLoader.Init();
    modLoader.Fire(Volcano::EventType::PRE_START);

    // No Vulkan/GLFW dependency. Save this early since the debug overlay
    // wants it available from the start.
    state.systemInfo.DetectCPU();

    // Prefer the configured backend, then use the other available backend
    // if its device/window initialization fails.
    std::string preferredRenderer = std::get<std::string>(state.config->Get("Graphics.PreferredRenderer", "Vulkan"));
    std::unique_ptr<Volcano::Engine::RenderEngine> renderEngine;
    try
    {
        renderEngine = Volcano::Engine::CreateAvailableRenderEngine(&state, preferredRenderer);
    }
    catch (const std::exception& e)
    {
        Volcano::Platform::OS::ShowErrorDialog("Renderer initialization failed", e.what());
        return 1;
    }

    Volcano::RenderThread renderer(&state);
    // The splash is a Pincel layout drawn straight to the Vulkan swapchain (SplashScreen.cpp) - skipped on other
    // backends until it's ported. SetProgress/Hide are already safe no-ops without it.
    if (state.renderEngine->GetVulkan() != nullptr)
    {
        Volcano::SplashScreen::Show(*state.renderEngine, state.config);
    }
    modLoader.Fire(Volcano::EventType::SPLASH_SCREEN);

    // First run: the game's own assets aren't shipped, so ask, then fetch them from Mojang before anything reads them.
    if (!Volcano::BaseAssets::Installed())
    {
        std::string failure;
        bool agreed = Volcano::Platform::OS::ShowConsentDialog("Download game assets", Volcano::BaseAssets::NOTICE,
            Volcano::BaseAssets::AGREE_LABEL);
        bool ready = agreed && Volcano::BaseAssets::Download(
            [](float progress, const std::string& status)
            {
                Volcano::SplashScreen::SetStatus(status + " " + std::to_string(static_cast<int>(progress * 98.0f)) + "%");
                Volcano::SplashScreen::SetProgress(progress * 0.98f);
            },
            failure);
        Volcano::SplashScreen::SetStatus("");
        if (!ready)
        {
            if (agreed) Volcano::Platform::OS::ShowErrorDialog("Download failed", failure);
            Volcano::SplashScreen::Hide();
            Volcano::Log::Shutdown();
            return 1;
        }
        resourceManager.Reload();
    }

    // The passes (the entity pass loads its skins and mob models here) are created after the assets are on disk.
    renderEngine->InitPasses();

    // Each init step below reports progress, which also pumps the window's
    // event queue so the OS doesn't mark the client "Not Responding".
    Volcano::SplashScreen::SetProgress(0.02f);

    // Audio comes after the window/splash so the slow sound indexing and
    // decoding below doesn't leave the user staring at nothing.
    Volcano::AudioManager audioManager;
    state.audioManager = &audioManager;
    audioManager.Init();
    Volcano::SplashScreen::SetProgress(0.05f);

    Volcano::ParticleSystem particleSystem;
    state.particles = &particleSystem;
    particleSystem.Init();

    Volcano::WeatherState weatherState;
    state.weather = &weatherState;

    Volcano::SoundRegistry soundRegistry("assets/minecraft/sounds");
    state.soundRegistry = &soundRegistry;

    // The slow CPU-only loading (sound index, block and entity registries, decoding every texture) runs on a
    // temporary thread while this one keeps the splash alive and its bar easing. Nothing here touches the GPU, the
    // window or audio, so those stay on this thread; everything that needs the results comes after the join.
    Volcano::TextureManager textureManager;
    {
        std::atomic<float> loadProgress{ 0.05f };
        std::atomic<bool> loadDone{ false };
        std::exception_ptr loadError;
        std::thread loader([&]
        {
            Volcano::CrashReporter::InstallForThread();
            try
            {
                // Progress is weighted by how long each step takes (about 1.2 s, 1.1 s and 0.7 s), so the bar moves
                // steadily instead of crawling and then jumping.
                soundRegistry.IndexSounds();
                loadProgress = 0.37f;
                // Builds the protocol block-state-id -> texture mapping from minecraft-data + the vanilla
                // blockstate/model JSON.
                Volcano::BlockRegistry::Init();
                Volcano::EntityRegistry::Init();
                loadProgress = 0.67f;

                // Reports per-texture progress across 0.67 -> 0.85.
                Volcano::Log::Info("Loading textures... (this may take a moment)");
                textureManager.LoadResourcePack([&loadProgress](float fraction) { loadProgress = 0.67f + fraction * 0.18f; });
                loadProgress = 0.85f;
                Volcano::Log::Info("Texture loading complete!");
            }
            catch (...)
            {
                loadError = std::current_exception();
            }
            loadDone = true;
        });
        while (!loadDone.load())
        {
            Volcano::SplashScreen::SetProgress(loadProgress.load());
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        loader.join();
        if (loadError) std::rethrow_exception(loadError);
    }
    Volcano::SplashScreen::SetProgress(0.85f);
    Volcano::BlockSounds blockSounds(&state);
    state.blockSounds = &blockSounds;
    Volcano::EntitySounds entitySounds(&state);
    state.entitySounds = &entitySounds;
    Volcano::CombatSounds combatSounds(&state);
    state.combatSounds = &combatSounds;
    modLoader.Fire(Volcano::EventType::AUDIO_LOADED);
    Volcano::SplashScreen::SetProgress(0.10f);

    Volcano::MusicController musicController(&state, &soundRegistry);
    state.musicController = &musicController;

    // Create the player.
    Volcano::Player player;
    state.player = &player;

    // Input handler
    Volcano::InputHandler input(state.window);
    state.input = &input;
    if (std::get<bool>(state.config->Get("Controls.Mouse.RawInput", true))) input.EnableRawMouse();

    // Register camera inputs. Sensitivity (degrees per pixel of mouse motion)
    // is the ONLY scaling applied to mouse look
    input.RegisterAxis("Camera.X", InputAxis{ -1.0f, 1.0f, 0.0f, 0.15f, 0, 0, AxisSourceType::MouseX, false });
    input.RegisterAxis("Camera.Y", InputAxis{ -1.0f, 1.0f, 0.0f, 0.15f, 0, 0, AxisSourceType::MouseY, false });

    // Movement, actions and hotbar keys are rebindable (see KeyBindings.hpp):
    // the Move.* axes start with no keys and Apply fills them in from
    // settings.json's Controls.Keys.*, as it does every action. Movement is
    // client-side, matching Minecraft
    input.RegisterAxis("Move.Forward", InputAxis{ -1.0f, 1.0f, 0.0f, 1.0f, 0, 0, AxisSourceType::KeyPair, false });
    input.RegisterAxis("Move.Right", InputAxis{ -1.0f, 1.0f, 0.0f, 1.0f, 0, 0, AxisSourceType::KeyPair, false });
    Volcano::KeyBindings::Apply(*state.config, input);
    // Milliseconds between two presses that still count as a double-tap
    // (InputHandler's DOUBLE_TAP trigger - fly toggle, double-click, ...).
    input.SetDoubleTapWindow(
        std::get<uint32_t>(state.config->Get("Controls.DoubleTapWindow", uint32_t{250})) / 1000.0);

    // Fixed: RELEASE so F3+Z (wireframe, see RenderThread::PollInputs) can
    // cancel it, which only works with F3 itself.
    input.RegisterAction("ToggleDebugHud", InputActionTriggerType::RELEASE, {GLFW_KEY_F3});

    modLoader.Fire(Volcano::EventType::TEXTURES_LOADED);

    // Resolves item icon texture layers against the array textureManager
    // just built
    Volcano::ItemRegistry::Init(textureManager);
    Volcano::SplashScreen::SetProgress(0.88f);

    // Point the world passes at the texture array, and start the ImGui
    // backend against the engine's render pass.
    renderEngine->AttachTextures(textureManager);
    Volcano::SplashScreen::SetProgress(0.92f);
    renderEngine->AttachGUI(&textureManager);
    Volcano::SplashScreen::SetProgress(0.95f);

    // Draws 3D item models (inventory icons for blocks and custom models).
    // Needs the texture array attached above.
    std::unique_ptr<Volcano::ItemRenderer> itemRenderer;
    if (state.renderEngine->GetVulkan() != nullptr)
    {
        itemRenderer = std::make_unique<Volcano::ItemRenderer>(&textureManager);
        Volcano::Engine::ShaderLibrary itemShaders;
        itemRenderer->Init(itemShaders);
        state.itemRenderer = itemRenderer.get();
    }
    // Held items, dropped items and inventory icons on Direct3D 11. Not
    // essential: without it items fall back to their flat sprites/cubes.
#ifdef _WIN32
    state.d3dItemRenderer = Volcano::Engine::D3D11::CreateItemRenderer(state.renderEngine, &textureManager);
#endif
    Volcano::SplashScreen::SetProgress(0.97f);

    // World (placeholder - see the tick-loop plan) and attributes must exist
    // before GenerateChunks/TickLoop touch them.
    Volcano::World world;
    state.world = &world;
    Volcano::LightEngine lightEngine(&world);
    state.lightEngine = &lightEngine;

    Volcano::PlayerAttributes attributes = Volcano::PlayerAttributes::Defaults();
    state.attributes = &attributes;

    Volcano::InteractionManager interaction(&state);
    state.interaction = &interaction;

    // Constructed after player/input/world/attributes so its constructor
    // (which reads the player's starting position) has everything it needs.
    Volcano::TickLoop tickLoop(&state);
    state.tickLoop = &tickLoop;
    Volcano::RideController rideController(&state);
    state.rideController = &rideController;
    Volcano::PistonSimulator pistonSimulator(&state);
    state.pistons = &pistonSimulator;
    Volcano::ServerSwitchTransition serverSwitchTransition(&state);
    state.serverSwitch = &serverSwitchTransition;
    Volcano::MapManager mapManager;
    state.maps = &mapManager;
    Volcano::GUI::ToastQueue toastQueue;
    state.toasts = &toastQueue;
    Volcano::AdvancementTracker advancementTracker;
    state.advancements = &advancementTracker;
    Volcano::ItemPickups itemPickups(&state);
    state.itemPickups = &itemPickups;
    Volcano::GUI::PvpTracker pvpTracker;
    state.pvpTracker = &pvpTracker;

    Volcano::MeshingThread meshingThread(&state, &textureManager);
    meshingThread.Start();

    // F3+T / settings GUI reload (see ResourceReloader.hpp). Startup above
    // keeps calling the same per-subsystem Init functions in its own order.
    Volcano::ResourceReloader::Attach(&textureManager, &meshingThread);

    Volcano::TickThread tickThread(&state);
    tickThread.Start();

    std::unique_ptr<Volcano::NetworkThread> network;

    // Singleplayer screen: one button per settings.json's
    // Network.LocalServerDirs entry, each launching that directory's
    // server.jar on Network.LoopbackPort and connecting to it exactly like
    // any other server
    Volcano::GUI::Screen* singleplayerScreen = Volcano::GUIController::CreateScreen("Singleplayer", /* closable */ false);

    // Shown from the moment a connection attempt starts (singleplayer or
    // multiplayer) until the world is ready - the main loop below closes it
    // once Application::worldReady flips. See LoadingScreen.hpp; what it
    // says follows Application::connectionPhase. Cancel (only offered while
    // a local server is starting) doesn't block on the server shutting down
    // - see RequestStop's own comment. The old NetworkThread (and its
    // still-shutting-down LocalServer) gets joined for real whenever
    // `network` is next reassigned, not here, so this can't freeze the
    // render thread waiting on LocalServer::Stop()'s up-to-30s grace period.
    Volcano::GUI::Screen* loadingScreen = Volcano::GUI::CreateLoadingScreen(&state,
        [&state, &network, singleplayerScreen] {
            if (network) network->RequestStop();
            state.SetConnectionPhase(Volcano::ConnectionPhase::Idle);
            Volcano::GUIController::OpenScreen(singleplayerScreen);
        });

    // Over the world while a proxy moves the player between servers (opened below when one begins).
    Volcano::GUI::Screen* serverSwitchScreen = Volcano::GUI::CreateServerSwitchScreen(&state, &serverSwitchTransition);

    // Connect screen: collects server address + username and starts the
    // network thread on "Connect". Shown immediately so the player never
    // sees a hardcoded server.
    Volcano::GUI::Screen* connectScreen = Volcano::GUIController::CreateScreen("Connect to Server", /* closable */ false);

    uint16_t devServerPort = static_cast<uint16_t>(std::get<uint32_t>(state.config->Get("Network.DevServerPort", uint32_t{25565})));
    auto* addressInput = new Volcano::GUI::TextInput(
        "Server Address",
        std::get<std::string>(state.config->Get("Network.DevServerHost", std::string("localhost"))) + ":" + std::to_string(devServerPort));
    auto* connectButton = new Volcano::GUI::Button("Connect");

    // Network.AutoReconnect: plans the attempts the disconnected screen (below) makes.
    Volcano::AutoReconnect autoReconnect(state.config);

    // Starts a connection to "host[:port]" as the username on the connect
    // screen: shared by its Connect button and the server list's Join.
    auto connectToServer = [&state, &network, &accountManager, &autoReconnect, loadingScreen, devServerPort](const std::string& address) {
        std::string host;
        uint16_t port;
        Volcano::ResolveServerAddress(address, host, port, devServerPort);
        std::string username = accountManager.CurrentUsername();
        if (host.empty() || username.empty())
        {
            autoReconnect.Cancel();
            return;
        }
        autoReconnect.OnConnecting(address);

        state.SetConnectionPhase(Volcano::ConnectionPhase::Connecting, host + ":" + std::to_string(port));
        state.pvpTracker->SetServer(address);
        network = std::make_unique<Volcano::NetworkThread>(&state, host, port, username);
        network->Start();

        Volcano::GUIController::OpenScreen(loadingScreen);
    };
    connectButton->AddClickHandler(new std::function<void()>([connectToServer, addressInput] {
        connectToServer(addressInput->GetValue());
    }));

    // Singleplayer: the world list (WorldManager). Play starts the world's folder as a local server through
    // the same NetworkThread path as before, with the world's own Java settings.
    uint16_t loopbackPort = static_cast<uint16_t>(std::get<uint32_t>(state.config->Get("Network.LoopbackPort", uint32_t{25565})));
    Volcano::GUI::Screen* mainMenuForWorlds = nullptr;
    Volcano::GUI::WorldListActions worldActions;
    worldActions.play = [&state, &network, &accountManager, &autoReconnect, loopbackPort, loadingScreen](const Volcano::GUI::World& world) {
        std::string username = accountManager.CurrentUsername();
        if (username.empty()) return;
        autoReconnect.OnLeft(); // A local world is never reconnected to.

        // A relative Java path would be looked up from the world's folder, where the server runs.
        std::filesystem::path javaPath(world.jvmPath);
        if (javaPath.has_parent_path() && javaPath.is_relative()) javaPath = std::filesystem::absolute(javaPath);

        state.SetConnectionPhase(Volcano::ConnectionPhase::StartingServer);
        state.pvpTracker->SetServer(""); // Not somewhere to show.
        network = std::make_unique<Volcano::NetworkThread>(&state, "127.0.0.1", loopbackPort, username, world.Path().string());
        network->javaPathOverride = javaPath.string();
        network->javaArgumentsOverride = world.jvmArgs;
        network->Start();

        Volcano::GUIController::OpenScreen(loadingScreen);
    };
    worldActions.back = [&mainMenuForWorlds] { Volcano::GUIController::OpenScreen(mainMenuForWorlds); };
    Volcano::GUI::ConfigureWorldScreen(singleplayerScreen, &state, worldActions);

    connectScreen->components.push_back(addressInput);
    connectScreen->components.push_back(connectButton);

    // Main menu: the actual startup screen and navigation hub now
    Volcano::GUI::Screen* settingsScreen = Volcano::GUI::CreateSettingsScreen(&state);
    // Multiplayer opens the saved-server list; Direct Connect from there opens
    // connectScreen. Its Back needs the main menu, which is built just after.
    Volcano::GUI::Screen* mainMenuScreen = nullptr;
    Volcano::GUI::ServerListActions serverListActions;
    serverListActions.join = [connectToServer](const Volcano::GUI::ServerEntry& server) { connectToServer(server.address); };
    serverListActions.directConnect = [connectScreen] { Volcano::GUIController::OpenScreen(connectScreen); };
    serverListActions.back = [&mainMenuScreen] { Volcano::GUIController::OpenScreen(mainMenuScreen); };
    Volcano::GUI::Screen* serverListScreen = Volcano::GUI::CreateServerList(serverListActions);

    mainMenuScreen = Volcano::GUI::CreateMainMenuScreen(&state, singleplayerScreen, serverListScreen, settingsScreen);
    mainMenuForWorlds = mainMenuScreen;
    Volcano::UpdateChecker::Start();

    // Why a session ended or never began, and the way back.
    Volcano::GUI::DisconnectedScreen disconnectedScreen(&autoReconnect, {
        connectToServer,
        [serverListScreen] { Volcano::GUIController::OpenScreen(serverListScreen); },
        [singleplayerScreen] { Volcano::GUIController::OpenScreen(singleplayerScreen); } });

    // Pause menu (Esc in a world). Servers and Disconnect both leave the
    // current session the same way
    Volcano::GUI::Screen* disconnectDestination = nullptr;
    auto beginDisconnect = [&state, &network, &disconnectDestination, &autoReconnect, loadingScreen](Volcano::GUI::Screen* destination) {
        disconnectDestination = destination;
        autoReconnect.OnLeft();
        state.SetConnectionPhase(Volcano::ConnectionPhase::Disconnecting);
        if (network) network->RequestStop();
        Volcano::GUIController::OpenScreen(loadingScreen);
    };
    Volcano::GUIController::SetPauseScreen(Volcano::GUI::CreatePauseScreen(
        [beginDisconnect, serverListScreen] { beginDisconnect(serverListScreen); },
        [settingsScreen] { Volcano::GUI::OpenSettingsScreen(settingsScreen, Volcano::GUIController::GetPauseScreen()); },
        [beginDisconnect, mainMenuScreen] { beginDisconnect(mainMenuScreen); }));

    auto* connectBackButton = new Volcano::GUI::Button("Back");
    connectBackButton->AddClickHandler(new std::function<void()>(
        [serverListScreen] { Volcano::GUIController::OpenScreen(serverListScreen); }));
    connectScreen->components.push_back(connectBackButton);

    // Loading is done: show a full bar for one frame, then free the
    // splash's Vulkan objects before the real frame loop takes over.
    Volcano::SplashScreen::SetProgress(1.0f);
    Volcano::SplashScreen::FadeOut();
    Volcano::SplashScreen::Hide();

    // Onboarding screen: Shown when the user launches the client for the first time.
    // This class will show the main menu once onboarding is done or it shouldn't be shown.
    Volcano::Onboarding onboarding(&state, mainMenuScreen);
    modLoader.Fire(Volcano::EventType::RENDER_START);

    // -j server:host[:port]: connect right away, as the Connect button would.
    if (!launchOptions.autoJoinServer.empty())
    {
        Volcano::Log::Info("Auto-joining " + launchOptions.autoJoinServer);
        connectToServer(launchOptions.autoJoinServer);
    }

    // This is now the frame loop itself (see RenderThread::RunFrame - it
    // calls glfwPollEvents() internally as the first step of PollInputs)
    // rather than a separate 1ms message-pump loop alongside a dedicated
    // render thread. Chunk/spawn handoff still happens entirely on
    // MeshingThread (see above).
    while (!state.shouldClose)
    {
        // GUIController and NotifyFramePresented run in this same loop now,
        // but GLFW still only guarantees glfwSetInputMode is safe from the
        // thread that created the window
        if (int mode = state.pendingCursorMode.exchange(-1); mode != -1)
        {
            glfwSetInputMode(state.window, GLFW_CURSOR, mode);
        }

        // The focus callback only fires on a change, so a window that was already focused when it appeared (or
        // when a screen closed) could be left with a free cursor until the user clicked away and back. Trust
        // GLFW's own answer: in game, focused, with no screen or chat open, the cursor is captured.
        {
            bool focused = glfwGetWindowAttrib(state.window, GLFW_FOCUSED) != 0;
            state.windowFocused.store(focused);
            if (focused && state.connectionPhase.load() == Volcano::ConnectionPhase::Playing
                && !Volcano::GUIController::IsScreenOpen() && !Volcano::GUIController::IsChatInputOpen()
                && glfwGetInputMode(state.window, GLFW_CURSOR) != GLFW_CURSOR_DISABLED)
            {
                glfwSetInputMode(state.window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
            }
        }

        // NetworkThread flags this when a session ends unexpectedly (kicked,
        // dropped, login failure) - see Application::ReportDisconnect. Reset
        // world/session state so the next connection starts clean instead of
        // layering onto the previous one's leftovers, then show the
        // disconnected screen with the reason.
        if (state.disconnected.exchange(false))
        {
            serverSwitchTransition.Cancel();
            Volcano::DisconnectReason reason;
            {
                std::lock_guard<std::mutex> lock(state.disconnectMutex);
                reason = state.disconnectReason;
            }
            Volcano::Log::Info("Disconnected: " + reason.text);
            const bool wasPlaying = state.connectionPhase.load() == Volcano::ConnectionPhase::Playing;
            modLoader.Fire(Volcano::EventType::LEAVE_PLAY_STATE);

            // See Application::ResetWorldState's own comment
            state.SetConnectionPhase(Volcano::ConnectionPhase::Idle);
            state.ResetWorldState();
            Volcano::ServerPacks::RequestPendingReload();

            toastQueue.Clear();
            advancementTracker.Clear();

            disconnectDestination = nullptr; // The unexpected disconnect wins over a pending player-requested one.
            autoReconnect.OnEnded(reason);
            disconnectedScreen.Open(reason, wasPlaying);
        }

        // Finishes a player-requested leave (pause menu's Servers/Disconnect
        // - see beginDisconnect above) once nothing can repopulate the world.
        if (disconnectDestination != nullptr && (!network || network->HasSessionEnded()))
        {
            Volcano::GUI::Screen* destination = disconnectDestination;
            disconnectDestination = nullptr;

            modLoader.Fire(Volcano::EventType::LEAVE_PLAY_STATE);
            state.SetConnectionPhase(Volcano::ConnectionPhase::Idle);
            state.ResetWorldState();
            Volcano::ServerPacks::RequestPendingReload();

            toastQueue.Clear();
            advancementTracker.Clear();
            Volcano::GUIController::OpenScreen(destination);
        }

        // The world actually streamed in (singleplayer or multiplayer alike)
        // - swap the loading screen out for the game itself. Checked after
        // the disconnect branch above (which already covers the failure
        // case: a connection dying before this ever becomes true reports
        // its own reason and opens the disconnected screen instead, with the phase
        // back at Idle). Playing also keeps the menu panorama off across a
        // mid-session Respawn, where worldReady briefly drops again.
        if (state.connectionPhase.load() == Volcano::ConnectionPhase::LoadingTerrain && state.worldReady.load())
        {
            state.SetConnectionPhase(Volcano::ConnectionPhase::Playing);
            autoReconnect.OnJoined();
            serverSwitchTransition.NotifyWorldReady(); // Fades out the blurred old world, if there is one.
            modLoader.Fire(Volcano::EventType::CHUNKS_READY);
            if (Volcano::GUIController::GetActiveScreen() == loadingScreen)
            {
                Volcano::GUIController::CloseScreen();
            }
        }

        // A server switch (Transfer or Start Configuration) shows the blurred old world instead of the menu. The
        // new world arriving fades it out; the screen finishes the transition itself and is closed here.
        if (serverSwitchTransition.IsActive())
        {
            if (Volcano::GUIController::GetActiveScreen() != serverSwitchScreen)
                Volcano::GUIController::OpenScreen(serverSwitchScreen);
        }
        else if (Volcano::GUIController::GetActiveScreen() == serverSwitchScreen)
        {
            Volcano::GUIController::CloseScreen();
        }

        musicController.Tick();

        renderer.RunFrame();
    }

    // Tear down the GUI and every render pass (waits for the GPU to finish
    // with them first) before renderEngine.Shutdown() below destroys the
    // device/window out from under them. No thread hand-off needed for this
    // anymore - RunFrame() above already stopped being called the moment
    // state.shouldClose went true, so nothing is still touching Vulkan/GLFW
    // by the time we get here. Previously nothing ever called
    // VulkanInit::Cleanup() at all: the process just exited with the Vulkan
    // device, swapchain, surface, instance and GLFW window all still alive,
    // which is what was hanging the graphics driver on shutdown (observed
    // on Windows/Intel Gen9) - the message-pump-while-stopping dance this
    // used to require was specifically to avoid that while a second thread
    // wound down; ThreadArchitecture.mdx's merge removes the second thread
    // instead of working around it.
    modLoader.Fire(Volcano::EventType::PRE_QUIT);
    renderer.Shutdown();

    // MeshingThread must be fully joined before renderEngine.Shutdown()
    // below - it calls ChunkMesher::Shutdown(), which destroys the slab
    // buffers MeshingThread writes into.
    meshingThread.Stop();

    if (itemRenderer) itemRenderer->Shutdown();
#ifdef _WIN32
    Volcano::Engine::D3D11::ShutdownItemRenderer(state.d3dItemRenderer);
#endif
    textureManager.Destroy();
    renderEngine->Shutdown();
#ifdef _WIN32
    Volcano::Engine::D3D11::DestroyItemRenderer(state.d3dItemRenderer);
#endif
    state.d3dItemRenderer = nullptr;

    Volcano::Log::Shutdown();
    return 0;
}
