// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/auth.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_NETWORK_PROFILE_KEYS_H
#define VOLCANO_NETWORK_PROFILE_KEYS_H

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include "ChatKeyPair.hpp"
#include "MSAccountManager.hpp"

namespace Volcano {

// The chat keys of the accounts that have joined a server this run, fetched from Mojang on a worker thread and kept in
// memory only. Every method is safe from any thread and returns at once.
class ProfileKeys
{
public:
    using ProfileId = std::array<uint8_t, 16>;

    explicit ProfileKeys(MSAccountManager* accounts);
    ~ProfileKeys();

    // Fetches the account's keys if there are none or they are due a refresh. Tries once an hour, or on every join.
    void Prepare(const LoginSession& login, bool joining);

    // The keys fetched so far; null before that and once they have expired.
    std::shared_ptr<const ChatKeyPair> Get(const ProfileId& profile);

private:
    struct Entry
    {
        std::shared_ptr<const ChatKeyPair> current;
        bool fetching = false;
        std::chrono::steady_clock::time_point nextTry{};
    };

    void Run(std::stop_token stopToken);
    std::shared_ptr<const ChatKeyPair> Fetch(const LoginSession& login, std::string& error);

    MSAccountManager* accounts;
    std::mutex mutex; // Guards entries and queue.
    std::condition_variable_any wake;
    std::map<ProfileId, Entry> entries;
    std::deque<LoginSession> queue;
    std::jthread worker;
};

} // namespace Volcano

#endif
