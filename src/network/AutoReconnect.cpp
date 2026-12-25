#include "AutoReconnect.hpp"
#include <variant>
#include "../Config.hpp"
#include "../Logger.hpp"

namespace Volcano {

bool AutoReconnect::IsEnabled() const
{
    return config != nullptr && std::get<bool>(config->Get(CONFIG_KEY, false));
}

void AutoReconnect::OnConnecting(const std::string& newAddress)
{
    policy.Connecting(newAddress);
    retry.reset();
    address = newAddress;
    joined = false;
}

void AutoReconnect::OnJoined()
{
    if (joined || address.empty()) return;
    joined = true;
    policy.Joined(Clock::now());
}

void AutoReconnect::OnLeft()
{
    Cancel();
    address.clear();
}

void AutoReconnect::OnEnded(const DisconnectReason& reason)
{
    retry.reset();
    if (address.empty()) return;
    if (!IsEnabled())
    {
        policy.Reset();
        return;
    }
    retry = policy.Ended(reason.text, reason.key, reason.fromServer, Clock::now());
    if (retry.has_value())
    {
        Log::Info("[NET] Reconnecting to " + retry->address + " in " + std::to_string(retry->SecondsLeft(Clock::now()))
            + " s (attempt " + std::to_string(retry->attempt) + " of " + std::to_string(retry->attempts) + ").");
    }
}

void AutoReconnect::Cancel()
{
    policy.Reset();
    retry.reset();
}

} // namespace Volcano
