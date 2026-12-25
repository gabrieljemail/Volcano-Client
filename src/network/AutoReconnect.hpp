#pragma once
#ifndef VOLCANO_AUTO_RECONNECT_H
#define VOLCANO_AUTO_RECONNECT_H

#include <optional>
#include <string>
#include "DisconnectReason.hpp"
#include "ReconnectPolicy.hpp"

namespace Volcano {

class Config;

// Applies ReconnectPolicy to the client's connections: main() reports what happens to them, the disconnected screen shows
// the planned attempt, and main() makes it when it is due. Plans nothing while Network.AutoReconnect is off.
// Render (main) thread only.
class AutoReconnect {
public:
    using Clock = ReconnectPolicy::Clock;
    static constexpr const char* CONFIG_KEY = "Network.AutoReconnect";

    explicit AutoReconnect(Config* config) : config(config) {}

    bool IsEnabled() const;

    // A connection to a server's address starts.
    void OnConnecting(const std::string& address);
    // The player is in the world. Only the first call per connection counts (a transfer loads another world).
    void OnJoined();
    // The player left, or plays a local world: nothing to retry.
    void OnLeft();
    // The connection ended by itself.
    void OnEnded(const DisconnectReason& reason);

    // Drops the planned attempt and starts counting anew.
    void Cancel();

    const std::optional<ReconnectPolicy::Retry>& GetRetry() const { return retry; }
    bool IsDue() const { return retry.has_value() && retry->IsDue(Clock::now()); }
    // The server last connected to; empty for a local world.
    const std::string& GetAddress() const { return address; }

private:
    Config* config;
    ReconnectPolicy policy;
    std::optional<ReconnectPolicy::Retry> retry;
    std::string address;
    bool joined = false;
};

} // namespace Volcano

#endif
