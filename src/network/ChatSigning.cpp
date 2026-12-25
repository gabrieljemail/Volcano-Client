// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-protocol/src/secure_chat.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "ChatSigning.hpp"
#include "microsoft/ChatKeyPair.hpp"
#include <algorithm>
#include <deque>
#include <limits>
#include <stdexcept>
#include <utility>

namespace Volcano {

std::vector<uint8_t> ChatMessageBody::SignedPayload(const ProfileUuid& sender, const ProfileUuid& session, int32_t index) const
{
    int64_t seconds = timestamp / 1000 - (timestamp % 1000 < 0 ? 1 : 0);

    PacketWriter writer;
    writer.WriteInt(1); // Version.
    writer.WriteBytes(sender.data(), sender.size());
    writer.WriteBytes(session.data(), session.size());
    writer.WriteInt(index);
    writer.WriteLong(salt);
    writer.WriteLong(seconds);
    writer.WriteInt(static_cast<int32_t>(content.size()));
    writer.WriteBytes(reinterpret_cast<const uint8_t*>(content.data()), content.size());
    writer.WriteInt(static_cast<int32_t>(lastSeen.size()));
    for (const ChatSignature& signature : lastSeen) writer.WriteBytes(signature.data(), signature.size());
    return writer.Data();
}

std::string ChatMessageBody::TruncateUtf16(const std::string& text, size_t maxUnits)
{
    size_t units = 0;
    size_t at = 0;
    while (at < text.size())
    {
        uint8_t lead = static_cast<uint8_t>(text[at]);
        size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        units += length == 4 ? 2 : 1;
        if (units > maxUnits) break;
        at = std::min(at + length, text.size());
    }
    return text.substr(0, at);
}

std::optional<ChatSignature> ChatMessageEncoder::Sign(const ChatKeyPair& keys, const ChatMessageBody& body)
{
    if (nextIndex == std::numeric_limits<int32_t>::max()) return std::nullopt;
    std::optional<ChatSignature> signature = keys.Sign(body.SignedPayload(sender, session, nextIndex));
    if (signature.has_value()) nextIndex++;
    return signature;
}

void LastSeenUpdate::Write(PacketWriter& writer) const
{
    writer.WriteVarInt(offset);
    writer.WriteBytes(acknowledged.data(), acknowledged.size());
    writer.WriteBytes(&checksum, 1);
}

bool LastSeenTracker::AddPending(const ChatSignature& signature, bool shown)
{
    if (lastTracked == signature) return false;
    lastTracked = signature;
    tracked[tail] = shown ? std::optional(Entry{ signature, true }) : std::nullopt;
    tail = (tail + 1) % WINDOW;
    offset++;
    return true;
}

void LastSeenTracker::IgnorePending(const ChatSignature& signature)
{
    for (std::optional<Entry>& entry : tracked)
    {
        if (entry.has_value() && entry->pending && entry->signature == signature)
        {
            entry.reset();
            return;
        }
    }
}

int32_t LastSeenTracker::TakeOffset()
{
    return std::exchange(offset, 0);
}

LastSeenUpdate LastSeenTracker::Update()
{
    LastSeenUpdate update;
    update.offset = TakeOffset();
    for (size_t i = 0; i < WINDOW; i++)
    {
        std::optional<Entry>& entry = tracked[(tail + i) % WINDOW];
        if (!entry.has_value()) continue;
        update.acknowledged[i / 8] |= static_cast<uint8_t>(1u << (i % 8));
        update.lastSeen.push_back(entry->signature);
        entry->pending = false;
    }
    update.checksum = Checksum(update.lastSeen);
    return update;
}

// Java's List.hashCode over Arrays.hashCode of each signature, cut to a byte.
uint8_t LastSeenTracker::Checksum(const std::vector<ChatSignature>& signatures)
{
    uint32_t sum = 1;
    for (const ChatSignature& signature : signatures)
    {
        uint32_t hash = 1;
        for (uint8_t byte : signature) hash = hash * 31 + static_cast<uint32_t>(static_cast<int8_t>(byte));
        sum = sum * 31 + hash;
    }
    uint8_t low = static_cast<uint8_t>(sum);
    return low == 0 ? 1 : low;
}

PackedChatSignature PackedChatSignature::Read(PacketReader& reader)
{
    PackedChatSignature packed;
    packed.cacheIndex = reader.ReadVarInt() - 1;
    if (packed.cacheIndex == -1)
    {
        packed.full.emplace();
        reader.ReadBytes(packed.full->data(), packed.full->size());
    }
    return packed;
}

std::optional<ChatSignature> ChatSignatureCache::Unpack(const PackedChatSignature& packed) const
{
    if (packed.full.has_value()) return packed.full;
    if (packed.cacheIndex < 0 || static_cast<size_t>(packed.cacheIndex) >= entries.size()) return std::nullopt;
    return entries[static_cast<size_t>(packed.cacheIndex)];
}

void ChatSignatureCache::Push(const std::vector<ChatSignature>& lastSeen, const std::optional<ChatSignature>& signature)
{
    std::deque<ChatSignature> queue(lastSeen.begin(), lastSeen.end());
    if (signature.has_value()) queue.push_back(*signature);
    const std::vector<ChatSignature> added(queue.begin(), queue.end());

    for (std::optional<ChatSignature>& slot : entries)
    {
        if (queue.empty()) break;
        std::optional<ChatSignature> old = std::exchange(slot, queue.back());
        queue.pop_back();
        if (old.has_value() && std::find(added.begin(), added.end(), *old) == added.end()) queue.push_front(*old);
    }
}

PlayerChatHeader PlayerChatHeader::Read(PacketReader& reader)
{
    PlayerChatHeader header;
    header.globalIndex = reader.ReadVarInt();
    reader.ReadBytes(header.sender.data(), header.sender.size());
    header.index = reader.ReadVarInt();
    if (reader.ReadBool())
    {
        header.signature.emplace();
        reader.ReadBytes(header.signature->data(), header.signature->size());
    }
    header.content = reader.ReadString();
    header.timestamp = reader.ReadLong();
    header.salt = reader.ReadLong();

    int32_t count = reader.ReadVarInt();
    if (count < 0 || count > static_cast<int32_t>(LastSeenTracker::WINDOW)) throw std::runtime_error("Bad last seen count");
    for (int32_t i = 0; i < count; i++) header.lastSeen.push_back(PackedChatSignature::Read(reader));
    return header;
}

} // namespace Volcano
