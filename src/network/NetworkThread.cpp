#include "NetworkThread.hpp"
#include "../CrashReporter.hpp"
#include "../Logger.hpp"
#include "../ServerSwitchTransition.hpp"
#include "../resources/ServerPacks.hpp"
#include "../renderer/gui/hud/PvpTracker.hpp"
#include <chrono>
#include <memory>
#include <optional>

namespace Volcano {

NetworkThread::NetworkThread(Application* application, std::string host, uint16_t port, std::string username,
    std::string localServerDir)
    : state(application), host(std::move(host)), port(port), username(std::move(username)),
      localServerDir(std::move(localServerDir))
{}

NetworkThread::~NetworkThread() = default;

void NetworkThread::Start()
{
    worker = std::jthread([this](std::stop_token st) { CrashReporter::InstallForThread(); ThreadEntry(st); });
}

void NetworkThread::RequestStop()
{
    worker.request_stop();
}

void NetworkThread::ThreadEntry(std::stop_token stopToken)
{
    Log::Info("Network thread created.");

    // Singleplayer: launch this session's server.jar and wait for host:port
    // to actually accept connections before doing anything else
    bool skipConnect = false;
    if (!localServerDir.empty())
    {
        std::string javaPath = std::get<std::string>(state->config->Get("Network.JavaPath", std::string("java")));
        std::string javaArguments = std::get<std::string>(state->config->Get("Network.JavaArguments", std::string("")));
        if (!javaPathOverride.empty()) javaPath = javaPathOverride;
        if (!javaArgumentsOverride.empty()) javaArguments = javaArgumentsOverride;

        // Mirrors every logged server line into Application::serverLogLines
        // too, for the starting-server screen to show live
        {
            std::lock_guard<std::mutex> lock(state->serverLogMutex);
            state->serverLogLines.clear();
        }
        localServer.onOutputLine = [this](const std::string& line) {
            std::lock_guard<std::mutex> lock(state->serverLogMutex);
            state->serverLogLines.push_back(line);
            if (state->serverLogLines.size() > 500) state->serverLogLines.pop_front();
        };

        Log::Info("Starting local server in " + localServerDir);
        if (!localServer.Start(localServerDir, javaPath, javaArguments, port))
        {
            state->ReportDisconnect("Failed to launch the local server - check Network.JavaPath in settings.json");
            skipConnect = true;
        }
        else if (!localServer.WaitUntilReady(stopToken))
        {
            localServer.Stop();
            if (!stopToken.stop_requested())
            {
                state->ReportDisconnect("The local server exited before finishing startup - see the server log");
            }
            skipConnect = true;
        }
        else
        {
            // Singleplayer owner gets operator, same as vanilla's integrated
            // server. Persists in ops.json; re-running it is a harmless no-op.
            localServer.SendCommand("op " + username);
        }
    }

    // A cancel that landed just as the local server finished starting must
    // not still go on to connect. A server can also send us to another one (Transfer) any number of times:
    // each round connects to the current host, and cookies it stored go along to the next.
    NetworkClient::CookieStore cookies;
    bool transferred = false;
    while (!skipConnect && !stopToken.stop_requested())
    {
        // Heap-allocated (rather than a stack local of this function) purely
        // so its Connection can be published to other threads safely
        auto client = std::make_shared<NetworkClient>(ioContext);
        client->SetCookies(std::move(cookies));
        state->SetConnectionPhase(ConnectionPhase::Connecting, host + ":" + std::to_string(port));

        // The selected Microsoft account, if any, logs in for real (refreshing its tokens first); otherwise offline.
        std::optional<LoginSession> session;
        std::string accountError;
        if (state->accountManager != nullptr && state->accountManager->CurrentIndex().has_value() && localServerDir.empty())
        {
            session = state->accountManager->AcquireSession(accountError);
            if (!session.has_value()) skipConnect = true;
        }

        if (!skipConnect && client->ConnectAndLogin(host, port, username, session ? &*session : nullptr, state->accountManager, transferred)) {
            // Published only once Configuration is behind us and the Play loop
            // is about to start
            state->activeConnection.store(
                std::shared_ptr<Connection>(client, &client->GetConnection()));
            client->RunSession(state, stopToken);
            state->activeConnection.store(nullptr);
        }

        // A server's resource packs end with the connection. The reload that puts the user's own packs back is
        // requested once the old world has been reset (RequestPendingReload).
        ServerPacks::Clear();

        cookies = client->TakeCookies();
        std::optional<NetworkClient::TransferTarget> transfer = client->TakeTransfer();
        if (transfer.has_value() && localServerDir.empty() && !stopToken.stop_requested() && !state->shouldClose)
        {
            host = transfer->host;
            port = transfer->port;
            transferred = true;
            if (state->pvpTracker != nullptr) state->pvpTracker->SetServer(host + ":" + std::to_string(port));
            if (state->serverSwitch != nullptr) state->serverSwitch->Begin(); // Blur the old world before it is cleared.
            state->ResetWorldState(); // The new server sends its own world.
            ServerPacks::RequestPendingReload();
            continue;
        }

        // Stop the local server (if any) before reporting the disconnect,
        // not after
        if (!localServerDir.empty()) localServer.Stop();

        // The session/login attempt is over one way or another
        if (!stopToken.stop_requested() && !state->shouldClose) {
            DisconnectReason reason = accountError.empty() ? client->GetDisconnectReason()
                : DisconnectReason::FromAccountError(accountError);
            if (reason.text.empty()) reason.text = "Disconnected from server";
            state->ReportDisconnect(std::move(reason));
        }
        break;
    }

    sessionEnded.store(true);

    // Stay alive/joinable alongside the render thread even after the
    // session ends (login failure, disconnect, or stop requested).
    while (!stopToken.stop_requested() && !state->shouldClose)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

} // namespace Volcano
