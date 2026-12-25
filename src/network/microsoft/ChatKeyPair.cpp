// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/auth.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "ChatKeyPair.hpp"
#include "../Base64.hpp"
#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <chrono>
#include <cstdio>

namespace Volcano {

namespace
{
using Json = nlohmann::json;

std::string StringAt(const Json& root, const char* pointer)
{
    Json::json_pointer at(pointer);
    return root.contains(at) && root[at].is_string() ? root[at].get<std::string>() : std::string();
}

// The base64 between a PEM block's armour lines. Mojang labels PKCS#8 as "RSA PRIVATE KEY", so OpenSSL's own PEM reader
// would take it for the wrong format.
std::vector<uint8_t> PemDer(const std::string& pem)
{
    std::string body;
    size_t at = 0;
    while (at < pem.size())
    {
        size_t end = pem.find('\n', at);
        if (end == std::string::npos) end = pem.size();
        if (pem.compare(at, 5, "-----") != 0) body.append(pem, at, end - at);
        at = end + 1;
    }
    return Base64Decode(body);
}

std::shared_ptr<EVP_PKEY> Own(EVP_PKEY* key)
{
    return key != nullptr ? std::shared_ptr<EVP_PKEY>(key, EVP_PKEY_free) : nullptr;
}
} // namespace

std::optional<int64_t> ChatKeyPair::ParseInstant(const std::string& text)
{
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0, read = 0;
    if (std::sscanf(text.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d%n", &year, &month, &day, &hour, &minute, &second, &read) != 6)
    {
        return std::nullopt;
    }

    size_t at = static_cast<size_t>(read);
    int64_t millis = 0;
    if (at < text.size() && text[at] == '.')
    {
        int digits = 0;
        for (at++; at < text.size() && text[at] >= '0' && text[at] <= '9'; at++, digits++)
        {
            if (digits < 3) millis = millis * 10 + (text[at] - '0');
        }
        for (; digits < 3; digits++) millis *= 10;
    }
    if (at + 1 != text.size() || text[at] != 'Z') return std::nullopt;

    std::chrono::year_month_day date{ std::chrono::year(year), std::chrono::month(static_cast<unsigned>(month)),
        std::chrono::day(static_cast<unsigned>(day)) };
    if (!date.ok() || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 60) return std::nullopt;
    int64_t days = std::chrono::sys_days(date).time_since_epoch().count();
    return ((days * 24 + hour) * 60 + minute) * 60000 + second * 1000 + millis;
}

std::shared_ptr<const ChatKeyPair> ChatKeyPair::Parse(const std::string& text)
{
    Json root = Json::parse(text, nullptr, false);
    if (!root.is_object()) return nullptr;

    auto pair = std::make_shared<ChatKeyPair>();
    std::vector<uint8_t> privateDer = PemDer(StringAt(root, "/keyPair/privateKey"));
    const uint8_t* cursor = privateDer.data();
    pair->privateKey = Own(d2i_AutoPrivateKey(nullptr, &cursor, static_cast<long>(privateDer.size())));

    pair->publicKey = PemDer(StringAt(root, "/keyPair/publicKey"));
    cursor = pair->publicKey.data();
    std::shared_ptr<EVP_PKEY> publicKey = Own(d2i_PUBKEY(nullptr, &cursor, static_cast<long>(pair->publicKey.size())));
    if (pair->privateKey == nullptr || publicKey == nullptr) return nullptr;
    if (EVP_PKEY_eq(pair->privateKey.get(), publicKey.get()) != 1) return nullptr;

    // V2 also covers the profile id, and is the one servers check.
    pair->keySignature = Base64Decode(StringAt(root, "/publicKeySignatureV2"));
    std::optional<int64_t> expires = ParseInstant(StringAt(root, "/expiresAt"));
    std::optional<int64_t> refreshed = ParseInstant(StringAt(root, "/refreshedAfter"));
    if (pair->keySignature.empty() || !expires || !refreshed) return nullptr;
    pair->expiresAt = *expires;
    pair->refreshedAfter = *refreshed;
    return pair;
}

std::optional<ChatSignature> ChatKeyPair::Sign(const std::vector<uint8_t>& payload) const
{
    ChatSignature signature{};
    if (privateKey == nullptr || EVP_PKEY_get_size(privateKey.get()) != static_cast<int>(signature.size())) return std::nullopt;

    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    size_t length = signature.size();
    bool ok = context != nullptr && EVP_DigestSignInit(context.get(), nullptr, EVP_sha256(), nullptr, privateKey.get()) > 0
        && EVP_DigestSign(context.get(), signature.data(), &length, payload.data(), payload.size()) > 0
        && length == signature.size();
    return ok ? std::optional(signature) : std::nullopt;
}

} // namespace Volcano
