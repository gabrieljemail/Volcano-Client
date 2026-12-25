// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/auth.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "ProfileKeys.hpp"
#include "../../Logger.hpp"
#include "../../platform/OS.hpp"
#include <optional>

namespace Volcano {

namespace
{
constexpr const char* CERTIFICATES_URL = "https://api.minecraftservices.com/player/certificates";
constexpr auto RETRY_INTERVAL = std::chrono::hours(1);

int64_t NowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}
} // namespace

ProfileKeys::ProfileKeys(MSAccountManager* accountsIn)
    : accounts(accountsIn), worker([this](std::stop_token stopToken) { Run(stopToken); })
{}

ProfileKeys::~ProfileKeys()
{
    worker.request_stop();
    wake.notify_all();
    if (worker.joinable()) worker.join();
}

void ProfileKeys::Prepare(const LoginSession& login, bool joining)
{
    {
        std::lock_guard<std::mutex> lock(mutex);
        Entry& entry = entries[login.uuid];
        auto now = std::chrono::steady_clock::now();
        if (entry.fetching || (!joining && now < entry.nextTry)) return;
        entry.nextTry = now + RETRY_INTERVAL;
        if (entry.current != nullptr && !entry.current->DueRefresh(NowMs())) return;
        entry.fetching = true;
        queue.push_back(login);
    }
    wake.notify_one();
}

std::shared_ptr<const ChatKeyPair> ProfileKeys::Get(const ProfileId& profile)
{
    std::lock_guard<std::mutex> lock(mutex);
    auto it = entries.find(profile);
    if (it == entries.end() || it->second.current == nullptr || it->second.current->HasExpired(NowMs())) return nullptr;
    return it->second.current;
}

void ProfileKeys::Run(std::stop_token stopToken)
{
    while (!stopToken.stop_requested())
    {
        LoginSession login;
        {
            std::unique_lock<std::mutex> lock(mutex);
            wake.wait(lock, stopToken, [this] { return !queue.empty(); });
            if (stopToken.stop_requested()) return;
            login = std::move(queue.front());
            queue.pop_front();
        }

        std::string error;
        std::shared_ptr<const ChatKeyPair> pair = Fetch(login, error);
        if (pair == nullptr) Log::Warn("[AUTH] No chat keys for " + login.username + ": " + error + " Chat goes out unsigned unless older keys are still valid.");
        else Log::Info("[AUTH] Chat keys ready for " + login.username + ".");

        std::lock_guard<std::mutex> lock(mutex);
        Entry& entry = entries[login.uuid];
        entry.fetching = false;
        if (pair != nullptr) entry.current = std::move(pair);
    }
}

std::shared_ptr<const ChatKeyPair> ProfileKeys::Fetch(const LoginSession& login, std::string& error)
{
    // A session can outlast the token it joined with, so take a fresh one while the account is still the selected one.
    std::string token = login.accessToken;
    if (accounts != nullptr)
    {
        std::string ignored;
        std::optional<LoginSession> fresh = accounts->AcquireSession(ignored);
        if (fresh.has_value() && fresh->uuid == login.uuid) token = fresh->accessToken;
    }

    int status = 0;
    std::vector<uint8_t> body;
    if (!Platform::OS::HttpRequest("POST", CERTIFICATES_URL, { "Authorization: Bearer " + token,
            "Content-Type: application/json; charset=utf-8", "Accept: application/json" }, "", status, body, error))
    {
        return nullptr;
    }
    if (status != 200)
    {
        error = "Mojang answered " + std::to_string(status) + ".";
        return nullptr;
    }
    std::shared_ptr<const ChatKeyPair> pair = ChatKeyPair::Parse(std::string(body.begin(), body.end()));
    if (pair == nullptr) error = "Mojang's answer couldn't be read.";
    return pair;
}

} // namespace Volcano
