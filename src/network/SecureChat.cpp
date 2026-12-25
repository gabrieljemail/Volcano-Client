// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/network/remote_chat.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "SecureChat.hpp"
#include "CommandWalker.hpp"
#include "PacketIds.hpp"
#include "../Logger.hpp"
#include <openssl/rand.h>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace Volcano {

namespace {

constexpr int32_t ACKNOWLEDGE_AFTER = 64;
constexpr size_t MAX_MESSAGE_UNITS = 256;

template<size_t N>
std::array<uint8_t, N> RandomBytes()
{
    std::array<uint8_t, N> bytes{};
    if (RAND_bytes(bytes.data(), static_cast<int>(N)) != 1) throw std::runtime_error("No random bytes for secure chat");
    return bytes;
}

int64_t RandomSalt()
{
    std::array<uint8_t, 8> bytes = RandomBytes<8>();
    int64_t salt;
    std::memcpy(&salt, bytes.data(), sizeof(salt));
    return salt;
}

ProfileUuid RandomUuid()
{
    ProfileUuid uuid = RandomBytes<16>();
    uuid[6] = static_cast<uint8_t>((uuid[6] & 0x0Fu) | 0x40u); // Version 4.
    uuid[8] = static_cast<uint8_t>((uuid[8] & 0x3Fu) | 0x80u); // RFC 4122 variant.
    return uuid;
}

int64_t NowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace

void SecureChat::Queue(Outgoing item)
{
    std::lock_guard<std::mutex> lock(queueMutex);
    queue.push_back(std::move(item));
}

bool SecureChat::HasQueued()
{
    std::lock_guard<std::mutex> lock(queueMutex);
    return !queue.empty();
}

void SecureChat::Begin()
{
    End();
    active = true;
}

void SecureChat::End()
{
    active = false;
    keys.reset();
    encoder.reset();
    tracker = LastSeenTracker();
    signatures = ChatSignatureCache();
    nextGlobalIndex = 0;
    std::lock_guard<std::mutex> lock(queueMutex);
    queue.clear();
}

void SecureChat::SetKeys(const ProfileUuid& profile, std::shared_ptr<const ChatKeyPair> newKeys, ChatOutput& output)
{
    if (newKeys == nullptr || newKeys == keys) return;
    keys = std::move(newKeys);
    encoder.emplace(profile, RandomUuid());

    PacketWriter writer;
    writer.WriteBytes(encoder->session.data(), encoder->session.size());
    writer.WriteLong(keys->expiresAt);
    writer.WriteVarInt(static_cast<int32_t>(keys->publicKey.size()));
    writer.WriteBytes(keys->publicKey.data(), keys->publicKey.size());
    writer.WriteVarInt(static_cast<int32_t>(keys->keySignature.size()));
    writer.WriteBytes(keys->keySignature.data(), keys->keySignature.size());
    output.Write(PlayC2S::ChatSessionUpdate, writer.Data());
    Log::Info("[NET] Chat session started; messages are signed.");
}

void SecureChat::Flush(std::shared_ptr<const CommandTree> tree, ChatOutput& output)
{
    std::vector<Outgoing> pending;
    {
        std::lock_guard<std::mutex> lock(queueMutex);
        pending.swap(queue);
    }
    for (Outgoing& item : pending) Send(std::move(item), tree, output);
}

void SecureChat::Send(Outgoing item, const std::shared_ptr<const CommandTree>& tree, ChatOutput& output)
{
    const LastSeenTracker trackerBefore = tracker;
    const std::optional<ChatMessageEncoder> encoderBefore = encoder;
    auto build = [&] { return item.command ? BuildCommand(item.text, tree) : BuildMessage(item.text); };
    auto undo = [&]
    {
        tracker = trackerBefore;
        encoder = encoderBefore;
    };

    Packet packet = build();
    std::vector<uint8_t> payload = packet.payload;
    if (!output.Filter(packet.id, payload))
    {
        undo(); // The server never sees it, so it must not leave a gap in the chain.
        return;
    }
    if (payload != packet.payload)
    {
        // A mod changed it: sign the text it left. Both packets start with it.
        undo();
        try
        {
            item.text = PacketReader(payload.data(), payload.size()).ReadString();
        }
        catch (const std::exception& e)
        {
            Log::Error(std::string("[NET] Dropped a chat packet a mod left unreadable: ") + e.what());
            return;
        }
        packet = build();
    }
    output.Write(packet.id, packet.payload);
}

SecureChat::Packet SecureChat::BuildMessage(const std::string& text)
{
    LastSeenUpdate update = tracker.Update();
    ChatMessageBody body{ ChatMessageBody::TruncateUtf16(text, MAX_MESSAGE_UNITS), NowMs(), RandomSalt(), update.lastSeen };
    std::optional<ChatSignature> signature = Sign(body);

    PacketWriter writer;
    writer.WriteString(body.content);
    writer.WriteLong(body.timestamp);
    writer.WriteLong(body.salt);
    writer.WriteBool(signature.has_value());
    if (signature.has_value()) writer.WriteBytes(signature->data(), signature->size());
    update.Write(writer);
    return { PlayC2S::ChatMessage, writer.Data() };
}

// A command with message arguments has each of them signed, all with the same time, salt and last-seen messages.
SecureChat::Packet SecureChat::BuildCommand(const std::string& command, const std::shared_ptr<const CommandTree>& tree)
{
    PacketWriter writer;
    writer.WriteString(command);
    std::vector<SignableArgument> arguments = CommandWalker(tree).SignableArguments(command);
    if (arguments.empty()) return { PlayC2S::ChatCommand, writer.Data() };

    LastSeenUpdate update = tracker.Update();
    ChatMessageBody body{ "", NowMs(), RandomSalt(), update.lastSeen };
    std::vector<std::pair<std::string, ChatSignature>> signedArguments;
    for (const SignableArgument& argument : arguments)
    {
        body.content = argument.value;
        if (auto signature = Sign(body)) signedArguments.emplace_back(argument.name, *signature);
    }

    writer.WriteLong(body.timestamp);
    writer.WriteLong(body.salt);
    writer.WriteVarInt(static_cast<int32_t>(signedArguments.size()));
    for (const auto& [name, signature] : signedArguments)
    {
        writer.WriteString(name);
        writer.WriteBytes(signature.data(), signature.size());
    }
    update.Write(writer);
    return { PlayC2S::ChatCommandSigned, writer.Data() };
}

std::optional<ChatSignature> SecureChat::Sign(const ChatMessageBody& body)
{
    if (!encoder.has_value()) return std::nullopt;
    std::optional<ChatSignature> signature = encoder->Sign(*keys, body);
    if (!signature.has_value()) Log::Error("[NET] Couldn't sign a chat message; it goes out unsigned.");
    return signature;
}

std::optional<ChatSignature> SecureChat::ReceivePlayerChat(const std::vector<uint8_t>& payload)
{
    PlayerChatHeader header;
    try
    {
        PacketReader reader(payload.data(), payload.size());
        header = PlayerChatHeader::Read(reader);
    }
    catch (const std::exception& e)
    {
        Log::Error(std::string("[NET] Failed to read a Player Chat Message's signature: ") + e.what());
        return std::nullopt;
    }

    if (header.globalIndex != nextGlobalIndex)
    {
        Log::Warn("[NET] Player chat out of order: expected index " + std::to_string(nextGlobalIndex) + ", got "
            + std::to_string(header.globalIndex) + ".");
    }
    nextGlobalIndex = header.globalIndex + 1;

    std::vector<ChatSignature> lastSeen;
    for (const PackedChatSignature& packed : header.lastSeen)
    {
        if (auto signature = signatures.Unpack(packed)) lastSeen.push_back(*signature);
        else Log::Warn("[NET] Player chat names a signature this client doesn't have.");
    }
    signatures.Push(lastSeen, header.signature);
    return header.signature;
}

void SecureChat::MarkProcessed(const ChatSignature& signature, bool shown, ChatOutput& output)
{
    if (tracker.AddPending(signature, shown) && tracker.Offset() > ACKNOWLEDGE_AFTER) SendAcknowledgement(output);
}

std::optional<ChatSignature> SecureChat::ReceiveDeleteChat(PacketReader& reader)
{
    std::optional<ChatSignature> signature = signatures.Unpack(PackedChatSignature::Read(reader));
    if (signature.has_value()) tracker.IgnorePending(*signature);
    else Log::Warn("[NET] Delete Chat names a signature this client doesn't have.");
    return signature;
}

void SecureChat::SendAcknowledgement(ChatOutput& output)
{
    int32_t offset = tracker.TakeOffset();
    if (offset <= 0) return;
    PacketWriter writer;
    writer.WriteVarInt(offset);
    output.Write(PlayC2S::MessageAcknowledgement, writer.Data());
}

} // namespace Volcano
