// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-protocol/src/secure_chat.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_CHAT_SIGNING_H
#define VOLCANO_CHAT_SIGNING_H

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "VarInt.hpp"
#include "models/ChatSignature.hpp"

namespace Volcano {

class ChatKeyPair;

using ProfileUuid = std::array<uint8_t, 16>;

// What a player signs besides the message's place in their chain.
struct ChatMessageBody
{
    std::string content;
    int64_t timestamp = 0; // Milliseconds since the epoch.
    int64_t salt = 0;
    std::vector<ChatSignature> lastSeen;

    // The exact bytes the signature covers.
    std::vector<uint8_t> SignedPayload(const ProfileUuid& sender, const ProfileUuid& session, int32_t index) const;

    // At most `maxUnits` UTF-16 units, which is how the protocol counts, without cutting a character in half.
    static std::string TruncateUtf16(const std::string& text, size_t maxUnits);
};

// Signs the local player's messages, each at the next link of the session's chain.
class ChatMessageEncoder
{
public:
    ChatMessageEncoder(const ProfileUuid& sender, const ProfileUuid& session) : sender(sender), session(session) {}

    // Empty if the key can't sign; the chain then stays where it was.
    std::optional<ChatSignature> Sign(const ChatKeyPair& keys, const ChatMessageBody& body);

    ProfileUuid sender;
    ProfileUuid session;
    int32_t nextIndex = 0;
};

// The acknowledgement a chat packet carries, and the signatures it stands for.
struct LastSeenUpdate
{
    int32_t offset = 0;
    std::array<uint8_t, 3> acknowledged{}; // One bit for each of the window's 20 messages, oldest first.
    uint8_t checksum = 0;
    std::vector<ChatSignature> lastSeen;

    void Write(PacketWriter& writer) const;
};

// The last 20 signed messages received, and how many came since the server was last told.
class LastSeenTracker
{
public:
    static constexpr size_t WINDOW = 20;

    // False for a repeat of the last message.
    bool AddPending(const ChatSignature& signature, bool shown);

    // Drops a deleted message that hasn't been acknowledged yet.
    void IgnorePending(const ChatSignature& signature);

    int32_t Offset() const { return offset; }
    int32_t TakeOffset();

    // Acknowledges the whole window.
    LastSeenUpdate Update();

    // Never 0, which would mean "not checked".
    static uint8_t Checksum(const std::vector<ChatSignature>& signatures);

private:
    struct Entry
    {
        ChatSignature signature;
        bool pending = true;
    };
    std::array<std::optional<Entry>, WINDOW> tracked{};
    size_t tail = 0;
    int32_t offset = 0;
    std::optional<ChatSignature> lastTracked;
};

// A signature on the wire: whole, or its place in the cache both ends keep.
struct PackedChatSignature
{
    int32_t cacheIndex = -1;
    std::optional<ChatSignature> full;

    static PackedChatSignature Read(PacketReader& reader);
};

// The 128 most recent signatures, in the same order as the server's copy.
class ChatSignatureCache
{
public:
    // Empty for a slot that holds nothing.
    std::optional<ChatSignature> Unpack(const PackedChatSignature& packed) const;

    // A message's last-seen signatures and its own go to the front, newest first; what they displace moves back.
    void Push(const std::vector<ChatSignature>& lastSeen, const std::optional<ChatSignature>& signature);

private:
    std::vector<std::optional<ChatSignature>> entries = std::vector<std::optional<ChatSignature>>(128);
};

// The signed part of a Player Chat packet, up to its unsigned content.
struct PlayerChatHeader
{
    int32_t globalIndex = 0;
    ProfileUuid sender{};
    int32_t index = 0;
    std::optional<ChatSignature> signature;
    std::string content;
    int64_t timestamp = 0;
    int64_t salt = 0;
    std::vector<PackedChatSignature> lastSeen;

    static PlayerChatHeader Read(PacketReader& reader);
};

} // namespace Volcano

#endif
