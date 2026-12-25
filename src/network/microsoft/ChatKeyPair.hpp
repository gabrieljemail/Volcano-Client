// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/auth.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_NETWORK_CHAT_KEY_PAIR_H
#define VOLCANO_NETWORK_CHAT_KEY_PAIR_H

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "../models/ChatSignature.hpp"

typedef struct evp_pkey_st EVP_PKEY;

namespace Volcano {

// An account's chat keys: the private key that signs its messages, and the public key with Mojang's signature over it.
// Immutable once read. The private key stays inside: it is never logged and never written to disk.
class ChatKeyPair
{
public:
    // Reads the certificates endpoint's answer. Null if it is malformed or the two keys don't belong together.
    static std::shared_ptr<const ChatKeyPair> Parse(const std::string& json);

    // An UTC time like 2022-07-30T23:05:24.548227Z, in milliseconds since the epoch.
    static std::optional<int64_t> ParseInstant(const std::string& text);

    // SHA256withRSA. Empty if it fails or the key is too small for a chat signature.
    std::optional<ChatSignature> Sign(const std::vector<uint8_t>& payload) const;

    bool DueRefresh(int64_t nowMs) const { return refreshedAfter < nowMs; }
    bool HasExpired(int64_t nowMs) const { return expiresAt < nowMs; }

    int64_t expiresAt = 0;              // Both in milliseconds since the epoch.
    int64_t refreshedAfter = 0;
    std::vector<uint8_t> publicKey;     // X.509 DER.
    std::vector<uint8_t> keySignature;  // Mojang's, over the profile id, the expiry and the key.

private:
    std::shared_ptr<EVP_PKEY> privateKey;
};

} // namespace Volcano

#endif
