// Standalone checks for auto-reconnect (src/network/ReconnectPolicy.hpp), with Horizon's test values.
// Build: clang++ -std=c++20 -Isrc/network tests/ReconnectPolicyTests.cpp src/network/ReconnectPolicy.cpp -o ReconnectPolicyTests && ./ReconnectPolicyTests
#include <cstdio>
#include <vector>
#include "ReconnectPolicy.hpp"

using namespace Volcano;
using namespace std::chrono_literals;

static int failures = 0;
#define CHECK(condition)                                                                \
    do {                                                                                \
        if (!(condition)) {                                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                  \
            failures++;                                                                 \
        }                                                                               \
    } while (0)

static bool Allowed(const char* reason, const char* key, bool fromServer)
{
    return ReconnectPolicy::IsAllowed(reason, key, fromServer);
}

int main()
{
    const ReconnectPolicy::TimePoint now = ReconnectPolicy::Clock::now();

    // Only lost connections and shutdowns are retried.
    CHECK(Allowed("Connection reset by peer (os error 104)", "", false));
    CHECK(Allowed("Connection refused (os error 111)", "", false));
    CHECK(Allowed("Server closed", "", true));
    CHECK(Allowed("Timed out", "", true));
    CHECK(Allowed("The server is full!", "", true));
    CHECK(Allowed("Server is restarting, back soon", "", true));
    CHECK(!Allowed("Kicked by an operator", "", true));
    CHECK(!Allowed("You are banned from this server.\nReason: griefing", "", true));
    CHECK(!Allowed("You are not white-listed on this server!", "", true));
    CHECK(!Allowed("You logged in from another location", "", true));
    CHECK(!Allowed("Incompatible client! Please use 26.3", "", true));
    CHECK(!Allowed("You have been idle for too long!", "", true));
    CHECK(!Allowed("Go away", "", true));
    CHECK(!Allowed("Kicked for spamming", "", false));

    // Online-mode login failures.
    CHECK(!Allowed("Failed to log in: Invalid session (try restarting your game and the launcher)",
        "disconnect.loginFailedInfo.invalidSession", false));
    CHECK(!Allowed("Failed to log in: You are banned from playing online", "disconnect.loginFailedInfo.userBanned", false));
    CHECK(!Allowed("Failed to log in: Multiplayer is disabled. Please check your Microsoft account settings.",
        "disconnect.loginFailedInfo.insufficientPrivileges", false));
    CHECK(!Allowed("This server is in online mode.", ReconnectPolicy::KEY_NOT_SIGNED_IN, false));
    CHECK(Allowed("Failed to log in: The authentication servers are currently not reachable. Please try again.",
        "disconnect.loginFailedInfo.serversUnavailable", false));
    CHECK(Allowed("Failed to log in: Connection timed out", "", false));
    CHECK(!Allowed("Failed to verify username!", "", true));
    CHECK(Allowed("Authentication servers are down. Please try again later. Sorry!",
        "multiplayer.disconnect.authservers_down", true));

    // Keys decide whatever language the text is in; unknown keys fall back to the text.
    CHECK(Allowed("\xE6\x9C\x8D", "multiplayer.disconnect.server_shutdown", true));
    CHECK(Allowed("\xE6\x9C\x8D", "multiplayer.disconnect.server_full", true));
    CHECK(Allowed("\xE6\x9C\x8D", "multiplayer.disconnect.slow_login", true));
    CHECK(!Allowed("\xE6\x9C\x8D", "multiplayer.disconnect.kicked", true));
    CHECK(!Allowed("\xE6\x9C\x8D", "multiplayer.disconnect.banned", true));
    CHECK(!Allowed("\xE6\x9C\x8D", "multiplayer.disconnect.banned.expiration", true));
    CHECK(!Allowed("\xE6\x9C\x8D", "multiplayer.disconnect.not_whitelisted", true));
    CHECK(Allowed("Connection reset by peer (os error 104)", "made.up.key", false));
    CHECK(!Allowed("Go away", "made.up.key", true));

    {   // Attempts back off and stop, then the address is forgotten.
        ReconnectPolicy policy;
        policy.Connecting("localhost:25565");
        std::vector<int64_t> delays;
        while (auto retry = policy.Ended("Connection refused", "", false, now))
        {
            CHECK(retry->address == "localhost:25565" && retry->attempts == 5);
            CHECK(retry->attempt == static_cast<int>(delays.size()) + 1);
            delays.push_back(retry->SecondsLeft(now));
            policy.Connecting(retry->address);
        }
        CHECK((delays == std::vector<int64_t>{ 5, 10, 20, 40, 60 }));
        CHECK(!policy.Ended("Connection refused", "", false, now));
    }
    {   // A short stay does not reset the count; a minute does.
        ReconnectPolicy policy;
        for (int i = 0; i < 5; i++)
        {
            policy.Connecting("a");
            policy.Joined(now);
            CHECK(policy.Ended("Server closed", "", true, now + 5s).has_value());
        }
        policy.Connecting("a");
        policy.Joined(now);
        CHECK(!policy.Ended("Server closed", "", true, now + 5s));

        policy.Connecting("a");
        for (int i = 0; i < 3; i++)
        {
            policy.Ended("Timed out", "", true, now);
            policy.Connecting("a");
        }
        policy.Joined(now);
        auto retry = policy.Ended("Timed out", "", true, now + 60s);
        CHECK(retry && retry->attempt == 1);
    }
    {   // Kicks forget the address, and a new one starts over.
        ReconnectPolicy policy;
        policy.Connecting("a");
        CHECK(policy.Ended("Server closed", "", true, now).has_value());
        CHECK(!policy.Ended("Kicked by an operator", "", true, now));
        CHECK(!policy.Ended("Server closed", "", true, now));
        policy.Connecting("a");
        policy.Ended("Server closed", "", true, now);
        policy.Connecting("b");
        auto retry = policy.Ended("Server closed", "", true, now);
        CHECK(retry && retry->attempt == 1);
        CHECK(!ReconnectPolicy().Ended("Server closed", "", true, now));
        policy.Reset();
        CHECK(!policy.Ended("Server closed", "", true, now));
    }
    {   // The countdown rounds up.
        ReconnectPolicy::Retry retry{ "a", now + 4200ms, 2, 5 };
        CHECK(retry.SecondsLeft(now) == 5);
        CHECK(!retry.IsDue(now));
        CHECK(retry.IsDue(now + 5s));
        CHECK(retry.SecondsLeft(now + 9s) == 0);
    }

    if (failures == 0) std::printf("ReconnectPolicy: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
