// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-protocol/src/secure_chat.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
// Standalone checks for secure chat (ChatSigning, ChatKeyPair, SecureChat, CommandWalker::SignableArguments). The key is
// made here and forgotten; the expected values are Horizon's own.
// Build: clang++ -std=c++20 -Isrc -Isrc/network -Ithird_party -I<openssl>/include tests/SecureChatTests.cpp src/network/ChatSigning.cpp
//        src/network/SecureChat.cpp src/network/CommandTree.cpp src/network/CommandWalker.cpp
//        src/network/microsoft/ChatKeyPair.cpp <openssl>/libcrypto.lib -o SecureChatTests
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <nlohmann/json.hpp>
#include "CommandWalker.hpp"
#include "Logger.hpp"
#include "PacketIds.hpp"
#include "SecureChat.hpp"

using namespace Volcano;

static int warnings = 0;
namespace Volcano::Log {
void Info(const std::string&) {}
void Warn(const std::string&) { warnings++; }
void Error(const std::string&) { warnings++; }
void Debug(const std::string&) {}
}

static int failures = 0;
#define CHECK(condition)                                                                \
    do {                                                                                \
        if (!(condition)) {                                                             \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                  \
            failures++;                                                                 \
        }                                                                               \
    } while (0)

using Bytes = std::vector<uint8_t>;

// Made outside Horizon with the private half of this key: sender 1, session 2.
static const char* const TEST_SPKI =
    "30820122300d06092a864886f70d01010105000382010f003082010a0282010100dbe0bf1391ce3498fd40343c9f6d569c76"
    "f39c0cd6fca817a5d8102aed03ed5dbf4daedc097e786a85d21fa7aea19c23266a1b560916dd027700eae45cf54f072db2f0"
    "869c19ae26aa09d5fdf96bed9d9044c4e50b4dad1ee97d552e6d4c8d599771245f9afc5b34a470705baac58a0ba2d889ad89"
    "bf7f3d9a57cfb75b3938e7388b574176bd8b43a72806df5aec4a5471acb48a9d31d34de7468f0cca70c7598734693541936f"
    "098fc04290576deaa00929e56958d5d21bdb8db4df561960ca7402501a26471f327026d078ea6b8f8cea96f0d077c175d1bf"
    "9da6fe89908551ceed1737d9bfe6c633842b4a666450edb7ab279f506695f8d87df6ee13024fab0203010001";
static const char* const SIG_0 =
    "620c7c55ef0184ebed11c2d0c6c8df7e6b75cd7a1f7f9e81b782cca33be8c23935a7a5bb2e01c924f205c1e0ab19357fc454"
    "c95b04b81bd636e588be227848ced911506554296e4a0219c7fa2d5852dd8b80d6aaa3a8b50d3ddb0afd14d5921148fdc0b8"
    "66976ebeaeb97b075ba34882c3926cd50dabe4dba3c781ae0665044745db33df7228c37abab74049862235e021c227435de4"
    "70ec1aa9023daddf5129afb7039ea482a97a0fdc8c817e9731143042e05da28be4a4362905c981c55256ceab07976a8f3590"
    "c1e7bd0bc17d2ce73a64cbe9be23ab3f9688eec4c8b90298dd087632d6c66e59f7acbda485dad2825a5f8e1f30d76ef9abc4"
    "7af0a8d7b346";
static const char* const SIG_1 =
    "9ca9c9f0ba97e0a5cc56a63025c8d5935bddde07fd065a567bdaa5157b9bc2b435128913284c80e3d22aaa4c757e0c6be026"
    "868dbe84e8a377cd188e95f826ced5fbb8cb433d29a764cfeaf8b45eb50ebaeb7ce846dd35aa3f02de974f250fc2a98519e3"
    "a8d213f1c4387e677cde131cc3b8434625b1f364fd9269a4eeb89cddb85191e159a5cea41b839298360366a715f77746503c"
    "4e1c6109cb23d152637110324f0094b9b533c90db15cc1908b8f4b6b86b94d3c76cd3e35e384c1583d22c05dda56b7c76a9b"
    "427fcdd5d1061a58494e480499562710ad2bc711c4f1f3c9321dd20ed291cbbe4f9a96f757b6ec65a544d0bbb21d9f169445"
    "39306e00b348";

static Bytes Hex(const std::string& text)
{
    Bytes bytes;
    for (size_t i = 0; i + 1 < text.size(); i += 2) bytes.push_back(static_cast<uint8_t>(std::stoi(text.substr(i, 2), nullptr, 16)));
    return bytes;
}

static ChatSignature Sig(uint8_t value) { ChatSignature s; s.fill(value); return s; }
static ProfileUuid Uuid(uint8_t last) { ProfileUuid u{}; u[15] = last; return u; }

static bool Verify(const Bytes& spki, const Bytes& payload, const ChatSignature& signature)
{
    const uint8_t* cursor = spki.data();
    EVP_PKEY* key = d2i_PUBKEY(nullptr, &cursor, static_cast<long>(spki.size()));
    EVP_MD_CTX* context = EVP_MD_CTX_new();
    bool ok = key != nullptr && EVP_DigestVerifyInit(context, nullptr, EVP_sha256(), nullptr, key) == 1
        && EVP_DigestVerify(context, signature.data(), signature.size(), payload.data(), payload.size()) == 1;
    EVP_MD_CTX_free(context);
    EVP_PKEY_free(key);
    return ok;
}

// A certificates answer around a fresh key, PKCS#8 under Mojang's "RSA" label.
static std::string Pem(const char* label, const Bytes& der)
{
    std::string base64(4 * ((der.size() + 2) / 3) + 1, '\0');
    base64.resize(static_cast<size_t>(EVP_EncodeBlock(reinterpret_cast<uint8_t*>(base64.data()), der.data(), static_cast<int>(der.size()))));
    std::string pem = std::string("-----BEGIN ") + label + "-----\n";
    for (size_t i = 0; i < base64.size(); i += 76) pem += base64.substr(i, 76) + "\n";
    return pem + "-----END " + label + "-----\n";
}

static nlohmann::json MakeCertificate(unsigned bits)
{
    EVP_PKEY* key = EVP_RSA_gen(bits);
    PKCS8_PRIV_KEY_INFO* info = EVP_PKEY2PKCS8(key);
    Bytes privateDer(static_cast<size_t>(i2d_PKCS8_PRIV_KEY_INFO(info, nullptr)));
    uint8_t* out = privateDer.data();
    i2d_PKCS8_PRIV_KEY_INFO(info, &out);
    Bytes publicDer(static_cast<size_t>(i2d_PUBKEY(key, nullptr)));
    out = publicDer.data();
    i2d_PUBKEY(key, &out);
    PKCS8_PRIV_KEY_INFO_free(info);
    EVP_PKEY_free(key);
    return { { "keyPair", { { "privateKey", Pem("RSA PRIVATE KEY", privateDer) }, { "publicKey", Pem("RSA PUBLIC KEY", publicDer) } } },
        { "publicKeySignature", "b2xk" }, { "publicKeySignatureV2", "c2ln" },
        { "expiresAt", "2022-07-30T23:05:24.548227Z" }, { "refreshedAfter", "2022-07-30T15:05:24.548227Z" } };
}

// The server's side: LastSeenMessagesValidator as Horizon has it.
struct Validator
{
    std::deque<std::optional<std::pair<ChatSignature, bool>>> tracked{ 20 };
    std::optional<ChatSignature> lastPending;

    void AddPending(const ChatSignature& s)
    {
        if (lastPending == s) return;
        tracked.push_back(std::pair(s, true));
        lastPending = s;
    }

    bool ApplyOffset(int32_t offset)
    {
        if (offset < 0 || static_cast<size_t>(offset) > tracked.size() - 20) return false;
        tracked.erase(tracked.begin(), tracked.begin() + offset);
        return true;
    }

    // Java's hash, written the way the JDK documents it rather than as the client has it.
    static uint8_t Checksum(const std::vector<ChatSignature>& seen)
    {
        int64_t sum = 1;
        for (const ChatSignature& s : seen)
        {
            int64_t hash = 1;
            for (uint8_t b : s) hash = static_cast<int32_t>(static_cast<uint32_t>(31 * hash + (b < 128 ? b : b - 256)));
            sum = static_cast<int32_t>(static_cast<uint32_t>(31 * sum + hash));
        }
        uint8_t low = static_cast<uint8_t>(sum & 0xFF);
        return low == 0 ? 1 : low;
    }

    std::optional<std::vector<ChatSignature>> Apply(int32_t offset, const std::array<uint8_t, 3>& bits, uint8_t checksum)
    {
        if (!ApplyOffset(offset) || (bits[2] & 0xF0) != 0) return std::nullopt;
        std::vector<ChatSignature> seen;
        for (size_t i = 0; i < 20; i++)
        {
            auto& entry = tracked[i];
            if ((bits[i / 8] >> (i % 8) & 1) != 0)
            {
                if (!entry) return std::nullopt;
                entry->second = false;
                seen.push_back(entry->first);
            }
            else
            {
                if (entry && !entry->second) return std::nullopt;
                entry.reset();
            }
        }
        if (checksum != 0 && checksum != Checksum(seen)) return std::nullopt;
        return seen;
    }
    std::optional<std::vector<ChatSignature>> Apply(const LastSeenUpdate& u) { return Apply(u.offset, u.acknowledged, u.checksum); }
};

struct FakeWire : ChatOutput
{
    std::vector<std::pair<int32_t, Bytes>> sent;
    std::function<bool(int32_t, Bytes&)> filter;
    bool Filter(int32_t id, Bytes& payload) override { return !filter || filter(id, payload); }
    void Write(int32_t id, const Bytes& payload) override { sent.emplace_back(id, payload); }
};

// A Player Chat packet's signed part, its last-seen signatures sent whole.
static Bytes PlayerChat(int32_t globalIndex, const std::optional<ChatSignature>& signature, const std::vector<ChatSignature>& lastSeen = {})
{
    PacketWriter w;
    w.WriteVarInt(globalIndex);
    w.WriteBytes(Uuid(9).data(), 16);
    w.WriteVarInt(0);
    w.WriteBool(signature.has_value());
    if (signature) w.WriteBytes(signature->data(), signature->size());
    w.WriteString("hi");
    w.WriteLong(5);
    w.WriteLong(6);
    w.WriteVarInt(static_cast<int32_t>(lastSeen.size()));
    for (const ChatSignature& s : lastSeen) { w.WriteVarInt(0); w.WriteBytes(s.data(), s.size()); }
    w.WriteBool(false); // No unsigned content.
    return w.Data();
}

struct SentMessage
{
    ChatMessageBody body;
    std::vector<std::pair<std::string, ChatSignature>> signatures;
    int32_t offset = 0;
    std::array<uint8_t, 3> bits{};
    uint8_t checksum = 0;
    bool whole = false; // Nothing left over.

    static SentMessage Read(int32_t id, const Bytes& payload)
    {
        PacketReader r(payload.data(), payload.size());
        SentMessage m;
        m.body.content = r.ReadString();
        m.body.timestamp = r.ReadLong();
        m.body.salt = r.ReadLong();
        int32_t count = id == PlayC2S::ChatMessage ? r.ReadBool() : r.ReadVarInt();
        for (int32_t i = 0; i < count; i++)
        {
            std::string name = id == PlayC2S::ChatMessage ? "" : r.ReadString();
            ChatSignature s;
            r.ReadBytes(s.data(), s.size());
            m.signatures.emplace_back(name, s);
        }
        m.offset = r.ReadVarInt();
        r.ReadBytes(m.bits.data(), 3);
        m.checksum = r.ReadByte();
        m.whole = r.Remaining() == 0;
        return m;
    }
};

static void PutNode(PacketWriter& w, uint8_t flags, std::vector<int32_t> children, const char* name, int parser = -1, int property = -1, int redirect = -1)
{
    w.WriteBytes(&flags, 1);
    w.WriteVarInt(static_cast<int32_t>(children.size()));
    for (int32_t child : children) w.WriteVarInt(child);
    if (redirect >= 0) w.WriteVarInt(redirect);
    if ((flags & 3) != 0) w.WriteString(name);
    if (parser >= 0) w.WriteVarInt(parser);
    if (property >= 0) { uint8_t b = static_cast<uint8_t>(property); w.WriteBytes(&b, 1); }
}

// msg <targets> <message>, shout <text>, spawn, execute run -> root.
static std::shared_ptr<const CommandTree> MakeTree()
{
    PacketWriter w;
    w.WriteVarInt(9);
    PutNode(w, 0, { 1, 4, 6, 7 }, "");
    PutNode(w, 1, { 2 }, "msg");
    PutNode(w, 2, { 3 }, "targets", static_cast<int>(CommandParser::Entity), 2);
    PutNode(w, 2 | 4, {}, "message", static_cast<int>(CommandParser::Message));
    PutNode(w, 1, { 5 }, "shout");
    PutNode(w, 2 | 4, {}, "text", static_cast<int>(CommandParser::Message));
    PutNode(w, 1 | 4, {}, "spawn");
    PutNode(w, 1, { 8 }, "execute");
    PutNode(w, 1 | 8, {}, "run", -1, -1, 0);
    w.WriteVarInt(0);
    PacketReader r(w.Data().data(), w.Data().size());
    return CommandTree::Read(r);
}

static void TestPayloadAndChecksum()
{
    ChatMessageBody body{ "h\xC3\xA9", 1700000123456, -2, { Sig(7) } };
    PacketWriter expected;
    expected.WriteInt(1);
    expected.WriteBytes(Uuid(1).data(), 16);
    expected.WriteBytes(Uuid(2).data(), 16);
    expected.WriteInt(3);
    expected.WriteLong(-2);
    expected.WriteLong(1700000123);
    expected.WriteInt(3);
    expected.WriteBytes(reinterpret_cast<const uint8_t*>("h\xC3\xA9"), 3);
    expected.WriteInt(1);
    expected.WriteBytes(Sig(7).data(), 256);
    Bytes payload = body.SignedPayload(Uuid(1), Uuid(2), 3);
    CHECK(payload.size() == 67 + 256);
    CHECK(payload == expected.Data());
    body.timestamp = -1;
    payload = body.SignedPayload(Uuid(1), Uuid(2), 3);
    CHECK(std::all_of(payload.begin() + 48, payload.begin() + 56, [](uint8_t b) { return b == 0xFF; }));

    CHECK(LastSeenTracker::Checksum({}) == 1);
    for (int i = 0; i < 256; i++)
    {
        std::vector<ChatSignature> two = { Sig(static_cast<uint8_t>(i)), Sig(static_cast<uint8_t>(i * 7)) };
        CHECK(LastSeenTracker::Checksum(two) == Validator::Checksum(two));
        CHECK(LastSeenTracker::Checksum(two) != 0);
    }

    ChatSignature first, second;
    Bytes bytes = Hex(SIG_0);
    std::copy(bytes.begin(), bytes.end(), first.begin());
    bytes = Hex(SIG_1);
    std::copy(bytes.begin(), bytes.end(), second.begin());
    ChatMessageBody hello{ "hello", 1700000000000, 7, {} }, world{ "world", 1700000001000, 8, {} };
    CHECK(Verify(Hex(TEST_SPKI), hello.SignedPayload(Uuid(1), Uuid(2), 0), first));
    CHECK(Verify(Hex(TEST_SPKI), world.SignedPayload(Uuid(1), Uuid(2), 1), second));
    CHECK(!Verify(Hex(TEST_SPKI), world.SignedPayload(Uuid(1), Uuid(2), 0), second));
    hello.content = "hellO";
    CHECK(!Verify(Hex(TEST_SPKI), hello.SignedPayload(Uuid(1), Uuid(2), 0), first));

    std::string smile = "\xF0\x9F\x98\x80", smiles;
    for (int i = 0; i < 256; i++) smiles += smile;
    CHECK(ChatMessageBody::TruncateUtf16(smiles, 256).size() == 128 * 4);
    CHECK(ChatMessageBody::TruncateUtf16(smiles, 255).size() == 127 * 4);
    CHECK(ChatMessageBody::TruncateUtf16(std::string(255, 'a') + smile, 256) == std::string(255, 'a'));
}

static void TestKeys(const nlohmann::json& certificate)
{
    auto keys = ChatKeyPair::Parse(certificate.dump());
    CHECK(keys != nullptr);
    if (keys == nullptr) return;
    CHECK(keys->expiresAt == 1659222324548);
    CHECK(keys->refreshedAfter == 1659193524548);
    CHECK((keys->keySignature == Bytes{ 's', 'i', 'g' }));
    CHECK(!keys->DueRefresh(1659193524548) && keys->DueRefresh(1659193524549));

    nlohmann::json other = MakeCertificate(2048);
    other["keyPair"]["publicKey"] = certificate["keyPair"]["publicKey"];
    CHECK(ChatKeyPair::Parse(other.dump()) == nullptr); // The keys don't match.
    for (const char* gone : { "keyPair", "publicKeySignatureV2", "expiresAt", "refreshedAfter" })
    {
        nlohmann::json broken = certificate;
        broken.erase(gone);
        CHECK(ChatKeyPair::Parse(broken.dump()) == nullptr);
    }
    CHECK(ChatKeyPair::Parse("") == nullptr);
    CHECK(ChatKeyPair::Parse("[1]") == nullptr);

    // A 1024-bit key can't make a chat signature: unsigned, not wrong.
    auto small = ChatKeyPair::Parse(MakeCertificate(1024).dump());
    CHECK(small != nullptr);
    ChatMessageEncoder encoder(Uuid(1), Uuid(2));
    ChatMessageBody body{ "original", 1700000001000, 1, { Sig(4) } };
    CHECK(small && !encoder.Sign(*small, body) && encoder.nextIndex == 0);

    for (int32_t i = 0; i < 3; i++)
    {
        auto signature = encoder.Sign(*keys, body);
        CHECK(signature && Verify(keys->publicKey, body.SignedPayload(Uuid(1), Uuid(2), i), *signature));
    }
    CHECK(encoder.nextIndex == 3);
}

static void TestTracker()
{
    LastSeenTracker tracker;
    Validator validator;
    LastSeenUpdate u = tracker.Update();
    CHECK(u.lastSeen.empty() && u.offset == 0 && u.checksum == 1);
    for (int round = 0; round < 4; round++)
    {
        for (int n = 0; n < round * 9 + 1; n++)
        {
            ChatSignature s = Sig(static_cast<uint8_t>(round * 40 + n + 1));
            validator.AddPending(s);
            CHECK(tracker.AddPending(s, true));
            CHECK(!tracker.AddPending(s, true));
        }
        u = tracker.Update();
        CHECK(validator.Apply(u) == u.lastSeen);
        CHECK(tracker.Offset() == 0);
    }
    u = tracker.Update();
    CHECK(u.lastSeen.size() == 20 && u.lastSeen.back() == Sig(3 * 40 + 28));
    CHECK((u.acknowledged == std::array<uint8_t, 3>{ 0xFF, 0xFF, 0x0F }));

    // A message not shown and a deleted pending one leave holes; a deleted one already acknowledged stays.
    LastSeenTracker holes;
    Validator server;
    for (uint8_t i = 1; i <= 3; i++) server.AddPending(Sig(i));
    holes.AddPending(Sig(1), true);
    holes.AddPending(Sig(2), false);
    holes.AddPending(Sig(3), true);
    holes.IgnorePending(Sig(3));
    CHECK(holes.Offset() == 3);
    u = holes.Update();
    CHECK(u.lastSeen == std::vector{ Sig(1) });
    CHECK(server.Apply(u) == u.lastSeen);
    holes.IgnorePending(Sig(1));
    CHECK(holes.Update().lastSeen == std::vector{ Sig(1) });
}

static void TestCache()
{
    auto at = [](const ChatSignatureCache& c, int32_t i) { return c.Unpack({ i, std::nullopt }); };
    ChatSignatureCache c;
    CHECK(c.Unpack({ -1, Sig(4) }) == Sig(4));
    CHECK(!at(c, 0));
    c.Push({ Sig(1) }, Sig(2));
    CHECK(at(c, 0) == Sig(2) && at(c, 1) == Sig(1) && !at(c, 2) && !at(c, 128) && !at(c, -2));
    ChatSignatureCache d;
    d.Push({}, Sig(1));
    d.Push({ Sig(1) }, Sig(2));
    d.Push({}, Sig(3));
    CHECK(at(d, 0) == Sig(3) && at(d, 1) == Sig(2) && at(d, 2) == Sig(1) && !at(d, 3));
}

static void TestSignableArguments(const std::shared_ptr<const CommandTree>& tree)
{
    CommandWalker walker(tree);
    auto one = [&](const char* input, const char* name, const char* value)
    {
        auto found = walker.SignableArguments(input);
        return found.size() == 1 && found[0].name == name && found[0].value == value;
    };
    CHECK(one("msg Steve hi there @a", "message", "hi there @a"));
    CHECK(one("shout hello", "text", "hello"));
    for (const char* none : { "spawn", "unknown words", "msg", "msg Steve", "msg Steve ", "execute run msg Steve hi", "" })
    {
        CHECK(walker.SignableArguments(none).empty());
    }
    CHECK(CommandWalker(nullptr).SignableArguments("msg Steve hi").empty());
}

static void TestSession(const nlohmann::json& certificate, const std::shared_ptr<const CommandTree>& tree)
{
    std::shared_ptr<const ChatKeyPair> keys = ChatKeyPair::Parse(certificate.dump());
    SecureChat chat;
    FakeWire wire;
    Validator server;
    int32_t globalIndex = 0;
    auto receive = [&](uint8_t value, bool shown = true)
    {
        server.AddPending(Sig(value));
        auto signature = chat.ReceivePlayerChat(PlayerChat(globalIndex++, Sig(value)));
        CHECK(signature == Sig(value));
        if (signature) chat.MarkProcessed(*signature, shown, wire);
    };
    auto send = [&](const char* text, bool command = false)
    {
        wire.sent.clear();
        command ? chat.QueueCommand(text) : chat.QueueMessage(text);
        CHECK(chat.HasQueued());
        chat.Flush(tree, wire);
        CHECK(!chat.HasQueued());
        if (wire.sent.empty() || wire.sent[0].first == PlayC2S::ChatCommand) return SentMessage{};
        return SentMessage::Read(wire.sent[0].first, wire.sent[0].second);
    };

    // Without keys: unsigned, but the update still satisfies the server.
    chat.Begin();
    receive(1);
    SentMessage m = send("plain");
    CHECK(wire.sent.size() == 1 && wire.sent[0].first == PlayC2S::ChatMessage && m.whole);
    CHECK(m.body.content == "plain" && m.signatures.empty() && m.offset == 1);
    CHECK(server.Apply(m.offset, m.bits, m.checksum) == std::vector{ Sig(1) });
    m = send("msg Steve hi there", true);
    CHECK(wire.sent[0].first == PlayC2S::ChatCommandSigned && m.whole && m.signatures.empty());
    CHECK(server.Apply(m.offset, m.bits, m.checksum).has_value());

    // Keys: one Chat Session Update, laid out as the server reads it.
    wire.sent.clear();
    chat.SetKeys(Uuid(1), nullptr, wire);
    CHECK(wire.sent.empty() && !chat.IsSigned());
    chat.SetKeys(Uuid(1), keys, wire);
    chat.SetKeys(Uuid(1), keys, wire);
    CHECK(wire.sent.size() == 1 && wire.sent[0].first == PlayC2S::ChatSessionUpdate && chat.IsSigned());
    ProfileUuid session{};
    {
        PacketReader r(wire.sent[0].second.data(), wire.sent[0].second.size());
        r.ReadBytes(session.data(), 16);
        CHECK(r.ReadLong() == keys->expiresAt);
        Bytes key(static_cast<size_t>(r.ReadVarInt()));
        r.ReadBytes(key.data(), key.size());
        Bytes signature(static_cast<size_t>(r.ReadVarInt()));
        r.ReadBytes(signature.data(), signature.size());
        CHECK(key == keys->publicKey && signature == keys->keySignature && r.Remaining() == 0);
        CHECK((session[6] & 0xF0) == 0x40 && (session[8] & 0xC0) == 0x80);
    }

    // What the server verifies: its own idea of what was seen, and the next link of the chain.
    int32_t link = 0;
    auto verify = [&](SentMessage& sent, size_t signature, const std::string& content)
    {
        ChatMessageBody body = sent.body;
        body.content = content;
        return signature < sent.signatures.size()
            && Verify(keys->publicKey, body.SignedPayload(Uuid(1), session, link++), sent.signatures[signature].second);
    };
    auto accept = [&](SentMessage& sent)
    {
        auto seen = server.Apply(sent.offset, sent.bits, sent.checksum);
        CHECK(seen.has_value() && sent.whole);
        if (seen) sent.body.lastSeen = *seen;
    };
    receive(2);
    receive(3, false); // Dropped by a mod: counted, not seen.
    m = send("h\xC3\xA9llo");
    accept(m);
    CHECK((m.body.lastSeen == std::vector{ Sig(1), Sig(2) }));
    CHECK(verify(m, 0, "h\xC3\xA9llo"));

    m = send("msg Steve psst you", true);
    accept(m);
    CHECK(wire.sent[0].first == PlayC2S::ChatCommandSigned && m.body.content == "msg Steve psst you");
    CHECK(m.signatures.size() == 1 && m.signatures[0].first == "message" && verify(m, 0, "psst you"));

    send("spawn", true);
    CHECK(wire.sent[0].first == PlayC2S::ChatCommand && wire.sent[0].second == (Bytes{ 5, 's', 'p', 'a', 'w', 'n' }));

    // A dropped message leaves no gap, in the chain or in the count.
    receive(4);
    wire.filter = [](int32_t, Bytes&) { return false; };
    send("dropped");
    CHECK(wire.sent.empty());

    // Text a mod changed is what gets signed.
    wire.filter = [](int32_t, Bytes& payload) { payload[1] = 'j'; return true; };
    m = send("hello");
    wire.filter = nullptr;
    accept(m);
    CHECK(m.offset == 1 && m.body.content == "jello" && verify(m, 0, "jello"));

    // More than 64 unacknowledged messages are acknowledged on their own.
    wire.sent.clear();
    for (int i = 0; i < 64; i++) receive(static_cast<uint8_t>(10 + i));
    CHECK(wire.sent.empty());
    receive(100);
    CHECK(wire.sent.size() == 1 && wire.sent[0].first == PlayC2S::MessageAcknowledgement && wire.sent[0].second == Bytes{ 65 });
    CHECK(server.ApplyOffset(65));
    m = send("after");
    accept(m);
    CHECK(m.offset == 0 && m.body.lastSeen.size() == 20 && verify(m, 0, "after"));

    // Delete Chat by cache index: 1 + the newest message's place. Pending, so it is forgotten.
    receive(101);
    CHECK(warnings == 0);
    Bytes deletion{ 1 };
    PacketReader r(deletion.data(), deletion.size());
    CHECK(chat.ReceiveDeleteChat(r) == Sig(101));
    m = send("last");
    accept(m);
    CHECK(m.body.lastSeen.back() == Sig(100) && verify(m, 0, "last"));

    // Start Configuration: the rest is acknowledged, then everything starts over.
    receive(102);
    wire.sent.clear();
    chat.SendAcknowledgement(wire);
    chat.SendAcknowledgement(wire);
    CHECK(wire.sent.size() == 1 && wire.sent[0].second == Bytes{ 1 });
    chat.End();
    CHECK(!chat.IsActive() && !chat.IsSigned());
    chat.Begin();
    m = send("fresh");
    CHECK(m.signatures.empty() && m.offset == 0 && m.checksum == 1 && (m.bits == std::array<uint8_t, 3>{}));
}

int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    try
    {
        nlohmann::json certificate = MakeCertificate(2048);
        std::shared_ptr<const CommandTree> tree = MakeTree();
        TestPayloadAndChecksum();
        TestKeys(certificate);
        TestTracker();
        TestCache();
        TestSignableArguments(tree);
        TestSession(certificate, tree);
    }
    catch (const std::exception& e)
    {
        std::printf("FAILED with an exception: %s\n", e.what());
        failures++;
    }
    std::printf(failures == 0 ? "All secure chat checks passed.\n" : "%d checks failed.\n", failures);
    return failures == 0 ? 0 : 1;
}
