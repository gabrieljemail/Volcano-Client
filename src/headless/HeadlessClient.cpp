#include <asio.hpp> // Before anything that brings in <windows.h>.
#include "HeadlessClient.hpp"
#include "ScriptedInput.hpp"
#include "control/ControlServer.hpp"
#include "game/PlayerControls.hpp"
#include "game/WorldIngest.hpp"
#include "Logger.hpp"
#include "ModLoader.hpp"
#include "PistonSimulator.hpp"
#include "RideController.hpp"
#include "TickLoop.hpp"
#include "TickThread.hpp"
#include "interaction/InteractionManager.hpp"
#include "inventory/ItemRegistry.hpp"
#include "network/NetworkThread.hpp"
#include "network/ServerPing.hpp"
#include "network/microsoft/MSAccountManager.hpp"
#include "renderer/entity/models/EntityRegistry.hpp"
#include "renderer/terrain/LightEngine.hpp"
#include "renderer/terrain/models/BlockRegistry.hpp"
#include "renderer/terrain/models/World.hpp"
#include "resources/BaseAssets.hpp"
#include "resources/ServerPacks.hpp"
#include <chrono>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <thread>
#include <vector>

namespace Volcano {

namespace {

using Clock = std::chrono::steady_clock;
using Json = nlohmann::json;
using Reply = ControlServer::Reply;

constexpr const char* CONTROL_FILE = "volcano-control.txt";

Json Ok() { return { { "ok", true } }; }
Json Error(const std::string& message) { return { { "error", message } }; }

const char* PhaseName(ConnectionPhase phase)
{
    switch (phase)
    {
    case ConnectionPhase::Idle: return "idle";
    case ConnectionPhase::LoadingTerrain: return "loading";
    case ConnectionPhase::Playing: return "playing";
    case ConnectionPhase::Disconnecting: return "disconnecting";
    default: return "connecting";
    }
}

// The session around the simulation: what the window's main loop does for a
// client that draws.
class Session {
public:
    explicit Session(Application& state)
        : state(state), controls(&state), ingest(&state) {}

    void Handle(const std::string& line, Reply reply);
    void Frame(float deltaSeconds);
    // Answers whatever still waits, while the control socket exists.
    void Abandon();

private:
    // A "wait-for" or "disconnect" still to be answered.
    struct Wait {
        ConnectionPhase phase;
        Clock::time_point deadline;
        Reply reply;
    };

    // A tick-indexed script: each step's lines apply before that tick.
    struct Script {
        std::map<uint64_t, std::vector<std::string>> steps;
        uint64_t start = 0;
        uint64_t ticks = 0;
        Reply reply;
    };

    Application& state;
    PlayerControls controls;
    WorldIngest ingest;
    WorldListener noListener;
    ScriptedInput input;
    std::unique_ptr<NetworkThread> network;
    std::vector<Wait> waits;
    std::optional<Script> script;
    bool leaving = false;
    std::string lastDisconnect;

    void Connect(std::istringstream& words, Reply reply);
    void RunScript(const std::string& path, Reply reply);
    Json Describe() const;
    void EndSession();
    void StepScript();
};

void Session::Handle(const std::string& line, Reply reply)
{
    std::istringstream words(line);
    std::string command;
    words >> command;
    std::string rest;
    std::getline(words >> std::ws, rest);
    std::istringstream arguments(rest);

    if (command == "key" || command == "mouse" || command == "look")
    {
        std::string problem = input.Apply(line);
        reply(problem.empty() ? Ok() : Error(problem));
    }
    else if (command == "state") reply(Describe());
    else if (command == "connect") Connect(arguments, std::move(reply));
    else if (command == "wait-for")
    {
        std::string what, flag;
        double seconds = 60.0;
        arguments >> what;
        if (arguments >> flag)
        {
            if (flag != "--timeout" || !(arguments >> seconds))
            {
                reply(Error("usage: wait-for loaded|disconnected "
                        "[--timeout SECONDS]"));
                return;
            }
        }
        if (what != "loaded" && what != "disconnected")
        {
            reply(Error("usage: wait-for loaded|disconnected"));
            return;
        }
        waits.push_back({ what == "loaded" ? ConnectionPhase::Playing
                : ConnectionPhase::Idle,
                Clock::now() + std::chrono::duration_cast<Clock::duration>(
                        std::chrono::duration<double>(seconds)),
                std::move(reply) });
    }
    else if (command == "command" || command == "respawn")
    {
        if (state.connectionPhase.load() != ConnectionPhase::Playing)
        {
            reply(Error("not in a world"));
            return;
        }
        if (command == "respawn") SendRespawnRequest(&state);
        else SendChatCommand(&state, rest);
        reply(Ok());
    }
    else if (command == "run-script") RunScript(rest, std::move(reply));
    else if (command == "disconnect")
    {
        if (!network)
        {
            reply(Error("not connected"));
            return;
        }
        leaving = true;
        state.SetConnectionPhase(ConnectionPhase::Disconnecting);
        network->RequestStop();
        waits.push_back({ ConnectionPhase::Idle,
                Clock::now() + std::chrono::seconds(60), std::move(reply) });
    }
    else if (command == "quit")
    {
        state.shouldClose = true;
        reply(Ok());
    }
    else reply(Error("unknown command: " + command));
}

void Session::Connect(std::istringstream& words, Reply reply)
{
    std::string address, username;
    words >> address >> username;
    if (address.empty())
    {
        reply(Error("usage: connect HOST[:PORT] [USERNAME]"));
        return;
    }
    if (state.connectionPhase.load() != ConnectionPhase::Idle)
    {
        reply(Error("already connected; use: disconnect"));
        return;
    }

    std::string host;
    uint16_t port;
    ResolveServerAddress(address, host, port, 25565);
    if (username.empty()) username = state.accountManager->CurrentUsername();
    if (host.empty() || username.empty())
    {
        reply(Error("no host or username"));
        return;
    }

    lastDisconnect.clear();
    state.SetConnectionPhase(ConnectionPhase::Connecting,
            host + ":" + std::to_string(port));
    network = std::make_unique<NetworkThread>(&state, host, port, username);
    network->Start();
    reply(Ok());
}

// {"ticks": N, "steps": {"TICK": ["key w down", ...]}}
void Session::RunScript(const std::string& path, Reply reply)
{
    if (state.connectionPhase.load() != ConnectionPhase::Playing)
    {
        reply(Error("not in a world"));
        return;
    }
    if (script.has_value())
    {
        reply(Error("a script is already running"));
        return;
    }

    Script loaded;
    try
    {
        std::ifstream in(path);
        if (!in) throw std::runtime_error("can't open it");
        Json json = Json::parse(in);
        loaded.ticks = json.at("ticks").get<uint64_t>();
        for (const auto& [tick, lines] : json.at("steps").items())
        {
            loaded.steps[std::stoull(tick)] =
                    lines.get<std::vector<std::string>>();
        }
    }
    catch (const std::exception& e)
    {
        reply(Error("script " + path + ": " + e.what()));
        return;
    }

    loaded.start = state.clientTicks.load();
    loaded.reply = std::move(reply);
    script = std::move(loaded);
}

Json Session::Describe() const
{
    glm::vec3 position = state.player->GetPosition();
    TickLoop::MovementSnapshot movement =
            state.tickLoop->GetMovementSnapshot();
    float health;
    {
        std::lock_guard<std::mutex> lock(state.healthMutex);
        health = state.health;
    }
    return {
        { "phase", PhaseName(state.connectionPhase.load()) },
        { "tick", state.clientTicks.load() },
        { "position", { position.x, position.y, position.z } },
        { "yaw", -state.player->camera.GetYaw() },
        { "pitch", -state.player->camera.GetPitch() },
        { "onGround", state.tickLoop->IsGrounded() },
        { "sprinting", movement.sprinting },
        { "health", health },
        { "disconnect", lastDisconnect },
    };
}

void Session::EndSession()
{
    leaving = false;
    state.modLoader->Fire(EventType::LEAVE_PLAY_STATE);
    state.SetConnectionPhase(ConnectionPhase::Idle);
    state.ResetWorldState();
    ServerPacks::RequestPendingReload();
    input.ReleaseAll();
    if (script.has_value())
    {
        script->reply(Error("disconnected"));
        script.reset();
    }
}

void Session::StepScript()
{
    if (!script.has_value()) return;
    uint64_t tick = state.clientTicks.load() - script->start;

    while (!script->steps.empty() && script->steps.begin()->first <= tick)
    {
        for (const std::string& line : script->steps.begin()->second)
        {
            std::string problem;
            if (line.starts_with("command "))
            {
                SendChatCommand(&state, line.substr(8));
            }
            else problem = input.Apply(line);

            if (!problem.empty())
            {
                script->reply(Error(problem));
                script.reset();
                return;
            }
        }
        script->steps.erase(script->steps.begin());
    }

    if (tick >= script->ticks)
    {
        script->reply(Ok());
        script.reset();
    }
}

void Session::Abandon()
{
    for (Wait& wait : waits) wait.reply(Error("client is quitting"));
    waits.clear();
    if (script.has_value()) script->reply(Error("client is quitting"));
    script.reset();
}

void Session::Frame(float deltaSeconds)
{
    if (state.disconnected.exchange(false))
    {
        {
            std::lock_guard<std::mutex> lock(state.disconnectMutex);
            lastDisconnect = state.disconnectReason;
        }
        Log::Info("Disconnected: " + lastDisconnect);
        EndSession();
    }
    if (leaving && (!network || network->HasSessionEnded())) EndSession();

    constexpr size_t MAX_CHUNKS = 64;
    ingest.Run(noListener, MAX_CHUNKS);
    if (state.connectionPhase.load() == ConnectionPhase::LoadingTerrain
            && state.worldReady.load())
    {
        state.SetConnectionPhase(ConnectionPhase::Playing);
        state.modLoader->Fire(EventType::CHUNKS_READY);
    }

    StepScript();
    controls.Apply(input.Take(state.player->camera.GetYaw(),
            state.player->camera.GetPitch(), deltaSeconds));
    state.tickLoop->Tick();

    for (auto it = waits.begin(); it != waits.end();)
    {
        ConnectionPhase phase = state.connectionPhase.load();
        bool reached = phase == it->phase;
        // Nothing is on its way into a world from idle.
        bool failed = !reached && phase == ConnectionPhase::Idle;
        if (!reached && !failed && Clock::now() < it->deadline)
        {
            ++it;
            continue;
        }
        std::string problem = failed ? "not connected" : "timed out";
        if (!lastDisconnect.empty()) problem += ": " + lastDisconnect;
        it->reply(reached ? Ok() : Error(problem));
        it = waits.erase(it);
    }
}

} // namespace

int RunHeadless(Application& state, const std::string& autoJoin)
{
    if (!BaseAssets::Installed())
    {
        Log::Error("The base game assets aren't installed. Run the client once "
                "without -Headless to download them.");
        return 1;
    }

    // Never Init()ed: mods expect a window.
    ModLoader modLoader(&state);
    state.modLoader = &modLoader;

    BlockRegistry::Init();
    EntityRegistry::Init();
    ItemRegistry::Init(nullptr);

    Player player;
    state.player = &player;
    World world;
    state.world = &world;
    LightEngine lightEngine(&world);
    state.lightEngine = &lightEngine;
    PlayerAttributes attributes = PlayerAttributes::Defaults();
    state.attributes = &attributes;
    InteractionManager interaction(&state);
    state.interaction = &interaction;
    TickLoop tickLoop(&state);
    state.tickLoop = &tickLoop;
    RideController rideController(&state);
    state.rideController = &rideController;
    PistonSimulator pistonSimulator(&state);
    state.pistons = &pistonSimulator;

    TickThread tickThread(&state);
    tickThread.Start();

    Session session(state);
    ControlServer control([&session](const std::string& line, Reply reply)
            { session.Handle(line, std::move(reply)); });
    try
    {
        control.Start(CONTROL_FILE);
    }
    catch (const std::exception& e)
    {
        Log::Error(std::string("Couldn't open the control socket: ") + e.what());
        state.shouldClose = true;
        return 1;
    }
    Log::Info(std::string("Headless: waiting for commands (") + CONTROL_FILE
            + ").");
    if (!autoJoin.empty())
    {
        session.Handle("connect " + autoJoin, [](const Json& reply)
        {
            if (reply.contains("error")) Log::Error(reply.dump());
        });
    }

    Clock::time_point last = Clock::now();
    while (!state.shouldClose)
    {
        control.Poll();
        Clock::time_point now = Clock::now();
        session.Frame(std::chrono::duration<float>(now - last).count());
        last = now;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    session.Abandon();
    control.Poll(); // Lets the last replies go out.
    return 0;
}

} // namespace Volcano
