// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/network/remote_chat.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_SECURE_CHAT_H
#define VOLCANO_SECURE_CHAT_H

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>
#include "ChatSigning.hpp"
#include "CommandTree.hpp"
#include "microsoft/ChatKeyPair.hpp"

namespace Volcano {

// Where SecureChat's packets go.
class ChatOutput
{
public:
    virtual ~ChatOutput() = default;

    // Lets mods see a chat or command packet, edit it, or drop it (false).
    virtual bool Filter(int32_t packetId, std::vector<uint8_t>& payload) = 0;
    virtual void Write(int32_t packetId, const std::vector<uint8_t>& payload) = 0;
};

// The connection's side of secure chat: signs outgoing messages and signed command arguments once there are keys, and
// keeps count of the signed messages received so the server's idea of them matches. Without keys everything goes
// unsigned. The Queue methods are for any thread; everything else is the network thread's.
class SecureChat
{
public:
    // Wait for the network thread's next Flush, so packets leave in the order they were signed.
    void QueueMessage(std::string text) { Queue({ std::move(text), false }); }
    void QueueCommand(std::string command) { Queue({ std::move(command), true }); } // Without its "/".
    bool HasQueued();

    // Between Begin (Login Play) and End nothing carries over from an earlier server.
    void Begin();
    void End();
    bool IsActive() const { return active; }

    // Starts a new chat session if these are new keys, and tells the server. Null keys change nothing.
    void SetKeys(const ProfileUuid& profile, std::shared_ptr<const ChatKeyPair> newKeys, ChatOutput& output);
    bool IsSigned() const { return encoder.has_value(); }

    // Sends what is queued. `tree` says which command arguments are signed; null before the server sent one.
    void Flush(std::shared_ptr<const CommandTree> tree, ChatOutput& output);

    // Reads a Player Chat packet's signed part. Returns its signature, to pass to MarkProcessed.
    std::optional<ChatSignature> ReceivePlayerChat(const std::vector<uint8_t>& payload);

    // Counts a signed message as seen, and acknowledges once more than 64 wait.
    void MarkProcessed(const ChatSignature& signature, bool shown, ChatOutput& output);

    // Reads a Delete Chat packet: the deleted message's signature, or nothing if it isn't known.
    std::optional<ChatSignature> ReceiveDeleteChat(PacketReader& reader);

    void SendAcknowledgement(ChatOutput& output);

private:
    struct Outgoing
    {
        std::string text;
        bool command = false;
    };
    struct Packet
    {
        int32_t id = 0;
        std::vector<uint8_t> payload;
    };

    void Queue(Outgoing item);
    void Send(Outgoing item, const std::shared_ptr<const CommandTree>& tree, ChatOutput& output);
    Packet BuildMessage(const std::string& text);
    Packet BuildCommand(const std::string& command, const std::shared_ptr<const CommandTree>& tree);
    std::optional<ChatSignature> Sign(const ChatMessageBody& body);

    std::mutex queueMutex;
    std::vector<Outgoing> queue;

    bool active = false;
    std::shared_ptr<const ChatKeyPair> keys;
    std::optional<ChatMessageEncoder> encoder; // Set while there is a chat session.
    LastSeenTracker tracker;
    ChatSignatureCache signatures;
    int32_t nextGlobalIndex = 0;
};

} // namespace Volcano

#endif
