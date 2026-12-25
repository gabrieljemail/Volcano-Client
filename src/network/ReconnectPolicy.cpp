// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/reconnect.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "ReconnectPolicy.hpp"
#include <algorithm>
#include <cctype>
#include <initializer_list>

namespace Volcano {

namespace {

// Kicks, bans, whitelists, version refusals and refusals of the account's session.
constexpr std::initializer_list<const char*> NEVER_WORDS = {
    "ban", "kick", "white-list", "whitelist", "incompatible", "outdated", "another location", "online mode",
    "invalid server address", "invalid session", "multiplayer is disabled", "failed to verify username",
    "microsoft account",
};

// The server going away for a while.
constexpr std::initializer_list<const char*> RETRY_WORDS = {
    "server closed", "timed out", "the server is full", "took too long to log in", "authentication servers", "restart",
};

// The same as the keys those texts carry. Matched as prefixes: "banned" covers "banned.expiration".
constexpr std::initializer_list<const char*> NEVER_KEYS = {
    "multiplayer.disconnect.banned",
    "multiplayer.disconnect.ip_banned",
    "multiplayer.disconnect.kicked",
    "multiplayer.disconnect.not_whitelisted",
    "multiplayer.disconnect.incompatible",
    "multiplayer.disconnect.outdated_client",
    "multiplayer.disconnect.outdated_server",
    "multiplayer.disconnect.duplicate_login",
    "multiplayer.disconnect.unverified_username",
    ReconnectPolicy::KEY_INVALID_SESSION,
    "disconnect.loginFailedInfo.insufficientPrivileges",
    "disconnect.loginFailedInfo.userBanned",
    ReconnectPolicy::KEY_NOT_SIGNED_IN,
};

constexpr std::initializer_list<const char*> RETRY_KEYS = {
    "multiplayer.disconnect.server_shutdown",
    "multiplayer.disconnect.server_full",
    "multiplayer.disconnect.slow_login",
    "multiplayer.disconnect.authservers_down",
    ReconnectPolicy::KEY_SESSION_SERVERS_DOWN,
    "disconnect.timeout",
};

bool StartsWithAny(const std::string& key, std::initializer_list<const char*> prefixes)
{
    return std::any_of(prefixes.begin(), prefixes.end(), [&](const char* prefix) { return key.rfind(prefix, 0) == 0; });
}

bool ContainsAny(const std::string& text, std::initializer_list<const char*> words)
{
    return std::any_of(words.begin(), words.end(),
        [&](const char* word) { return text.find(word) != std::string::npos; });
}

} // namespace

int64_t ReconnectPolicy::Retry::SecondsLeft(TimePoint now) const
{
    return now >= at ? 0 : std::chrono::ceil<std::chrono::seconds>(at - now).count();
}

bool ReconnectPolicy::IsAllowed(const std::string& reason, const std::string& key, bool fromServer)
{
    if (key == "disconnect.loginFailedInfo" || StartsWithAny(key, NEVER_KEYS)) return false;
    if (StartsWithAny(key, RETRY_KEYS)) return true;

    std::string lower = reason;
    std::transform(lower.begin(), lower.end(), lower.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ContainsAny(lower, NEVER_WORDS)) return false;
    return !fromServer || ContainsAny(lower, RETRY_WORDS);
}

void ReconnectPolicy::Connecting(const std::string& newAddress)
{
    if (address != newAddress)
    {
        address = newAddress;
        attempts = 0;
    }
    joined.reset();
}

std::optional<ReconnectPolicy::Retry> ReconnectPolicy::Ended(const std::string& reason, const std::string& key,
    bool fromServer, TimePoint now)
{
    if (joined.has_value() && now - *joined >= STABLE) attempts = 0;
    joined.reset();
    if (!address.has_value()) return std::nullopt;
    if (!IsAllowed(reason, key, fromServer) || attempts >= DELAYS.size())
    {
        Reset();
        return std::nullopt;
    }

    Retry retry;
    retry.address = *address;
    retry.at = now + std::chrono::seconds(DELAYS[attempts]);
    retry.attempt = static_cast<int>(++attempts);
    retry.attempts = static_cast<int>(DELAYS.size());
    return retry;
}

} // namespace Volcano
