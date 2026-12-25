// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/reconnect.rs and crates/horizon-hooks/src/lib.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_RECONNECT_POLICY_H
#define VOLCANO_RECONNECT_POLICY_H

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace Volcano {

// Whether a lost multiplayer connection may be retried, and when. Only lost connections and the server's own shutdown or
// restart are retried, never kicks, bans or refusals; attempts back off and stop after a few.
class ReconnectPolicy {
public:
    using Clock = std::chrono::steady_clock;
    using TimePoint = Clock::time_point;

    // Seconds before each attempt; there are no more after the last.
    static constexpr std::array<int, 5> DELAYS = { 5, 10, 20, 40, 60 };
    // Staying connected this long counts the next drop as a fresh one.
    static constexpr std::chrono::seconds STABLE{ 60 };

    // Reasons this client gives itself, as keys (see DisconnectReason).
    static constexpr const char* KEY_NOT_SIGNED_IN = "volcano.multiplayer.not_signed_in";
    static constexpr const char* KEY_INVALID_SESSION = "disconnect.loginFailedInfo.invalidSession";
    static constexpr const char* KEY_SESSION_SERVERS_DOWN = "disconnect.loginFailedInfo.serversUnavailable";

    // A planned attempt.
    struct Retry
    {
        std::string address;
        TimePoint at;
        int attempt = 0;
        int attempts = 0;

        // For the countdown: rounded up, never negative.
        int64_t SecondsLeft(TimePoint now) const;
        bool IsDue(TimePoint now) const { return now >= at; }
    };

    // Whether a disconnect may be retried. A known translation key decides; the text is only searched for English words
    // when there is none. `fromServer`: the server gave the reason, rather than the connection failing.
    static bool IsAllowed(const std::string& reason, const std::string& key, bool fromServer);

    // A connection starts: a new address starts counting anew.
    void Connecting(const std::string& address);
    // The server let the player in.
    void Joined(TimePoint now) { joined = now; }
    // The player left on purpose, or cancelled: nothing to retry.
    void Reset() { *this = ReconnectPolicy(); }
    // The connection ended: the next attempt, or none (not allowed, or out of attempts).
    std::optional<Retry> Ended(const std::string& reason, const std::string& key, bool fromServer, TimePoint now);

private:
    std::optional<std::string> address;
    size_t attempts = 0; // Already made since the last stable connection.
    std::optional<TimePoint> joined;
};

} // namespace Volcano

#endif
