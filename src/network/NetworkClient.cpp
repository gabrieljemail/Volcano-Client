#include <condition_variable>
#include <deque>
#include "NetworkClient.hpp"
#include "VarInt.hpp"
#include "SlotSkipper.hpp"
#include "../inventory/ItemRegistry.hpp"
#include "PacketIds.hpp"
#include "NetworkStats.hpp"
#include "../renderer/entity/models/EntityMotion.hpp"
#include <thread>
#include "TextComponent.hpp"
#include "ChatTypes.hpp"
#include "CommandWalker.hpp"
#include "SecureChat.hpp"
#include "SkinFetcher.hpp"
#include "microsoft/ProfileKeys.hpp"
#include "Uuid.hpp"
#include "models/ChatEvent.hpp"
#include "models/PacketEvent.hpp"
#include "../Logger.hpp"
#include "../ModLoader.hpp"
#include "../TickLoop.hpp"
#include "../RideController.hpp"
#include "../PistonSimulator.hpp"
#include "../MapManager.hpp"
#include "AdvancementTracker.hpp"
#include "RecipeUnlocks.hpp"
#include "ReconnectPolicy.hpp"
#include "../ServerSwitchTransition.hpp"
#include "../audio/EntitySounds.hpp"
#include "../interaction/CombatSounds.hpp"
#include "../renderer/terrain/ChunkParser.hpp"
#include "../renderer/terrain/DimensionTypes.hpp"
#include "../renderer/BiomeRegistry.hpp"
#include "../renderer/blockentity/SignText.hpp"
#include "../dialog/DialogManager.hpp"
#include "../resources/ServerPacks.hpp"
#include "NBT.hpp"
#include "../renderer/terrain/models/BlockRegistry.hpp"
#include "../renderer/gui/models/Chat.hpp"
#include "../renderer/gui/models/HudState.hpp"
#include "../renderer/gui/hud/PvpTracker.hpp"
#include "../renderer/entity/models/Entity.hpp"
#include "../renderer/entity/models/EntityRegistry.hpp"
#include "../renderer/entity/ItemPickups.hpp"
#include "../audio/ServerSounds.hpp"
#include "../renderer/particle/ParticleSystem.hpp"
#include <glm/gtc/constants.hpp>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <optional>
#include <sstream>
#include <unordered_set>
#include <fstream>

namespace Volcano {

namespace {

// Tells mods a chat message arrived (CHAT_RECEIVED): sender and message flattened to plain text.
// Numeric NBT value as a double (the registry writes colors as ints and temperature as a float, but a data pack
// could use any numeric type).
std::optional<double> NbtNumber(const NBT::TagCompound& compound, const char* key)
{
    auto it = compound.find(key);
    if (it == compound.end()) return std::nullopt;
    const NBT::TagValue& value = it->second.value;
    if (auto* v = std::get_if<int8_t>(&value)) return *v;
    if (auto* v = std::get_if<int16_t>(&value)) return *v;
    if (auto* v = std::get_if<int32_t>(&value)) return *v;
    if (auto* v = std::get_if<int64_t>(&value)) return static_cast<double>(*v);
    if (auto* v = std::get_if<float>(&value)) return *v;
    if (auto* v = std::get_if<double>(&value)) return *v;
    return std::nullopt;
}

// One anonymous (nameless, network format) NBT value off the reader, as JSON. Null for an empty one.
nlohmann::json ReadAnonymousNbtJson(PacketReader& reader)
{
    auto tagType = static_cast<NBT::TagType>(reader.ReadByte());
    if (tagType == NBT::TagType::End) return nullptr;
    std::string buffer(reinterpret_cast<const char*>(reader.Cursor()), reader.Remaining());
    std::istringstream stream(buffer, std::ios::binary);
    NBT::Tag tag(tagType, NBT::ReadPayload(stream, tagType));
    auto consumed = stream.tellg();
    reader.Skip(consumed < 0 ? buffer.size() : static_cast<size_t>(consumed));
    return Dialogs::NbtToJson(tag);
}

// Reads the body of a minecraft:dialog registry packet (after its identifier). Entries of vanilla dialogs come
// without data and are read from the bundled data pack when they are first needed (DialogManager).
void ReadDialogRegistry(PacketReader& reader)
{
    try {
        int32_t count = reader.ReadVarInt();
        if (count < 0 || count > 4096) throw std::runtime_error("implausible dialog count " + std::to_string(count));
        std::vector<std::pair<std::string, nlohmann::json>> entries;
        for (int32_t i = 0; i < count; i++) {
            std::string name = reader.ReadString();
            nlohmann::json json = nullptr;
            if (reader.ReadBool()) json = ReadAnonymousNbtJson(reader);
            entries.emplace_back(std::move(name), std::move(json));
        }
        Dialogs::DialogManager::Instance().SetRegistry(entries);
    } catch (const std::exception& e) {
        Log::Warn(std::string("Couldn't read the dialog registry: ") + e.what());
    }
}

// Show Dialog / Clear Dialog, which both states send. `holder` is play state's registry-or-inline encoding.
void HandleShowDialog(PacketReader& reader, bool holder)
{
    try {
        std::shared_ptr<const Dialogs::Dialog> dialog;
        int32_t id = holder ? reader.ReadVarInt() : 0;
        if (id == 0) dialog = Dialogs::ParseDialog(ReadAnonymousNbtJson(reader));
        else dialog = Dialogs::DialogManager::Instance().FindById(id - 1);
        if (dialog == nullptr) {
            Log::Warn("[DIALOG] Show Dialog names a dialog this client doesn't have (registry id " + std::to_string(id - 1) + ").");
            return;
        }
        Dialogs::DialogManager::Instance().QueueShow(std::move(dialog), Dialogs::Source::Server);
    } catch (const std::exception& e) {
        Log::Warn(std::string("[DIALOG] Couldn't read Show Dialog: ") + e.what());
    }
}

// Add Resource Pack, which both states send. The answers go out in the state the offer arrived in.
void HandleAddResourcePack(PacketReader& reader, Application* state, bool configuration)
{
    try {
        ServerPacks::Offer offer;
        reader.ReadBytes(offer.uuid.data(), offer.uuid.size());
        offer.url = reader.ReadString();
        offer.hash = reader.ReadString();
        reader.ReadBool(); // Forced: the server acts on our answer either way.
        if (reader.ReadBool()) ReadAnonymousNbtJson(reader); // The prompt isn't shown.

        auto respond = [state, uuid = offer.uuid, configuration](ServerPacks::Result result) {
            std::shared_ptr<Connection> connection = state->activeConnection.load();
            if (connection == nullptr) return;
            PacketWriter writer;
            writer.WriteBytes(uuid.data(), uuid.size());
            writer.WriteVarInt(static_cast<int32_t>(result));
            if (configuration) connection->QueueConfigurationPacket(ConfigC2S::ResourcePackResponse, writer.Data());
            else connection->QueuePacket(PlayC2S::ResourcePackResponse, writer.Data());
        };

        if (!std::get<bool>(state->config->Get("Network.ServerResourcePacks", true))) {
            respond(ServerPacks::Result::Declined);
            return;
        }
        ServerPacks::Add(state->config->ResolvePath("serverpacks"), offer, respond);
    } catch (const std::exception& e) {
        Log::Warn(std::string("[PACK] Couldn't read Add Resource Pack: ") + e.what());
    }
}

void HandleRemoveResourcePack(PacketReader& reader)
{
    try {
        std::optional<ServerPacks::Uuid> uuid;
        if (reader.ReadBool()) {
            ServerPacks::Uuid id;
            reader.ReadBytes(id.data(), id.size());
            uuid = id;
        }
        ServerPacks::Remove(uuid);
    } catch (const std::exception& e) {
        Log::Warn(std::string("[PACK] Couldn't read Remove Resource Pack: ") + e.what());
    }
}

const NBT::TagCompound* NbtCompound(const NBT::TagCompound& compound, const char* key)
{
    auto it = compound.find(key);
    if (it == compound.end()) return nullptr;
    auto* inner = std::get_if<std::unique_ptr<NBT::TagCompound>>(&it->second.value);
    return inner != nullptr ? inner->get() : nullptr;
}

// A biome's environment attributes for the fog under water. Colors are "#rrggbb"; a distance is a number, or a
// multiplier of the default.
WaterFog ReadWaterFog(const NBT::TagCompound& biome)
{
    WaterFog fog;
    const NBT::TagCompound* attributes = NbtCompound(biome, "attributes");
    if (attributes == nullptr) return fog;

    auto color = attributes->find("minecraft:visual/water_fog_color");
    if (color != attributes->end()) {
        auto* text = std::get_if<std::string>(&color->second.value);
        if (text != nullptr && text->size() == 7 && text->front() == '#') {
            fog.color = static_cast<uint32_t>(std::strtoul(text->c_str() + 1, nullptr, 16)) & 0xFFFFFFu;
        } else if (auto number = NbtNumber(*attributes, "minecraft:visual/water_fog_color")) {
            fog.color = static_cast<uint32_t>(static_cast<int64_t>(*number)) & 0xFFFFFFu;
        }
    }
    constexpr const char* DISTANCE = "minecraft:visual/water_fog_end_distance";
    if (auto blocks = NbtNumber(*attributes, DISTANCE)) {
        fog.distanceScale = static_cast<float>(*blocks) / 96.0f;
    } else if (const NBT::TagCompound* change = NbtCompound(*attributes, DISTANCE)) {
        auto argument = NbtNumber(*change, "argument");
        auto modifier = change->find("modifier");
        auto* name = modifier != change->end() ? std::get_if<std::string>(&modifier->second.value) : nullptr;
        if (argument && name != nullptr && *name == "multiply") fog.distanceScale = static_cast<float>(*argument);
    }
    return fog;
}

// Reads the body of a minecraft:worldgen/biome registry packet (after its identifier): the entries in id order,
// which is the order chunks refer to biomes by. Only the fields that decide the biome's colors are kept.
void ReadBiomeRegistry(PacketReader& reader)
{
    constexpr int32_t MAX_BIOMES = 4096;
    try {
        int32_t count = reader.ReadVarInt();
        if (count < 0 || count > MAX_BIOMES) throw std::runtime_error("implausible biome count " + std::to_string(count));

        std::vector<BiomeInfo> biomes;
        biomes.reserve(static_cast<size_t>(count));
        for (int32_t i = 0; i < count; i++) {
            BiomeInfo info;
            info.name = reader.ReadString();
            bool hasData = reader.ReadBool();
            // Vanilla biomes arrive without data because we told the server we know the vanilla pack.
            if (!hasData) { FillVanillaBiome(info); biomes.push_back(std::move(info)); continue; }

            auto tagType = static_cast<NBT::TagType>(reader.ReadByte());
            std::string buffer(reinterpret_cast<const char*>(reader.Cursor()), reader.Remaining());
            std::istringstream stream(buffer, std::ios::binary);
            NBT::TagValue root = NBT::ReadPayload(stream, tagType);
            reader.Skip(static_cast<size_t>(stream.tellg()));

            auto* compound = std::get_if<std::unique_ptr<NBT::TagCompound>>(&root);
            if (compound == nullptr || *compound == nullptr) { FillVanillaBiome(info); biomes.push_back(std::move(info)); continue; }

            if (auto v = NbtNumber(**compound, "temperature")) info.temperature = static_cast<float>(*v);
            if (auto v = NbtNumber(**compound, "downfall")) info.downfall = static_cast<float>(*v);
            if (auto v = NbtNumber(**compound, "has_precipitation")) info.hasPrecipitation = *v != 0.0;

            auto effects = (*compound)->find("effects");
            if (effects != (*compound)->end()) {
                if (auto* inner = std::get_if<std::unique_ptr<NBT::TagCompound>>(&effects->second.value); inner && *inner) {
                    if (auto v = NbtNumber(**inner, "grass_color")) info.grassColor = static_cast<int32_t>(*v);
                    if (auto v = NbtNumber(**inner, "foliage_color")) info.foliageColor = static_cast<int32_t>(*v);
                    if (auto v = NbtNumber(**inner, "dry_foliage_color")) info.dryFoliageColor = static_cast<int32_t>(*v);
                    if (auto v = NbtNumber(**inner, "water_color")) info.waterColor = static_cast<int32_t>(*v);
                    auto modifier = (**inner).find("grass_color_modifier");
                    if (modifier != (**inner).end()) {
                        if (auto* name = std::get_if<std::string>(&modifier->second.value)) info.grassModifier = *name;
                    }
                }
            }
            info.waterFog = ReadWaterFog(**compound);
            biomes.push_back(std::move(info));
        }
        BiomeRegistry::Set(biomes);
    } catch (const std::exception& e) {
        // The rest of the packet is skipped by the caller's `continue`; chunks then tint as plains.
        Log::Warn(std::string("Couldn't read the biome registry: ") + e.what());
    }
}

// The minecraft:dimension_type registry: how tall each dimension is, which decides how many sections a chunk
// packet holds. Entries come in the order Login Play and Respawn number them by.
void ReadDimensionTypeRegistry(PacketReader& reader)
{
    constexpr int32_t MAX_DIMENSION_TYPES = 1024;
    DimensionTypes::Begin();
    try {
        int32_t count = reader.ReadVarInt();
        if (count < 0 || count > MAX_DIMENSION_TYPES) throw std::runtime_error("implausible dimension type count " + std::to_string(count));

        for (int32_t i = 0; i < count; i++) {
            std::string name = reader.ReadString();
            bool hasData = reader.ReadBool();
            // Vanilla dimension types arrive without data because we told the server we know the vanilla pack.
            if (!hasData) { DimensionTypes::Add(name, std::nullopt); continue; }

            auto tagType = static_cast<NBT::TagType>(reader.ReadByte());
            std::string buffer(reinterpret_cast<const char*>(reader.Cursor()), reader.Remaining());
            std::istringstream stream(buffer, std::ios::binary);
            NBT::TagValue root = NBT::ReadPayload(stream, tagType);
            reader.Skip(static_cast<size_t>(stream.tellg()));

            std::optional<DimensionExtent> extent;
            auto* compound = std::get_if<std::unique_ptr<NBT::TagCompound>>(&root);
            if (compound != nullptr && *compound != nullptr) {
                auto minY = NbtNumber(**compound, "min_y");
                auto height = NbtNumber(**compound, "height");
                if (minY && height) extent = DimensionExtent{ static_cast<int>(*minY), static_cast<int>(*height) };
            }
            DimensionTypes::Add(name, extent);
        }
    } catch (const std::exception& e) {
        // Entries read so far stay; a Login Play or Respawn naming a later one keeps the overworld's height.
        Log::Warn(std::string("Couldn't read the dimension type registry: ") + e.what());
    }
}

// The minecraft:chat_type registry, which says how Player Chat and Disguised Chat lines are laid out.
void ReadChatTypeRegistry(PacketReader& reader)
{
    ChatTypes::Begin();
    try {
        int32_t count = reader.ReadVarInt();
        if (count < 0 || count > 1024) throw std::runtime_error("implausible chat type count " + std::to_string(count));
        for (int32_t i = 0; i < count; i++) {
            std::string name = reader.ReadString();
            nlohmann::json json = nullptr;
            if (reader.ReadBool()) json = ReadAnonymousNbtJson(reader);
            ChatTypes::Add(name, json);
        }
    } catch (const std::exception& e) {
        Log::Warn(std::string("Couldn't read the chat type registry: ") + e.what());
    }
}

// The minecraft:sound_event registry, in the order sound packets number it by. Only the names and an entry's
// optional "range" (fixed audible range in blocks) are kept.
void ReadSoundEventRegistry(PacketReader& reader)
{
    constexpr int32_t MAX_SOUNDS = 8192;
    try {
        int32_t count = reader.ReadVarInt();
        if (count < 0 || count > MAX_SOUNDS) throw std::runtime_error("implausible sound count " + std::to_string(count));

        std::vector<ServerSounds::SoundEventEntry> entries;
        entries.reserve(static_cast<size_t>(count));
        for (int32_t i = 0; i < count; i++) {
            ServerSounds::SoundEventEntry entry;
            entry.name = reader.ReadString();
            if (reader.ReadBool()) {
                auto tagType = static_cast<NBT::TagType>(reader.ReadByte());
                std::string buffer(reinterpret_cast<const char*>(reader.Cursor()), reader.Remaining());
                std::istringstream stream(buffer, std::ios::binary);
                NBT::TagValue root = NBT::ReadPayload(stream, tagType);
                reader.Skip(static_cast<size_t>(stream.tellg()));
                auto* compound = std::get_if<std::unique_ptr<NBT::TagCompound>>(&root);
                if (compound != nullptr && *compound != nullptr) {
                    if (auto v = NbtNumber(**compound, "range")) entry.range = static_cast<float>(*v);
                }
            }
            entries.push_back(std::move(entry));
        }
        ServerSounds::SetRegistry(entries);
    } catch (const std::exception& e) {
        Log::Warn(std::string("Couldn't read the sound event registry: ") + e.what());
    }
}

// A chat message's type: the registry id plus one. A type sent inline reads as 0, which no line layout is known for.
int32_t ReadChatType(PacketReader& reader)
{
    constexpr int32_t MAX_PARAMETERS = 64;
    int32_t id = reader.ReadVarInt();
    if (id != 0) return id;
    for (int i = 0; i < 2; i++) { // The chat layout, then the narrator's.
        reader.ReadString(); // Translation key.
        int32_t count = reader.ReadVarInt();
        if (count < 0 || count > MAX_PARAMETERS) throw std::runtime_error("implausible chat type parameter count");
        for (int32_t p = 0; p < count; p++) reader.ReadVarInt();
        ReadAnonymousNbtJson(reader); // Style.
    }
    return id;
}

// SecureChat's packets, written straight to the socket. NETWORK THREAD ONLY.
class ChatWire : public ChatOutput
{
public:
    explicit ChatWire(Connection& connection) : connection(connection) {}

    bool Filter(int32_t packetId, std::vector<uint8_t>& payload) override
    {
        PacketEvent event{ PacketEvent::Direction::SERVERBOUND, packetId, payload };
        return PacketEvents::Dispatch(event);
    }

    void Write(int32_t packetId, const std::vector<uint8_t>& payload) override { connection.SendPacket(packetId, payload); }

private:
    Connection& connection;
};

// A chat line's event: the sender and text, and the line as the server's chat type lays it out when it is known.
ChatEvent MakeChatEvent(int32_t chatType, std::vector<ChatSegment> sender, std::vector<ChatSegment> message,
    const std::vector<ChatSegment>* target)
{
    ChatEvent event;
    if (auto line = ChatTypes::Decorate(chatType, sender, message, target)) event.display = std::move(*line);
    event.sender = std::move(sender);
    event.message = std::move(message);
    return event;
}

void FireChatReceived(Application* state, const ChatEvent& event)
{
    if (state->modLoader == nullptr || !state->modLoader->HasHandlers(EventType::CHAT_RECEIVED)) return;

    std::string text;
    if (!event.display.empty())
    {
        text = PlainText(event.display);
    }
    else if (!event.sender.empty())
    {
        text += "<";
        for (const ChatSegment& segment : event.sender) text += segment.text;
        text += "> ";
    }
    if (event.display.empty())
        for (const ChatSegment& segment : event.message) text += segment.text;

    VC_EventData data{ sizeof(VC_EventData), text.c_str(), 0, 0, 0, 0 };
    state->modLoader->Fire(EventType::CHAT_RECEIVED, &data);
}

// Matches Java's UUID.nameUUIDFromBytes("OfflinePlayer:<name>"), which is
// what vanilla uses to derive an offline-mode account's UUID: MD5 of the
// UTF-8 name bytes, then force the version (3) and variant bits per RFC
// 4122 §4.3. An offline-mode server recomputes/overrides this from the
// submitted username anyway, but the Login Start packet still requires a
// well-formed 16-byte UUID field to be present.
std::array<uint8_t, 16> OfflineUuidFromUsername(const std::string& username)
{
    std::string input = "OfflinePlayer:" + username;

    std::array<uint8_t, 16> digest{};
    unsigned int digestLen = 0;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_md5(), nullptr);
    EVP_DigestUpdate(ctx, input.data(), input.size());
    EVP_DigestFinal_ex(ctx, digest.data(), &digestLen);
    EVP_MD_CTX_free(ctx);

    digest[6] = (digest[6] & 0x0Fu) | 0x30u; // version 3
    digest[8] = (digest[8] & 0x3Fu) | 0x80u; // RFC 4122 variant
    return digest;
}

// Minecraft's server hash: SHA-1 of the server id, shared secret and public key, printed as Java's signed BigInteger
// (so a leading 1 bit makes it a negative number, written with a minus sign and no leading zeros).
std::string MinecraftServerHash(const std::string& serverId, const std::array<uint8_t, 16>& secret,
    const std::vector<uint8_t>& publicKey)
{
    uint8_t digest[20]{};
    unsigned int digestLength = 0;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha1(), nullptr);
    EVP_DigestUpdate(ctx, serverId.data(), serverId.size());
    EVP_DigestUpdate(ctx, secret.data(), secret.size());
    EVP_DigestUpdate(ctx, publicKey.data(), publicKey.size());
    EVP_DigestFinal_ex(ctx, digest, &digestLength);
    EVP_MD_CTX_free(ctx);

    bool negative = (digest[0] & 0x80u) != 0;
    if (negative)
    {
        int carry = 1;
        for (int i = 19; i >= 0; i--)
        {
            int value = (~digest[i] & 0xFF) + carry;
            digest[i] = static_cast<uint8_t>(value & 0xFF);
            carry = value >> 8;
        }
    }

    static const char* hex = "0123456789abcdef";
    std::string text;
    for (uint8_t byte : digest)
    {
        text += hex[byte >> 4];
        text += hex[byte & 15];
    }
    size_t firstDigit = text.find_first_not_of('0');
    text = firstDigit == std::string::npos ? "0" : text.substr(firstDigit);
    return negative ? "-" + text : text;
}

// RSA with PKCS#1 v1.5 padding against the server's DER public key, as the login encryption handshake requires.
std::vector<uint8_t> RsaEncrypt(const std::vector<uint8_t>& publicKeyDer, const uint8_t* data, size_t size)
{
    const uint8_t* cursor = publicKeyDer.data();
    EVP_PKEY* key = d2i_PUBKEY(nullptr, &cursor, static_cast<long>(publicKeyDer.size()));
    if (key == nullptr) throw std::runtime_error("The server's public key is unreadable");

    EVP_PKEY_CTX* ctx = EVP_PKEY_CTX_new(key, nullptr);
    std::vector<uint8_t> out;
    size_t outLength = 0;
    bool ok = ctx != nullptr && EVP_PKEY_encrypt_init(ctx) > 0
        && EVP_PKEY_CTX_set_rsa_padding(ctx, RSA_PKCS1_PADDING) > 0
        && EVP_PKEY_encrypt(ctx, nullptr, &outLength, data, size) > 0;
    if (ok)
    {
        out.resize(outLength);
        ok = EVP_PKEY_encrypt(ctx, out.data(), &outLength, data, size) > 0;
        out.resize(outLength);
    }
    EVP_PKEY_CTX_free(ctx);
    EVP_PKEY_free(key);
    if (!ok) throw std::runtime_error("Couldn't encrypt the login handshake");
    return out;
}

// Minecraft packs yaw/pitch as a signed byte spanning a full 360 degrees
// (256 steps per turn). entity.vert/entity_textured.vert's shared yaw
// rotation matrix computes world forward as (sin(yaw), 0, cos(yaw)) for a
// mesh's local +Z - the mirror image of Minecraft's own convention
// (forward = (-sin(yaw), 0, cos(yaw)), verified against
// Entity.calculateViewVector in resources/minecraft-code). Every shape's
// mesh (QuadrupedModel, PigModel, CowModel, and EntityJsonModel's humanoid
// path via its own 180-degree flip) is authored consistently against that
// shader convention, not vanilla's real one, so patching the shader (or any
// one mesh) would just move the mirroring elsewhere. Negating here instead
// feeds the whole already-self-consistent rendering pipeline the angle that
// makes its output match vanilla's real facing direction, without touching
// the shader or any mesh.
// A pitch byte in radians, positive looking down as Minecraft's xRot is.
float PitchByteToRadians(int8_t angleByte)
{
    return static_cast<float>(angleByte) * (glm::pi<float>() / 128.0f);
}

float AngleByteToRadians(int8_t angleByte)
{
    return static_cast<float>(-angleByte) * (glm::pi<float>() / 128.0f);
}

// Puts an entity where the server says it is. A simulated entity (items,
// arrows, ...) keeps its own flight and fades any real difference out as a
// correction, rather than snapping to the position the server sent a few
// ticks ago.
void SetServerPosition(Entity& entity, const glm::vec3& serverPosition, std::chrono::steady_clock::time_point now)
{
    entity.serverPosition = serverPosition;
    if (!entity.simulated) {
        // Blend from where the entity is drawn now, so a packet that lands mid-blend doesn't make it jump; a far
        // move (a teleport) has no blend at all.
        glm::vec3 drawn = entity.InterpolatedPosition(now);
        entity.previousPosition = glm::length(drawn - serverPosition) > 8.0f ? serverPosition : drawn;
        entity.position = serverPosition;
        entity.lastUpdateTime = now;
        return;
    }

    if (glm::length(serverPosition - entity.position) < 0.6f) return; // The simulation is close enough.
    entity.correction = entity.InterpolatedPosition(now) - serverPosition;
    entity.correctionTime = now;
    entity.previousPosition = entity.position = serverPosition;
    entity.interpSeconds = 1.0f / 20.0f;
    entity.lastUpdateTime = now;
}

void MoveServerPosition(Entity& entity, const glm::vec3& delta, std::chrono::steady_clock::time_point now)
{
    SetServerPosition(entity, (entity.simulated ? entity.serverPosition : entity.position) + delta, now);
}

// Minecraft's LpVec3
glm::vec3 ReadLpVec3(PacketReader& reader)
{
    uint8_t lowest = reader.ReadByte();
    if (lowest == 0) return glm::vec3(0.0f);

    uint8_t middle = reader.ReadByte();
    uint64_t highest = static_cast<uint32_t>(reader.ReadInt());
    uint64_t packed = (highest << 16) | (static_cast<uint64_t>(middle) << 8) | lowest;

    uint64_t scale = lowest & 3u;
    if ((lowest & 4u) != 0) scale |= static_cast<uint64_t>(static_cast<uint32_t>(reader.ReadVarInt())) << 2;

    auto unpack = [](uint64_t value) {
        return std::min(static_cast<double>(value & 32767u), 32766.0) * 2.0 / 32766.0 - 1.0;
    };
    double s = static_cast<double>(scale);
    return glm::vec3(static_cast<float>(unpack(packed >> 3) * s),
                     static_cast<float>(unpack(packed >> 18) * s),
                     static_cast<float>(unpack(packed >> 33) * s));
}

// Attribute ids as Update Attributes sends them
constexpr std::array<const char*, 35> ATTRIBUTE_NAMES = {
    "generic.armor", "generic.armor_toughness", "generic.attack_damage", "generic.attack_knockback",
    "generic.attack_speed", "player.block_break_speed", "player.block_interaction_range", "burning_time",
    "camera_distance", "explosion_knockback_resistance", "player.entity_interaction_range",
    "generic.fall_damage_multiplier", "generic.flying_speed", "generic.follow_range", "generic.gravity",
    "generic.jump_strength", "generic.knockback_resistance", "generic.luck", "generic.max_absorption",
    "generic.max_health", "player.mining_efficiency", "generic.movement_efficiency", "generic.movement_speed",
    "generic.oxygen_bonus", "generic.safe_fall_distance", "generic.scale", "player.sneaking_speed",
    "zombie.spawn_reinforcements", "generic.step_height", "submerged_mining_speed", "sweeping_damage_ratio",
    "tempt_range", "water_movement_efficiency", "waypoint_transmit_range", "waypoint_receive_range",
};

// Update Entity Position packets encode movement as a fixed-point delta:
// 1/4096th of a block per unit, in a signed short (matches vanilla's own
// (currentX*32 - prevX*32)*128 encoding, which inverts to value/4096.0).
float FixedDeltaToBlocks(int16_t delta)
{
    return static_cast<float>(delta) / 4096.0f;
}

// x, y, z as three f64. Read as separate statements: the order a call's arguments are evaluated in is
// unspecified, and this compiler (MSVC conventions) does the last first, which once swapped x and z and sent every
// synced mob thousands of blocks away. Never read more than once inside one call's arguments.
glm::vec3 ReadVec3(PacketReader& reader)
{
    float x = static_cast<float>(reader.ReadDouble());
    float y = static_cast<float>(reader.ReadDouble());
    float z = static_cast<float>(reader.ReadDouble());
    return glm::vec3(x, y, z);
}

// Debug trace for entity position bugs. Turn on with "Debug.EntityTrace": true
// in settings.json; each line is one entity update with the raw packet bytes,
// the parsed numbers, the entity's position before/after, and the local
// player's position and camera yaw at that moment.
bool EntityTraceEnabled(Application* state)
{
    static const bool enabled = std::get<bool>(state->config->Get("Debug.EntityTrace", false));
    return enabled;
}

// Debug.EntityTraceNear: the same trace, for entities within NEAR_TRACE_BLOCKS of the player only
constexpr float NEAR_TRACE_BLOCKS = 8.0f;

bool EntityTraceNearEnabled(Application* state)
{
    static const bool enabled = std::get<bool>(state->config->Get("Debug.EntityTraceNear", false));
    return enabled;
}

// Drops every riding link that names `id`, before that entity is erased.
// Caller holds entitiesMutex.
void UnlinkRider(Application* state, uint32_t id)
{
    if (state->ridingEntityId.load() == static_cast<int32_t>(id)) state->ridingEntityId.store(-1);

    Entity* entity = state->FindEntity(id);
    if (entity == nullptr) return;

    for (uint32_t passengerId : entity->passengers)
    {
        if (Entity* passenger = state->FindEntity(passengerId)) passenger->vehicleId = -1;
    }
    if (entity->vehicleId >= 0)
    {
        if (Entity* vehicle = state->FindEntity(static_cast<uint32_t>(entity->vehicleId)))
        {
            std::erase(vehicle->passengers, id);
        }
    }
}

void TraceEntity(Application* state, const char* label, int32_t packetId,
                 const std::vector<uint8_t>& payload, uint32_t entityId,
                 const std::string& parsed, glm::vec3 before, glm::vec3 after)
{
    if (!EntityTraceEnabled(state))
    {
        if (!EntityTraceNearEnabled(state) || !state->player) return;
        // Near either end of the move, so a jump away from the player is logged too.
        glm::vec3 p = state->player->GetPosition();
        if (glm::distance(p, before) > NEAR_TRACE_BLOCKS && glm::distance(p, after) > NEAR_TRACE_BLOCKS) return;
    }

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(3) << "[ENTDBG] " << label << " id=0x" << std::hex << packetId
        << std::dec << " entity=" << entityId << " parsed{" << parsed << "} before=("
        << before.x << "," << before.y << "," << before.z << ") after=("
        << after.x << "," << after.y << "," << after.z << ")";
    if (state->player)
    {
        glm::vec3 p = state->player->GetPosition();
        oss << " player=(" << p.x << "," << p.y << "," << p.z << ") camYaw=" << state->player->camera.GetYaw();
    }
    oss << " hex=" << std::hex << std::setfill('0');
    for (uint8_t byte : payload) oss << std::setw(2) << static_cast<int>(byte);
    Log::Info(oss.str());
}

// One parsed protocol Slot (see resources/minecraft-data/.../protocol.json's
// "Slot" type) plus whether the reader's position can still be trusted for
// whatever comes after it in the packet.
struct ParsedSlot {
    ItemStack item;
    // False only if SlotSkipper couldn't skip this Slot's data components
    // (protocol.json missing, or an unknown/malformed component). The
    // post-1.20.5 encoding has no length prefix around a component payload,
    // so the reader's position is then untrusted and a caller reading more
    // than one Slot must stop after this one. item.itemId/count are correct
    // either way.
    bool complete = true;
};

ParsedSlot ReadItemStack(PacketReader& reader)
{
    ParsedSlot result;

    int32_t count = reader.ReadVarInt();
    if (count == 0) return result; // Empty slot

    result.item.itemId = reader.ReadVarInt();
    result.item.count = static_cast<uint8_t>(std::clamp(count, 0, 255));

    int32_t addedComponentCount = reader.ReadVarInt();
    int32_t removedComponentCount = reader.ReadVarInt();
    if (addedComponentCount == 0 && removedComponentCount == 0) return result;

    SlotSkipper& skipper = SlotSkipper::Instance();
    SlotComponentValues values;
    result.complete = skipper.SkipComponents(reader, addedComponentCount, removedComponentCount, values);
    result.item.damage = values.damage;
    result.item.maxDamage = values.maxDamage;
    result.item.glint = values.glintOverride >= 0 ? values.glintOverride == 1 : values.enchanted;
    result.item.mapId = values.mapId;
    if (!values.itemModel.empty()) {
        // A model that is some other item's draws as that item; a model only a resource pack defines isn't known here.
        int32_t modelItem = ItemRegistry::LookupId(values.itemModel);
        if (modelItem > 0 && modelItem != result.item.itemId) result.item.modelItemId = modelItem;
    }
    result.item.customName = std::move(values.customName);
    result.item.itemName = std::move(values.itemName);
    result.item.lore = std::move(values.lore);
    return result;
}

// The Set Entity Data fields tracked on a PlayerEntity, when present in
// one packet
struct PlayerDataUpdate {
    std::optional<uint8_t> sharedFlags; // Index 0 (Entity.DATA_SHARED_FLAGS_ID).
    std::optional<int32_t> pose;        // Index 6 (Entity.DATA_POSE), Pose ordinal.
    std::optional<int32_t> ticksFrozen; // Index 7 (Entity.DATA_TICKS_FROZEN).
    std::optional<float> health;        // Index 9 (LivingEntity.DATA_HEALTH_ID).
    std::optional<int32_t> attachedEntity; // Index 9 of a firework rocket: the entity it boosts, -1 for none.
    std::optional<float> absorption;    // Index 17 in 26.1 (Player's additional hearts).
    std::optional<uint8_t> blazeFlags;  // Index 16 (Blaze.DATA_FLAGS_ID); 0x01 is charged.
    std::optional<int32_t> orbValue;    // Index 8, int (ExperienceOrb.DATA_VALUE).
    std::optional<ItemStack> itemStack; // Index 8, the whole stack itemId is from.
    std::optional<int32_t> itemId;      // Index 8, item stack (ItemEntity.DATA_ITEM).
    std::optional<int32_t> mapId;       // Index 8's stack, when it is a filled map (an item frame's DATA_ITEM): -1 for other items.
};

// Walks a Set Entity Data entry list (u8 index, varint type, value; 0xFF
// ends it) picking out the player fields above. Indices are from the
// define order in vanilla's Entity/LivingEntity (resources/26.2.zip):
// Entity 0-7, then LivingEntity 8-14 starting with its flags and health.
// Every value type is skipped by its protocol.json encoding; a type with no
// fixed shape to skip (particles, profiles, ...) ends the walk early -
// entries arrive in index order and the ones read here come first, so that
// only ever loses fields this doesn't track.
// Which particle types (by their protocol id) carry no data, so one can be skipped by its id alone, and the id of
// the ones whose data is a single int color (an effect's swirl). Read once from minecraft-data.
struct ParticleShapes {
    std::unordered_set<int32_t> noData;
    std::unordered_set<int32_t> colored;
};

const ParticleShapes& GetParticleShapes()
{
    static const ParticleShapes shapes = []
    {
        ParticleShapes result;
        std::ifstream file("resources/minecraft-data/data/pc/26.1/particles.json");
        if (!file) return result;
        nlohmann::json list = nlohmann::json::parse(file, nullptr, false);
        if (!list.is_array()) return result;
        // The particles whose options hold more than a color (blocks, items, dust, trails...) end the walk instead.
        static const std::unordered_set<std::string> withData = {
            "block", "block_marker", "dust", "dust_color_transition", "falling_dust", "item", "vibration", "sculk_charge",
            "shriek", "dragon_breath", "effect", "instant_effect", "trail", "block_crumble", "dust_pillar", "entity_effect",
            "tinted_leaves" };
        for (const nlohmann::json& entry : list)
        {
            if (!entry.contains("id") || !entry.contains("name")) continue;
            const int32_t id = entry["id"].get<int32_t>();
            const std::string name = entry["name"].get<std::string>();
            if (name == "entity_effect" || name == "tinted_leaves") result.colored.insert(id);
            else if (!withData.contains(name)) result.noData.insert(id);
        }
        return result;
    }();
    return shapes;
}

// Skips one particle option (its type id and data). False for a type whose data isn't known here.
bool SkipParticle(PacketReader& reader)
{
    const ParticleShapes& shapes = GetParticleShapes();
    const int32_t id = reader.ReadVarInt();
    if (shapes.noData.contains(id)) return true;
    if (shapes.colored.contains(id))
    {
        reader.Skip(4);
        return true;
    }
    return false;
}

// The last metadata index worth reading for a mob or object: its orb value, a rocket's rider or a blaze's flags.
constexpr uint8_t LAST_OBJECT_INDEX = 8, ATTACHED_INDEX = 9, BLAZE_FLAGS_INDEX = 16;

// Stops after `lastIndex`: the entries come in index order.
PlayerDataUpdate ReadPlayerEntityData(PacketReader& reader, uint8_t lastIndex = 0xFF)
{
    constexpr uint8_t SHARED_FLAGS_INDEX = 0, POSE_INDEX = 6, FROZEN_INDEX = 7, ITEM_INDEX = 8, HEALTH_INDEX = 9, ABSORPTION_INDEX = 17,
        END_OF_DATA = 0xFF;
    PlayerDataUpdate update;

    for (;;) {
        uint8_t index = reader.ReadByte();
        if (index == END_OF_DATA || index > lastIndex) break;
        int32_t type = reader.ReadVarInt();

        switch (type) {
        case 0: { // byte
            uint8_t value = reader.ReadByte();
            if (index == SHARED_FLAGS_INDEX) update.sharedFlags = value;
            else if (index == BLAZE_FLAGS_INDEX) update.blazeFlags = value;
            break;
        }
        case 3: { // float
            float value = reader.ReadFloat();
            if (index == HEALTH_INDEX) update.health = value;
            else if (index == ABSORPTION_INDEX) update.absorption = value;
            break;
        }
        case 20: // pose
        {
            int32_t value = reader.ReadVarInt();
            if (index == POSE_INDEX) update.pose = value;
            break;
        }
        case 1: // int
        {
            int32_t value = reader.ReadVarInt();
            if (index == FROZEN_INDEX) update.ticksFrozen = value;
            else if (index == ITEM_INDEX) update.orbValue = value;
            break;
        }
        case 19: // optional unsigned int: the value plus one, 0 for none
        {
            int32_t value = reader.ReadVarInt();
            if (index == ATTACHED_INDEX) update.attachedEntity = value - 1;
            break;
        }
        case 12: case 14: case 15: case 42: // varint-encoded (direction, block state(s), humanoid_arm)
        case 21: case 22: case 23: case 24: case 25: case 26: case 27: case 28: case 29: case 30: case 31: case 32: // registry variants
        case 35: case 36: case 37: case 38: // sniffer/armadillo/copper golem states
            reader.ReadVarInt();
            break;
        case 2: reader.ReadVarLong(); break;
        case 4: reader.ReadString(); break;
        case 5: ReadTextComponent(reader); break;
        case 6: if (reader.ReadBool()) ReadTextComponent(reader); break;
        case 7:
        {
            ParsedSlot slot = ReadItemStack(reader);
            if (index == ITEM_INDEX)
            {
                update.itemId = slot.item.IsEmpty() ? 0 : slot.item.itemId;
                update.mapId = slot.item.IsEmpty() ? -1 : slot.item.mapId;
                update.itemStack = slot.item;
            }
            if (!slot.complete) return update;
            break;
        }
        case 16: if (!SkipParticle(reader)) return update; break; // particle
        case 17: // particles: a list, as an effect's swirl
        {
            int32_t count = reader.ReadVarInt();
            for (int32_t i = 0; i < count; i++)
            {
                if (!SkipParticle(reader)) return update;
            }
            break;
        }
        case 8: reader.ReadBool(); break;
        case 9: reader.Skip(12); break; // rotations: 3x f32
        case 10: reader.Skip(8); break; // block_pos: packed i64
        case 11: if (reader.ReadBool()) reader.Skip(8); break;
        case 13: if (reader.ReadBool()) reader.Skip(16); break; // optional_uuid
        case 18: reader.ReadVarInt(); reader.ReadVarInt(); reader.ReadVarInt(); break; // villager_data
        case 39: reader.Skip(12); break; // vector3: 3x f32
        case 40: reader.Skip(16); break; // quaternion: 4x f32
        default:
            return update; // global pos, painting variant, profile, and the like
        }
    }
    return update;
}

// Skips one Set Entity Data value by its type. False for the types whose encoding isn't known here (particles,
// profiles, ...), which ends the walk: the rest of the entries can't be found without them.
bool SkipEntityValue(PacketReader& reader, int32_t type)
{
    switch (type) {
    case 0: reader.ReadByte(); return true;
    case 1: case 12: case 14: case 15: case 19: case 20: case 42:
    case 21: case 22: case 23: case 24: case 25: case 26: case 27: case 28: case 29: case 30: case 31: case 32:
    case 35: case 36: case 37: case 38:
        reader.ReadVarInt();
        return true;
    case 2: reader.ReadVarLong(); return true;
    case 3: reader.ReadFloat(); return true;
    case 4: reader.ReadString(); return true;
    case 5: ReadTextComponent(reader); return true;
    case 6: if (reader.ReadBool()) ReadTextComponent(reader); return true;
    case 7: return ReadItemStack(reader).complete;
    case 8: reader.ReadBool(); return true;
    case 9: reader.Skip(12); return true;
    case 10: reader.Skip(8); return true;
    case 11: if (reader.ReadBool()) reader.Skip(8); return true;
    case 13: if (reader.ReadBool()) reader.Skip(16); return true;
    case 18: reader.ReadVarInt(); reader.ReadVarInt(); reader.ReadVarInt(); return true;
    case 39: reader.Skip(12); return true;
    case 40: reader.Skip(16); return true;
    default: return false;
    }
}

// Reads the value when the server sent the type the field is defined with, and skips it otherwise.
template <typename Read>
bool ReadOrSkip(PacketReader& reader, int32_t type, int32_t expected, Read read)
{
    if (type != expected) return SkipEntityValue(reader, type);
    read(reader);
    return true;
}

glm::vec3 ReadFloatVec3(PacketReader& reader)
{
    float x = reader.ReadFloat();
    float y = reader.ReadFloat();
    float z = reader.ReadFloat();
    return glm::vec3(x, y, z);
}

// A quaternion is sent as x, y, z, w.
glm::quat ReadFloatQuat(PacketReader& reader)
{
    float x = reader.ReadFloat();
    float y = reader.ReadFloat();
    float z = reader.ReadFloat();
    float w = reader.ReadFloat();
    return glm::quat(w, x, y, z);
}

// Index-to-field numbers, from the define order in vanilla's Display classes (metadataKeys in resources/maps/
// entities.json): Entity 0-7, Display 8-22, then the kind's own 23-27. Returns false when the walk must stop.
bool ReadDisplayField(PacketReader& reader, DisplayEntityData& data, uint8_t index, int32_t type)
{
    switch (index) {
    case 8: return ReadOrSkip(reader, type, 1, [&](PacketReader& r) { data.interpolationDelayTicks = r.ReadVarInt(); });
    case 9: return ReadOrSkip(reader, type, 1, [&](PacketReader& r) { data.interpolationDurationTicks = r.ReadVarInt(); });
    case 10: return ReadOrSkip(reader, type, 1, [&](PacketReader& r) { data.teleportDurationTicks = r.ReadVarInt(); });
    case 11: return ReadOrSkip(reader, type, 39, [&](PacketReader& r) { data.translation = ReadFloatVec3(r); });
    case 12: return ReadOrSkip(reader, type, 39, [&](PacketReader& r) { data.scale = ReadFloatVec3(r); });
    case 13: return ReadOrSkip(reader, type, 40, [&](PacketReader& r) { data.leftRotation = ReadFloatQuat(r); });
    case 14: return ReadOrSkip(reader, type, 40, [&](PacketReader& r) { data.rightRotation = ReadFloatQuat(r); });
    case 15: return ReadOrSkip(reader, type, 0, [&](PacketReader& r) {
        uint8_t value = r.ReadByte();
        data.billboard = value <= static_cast<uint8_t>(BillboardConstraint::Center)
            ? static_cast<BillboardConstraint>(value) : BillboardConstraint::Fixed;
    });
    case 16: return ReadOrSkip(reader, type, 1, [&](PacketReader& r) { data.brightnessOverride = r.ReadVarInt(); });
    case 17: return ReadOrSkip(reader, type, 3, [&](PacketReader& r) { data.viewRange = r.ReadFloat(); });
    case 18: return ReadOrSkip(reader, type, 3, [&](PacketReader& r) { data.shadowRadius = r.ReadFloat(); });
    case 19: return ReadOrSkip(reader, type, 3, [&](PacketReader& r) { data.shadowStrength = r.ReadFloat(); });
    case 20: return ReadOrSkip(reader, type, 3, [&](PacketReader& r) { data.width = r.ReadFloat(); });
    case 21: return ReadOrSkip(reader, type, 3, [&](PacketReader& r) { data.height = r.ReadFloat(); });
    case 22: return ReadOrSkip(reader, type, 1, [&](PacketReader& r) { data.glowColorOverride = r.ReadVarInt(); });
    case 23:
        switch (data.kind) {
        case DisplayEntityData::Kind::Item:
            if (type != 7) return SkipEntityValue(reader, type);
            {
                ParsedSlot slot = ReadItemStack(reader);
                data.itemId = slot.item.IsEmpty() ? 0 : slot.item.itemId;
                return slot.complete;
            }
        case DisplayEntityData::Kind::Block:
            return ReadOrSkip(reader, type, 14, [&](PacketReader& r) { data.blockStateId = r.ReadVarInt(); });
        case DisplayEntityData::Kind::Text:
            if (type != 5) return SkipEntityValue(reader, type);
            data.text = PlainText(ReadTextComponent(reader));
            return true;
        }
        return SkipEntityValue(reader, type);
    case 24:
        if (data.kind == DisplayEntityData::Kind::Item)
            return ReadOrSkip(reader, type, 0, [&](PacketReader& r) { data.itemDisplayContext = r.ReadByte(); });
        if (data.kind == DisplayEntityData::Kind::Text)
            return ReadOrSkip(reader, type, 1, [&](PacketReader& r) { data.lineWidth = r.ReadVarInt(); });
        return SkipEntityValue(reader, type);
    case 25:
        if (data.kind == DisplayEntityData::Kind::Text)
            return ReadOrSkip(reader, type, 1, [&](PacketReader& r) { data.backgroundColor = r.ReadVarInt(); });
        return SkipEntityValue(reader, type);
    case 26:
        if (data.kind == DisplayEntityData::Kind::Text)
            return ReadOrSkip(reader, type, 0, [&](PacketReader& r) { data.textOpacity = r.ReadByte(); });
        return SkipEntityValue(reader, type);
    case 27:
        if (data.kind == DisplayEntityData::Kind::Text)
            return ReadOrSkip(reader, type, 0, [&](PacketReader& r) { data.styleFlags = r.ReadByte(); });
        return SkipEntityValue(reader, type);
    default:
        return SkipEntityValue(reader, type);
    }
}

// Walks a Set Entity Data entry list (u8 index, varint type, value; 0xFF ends it) into a display entity's fields.
void ReadDisplayEntityData(PacketReader& reader, DisplayEntityData& data)
{
    constexpr uint8_t END_OF_DATA = 0xFF;
    for (;;) {
        uint8_t index = reader.ReadByte();
        if (index == END_OF_DATA) return;
        int32_t type = reader.ReadVarInt();
        if (!ReadDisplayField(reader, data, index, type)) return;
    }
}

// The kind of display entity an entity type is, or nothing for any other type.
std::optional<DisplayEntityData::Kind> DisplayKindFor(const std::string& typeName)
{
    if (typeName == "item_display") return DisplayEntityData::Kind::Item;
    if (typeName == "block_display") return DisplayEntityData::Kind::Block;
    if (typeName == "text_display") return DisplayEntityData::Kind::Text;
    return std::nullopt;
}

} // namespace

// Cookie Response: the stored value for the key, or "not present". The same body in every state.
void NetworkClient::AnswerCookieRequest(PacketReader& reader, int32_t responseId)
{
    std::string key = reader.ReadString();
    PacketWriter reply;
    reply.WriteString(key);
    auto stored = cookies.find(key);
    reply.WriteBool(stored != cookies.end());
    if (stored != cookies.end())
    {
        reply.WriteVarInt(static_cast<int32_t>(stored->second.size()));
        reply.WriteBytes(stored->second.data(), stored->second.size());
    }
    connection.SendPacket(responseId, reply.Data());
    Log::Info("[NET] Cookie '" + key + "' requested: " + (stored != cookies.end() ? "sent" : "not stored") + ".");
}

void NetworkClient::StoreCookie(PacketReader& reader)
{
    constexpr int32_t MAX_COOKIE_BYTES = 5120; // Vanilla's limit.
    std::string key = reader.ReadString();
    int32_t length = reader.ReadVarInt();
    if (length < 0 || length > MAX_COOKIE_BYTES) throw std::runtime_error("Store Cookie payload too large");
    std::vector<uint8_t> data(static_cast<size_t>(length));
    if (length > 0) reader.ReadBytes(data.data(), data.size());
    cookies[key] = std::move(data);
    Log::Info("[NET] Cookie '" + key + "' stored (" + std::to_string(length) + " bytes).");
}

void NetworkClient::RequestTransfer(PacketReader& reader)
{
    TransferTarget target;
    target.host = reader.ReadString();
    target.port = static_cast<uint16_t>(reader.ReadVarInt());
    Log::Info("[NET] Server transferred us to " + target.host + ":" + std::to_string(target.port) + ".");
    pendingTransfer = std::move(target);
}

bool NetworkClient::ConnectAndLogin(const std::string& host, uint16_t port, const std::string& username,
    const LoginSession* session, MSAccountManager* accounts, bool transferred)
{
    try {
        Log::Info("Connecting to " + host + ":" + std::to_string(port) + "...");
        connection.Connect(host, port);

        // Handshake (-> Login state).
        PacketWriter handshake;
        handshake.WriteVarInt(PROTOCOL_VERSION);
        handshake.WriteString(host);
        handshake.WriteUShortBE(port);
        handshake.WriteVarInt(transferred ? 3 : 2); // next state: Login, or Transfer when a server sent us here
        connection.SendPacket(0x00, handshake.Data());

        // Login Start.
        auto uuid = session != nullptr ? session->uuid : OfflineUuidFromUsername(username);
        const std::string& loginName = session != nullptr ? session->username : username;
        PacketWriter loginStart;
        loginStart.WriteString(loginName);
        loginStart.WriteBytes(uuid.data(), uuid.size());
        connection.SendPacket(0x00, loginStart.Data());

        Log::Info("Sent Handshake + Login Start as '" + loginName + "' ("
                  + (session != nullptr ? "account" : "offline") + " UUID " + FormatUuid(uuid) + "). Waiting for response...");

        bool encrypted = false;

        // Set Compression (0x03) can arrive before Login Success once the
        // server has compression enabled (the common case)
        for (;;) {
            std::vector<uint8_t> payload;
            int32_t packetId = connection.ReadPacket(payload);
            PacketReader reader(payload.data(), payload.size());

            if (packetId == 0x01) {
                // Encryption Request: prove the account to Mojang's session server, then switch the stream to AES.
                std::string serverId = reader.ReadString();
                std::vector<uint8_t> publicKey(static_cast<size_t>(reader.ReadVarInt()));
                reader.ReadBytes(publicKey.data(), publicKey.size());
                std::vector<uint8_t> verifyToken(static_cast<size_t>(reader.ReadVarInt()));
                reader.ReadBytes(verifyToken.data(), verifyToken.size());
                bool shouldAuthenticate = reader.Remaining() == 0 || reader.ReadBool();

                if (shouldAuthenticate && (session == nullptr || accounts == nullptr)) {
                    disconnectReason.key = ReconnectPolicy::KEY_NOT_SIGNED_IN;
                    lastError = "This server is in online mode. Sign in with a Microsoft account first (top right), then join again.";
                    Log::Error("[NET] " + lastError);
                    return false;
                }

                std::array<uint8_t, 16> sharedSecret{};
                if (RAND_bytes(sharedSecret.data(), static_cast<int>(sharedSecret.size())) != 1) {
                    throw std::runtime_error("No random bytes for the login handshake");
                }

                if (shouldAuthenticate) {
                    std::string joinError;
                    if (!accounts->JoinServer(*session, MinecraftServerHash(serverId, sharedSecret, publicKey), joinError)) {
                        disconnectReason = DisconnectReason::FromAccountError(joinError);
                        lastError = joinError;
                        Log::Error("[NET] " + joinError);
                        return false;
                    }
                }

                std::vector<uint8_t> encryptedSecret = RsaEncrypt(publicKey, sharedSecret.data(), sharedSecret.size());
                std::vector<uint8_t> encryptedToken = RsaEncrypt(publicKey, verifyToken.data(), verifyToken.size());
                PacketWriter response;
                response.WriteVarInt(static_cast<int32_t>(encryptedSecret.size()));
                response.WriteBytes(encryptedSecret.data(), encryptedSecret.size());
                response.WriteVarInt(static_cast<int32_t>(encryptedToken.size()));
                response.WriteBytes(encryptedToken.data(), encryptedToken.size());
                connection.SendPacket(0x01, response.Data());
                connection.EnableEncryption(sharedSecret);
                encrypted = true;
                Log::Info(shouldAuthenticate ? "Login encryption on (authenticated)." : "Login encryption on.");
                continue;
            }

            if (packetId == 0x03) {
                int32_t compressionThreshold = reader.ReadVarInt();
                connection.EnableCompression(compressionThreshold);
                Log::Info("Set Compression: threshold " + std::to_string(compressionThreshold));
                continue;
            }

            if (packetId == 0x02) {
                std::array<uint8_t, 16> serverUuid{};
                reader.ReadBytes(serverUuid.data(), serverUuid.size());
                std::string serverUsername = reader.ReadString();
                Log::Info("Login Success: " + serverUsername
                          + " (" + FormatUuid(serverUuid) + ")");
                loginUsername = serverUsername;
                loginUuid = serverUuid;
                if (encrypted && session != nullptr && serverUuid == session->uuid) chatAccount = *session;

                // The profile's properties follow; the textures one is this player's skin.
                int32_t propertyCount = reader.Remaining() > 0 ? reader.ReadVarInt() : 0;
                for (int32_t i = 0; i < propertyCount; i++) {
                    std::string propertyName = reader.ReadString();
                    std::string propertyValue = reader.ReadString();
                    if (reader.ReadBool()) reader.ReadString(); // signature
                    if (propertyName == "textures") loginTextures = propertyValue;
                }
                if (session != nullptr && accounts != nullptr) {
                    fallbackSkinUrl = accounts->CurrentSkinUrl(fallbackSkinSlim);
                }

                // Login Acknowledged (Login state, serverbound, empty body) -
                // required since the Configuration state was introduced: the
                // server stays in Login state, and any Configuration packet
                // we send is misinterpreted (or the connection is dropped
                // outright), until the client explicitly acks Login Success.
                PacketWriter loginAcknowledged;
                connection.SendPacket(0x03, loginAcknowledged.Data());
                Log::Info("Sent Login Acknowledged. Configuration state handling comes next.");
                return true;
            }

            if (packetId == 0x04) {
                // Login Plugin Request (proxy forwarding, mod handshakes): answer "not understood", as vanilla does.
                int32_t messageId = reader.ReadVarInt();
                Log::Info("Login Plugin Request '" + reader.ReadString() + "' declined.");
                PacketWriter reply;
                reply.WriteVarInt(messageId);
                reply.WriteBool(false);
                connection.SendPacket(0x02, reply.Data());
                continue;
            }

            if (packetId == 0x05) {
                AnswerCookieRequest(reader, 0x04);
                continue;
            }

            if (packetId == 0x00) {
                disconnectReason = DisconnectReason::FromLoginJson(reader.ReadString());
                lastError = disconnectReason.text;
                Log::Error("Server disconnected during login: " + lastError);
                return false;
            }

            {
                std::ostringstream oss;
                oss << "[NET] Unexpected packet ID 0x" << std::hex << packetId << std::dec
                    << " while waiting for Login Success.";
                Log::Error(oss.str());
                char idText[16];
                std::snprintf(idText, sizeof(idText), "0x%02X", packetId);
                lastError = std::string("The server sent an unexpected login packet (") + idText + "); see the log.";
            }
            return false;
        }
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Connection failed: ") + e.what());
        lastError = e.what();
        return false;
    }
}

void NetworkClient::RunSession(Application* state, std::stop_token stopToken)
{
    {
        std::lock_guard<std::mutex> lock(state->localUsernameMutex);
        state->localUsername = loginUsername;
    }

    // The local player's skin: the server's textures property, else the signed-in account's own.
    {
        std::string url = fallbackSkinUrl;
        bool slim = fallbackSkinSlim;
        if (!loginTextures.empty()) SkinFetcher::ParseTexturesProperty(loginTextures, url, slim);
        if (!url.empty())
        {
            std::lock_guard<std::mutex> lock(state->skinSourcesMutex);
            state->skinSources["local"] = { url, slim };
        }
    }

    try {
        for (;;) {
            if (state->modLoader) state->modLoader->Fire(EventType::ENTER_CONFIG_STATE);
            if (!RunConfiguration(state)) return;
            if (state->modLoader) state->modLoader->Fire(EventType::ENTER_PLAY_STATE);
            RunPlayLoop(state, stopToken);
            if (!reconfigure) break;

            // Back to Configuration with the same connection; the next server sends its own world.
            reconfigure = false;
            if (state->modLoader) state->modLoader->Fire(EventType::LEAVE_PLAY_STATE);
            state->ResetWorldState();
        }
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Session error: ") + e.what());
        lastError = e.what();
    }
}

bool NetworkClient::RunConfiguration(Application* state)
{
    // Client Information
    uint32_t renderDistance = std::get<uint32_t>(state->config->Get("Graphics.RenderDistance", uint32_t{8}));
    uint8_t renderDistanceByte = static_cast<uint8_t>(std::clamp<uint32_t>(renderDistance, 2, 32));

    PacketWriter clientInfo;
    clientInfo.WriteString("en_us");
    clientInfo.WriteBytes(&renderDistanceByte, 1); // view distance, signed byte
    clientInfo.WriteVarInt(0);   // chat mode: enabled
    clientInfo.WriteBool(true);  // chat colors
    clientInfo.WriteBytes(reinterpret_cast<const uint8_t*>("\x7F"), 1); // displayed skin parts: all
    clientInfo.WriteVarInt(1);   // main hand: right
    clientInfo.WriteBool(false); // enable text filtering
    clientInfo.WriteBool(true);  // allow server listings
    clientInfo.WriteVarInt(static_cast<int32_t>(std::min<uint32_t>(std::get<uint32_t>(state->config->Get("Graphics.Particles", uint32_t{0})), 2))); // particle status: all, decreased, minimal
    {
        std::ostringstream diagBytes;
        diagBytes << "[DIAG] Client Information bytes: ";
        for (uint8_t b : clientInfo.Data()) diagBytes << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(b) << " ";
        Log::Debug(diagBytes.str());
    }
    if (!std::getenv("NETDIAG_SKIP_SEND")) {
        connection.SendPacket(ConfigC2S::ClientInformation, clientInfo.Data());
        Log::Debug("[DIAG] Client Information sent.");

        // Every real client sends this right after Client Information -
        // some servers' anti-bot plugins use its absence as a bot signal
        // and silently hide the connection from the tab list/`/list` (still
        // fully joined and receiving world state) rather than kicking it,
        // which looks exactly like a server-side mystery until you notice
        // the missing brand. Identifies honestly as "volcano-client" rather
        // than spoofing "vanilla"
        PacketWriter brand;
        brand.WriteString("minecraft:brand");
        brand.WriteString("volcano-client");
        connection.SendPacket(ConfigC2S::PluginMessage, brand.Data());
        Log::Debug("[DIAG] Brand plugin message sent.");
    } else {
        Log::Debug("[DIAG] Skipping Client Information send (NETDIAG_SKIP_SEND set).");
    }

    // Each packet below updates Application::connectionDetail so the loading
    // screen can say what Configuration is up to
    state->SetConnectionPhase(ConnectionPhase::Configuring, "Sending client information");
    int registryCount = 0;
    BiomeRegistry::Clear(); // The new server sends its own list below.
    ServerSounds::ClearRegistry(); // ... and its own sound event registry.
    if (state->maps != nullptr) state->maps->Clear(); // Map ids mean something else on the next server.
    Dialogs::DialogManager::Instance().ClearRegistry();

    for (;;) {
        std::vector<uint8_t> payload;
        // Wake every 50 ms so answers other threads queue (a pack download finishing, a dialog click) don't wait for
        // the server's next packet.
        while (!connection.WaitForReadable(std::chrono::milliseconds(50))) connection.FlushOutbound(true);
        int32_t packetId = connection.ReadPacket(payload);
        PacketReader reader(payload.data(), payload.size());
        connection.FlushOutbound(true);

        if (packetId == ConfigS2C::ShowDialog) {
            HandleShowDialog(reader, false);
            continue;
        }
        if (packetId == ConfigS2C::ClearDialog) {
            Dialogs::DialogManager::Instance().QueueClear(Dialogs::Source::Server);
            continue;
        }

        if (packetId == ConfigS2C::FinishConfiguration) {
            PacketWriter ack;
            connection.SendPacket(ConfigC2S::AcknowledgeFinishConfiguration, ack.Data());
            Log::Info("Configuration finished, entering Play state.");
            state->SetConnectionPhase(ConnectionPhase::LoadingTerrain);
            return true;
        }

        if (packetId == ConfigS2C::RegistryData) {
            // Body starts with the registry's identifier; the entries after
            // it aren't needed here (see the catch-all comment below).
            registryCount++;
            std::string registryId = reader.ReadString();
            if (registryId == "minecraft:worldgen/biome") ReadBiomeRegistry(reader);
            else if (registryId == "minecraft:dimension_type") ReadDimensionTypeRegistry(reader);
            else if (registryId == "minecraft:dialog") ReadDialogRegistry(reader);
            else if (registryId == "minecraft:chat_type") ReadChatTypeRegistry(reader);
            else if (registryId == "minecraft:sound_event") ReadSoundEventRegistry(reader);
            state->SetConnectionDetail("Receiving registries (" + std::to_string(registryCount) + "): " + registryId);
            continue;
        }

        if (packetId == ConfigS2C::UpdateTags) {
            state->SetConnectionDetail("Updating tags");
            continue;
        }

        if (packetId == ConfigS2C::FeatureFlags) {
            state->SetConnectionDetail("Receiving feature flags");
            continue;
        }

        if (packetId == ConfigS2C::AddResourcePack) {
            state->SetConnectionDetail("Downloading server resource pack");
            HandleAddResourcePack(reader, state, true);
            continue;
        }

        if (packetId == ConfigS2C::RemoveResourcePack) {
            HandleRemoveResourcePack(reader);
            continue;
        }

        if (packetId == ConfigS2C::KnownPacks) {
            state->SetConnectionDetail("Negotiating known packs");
            // Same array schema in both directions
            connection.SendPacket(ConfigC2S::KnownPacks, payload);
            continue;
        }

        if (packetId == ConfigS2C::CookieRequest) {
            AnswerCookieRequest(reader, ConfigC2S::CookieResponse);
            continue;
        }

        if (packetId == ConfigS2C::StoreCookie) {
            StoreCookie(reader);
            continue;
        }

        if (packetId == ConfigS2C::Transfer) {
            RequestTransfer(reader);
            return false;
        }

        if (packetId == ConfigS2C::KeepAlive) {
            // Same echo as the Play-state handler; vanilla's common listener
            // answers it in both states.
            int64_t id = reader.ReadLong();
            PacketWriter response;
            response.WriteLong(id);
            connection.SendPacket(ConfigC2S::KeepAlive, response.Data());
            continue;
        }

        if (packetId == ConfigS2C::Ping) {
            // Fixed 4-byte int, NOT a VarInt
            int32_t id = reader.ReadInt();
            PacketWriter pong;
            pong.WriteInt(id);
            connection.SendPacket(ConfigC2S::Pong, pong.Data());
            continue;
        }

        if (packetId == ConfigS2C::Disconnect) {
            // reason is `anonymousNbt` per this client's own bundled
            // protocol.json, not a plain string
            disconnectReason = DisconnectReason::FromNetwork(reader);
            lastError = disconnectReason.text;
            Log::Error("Server disconnected during configuration: " + lastError);
            return false;
        }

        // Registry Data, Update Tags, Feature Flags, resource pack packets,
        // plugin messages, etc.
    }
}

void NetworkClient::SendPlayerPosition(glm::vec3 position, float yaw, float pitch, bool onGround)
{
    // Every outgoing position funnels through here, so this is the one place
    // that can catch a non-finite value regardless of which caller produced
    // it - see the "Invalid move player packet received" server kick this
    // was added to chase down; a vanilla server disconnects the instant
    // x/y/z stops being finite, but gives no hint which of this client's own
    // writers put it there.
    if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z)) {
        std::ostringstream oss;
        oss << "[NET] About to send non-finite player position: (" << position.x << ", "
            << position.y << ", " << position.z << ") onGround: " << (onGround ? "true" : "false");
        Log::Error(oss.str());
    }

    PacketWriter writer;
    writer.WriteDouble(static_cast<double>(position.x));
    writer.WriteDouble(static_cast<double>(position.y));
    writer.WriteDouble(static_cast<double>(position.z));
    writer.WriteFloat(yaw);
    writer.WriteFloat(pitch);
    // MovementFlags is a u8 bitflag
    uint8_t flags = onGround ? 0x01 : 0x00;
    writer.WriteBytes(&flags, 1);
    connection.SendPacket(PlayC2S::SetPlayerPositionAndRotation, writer.Data());
}

void NetworkClient::UpdateChat(Application* state)
{
    GUI::Chat::ApplyDeletions();
    SecureChat* chat = state->secureChat;
    if (chat == nullptr || !chat->IsActive()) return;

    ChatWire wire(connection);
    auto now = std::chrono::steady_clock::now();
    if (chatAccount.has_value() && state->profileKeys != nullptr && now >= nextKeyCheck) {
        nextKeyCheck = now + std::chrono::milliseconds(50);
        if (chat->IsSigned()) state->profileKeys->Prepare(*chatAccount, false); // Refreshes them when they are due.
        chat->SetKeys(chatAccount->uuid, state->profileKeys->Get(chatAccount->uuid), wire);
    }
    if (chat->HasQueued()) {
        std::shared_ptr<const CommandTree> tree;
        {
            std::lock_guard<std::mutex> lock(state->commandsMutex);
            tree = state->commands;
        }
        chat->Flush(tree, wire);
    }
}

void NetworkClient::RunPlayLoop(Application* state, std::stop_token stopToken)
{
    if (state->secureChat != nullptr) state->secureChat->End(); // Until this server's Login Play.

    // Bounds how long WaitForReadable() below can block with nothing to
    // read, so this loop can drive TickLoop::Tick() on its own steady
    // cadence even when the server goes quiet between packets (idle time
    // between Keep Alives can be many seconds) - see the tick-loop plan's
    // "blocker" section.
    constexpr auto kReadPollInterval = std::chrono::milliseconds(15);

    // Logs once per stall when this loop sits in one phase for over 3 s, so a
    // hang names the packet handler (or wait) it is stuck in. Locks held by
    // other threads show up here as a long "handling a packet".
    std::jthread watchdog([](std::stop_token token) {
        int64_t reportedTicks = 0;
        while (!token.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            int64_t since = networkStats.loopPhaseTicks.load(std::memory_order_relaxed);
            int32_t phase = networkStats.loopPhase.load(std::memory_order_relaxed);
            if (phase == 0 || since == reportedTicks) continue;
            double ageMs = NetworkStats::AgeMs(since);
            if (ageMs < 3000.0) continue;
            reportedTicks = since;
            char buffer[160];
            std::snprintf(buffer, sizeof(buffer), "[NET] Network thread stalled for %.0f ms while %s (packet id 0x%x)",
                ageMs, NetworkStats::LoopPhaseName(phase), static_cast<unsigned>(networkStats.loopPacketId.load()));
            Log::Error(buffer);
        }
    });

    // Packet listeners (PacketEvents) only see the play state.
    struct PlayTapScope {
        PlayTapScope() { PacketEvents::SetPlayActive(true); }
        ~PlayTapScope() { PacketEvents::SetPlayActive(false); }
    } playTapScope;

    // Chunk, light and unload packets are parsed on their own thread. Decoding a chunk's palettes is real work, and
    // done here it held up every packet behind it: damage, entity movement and keep-alives arrived in bursts after
    // each chunk. One thread and one queue keep these three in the order they came, so an unload can't pass the chunk
    // it unloads.
    struct BulkPacket
    {
        int32_t packetId = 0;
        std::vector<uint8_t> payload;
    };
    std::mutex bulkMutex;
    std::condition_variable_any bulkWake;
    std::deque<BulkPacket> bulkQueue;
    auto queueBulk = [&](int32_t id, const std::vector<uint8_t>& bytes) {
        {
            std::lock_guard lock(bulkMutex);
            bulkQueue.push_back({ id, bytes });
        }
        bulkWake.notify_one();
    };
    std::jthread bulkWorker([&](std::stop_token token) {
        while (true) {
            BulkPacket packet;
            {
                std::unique_lock lock(bulkMutex);
                bulkWake.wait(lock, token, [&] { return !bulkQueue.empty(); });
                if (token.stop_requested()) return;
                packet = std::move(bulkQueue.front());
                bulkQueue.pop_front();
            }
            PacketReader reader(packet.payload.data(), packet.payload.size());
            if (packet.packetId == PlayS2C::UpdateLight) {
                try {
                    PendingLightUpdate update = ChunkParser::ParseLightUpdatePacket(reader);
                    std::lock_guard lock(state->networkInbox.mutex);
                    state->networkInbox.pendingLightUpdates.push_back(std::move(update));
                } catch (const std::exception& e) {
                    Log::Error(std::string("[NET] Failed to parse Update Light packet: ") + e.what());
                }
            } else if (packet.packetId == PlayS2C::ChunkDataAndUpdateLight) {
                try {
                    auto chunk = ChunkParser::ParseChunkDataPacket(reader);
                    std::lock_guard lock(state->networkInbox.mutex);
                    state->networkInbox.chunks.push(std::move(chunk));
                } catch (const std::exception& e) {
                    Log::Error(std::string("[NET] Failed to parse chunk data packet: ") + e.what());
                }
            } else if (packet.packetId == PlayS2C::UnloadChunk) {
                try {
                    int32_t chunkZ = reader.ReadInt();
                    int32_t chunkX = reader.ReadInt();

                    std::lock_guard lock(state->networkInbox.mutex);
                    // Drop any not-yet-meshed copy of this chunk still queued,
                    // so it can't be inserted after the unload is processed.
                    auto& queue = state->networkInbox.chunks;
                    for (size_t i = 0, n = queue.size(); i < n; i++) {
                        std::unique_ptr<Chunk> queued = std::move(queue.front());
                        queue.pop();
                        if (queued->getX() != chunkX || queued->getZ() != chunkZ) queue.push(std::move(queued));
                    }
                    state->networkInbox.pendingUnloads.emplace_back(chunkX, chunkZ);
                    SignTextStore::Instance().RemoveChunk(chunkX, chunkZ);
                } catch (const std::exception& e) {
                    Log::Error(std::string("[NET] Failed to parse unload chunk packet: ") + e.what());
                }
            }
        }
    });

    while (!stopToken.stop_requested() && !state->shouldClose) {
        networkStats.SetLoopPhase(1);
        // TickLoop::Tick() (and with it, sending PlayC2S::PlayerLoaded and
        // the per-tick position/rotation/sprint/input report) used to happen
        // right here, once per RunPlayLoop iteration

        // Drain anything other threads queued (chat, commands, respawn -
        // see SendChatMessage). Must happen on this thread and outside
        // WaitForReadable below, since that call cancels socket operations
        // and a write racing it can be left half-written
        connection.FlushOutbound();
        UpdateChat(state);

        networkStats.SetLoopPhase(2);
        if (!connection.WaitForReadable(kReadPollInterval)) {
            continue; // Nothing arrived within the poll window
        }

        std::vector<uint8_t> payload;
        networkStats.SetLoopPhase(3);
        int32_t packetId = connection.ReadPacket(payload);
        networkStats.SetLoopPhase(4, packetId);

        // Read before a listener can touch it: the server counts every signed message it sent, dropped here or not.
        std::optional<ChatSignature> chatSignature;
        if (packetId == PlayS2C::PlayerChatMessage && state->secureChat != nullptr) {
            chatSignature = state->secureChat->ReceivePlayerChat(payload);
        }

        // Clientbound tap: listeners may edit the packet or drop it unhandled.
        PacketEvent packetEvent{ PacketEvent::Direction::CLIENTBOUND, packetId, payload };
        const bool delivered = PacketEvents::Dispatch(packetEvent);
        if (chatSignature.has_value()) {
            ChatWire wire(connection);
            state->secureChat->MarkProcessed(*chatSignature, delivered, wire);
        }
        if (!delivered) continue;

        PacketReader reader(payload.data(), payload.size());

        if (packetId == PlayS2C::LoginPlay) {
            {
                std::lock_guard<std::mutex> lock(state->commandsMutex);
                state->commands.reset(); // The last server's: it must not decide what gets signed here.
            }
            if (state->secureChat != nullptr) state->secureChat->Begin();
            if (chatAccount.has_value() && state->profileKeys != nullptr) state->profileKeys->Prepare(*chatAccount, true);
            try {
                int32_t entityId = reader.ReadInt();
                state->localEntityId.store(entityId); // PlayC2S::PlayerCommand has to name this.
                state->hasteAmplifier.store(-1); // A new world starts without effects; the server resends any that apply.
                state->conduitPowerAmplifier.store(-1);
                state->miningFatigueAmplifier.store(-1);
                state->levitationAmplifier.store(-1);
                state->slowFallingAmplifier.store(-1);
                if (state->tickLoop != nullptr) state->tickLoop->SetGliding(false);
                GUI::HudState::Get().Reset(); // Titles, action bar, scoreboard and effects belong to the world we left.
                if (state->pvpTracker != nullptr) state->pvpTracker->Reset();
                reader.ReadBool(); // isHardcore
                int32_t worldCount = reader.ReadVarInt();
                for (int32_t i = 0; i < worldCount; i++) reader.ReadString(); // worldNames
                reader.ReadVarInt(); // maxPlayers
                reader.ReadVarInt(); // viewDistance
                reader.ReadVarInt(); // simulationDistance
                bool reducedDebugInfo = reader.ReadBool();
                if (state->pvpTracker != nullptr) state->pvpTracker->SetReducedDebugInfo(reducedDebugInfo);
                reader.ReadBool();   // enableRespawnScreen
                reader.ReadBool();   // doLimitedCrafting
                int32_t dimensionTypeId = reader.ReadVarInt(); // worldState.dimension: index into the dimension_type registry
                DimensionTypes::Select(dimensionTypeId);       // Before any chunk: it decides how many sections they hold.
                std::string dimensionName = reader.ReadString(); // worldState.name
                {
                    std::lock_guard<std::mutex> lock(state->currentDimensionMutex);
                    state->currentDimension = dimensionName;
                }
                reader.ReadLong();   // worldState.hashedSeed
                uint8_t gameMode = reader.ReadByte(); // worldState.gamemode
                state->localGameMode.store(gameMode, std::memory_order_relaxed);
                reader.ReadByte(); // worldState.previousGamemode
                reader.ReadBool(); // worldState.isDebug
                state->flatWorld.store(reader.ReadBool(), std::memory_order_relaxed);
                // Rest of SpawnInfo (death,
                // portalCooldown, seaLevel) and enforcesSecureChat aren't
                // needed - nothing else in this packet is read.
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Login Play (gamemode keeps its previous value): ") + e.what());
            }
            Log::Info("Entered Play state.");
            continue;
        }

        if (packetId == PlayS2C::GameStateChange) {
            try {
                uint8_t reason = reader.ReadByte();
                float value = reader.ReadFloat();
                if (reason == 3) { // change_game_mode
                    state->localGameMode.store(static_cast<uint8_t>(value), std::memory_order_relaxed);
                } else if (state->weather != nullptr) {
                    state->weather->OnGameEvent(reason, value); // Rain and thunder levels; other reasons are ignored.
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Game Event packet: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::UpdateLight) {
            queueBulk(packetId, payload); // Parsed by bulkWorker.
            continue;
        }

        if (packetId == PlayS2C::PlayerAbilities) {
            try {
                // flags i8, then flyingSpeed/walkingSpeed f32 (protocol.json's
                // clientbound packet_abilities). Flag bits: 0x02 flying,
                // 0x04 mayFly, 0x08 instabuild.
                uint8_t flags = reader.ReadByte();
                reader.ReadFloat();
                state->abilityWalkingSpeed.store(reader.ReadFloat(), std::memory_order_relaxed);
                state->canInstabuild.store((flags & 0x08) != 0, std::memory_order_relaxed);
                state->mayFly.store((flags & 0x04) != 0, std::memory_order_relaxed);
                // The server is authoritative for the flying state too - it
                // force-lands players whose permission was revoked.
                if (state->tickLoop != nullptr) {
                    state->tickLoop->SetFlying((flags & 0x02) != 0);
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Player Abilities packet: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::Respawn) {
            bool keepsEntityData = false; // A dimension change: a glide goes on through it.
            try {
                DimensionTypes::Select(reader.ReadVarInt()); // dimension type id; chunks of the new dimension follow
                std::string dimensionName = reader.ReadString();
                {
                    std::lock_guard<std::mutex> lock(state->currentDimensionMutex);
                    state->currentDimension = dimensionName;
                }
                Log::Info("Respawn: switching to dimension " + dimensionName);
                reader.ReadLong(); // hashedSeed
                reader.Skip(3);    // gamemode, previousGamemode, isDebug
                state->flatWorld.store(reader.ReadBool(), std::memory_order_relaxed);
                if (reader.ReadBool()) { // Last death: dimension and packed position.
                    reader.ReadString();
                    reader.Skip(8);
                }
                reader.ReadVarInt(); // portalCooldown
                reader.ReadVarInt(); // seaLevel
                keepsEntityData = (reader.ReadByte() & 0x02) != 0;
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Respawn (resetting world state anyway): ") + e.what());
            }

            // Sent on every dimension change, not just death
            state->ResetWorldState();
            state->levitationAmplifier.store(-1); // The server sends the effects that last again.
            state->slowFallingAmplifier.store(-1);
            if (!keepsEntityData && state->tickLoop != nullptr) state->tickLoop->SetGliding(false);

            // A respawn is a fresh player entity server-side: not sprinting,
            // no keys held. TickLoop resets its own side the same way once
            // the new spawn position lands (SyncToPlayerPosition) - that
            // naturally makes TickThread's next report a stop_sprinting/
            // cleared-input diff against whatever it last told the server.
            continue;
        }

        if (packetId == PlayS2C::PlayerCombatKill) {
            reader.ReadVarInt(); // playerId
            std::string message = PlainText(ReadTextComponent(reader));
            state->ReportDeath(message);
            continue;
        }

        if (packetId == PlayS2C::SetExperience) {
            float progress = reader.ReadFloat();
            int32_t level = reader.ReadVarInt();
            reader.ReadVarInt(); // total experience
            {
                std::lock_guard<std::mutex> lock(state->experienceMutex);
                state->experienceProgress = progress;
                state->experienceLevel = level;
            }
            continue;
        }

        // A sound the server wants played: by registry id (+1; 0 means a name follows) or by name, at a position or on an
        // entity. The sound's seed isn't used.
        if (packetId == PlayS2C::SoundEffect || packetId == PlayS2C::EntitySoundEffect) {
            try {
                const int32_t holder = reader.ReadVarInt();
                std::string event;
                float fixedRange = -1.0f;
                if (holder == 0) {
                    // An inline SoundEvent: name, then its fixed range when it has one.
                    event = reader.ReadString();
                    if (reader.ReadBool()) fixedRange = reader.ReadFloat();
                } else {
                    event = ServerSounds::NameOf(holder - 1);
                }
                const SoundCategory category = SoundCategories::FromId(reader.ReadVarInt());

                glm::dvec3 position(0.0);
                bool located = true;
                if (packetId == PlayS2C::SoundEffect) {
                    const int32_t fixedX = reader.ReadInt();
                    const int32_t fixedY = reader.ReadInt();
                    const int32_t fixedZ = reader.ReadInt();
                    position = glm::dvec3(fixedX, fixedY, fixedZ) / 8.0; // Fixed point, 3 fractional bits.
                } else {
                    const int32_t entityId = reader.ReadVarInt();
                    if (entityId == state->localEntityId.load()) {
                        position = glm::dvec3(state->player->GetPosition());
                    } else {
                        std::lock_guard<std::mutex> lock(state->entitiesMutex);
                        if (const Entity* entity = state->FindEntity(static_cast<uint32_t>(entityId))) position = glm::dvec3(entity->position);
                        else located = false;
                    }
                }
                const float volume = reader.ReadFloat();
                const float pitch = reader.ReadFloat();
                if (located && !event.empty())
                    ServerSounds::PlayAt(state, event, position, volume, pitch, category,
                        fixedRange >= 0.0f ? fixedRange : ServerSounds::FixedRangeOf(event));
            } catch (const std::exception& e) {
                Log::Warn(std::string("[NET] Couldn't read a Sound Effect: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::SetHealth) {
            float health = reader.ReadFloat();
            int32_t food = reader.ReadVarInt();
            float saturation = reader.ReadFloat();

            // Stored for GUIController::RenderPlayerStatusBars' HUD display
            // - same manual-mutex-next-to-data convention as entities/
            // entitiesMutex (see Application's own comment on health/food/
            // saturation/healthMutex).
            {
                std::lock_guard<std::mutex> lock(state->healthMutex);
                state->health = health;
                state->food = food;
                state->saturation = saturation;
            }

            // Catches joining a server while already dead from a previous
            // session - PlayerCombatKill above only fires at the actual
            // moment of death, never on a later rejoin, so without this the
            // death screen would just never appear (stuck with no chunks
            // loading and chat disabled, both the server's own normal
            // behavior for a not-yet-respawned player). Don't stomp a
            // real death message a PlayerCombatKill already supplied,
            // in case both arrive around the same live death.
            if (health <= 0.0f) {
                std::string existing;
                {
                    std::lock_guard<std::mutex> lock(state->deathMutex);
                    existing = state->deathMessage;
                }
                state->ReportDeath(existing.empty() ? "You died." : existing);
            }
            continue;
        }

        if (packetId == PlayS2C::OpenWindow) {
            try {
                int32_t windowId = reader.ReadVarInt();
                int32_t windowType = reader.ReadVarInt();
                std::string title = PlainText(ReadTextComponent(reader));
                Log::Info("Open window id=" + std::to_string(windowId) + " type=" + std::to_string(windowType)
                    + " title=\"" + title + "\"");
                if (windowId != 0) {
                    std::lock_guard<std::mutex> lock(state->inventory.mutex);
                    state->inventory.OpenServerWindow(windowId, windowType, std::move(title));
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Open Window: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::CloseWindow) {
            try {
                int32_t windowId = reader.ReadVarInt();
                std::lock_guard<std::mutex> lock(state->inventory.mutex);
                Log::Info("Server closed window id=" + std::to_string(windowId)
                    + " (active=" + std::to_string(state->inventory.activeWindowId) + ")");
                if (windowId == state->inventory.activeWindowId)
                    state->inventory.CloseServerWindow();
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Close Window: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::EntityEffect || packetId == PlayS2C::RemoveEntityEffect) {
            try {
                int32_t entityId = reader.ReadVarInt();
                int32_t effectId = reader.ReadVarInt();
                bool applied = packetId == PlayS2C::EntityEffect;
                int32_t amplifier = applied ? reader.ReadVarInt() : -1;
                if (entityId == state->localEntityId.load()) {
                    if (applied) {
                        int32_t duration = reader.ReadVarInt();
                        uint8_t flags = reader.ReadByte();
                        GUI::HudState::Get().SetEffect(effectId, amplifier, duration, flags);
                    } else {
                        GUI::HudState::Get().RemoveEffect(effectId);
                    }
                    // Registry ids: Haste 2, Mining Fatigue 3, Levitation 24, Slow Falling 27, Conduit Power 28 (minecraft-data effects.json).
                    if (effectId == 24) state->levitationAmplifier.store(amplifier);
                    else if (effectId == 27) state->slowFallingAmplifier.store(amplifier);
                    else if (effectId == 2) state->hasteAmplifier.store(amplifier);
                    else if (effectId == 3) state->miningFatigueAmplifier.store(amplifier);
                    else if (effectId == 28) state->conduitPowerAmplifier.store(amplifier);
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse an entity effect packet: ") + e.what());
            }
            continue;
        }

        // The action bar, titles and scoreboard: kept in HudState and drawn by their widgets.
        if (packetId == PlayS2C::SetActionBarText) {
            try {
                GUI::HudState::Get().SetActionBar(ReadTextComponent(reader));
            } catch (const std::exception& e) {
                Log::Warn(std::string("[NET] Couldn't read Set Action Bar Text: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::SetTitleText) {
            try {
                GUI::HudState::Get().SetTitle(ReadTextComponent(reader));
            } catch (const std::exception& e) {
                Log::Warn(std::string("[NET] Couldn't read Set Title Text: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::SetSubtitleText) {
            try {
                GUI::HudState::Get().SetSubtitle(ReadTextComponent(reader));
            } catch (const std::exception& e) {
                Log::Warn(std::string("[NET] Couldn't read Set Subtitle Text: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::SetTitlesAnimation) {
            try {
                int32_t fadeIn = reader.ReadInt();
                int32_t stay = reader.ReadInt();
                int32_t fadeOut = reader.ReadInt();
                GUI::HudState::Get().SetTitleTimes(fadeIn, stay, fadeOut);
            } catch (const std::exception& e) {
                Log::Warn(std::string("[NET] Couldn't read Set Titles Animation: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::ClearTitles) {
            try {
                GUI::HudState::Get().ClearTitles(reader.ReadBool());
            } catch (const std::exception& e) {
                Log::Warn(std::string("[NET] Couldn't read Clear Titles: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::UpdateObjective) {
            try {
                std::string name = reader.ReadString();
                int action = static_cast<int8_t>(reader.ReadByte());
                std::vector<ChatSegment> title;
                int renderType = 0;
                if (action == 0 || action == 2) {
                    title = ReadTextComponent(reader);
                    renderType = reader.ReadVarInt(); // The number format that may follow only matters to the numbers.
                }
                GUI::HudState::Get().UpdateObjective(action, name, std::move(title), renderType);
            } catch (const std::exception& e) {
                Log::Warn(std::string("[NET] Couldn't read Update Objectives: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::DisplayObjective) {
            try {
                int32_t slot = reader.ReadVarInt();
                std::string name = reader.ReadString();
                GUI::HudState::Get().SetDisplaySlot(slot, name);
            } catch (const std::exception& e) {
                Log::Warn(std::string("[NET] Couldn't read Set Display Objective: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::UpdateScore) {
            try {
                GUI::HudState::ScoreEntry entry;
                entry.owner = reader.ReadString();
                std::string objective = reader.ReadString();
                entry.value = reader.ReadVarInt();
                if (reader.ReadBool()) {
                    entry.displayName = ReadTextComponent(reader);
                    entry.hasDisplayName = true;
                }
                if (reader.ReadBool()) {
                    int32_t format = reader.ReadVarInt(); // 0 blank, 1 styled (the style is not used), 2 fixed text.
                    if (format == 0) entry.blank = true;
                    else if (format == 1) ReadTextComponent(reader);
                    else if (format == 2) {
                        entry.fixed = ReadTextComponent(reader);
                        entry.hasFixed = true;
                    }
                }
                GUI::HudState::Get().SetScore(objective, std::move(entry));
            } catch (const std::exception& e) {
                Log::Warn(std::string("[NET] Couldn't read Update Score: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::ResetScore) {
            try {
                std::string owner = reader.ReadString();
                std::optional<std::string> objective;
                if (reader.ReadBool()) objective = reader.ReadString();
                GUI::HudState::Get().ResetScore(owner, objective);
            } catch (const std::exception& e) {
                Log::Warn(std::string("[NET] Couldn't read Reset Score: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::ShowDialog) {
            HandleShowDialog(reader, true);
            continue;
        }

        if (packetId == PlayS2C::ClearDialog) {
            Dialogs::DialogManager::Instance().QueueClear(Dialogs::Source::Server);
            continue;
        }

        if (packetId == PlayS2C::AddResourcePack) {
            HandleAddResourcePack(reader, state, false);
            continue;
        }

        if (packetId == PlayS2C::RemoveResourcePack) {
            HandleRemoveResourcePack(reader);
            continue;
        }

        if (packetId == PlayS2C::SetContainerContent) {
            try {
                int32_t windowId = reader.ReadVarInt();
                int32_t stateId = reader.ReadVarInt();
                int32_t itemCount = reader.ReadVarInt();

                bool activeContainer = false;
                {
                    std::lock_guard<std::mutex> lock(state->inventory.mutex);
                    activeContainer = windowId != 0 && windowId == state->inventory.activeWindowId;
                }
                if (windowId != 0 && !activeContainer) continue;

                bool appliedAll = true;
                std::vector<ItemStack> items;
                items.reserve(static_cast<size_t>(std::max(itemCount, 0)));
                for (int32_t i = 0; i < itemCount; i++) {
                    ParsedSlot slot = ReadItemStack(reader);
                    items.push_back(slot.item);
                    if (!slot.complete) {
                        appliedAll = false;
                        Log::Info("Set Container Content: slot " + std::to_string(i)
                            + " carries item data components this client doesn't decode yet - "
                            + std::to_string(itemCount - i - 1) + " remaining slot(s) in this packet "
                            + "not applied; a later Set Container Slot update will still catch up "
                            + "individual changes.");
                        break;
                    }
                }
                ItemStack cursorItem;
                if (appliedAll) cursorItem = ReadItemStack(reader).item;
                {
                    std::lock_guard<std::mutex> lock(state->inventory.mutex);
                    if (windowId == 0) {
                        state->inventory.playerStateId = stateId;
                        for (size_t i = 0; i < items.size(); i++)
                            state->inventory.SetSlot(static_cast<int32_t>(i), items[i]);
                        if (appliedAll) state->inventory.carriedItem = cursorItem;
                    } else if (windowId == state->inventory.activeWindowId) {
                        state->inventory.activeWindowStateId = stateId;
                        if (appliedAll) {
                            state->inventory.SetWindowContents(items, cursorItem);
                        } else {
                            // An item with data components cut the parse
                            // short. Still size the container from the
                            // packet's slot count (so its layout and click
                            // indices stay right) and apply the slots that
                            // did parse; later Set Container Slot packets
                            // fill in the rest.
                            constexpr int32_t PLAYER_SLOTS = 36;
                            size_t containerCount = itemCount > PLAYER_SLOTS ? static_cast<size_t>(itemCount - PLAYER_SLOTS) : 0;
                            state->inventory.containerSlots.assign(containerCount, ItemStack{});
                            for (size_t i = 0; i < items.size(); i++)
                                state->inventory.SetWindowSlot(static_cast<int32_t>(i), items[i]);
                        }
                    }
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Set Container Content: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::SetContainerSlot) {
            try {
                int32_t windowId = reader.ReadVarInt();
                int32_t stateId = reader.ReadVarInt();
                int32_t slotIndex = reader.ReadShort(); // i16 per protocol.json's packet_set_slot
                // Last field in this packet, so ParsedSlot::complete doesn't
                // matter here the way it does for Set Container Content's
                // array - nothing reads past it either way.
                ParsedSlot slot = ReadItemStack(reader);

                std::lock_guard<std::mutex> lock(state->inventory.mutex);
                if (windowId == -1 && slotIndex == -1) {
                    state->inventory.carriedItem = slot.item;
                } else if (windowId == -2) {
                    state->inventory.SetSlot(slotIndex, slot.item);
                } else if (windowId == 0) {
                    state->inventory.playerStateId = stateId;
                    state->inventory.SetSlot(slotIndex, slot.item);
                } else if (windowId == state->inventory.activeWindowId) {
                    state->inventory.activeWindowStateId = stateId;
                    state->inventory.SetWindowSlot(slotIndex, slot.item);
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Set Container Slot: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::SetPlayerInventory) {
            try {
                int32_t inventoryIndex = reader.ReadVarInt();
                ParsedSlot slot = ReadItemStack(reader);

                // Inventory numbering to the player window's protocol slots.
                int32_t windowSlot = -1;
                if (inventoryIndex >= 0 && inventoryIndex <= 8) windowSlot = 36 + inventoryIndex;
                else if (inventoryIndex >= 9 && inventoryIndex <= 35) windowSlot = inventoryIndex;
                else if (inventoryIndex >= 36 && inventoryIndex <= 39) windowSlot = 44 - inventoryIndex; // boots 36 -> 8 ... helmet 39 -> 5.
                else if (inventoryIndex == 40) windowSlot = 45;

                if (windowSlot >= 0) {
                    std::lock_guard<std::mutex> lock(state->inventory.mutex);
                    state->inventory.SetSlot(windowSlot, slot.item);
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Set Player Inventory: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::SetHeldItem) {
            try {
                int32_t slot = reader.ReadVarInt();
                if (slot >= 0 && slot < static_cast<int32_t>(InventoryManager::HOTBAR_SIZE)) {
                    std::lock_guard<std::mutex> lock(state->inventory.mutex);
                    state->inventory.selectedHotbarSlot = static_cast<uint8_t>(slot);
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Set Held Item: ") + e.what());
            }
            continue;
        }

        // A tick's worth of packets arrives bundled; each boundary counts as a
        // server tick for Application::serverTicks.
        if (packetId == PlayS2C::BundleDelimiter) {
            state->serverTicks.fetch_add(1, std::memory_order_relaxed);
            continue;
        }

        if (packetId == PlayS2C::UpdateTime) {
            state->serverTicks.fetch_add(1, std::memory_order_relaxed); // Keeps counting on a server that bundles nothing.
            reader.ReadLong(); // age (world age, ticks since creation)
            int32_t clockCount = reader.ReadVarInt();
            for (int32_t i = 0; i < clockCount; i++) {
                int32_t clockId = reader.ReadVarInt();
                int64_t totalTicks = reader.ReadVarLong();
                float partialTick = reader.ReadFloat();
                float rate = reader.ReadFloat();

                // Clock id 0 is assumed to be the day/night cycle clock -
                // undocumented in protocol.json beyond the field names, so
                // this is a best-effort guess like several other packets in
                // this file (see e.g. PlayerChatMessage's own comment). If a
                // server's clock 0 means something else, the sky gradient
                // will just track the wrong value rather than break anything.
                // The packet is a correction; TickLoop advances the clock
                // between packets (Application::TickDayClock).
                if (clockId == 0) state->SetDayClock(totalTicks, partialTick, rate);
            }
            continue;
        }

        if (packetId == PlayS2C::SetTickingState) {
            reader.ReadFloat(); // tick_rate: the client tick stays 20 Hz.
            state->tickingFrozen.store(reader.ReadBool(), std::memory_order_relaxed);
            continue;
        }

        if (packetId == PlayS2C::DamageEvent) {
            uint32_t entityId = static_cast<uint32_t>(reader.ReadVarInt());

            if (state->pvpTracker != nullptr)
            {
                std::optional<int32_t> direct; // The entity that dealt the damage itself; 0 on the wire is none.
                try
                {
                    PacketReader source = reader;
                    source.ReadVarInt(); // Source type.
                    source.ReadVarInt(); // Cause entity + 1.
                    if (int32_t id = source.ReadVarInt(); id > 0) direct = id - 1;
                }
                catch (const std::exception&)
                {
                }
                state->pvpTracker->OnHurt(static_cast<int32_t>(entityId), direct, state->localEntityId.load());
            }

            // Copy what the sound needs and play it outside the lock.
            uint16_t type = 0;
            glm::vec3 hurtPosition{0.0f};
            bool found = false;
            {
                std::lock_guard<std::mutex> lock(state->entitiesMutex);
                if (Entity* entity = state->FindEntity(entityId))
                {
                    entity->lastHurtTime = std::chrono::steady_clock::now();
                    type = entity->type;
                    hurtPosition = entity->position;
                    found = true;
                }
            }

            // The camera tilts away from where the hit came from, which the packet's source position gives.
            if (static_cast<int32_t>(entityId) == state->localEntityId.load())
            {
                float direction = 0.0f;
                try
                {
                    reader.ReadVarInt(); // Source type.
                    reader.ReadVarInt(); // Cause entity + 1.
                    reader.ReadVarInt(); // Direct entity + 1.
                    if (reader.ReadByte() != 0)
                    {
                        double x = reader.ReadDouble();
                        reader.ReadDouble();
                        double z = reader.ReadDouble();
                        glm::vec3 at = state->player->GetPosition();
                        // Vanilla's hurtDir: the bearing of the source minus where the player faces (Minecraft's yaw is
                        // the negative of this engine's).
                        float bearing = glm::degrees(std::atan2(static_cast<float>(z - at.z), static_cast<float>(x - at.x)));
                        direction = bearing + state->player->camera.GetYaw();
                    }
                }
                catch (const std::exception&)
                {
                }
                state->localHurtDirection.store(direction);
                state->localHurtNs.store(std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count());
            }

            if (state->entitySounds == nullptr) continue;
            if (static_cast<int32_t>(entityId) == state->localEntityId.load())
            {
                state->entitySounds->PlayHurt("player", 0.0f);
            }
            else if (found)
            {
                if (const EntityRegistry::EntityTypeInfo* info = EntityRegistry::Lookup(type))
                {
                    float distance = state->player ? glm::distance(hurtPosition, state->player->GetPosition()) : 0.0f;
                    SoundCategory category = info->entityKind == "hostile"
                        ? SoundCategory::Hostile : SoundCategory::Neutral;
                    state->entitySounds->PlayHurt(info->name, distance,
                        category);
                }
            }
            continue;
        }

        if (packetId == PlayS2C::ChunkBatchStart) {
            continue;
        }

        if (packetId == PlayS2C::ChunkBatchFinished) {
            // Vanilla's client reports its measured meshing rate here; a
            // fixed rate is fine since MeshingThread just queues the backlog.
            PacketWriter ack;
            ack.WriteFloat(20.0f);
            connection.SendPacket(PlayC2S::ChunkBatchReceived, ack.Data());
            continue;
        }

        if (packetId == PlayS2C::Ping) {
            PacketWriter pong;
            pong.WriteInt(reader.ReadInt());
            connection.SendPacket(PlayC2S::Pong, pong.Data());
            continue;
        }

        if (packetId == PlayS2C::KeepAlive) {
            int64_t id = reader.ReadLong();
            networkStats.RecordKeepAliveIn(id);
            PacketWriter response;
            response.WriteLong(id);
            connection.SendPacket(PlayC2S::KeepAlive, response.Data());
            networkStats.RecordKeepAliveOut();
            continue;
        }

        if (packetId == PlayS2C::SynchronizePlayerPosition) {
            int32_t teleportId = reader.ReadVarInt();
            double x = reader.ReadDouble();
            double y = reader.ReadDouble();
            double z = reader.ReadDouble();

            // Trailing fields: velocity, rotation, and "relative" flags. A
            // flagged axis is an offset from where the client already is,
            // not an absolute position (vanilla: PositionMoveRotation::
            // calculateAbsolute) - treating it as absolute teleports the
            // player to the wrong place.
            double deltaX = 0.0, deltaY = 0.0, deltaZ = 0.0;
            float syncYaw = 0.0f, syncPitch = 0.0f;
            int32_t relativeFlags = 0;
            try {
                deltaX = reader.ReadDouble();
                deltaY = reader.ReadDouble();
                deltaZ = reader.ReadDouble();
                syncYaw = reader.ReadFloat();
                syncPitch = reader.ReadFloat();
                relativeFlags = reader.ReadInt();
            } catch (const std::exception&) {
                // Shorter packet than expected: treat everything as absolute.
            }

            glm::vec3 clientPosition = state->player ? state->player->GetPosition() : glm::vec3(0.0f);
            double serverX = x, serverY = y, serverZ = z;
            if (relativeFlags & 0x1) x += clientPosition.x;
            if (relativeFlags & 0x2) y += clientPosition.y;
            if (relativeFlags & 0x4) z += clientPosition.z;
            double offX = x - clientPosition.x, offY = y - clientPosition.y, offZ = z - clientPosition.z;

            PacketWriter confirm;
            confirm.WriteVarInt(teleportId);
            connection.SendPacket(PlayC2S::ConfirmTeleportation, confirm.Data());

            // Reporting our position is what makes servers that don't push
            // chunks unprompted start streaming them; TickThread's own
            // per-tick report keeps the server current after this first one.
            // onGround=false: right after a teleport, TickLoop hasn't run a
            // fixed step from the new position yet, so there's no real
            // grounded state to report
            float yaw = state->player ? std::remainder(-state->player->camera.GetYaw(), 360.0f) : 0.0f;
            float pitch = state->player ? -state->player->camera.GetPitch() : 0.0f;
            SendPlayerPosition(glm::vec3(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)), yaw, pitch, false);

            {
                std::lock_guard lock(state->networkInbox.mutex);
                state->networkInbox.spawnPosition = glm::vec3(
                    static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
            }
            {
                std::ostringstream oss;
                oss << "[NET] Synchronized player position: ("
                    << x << ", " << y << ", " << z << ")"
                    << " | client was off by (" << offX << ", " << offY << ", " << offZ << ")"
                    << " | server sent (" << serverX << ", " << serverY << ", " << serverZ << ")"
                    << " velocity (" << deltaX << ", " << deltaY << ", " << deltaZ << ")"
                    << " relative flags 0x" << std::hex << relativeFlags;
                Log::Info(oss.str());
                (void)syncYaw;
                (void)syncPitch;
            }
            continue;
        }

        if (packetId == PlayS2C::ChunkDataAndUpdateLight) {
            queueBulk(packetId, payload);
            continue;
        }

        if (packetId == PlayS2C::UnloadChunk) {
            queueBulk(packetId, payload); // In the same queue as the chunks, so it can't overtake one.
            continue;
        }

        if (packetId == PlayS2C::MultiBlockChange) {
            try {
                int64_t packed = reader.ReadLong();
                int32_t sectionX = static_cast<int32_t>(packed >> 42);
                int32_t sectionZ = static_cast<int32_t>((packed << 22) >> 42);
                int32_t sectionY = static_cast<int32_t>((packed << 44) >> 44);

                int32_t count = reader.ReadVarInt();
                std::vector<PendingBlockEdit> edits;
                edits.reserve(static_cast<size_t>(std::max(count, 0)));
                for (int32_t i = 0; i < count; i++) {
                    int64_t record = static_cast<int64_t>(reader.ReadVarLong());
                    PendingBlockEdit edit;
                    edit.position = glm::ivec3(
                        sectionX * 16 + static_cast<int32_t>((record >> 8) & 15),
                        sectionY * 16 + static_cast<int32_t>(record & 15),
                        sectionZ * 16 + static_cast<int32_t>((record >> 4) & 15));
                    edit.block = BlockRegistry::ResolveStateId(static_cast<int32_t>(record >> 12));
                    edits.push_back(edit);
                }

                std::lock_guard lock(state->networkInbox.mutex);
                for (const PendingBlockEdit& edit : edits) state->networkInbox.pendingBlockEdits.push_back(edit);
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse multi block change packet: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::BlockEntityData) {
            try {
                int32_t worldX, worldY, worldZ;
                reader.ReadPosition(worldX, worldY, worldZ);
                reader.ReadVarInt(); // block entity type, unused
                SignTextStore::Instance().SetFromPacket(glm::ivec3(worldX, worldY, worldZ), reader);
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse block entity data packet: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::StartConfiguration) {
            // A proxy (Velocity) moving us to another server: acknowledge, and the new server's Configuration follows
            // on this connection. Leaving the Play phase first stops the tick thread queueing play packets.
            if (state->serverSwitch != nullptr) state->serverSwitch->Begin(); // Blur the old world before it is cleared.
            state->SetConnectionPhase(ConnectionPhase::Configuring, "Switching servers");
            if (state->secureChat != nullptr) {
                ChatWire wire(connection);
                state->secureChat->SendAcknowledgement(wire);
                state->secureChat->End();
            }
            PacketWriter ack;
            connection.SendPacket(PlayC2S::ConfigurationAcknowledged, ack.Data());
            Log::Info("[NET] Server asked for reconfiguration; acknowledged.");
            reconfigure = true;
            return;
        }

        if (packetId == PlayS2C::Map) {
            try {
                int32_t mapId = reader.ReadVarInt();
                int8_t scale = static_cast<int8_t>(reader.ReadByte());
                bool locked = reader.ReadBool();
                if (reader.ReadBool()) { // Decorations (markers): read past them, they are not drawn yet.
                    int32_t iconCount = reader.ReadVarInt();
                    for (int32_t i = 0; i < iconCount; i++) {
                        reader.ReadVarInt(); // type
                        reader.ReadByte(); reader.ReadByte(); reader.ReadByte(); // x, z, direction
                        if (reader.ReadBool()) ReadTextComponent(reader); // display name
                    }
                }
                int columns = reader.ReadByte();
                int rows = 0, patchX = 0, patchY = 0;
                std::vector<uint8_t> colors;
                if (columns > 0) {
                    rows = reader.ReadByte();
                    patchX = reader.ReadByte();
                    patchY = reader.ReadByte();
                    int32_t length = reader.ReadVarInt();
                    if (length < 0 || static_cast<size_t>(length) > reader.Remaining()) throw std::runtime_error("bad map colour length");
                    colors.resize(static_cast<size_t>(length));
                    if (length > 0) reader.ReadBytes(colors.data(), colors.size());
                }
                if (state->maps != nullptr)
                    state->maps->OnMapData(mapId, scale, locked, columns, rows, patchX, patchY, colors.data(), colors.size());
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Map Item Data: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::UpdateAdvancements) {
            try {
                if (state->advancements != nullptr) state->advancements->OnPacket(reader, state->toasts);
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Update Advancements: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::RecipeBookAdd) {
            try {
                for (RecipeUnlocks::Recipe& recipe : RecipeUnlocks::Read(reader)) {
                    if (state->toasts != nullptr) state->toasts->PushRecipe(std::move(recipe.station), std::move(recipe.result));
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Recipe Book Add: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::CookieRequest) {
            AnswerCookieRequest(reader, PlayC2S::CookieResponse);
            continue;
        }

        if (packetId == PlayS2C::StoreCookie) {
            StoreCookie(reader);
            continue;
        }

        if (packetId == PlayS2C::Transfer) {
            RequestTransfer(reader);
            return;
        }

        if (packetId == PlayS2C::BlockAction) {
            try {
                int32_t worldX, worldY, worldZ;
                reader.ReadPosition(worldX, worldY, worldZ);
                uint8_t action = reader.ReadByte();
                uint8_t parameter = reader.ReadByte();
                int32_t blockId = reader.ReadVarInt();
                if (state->pistons != nullptr && BlockRegistry::IsPistonBlockId(blockId))
                    state->pistons->OnBlockEvent(glm::ivec3(worldX, worldY, worldZ), action, parameter);
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse block action packet: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::BlockUpdate) {
            try {
                int32_t worldX, worldY, worldZ;
                reader.ReadPosition(worldX, worldY, worldZ);
                int32_t stateId = reader.ReadVarInt();

                PendingBlockEdit edit;
                edit.position = glm::ivec3(worldX, worldY, worldZ);
                edit.block = BlockRegistry::ResolveStateId(stateId);

                std::lock_guard lock(state->networkInbox.mutex);
                state->networkInbox.pendingBlockEdits.push_back(edit);
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse block update packet: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::SpawnEntity) {
            try {
                uint32_t entityId = static_cast<uint32_t>(reader.ReadVarInt());
                std::array<uint8_t, 16> uuid{};
                reader.ReadBytes(uuid.data(), uuid.size());
                uint16_t entityType = static_cast<uint16_t>(reader.ReadVarInt());
                double x = reader.ReadDouble();
                double y = reader.ReadDouble();
                double z = reader.ReadDouble();
                // [velocity: lpVec3][pitch: i8][yaw: i8][headYaw: i8]
                // [objectData: varint], in that order per resources/maps/
                // protocol.json. The velocity's width varies (1 byte when
                // zero, 6+ otherwise) - ReadLpVec3 decodes it exactly, which
                // is what used to make every Spawn Entity packet fail to
                // parse back when it was skipped as a fixed 6 bytes (49 out
                // of 49 threw "Unexpected end of packet" in a 20s session,
                // since the overwhelming majority of spawns carry no
                // velocity at all and are short of a fixed 6-byte skip).
                glm::vec3 spawnVelocity = ReadLpVec3(reader); // Only dropped items simulate with it.
                int8_t spawnPitchByte = static_cast<int8_t>(reader.ReadByte());
                int8_t yawByte = static_cast<int8_t>(reader.ReadByte());
                int8_t spawnHeadByte = static_cast<int8_t>(reader.ReadByte());
                int32_t objectData = reader.ReadVarInt(); // falling_block: block state id.

                Entity entity;
                entity.id = entityId;
                entity.type = entityType;
                entity.position = entity.previousPosition = glm::vec3(
                    static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
                TraceEntity(state, "SPAWN", packetId, payload, entityId,
                    "type=" + std::to_string(entityType), glm::vec3(0.0f), entity.position);
                entity.yaw = entity.previousYaw = AngleByteToRadians(yawByte);
                entity.headYaw = entity.previousHeadYaw = AngleByteToRadians(spawnHeadByte);
                entity.hasHeadYaw = true;
                entity.pitch = entity.previousPitch = PitchByteToRadians(spawnPitchByte);
                entity.velocity = spawnVelocity;
                entity.lastUpdateTime = entity.lastRotationTime = entity.lastHeadTime = std::chrono::steady_clock::now();
                entity.spawnTick = state->clientTicks.load(std::memory_order_relaxed);

                const EntityRegistry::EntityTypeInfo* info = EntityRegistry::Lookup(entityType);

                // A lightning bolt is a flash of the sky and its thunder here, not an entity to draw.
                if (info && info->name == "lightning_bolt") {
                    if (state->weather != nullptr) state->weather->TriggerLightning(entity.position);
                    continue;
                }
                if (info) {
                    entity.boundingBox = glm::vec2(info->width, info->height);
                    if (MotionFor(info->name).simulated) {
                        entity.simulated = true;
                        entity.serverPosition = entity.position;
                        entity.interpSeconds = 1.0f / 20.0f;
                    }
                    if (std::optional<DisplayEntityData::Kind> kind = DisplayKindFor(info->name)) {
                        DisplayEntityData display;
                        display.kind = *kind;
                        entity.display = display;
                    }
                    if (info->name == "falling_block") entity.blockStateId = objectData;
                    if (info->name == "experience_orb") entity.experienceValue = 0; // The value follows in its metadata.
                    if (info->name == "item_frame" || info->name == "glow_item_frame") entity.frameFacing = static_cast<int8_t>(objectData);
                    else if (info->name == "tnt") entity.blockStateId = BlockRegistry::DefaultStateIdForName("tnt");
                }

                // Every arrow's spawn is its shot, ours or anyone else's.
                if (info && state->combatSounds != nullptr
                    && (info->name == "arrow" || info->name == "spectral_arrow")) {
                    float distance = state->player ? glm::distance(entity.position, state->player->GetPosition()) : 0.0f;
                    state->combatSounds->PlayArrowShot(distance);
                }

                // Other players (the dedicated Spawn Player packet is long
                // gone - they arrive here too) get the full PlayerEntity,
                // with their name and game mode picked up from the tab list,
                // which the server always fills in before spawning them.
                if (info && info->entityKind == "player") {
                    PlayerEntity player;
                    static_cast<Entity&>(player) = entity;
                    player.uuid = uuid;
                    {
                        std::lock_guard<std::mutex> lock(state->playerListMutex);
                        std::string key = FormatUuid(uuid);
                        if (auto it = state->playerList.find(key); it != state->playerList.end()) player.username = it->second;
                        if (auto it = state->playerGameModes.find(key); it != state->playerGameModes.end()) player.gameMode = it->second;
                    }

                    std::lock_guard lock(state->entitiesMutex);
                    state->entities.erase(entityId);
                    state->playerEntities[entityId] = std::move(player);
                } else {
                    std::lock_guard lock(state->entitiesMutex);
                    state->playerEntities.erase(entityId);
                    state->entities[entityId] = entity;
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Spawn Entity: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::RelEntityMove || packetId == PlayS2C::EntityMoveLook) {
            try {
                uint32_t entityId = static_cast<uint32_t>(reader.ReadVarInt());
                int16_t rawX = reader.ReadShort();
                int16_t rawY = reader.ReadShort();
                int16_t rawZ = reader.ReadShort();
                glm::vec3 delta(FixedDeltaToBlocks(rawX), FixedDeltaToBlocks(rawY), FixedDeltaToBlocks(rawZ));

                bool hasRotation = (packetId == PlayS2C::EntityMoveLook);
                int8_t yawByte = hasRotation ? static_cast<int8_t>(reader.ReadByte()) : 0;
                int8_t pitchByte = hasRotation ? static_cast<int8_t>(reader.ReadByte()) : 0;
                reader.ReadBool(); // onGround, unused

                std::lock_guard lock(state->entitiesMutex);
                if (Entity* entity = state->FindEntity(entityId); entity != nullptr && !entity->locallyControlled) {
                    glm::vec3 before = entity->position;
                    MoveServerPosition(*entity, delta, std::chrono::steady_clock::now());
                    TraceEntity(state, "MOVE", packetId, payload, entityId,
                        "rawShorts=" + std::to_string(rawX) + "," + std::to_string(rawY) + "," + std::to_string(rawZ)
                            + " delta=" + std::to_string(delta.x) + "," + std::to_string(delta.y) + "," + std::to_string(delta.z),
                        before, entity->position);
                    if (hasRotation) {
                        entity->SetRotationTarget(AngleByteToRadians(yawByte), PitchByteToRadians(pitchByte),
                            std::chrono::steady_clock::now());
                    }
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Move Entity Pos(Rot): ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::EntityHeadRotation) {
            try {
                uint32_t entityId = static_cast<uint32_t>(reader.ReadVarInt());
                int8_t headByte = static_cast<int8_t>(reader.ReadByte());
                std::lock_guard lock(state->entitiesMutex);
                if (Entity* entity = state->FindEntity(entityId); entity != nullptr) {
                    entity->SetHeadYawTarget(AngleByteToRadians(headByte), std::chrono::steady_clock::now());
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Set Head Rotation: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::EntityLook) {
            try {
                uint32_t entityId = static_cast<uint32_t>(reader.ReadVarInt());
                int8_t yawByte = static_cast<int8_t>(reader.ReadByte());
                int8_t lookPitchByte = static_cast<int8_t>(reader.ReadByte());
                reader.ReadBool(); // onGround, unused.

                std::lock_guard lock(state->entitiesMutex);
                if (Entity* entity = state->FindEntity(entityId); entity != nullptr && !entity->locallyControlled) {
                    entity->SetRotationTarget(AngleByteToRadians(yawByte), PitchByteToRadians(lookPitchByte),
                        std::chrono::steady_clock::now());
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Move Entity Rot: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::SyncEntityPosition) {
            try {
                uint32_t entityId = static_cast<uint32_t>(reader.ReadVarInt());
                glm::vec3 newPosition = ReadVec3(reader);
                glm::vec3 velocity = ReadVec3(reader);
                float yawDegrees = reader.ReadFloat();
                float pitchDegrees = reader.ReadFloat();
                reader.ReadBool();  // onGround, unused.

                std::lock_guard lock(state->entitiesMutex);
                if (Entity* entity = state->FindEntity(entityId); entity != nullptr && !entity->locallyControlled) {
                    glm::vec3 before = entity->position;
                    SetServerPosition(*entity, newPosition, std::chrono::steady_clock::now());
                    entity->velocity = velocity;
                    TraceEntity(state, "SYNC", packetId, payload, entityId,
                        "pos=" + std::to_string(newPosition.x) + "," + std::to_string(newPosition.y) + "," + std::to_string(newPosition.z),
                        before, entity->position);
                    entity->SetRotationTarget(-glm::radians(yawDegrees), // Same turn direction as AngleByteToRadians.
                        glm::radians(pitchDegrees), std::chrono::steady_clock::now());
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Sync Entity Position: ") + e.what());
            }
            continue;
        }

        // TELEPORT_ENTITY, as vanilla 26.x's ClientboundTeleportEntityPacket: position and velocity (f64), yaw and
        // pitch (f32 degrees), then an int of which of those are relative to the entity's own (vanilla's Relative:
        // bit 0-2 X/Y/Z, 3 yaw, 4 pitch, 5-7 velocity), then onGround. A relative coordinate taken as absolute puts
        // the entity near the world origin.
        if (packetId == PlayS2C::EntityTeleport) {
            try {
                uint32_t entityId = static_cast<uint32_t>(reader.ReadVarInt());
                glm::vec3 position = ReadVec3(reader);
                glm::vec3 velocity = ReadVec3(reader);
                float yawDegrees = reader.ReadFloat();
                float teleportPitchDegrees = reader.ReadFloat();
                uint32_t relative = static_cast<uint32_t>(reader.ReadInt());
                reader.ReadBool(); // onGround, unused.

                std::lock_guard lock(state->entitiesMutex);
                if (Entity* entity = state->FindEntity(entityId); entity != nullptr && !entity->locallyControlled) {
                    glm::vec3 before = entity->position;
                    glm::vec3 base = entity->simulated ? entity->serverPosition : entity->position;
                    glm::vec3 newPosition(
                        (relative & 0x01u) ? base.x + position.x : position.x,
                        (relative & 0x02u) ? base.y + position.y : position.y,
                        (relative & 0x04u) ? base.z + position.z : position.z);
                    SetServerPosition(*entity, newPosition, std::chrono::steady_clock::now());
                    entity->velocity = glm::vec3(
                        (relative & 0x20u) ? entity->velocity.x + velocity.x : velocity.x,
                        (relative & 0x40u) ? entity->velocity.y + velocity.y : velocity.y,
                        (relative & 0x80u) ? entity->velocity.z + velocity.z : velocity.z);
                    TraceEntity(state, "TELEPORT", packetId, payload, entityId,
                        "pos=" + std::to_string(position.x) + "," + std::to_string(position.y) + "," + std::to_string(position.z)
                            + " relativeBits=" + std::to_string(relative),
                        before, entity->position);
                    float yaw = -glm::radians(yawDegrees); // Same turn direction as AngleByteToRadians.
                    entity->SetRotationTarget((relative & 0x08u) ? entity->yaw + yaw : yaw,
                        (relative & 0x10u) ? entity->pitch + glm::radians(teleportPitchDegrees) : glm::radians(teleportPitchDegrees),
                        std::chrono::steady_clock::now());
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Teleport Entity: ") + e.what());
            }
            continue;
        }

        // The full rider list of a vehicle: replaces the previous one. The
        // local player has no Entity, so being listed sets ridingEntityId.
        if (packetId == PlayS2C::SetPassengers) {
            try {
                uint32_t vehicleId = static_cast<uint32_t>(reader.ReadVarInt());
                int32_t count = reader.ReadVarInt();
                std::vector<uint32_t> riders;
                for (int32_t i = 0; i < count; i++) riders.push_back(static_cast<uint32_t>(reader.ReadVarInt()));

                uint32_t localId = static_cast<uint32_t>(state->localEntityId.load());
                std::lock_guard lock(state->entitiesMutex);
                Entity* vehicle = state->FindEntity(vehicleId);
                if (vehicle != nullptr) {
                    for (uint32_t oldId : vehicle->passengers) {
                        if (oldId == localId) continue;
                        if (Entity* passenger = state->FindEntity(oldId)) passenger->vehicleId = -1;
                    }
                }
                if (state->ridingEntityId.load() == static_cast<int32_t>(vehicleId)) state->ridingEntityId.store(-1);

                for (uint32_t riderId : riders) {
                    if (riderId == localId) {
                        state->ridingEntityId.store(static_cast<int32_t>(vehicleId));
                    } else if (Entity* passenger = state->FindEntity(riderId)) {
                        passenger->vehicleId = static_cast<int32_t>(vehicleId);
                    }
                }
                if (vehicle != nullptr) vehicle->passengers = std::move(riders);
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Set Passengers: ") + e.what());
            }
            continue;
        }

        // The server snapping the vehicle we steer; RideController applies it.
        if (packetId == PlayS2C::VehicleMove) {
            try {
                glm::vec3 position = ReadVec3(reader);
                float yawDegrees = reader.ReadFloat();
                float pitchDegrees = reader.ReadFloat();
                if (state->rideController != nullptr && state->ridingEntityId.load() >= 0) {
                    state->rideController->ApplyServerMove(position, yawDegrees, pitchDegrees);
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Vehicle Move: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::TakeItemEntity) {
            try {
                uint32_t takenId = static_cast<uint32_t>(reader.ReadVarInt());
                uint32_t collectorId = static_cast<uint32_t>(reader.ReadVarInt());
                int32_t amount = reader.ReadVarInt();
                if (state->itemPickups != nullptr) state->itemPickups->Take(takenId, collectorId, amount);
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Take Item Entity: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::EntityDestroy) {
            try {
                int32_t count = reader.ReadVarInt();
                std::lock_guard lock(state->entitiesMutex);
                for (int32_t i = 0; i < count; i++) {
                    uint32_t entityId = static_cast<uint32_t>(reader.ReadVarInt());
                    glm::vec3 lastPosition{0.0f};
                    if (const Entity* entity = state->FindEntity(entityId)) lastPosition = entity->position;
                    TraceEntity(state, "REMOVE", packetId, payload, entityId, "", lastPosition, lastPosition);
                    UnlinkRider(state, entityId);
                    state->entities.erase(entityId);
                    state->playerEntities.erase(entityId);
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Remove Entities: ") + e.what());
            }
            continue;
        }

        // Knockback. For our own entity id this replaces our velocity
        // outright
        if (packetId == PlayS2C::SetEntityMotion) {
            try {
                int32_t entityId = reader.ReadVarInt();
                glm::vec3 velocity = ReadLpVec3(reader);
                if (entityId == state->localEntityId.load()) {
                    state->localMotion.Push({ LocalMotionEvent::Kind::SetVelocity, velocity });
                } else {
                    std::lock_guard lock(state->entitiesMutex);
                    if (Entity* entity = state->FindEntity(static_cast<uint32_t>(entityId))) {
                        entity->velocity = velocity;
                        TraceEntity(state, "MOTION", packetId, payload, static_cast<uint32_t>(entityId),
                            "velocity=" + std::to_string(velocity.x) + "," + std::to_string(velocity.y) + "," + std::to_string(velocity.z),
                            entity->position, entity->position);
                    }
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Set Entity Motion: ") + e.what());
            }
            continue;
        }

        // Only the knockback part matters here: it's added onto our velocity
        // (vanilla's handleExplosion). Everything after it (particles,
        // sound, block particle list) is left unread.
        if (packetId == PlayS2C::Explosion) {
            try {
                reader.ReadDouble(); reader.ReadDouble(); reader.ReadDouble(); // center
                reader.ReadFloat(); // radius
                reader.ReadInt(); // blockCount
                if (reader.ReadBool()) {
                    glm::vec3 knockback = ReadVec3(reader);
                    state->localMotion.Push({ LocalMotionEvent::Kind::AddVelocity, knockback });
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Explosion: ") + e.what());
            }
            continue;
        }

        // Both mean "this entity just took damage"
        if (packetId == PlayS2C::DamageEvent || packetId == PlayS2C::HurtAnimation) {
            try {
                uint32_t entityId = static_cast<uint32_t>(reader.ReadVarInt());
                std::lock_guard lock(state->entitiesMutex);
                if (Entity* entity = state->FindEntity(entityId)) {
                    entity->lastHurtTime = std::chrono::steady_clock::now();
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Damage Event/Hurt Animation: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::EntityEvent) {
            try {
                uint32_t entityId = static_cast<uint32_t>(reader.ReadInt());
                int8_t status = static_cast<int8_t>(reader.ReadByte());

                constexpr int8_t LEGACY_HURT = 2, DEATH = 3, TOTEM_OF_UNDYING = 35;
                constexpr int8_t REDUCED_DEBUG_INFO = 22, FULL_DEBUG_INFO = 23; // The gamerule changed.
                if ((status == REDUCED_DEBUG_INFO || status == FULL_DEBUG_INFO) && state->pvpTracker != nullptr
                    && static_cast<int32_t>(entityId) == state->localEntityId.load())
                {
                    state->pvpTracker->SetReducedDebugInfo(status == REDUCED_DEBUG_INFO);
                }
                std::lock_guard lock(state->entitiesMutex);
                if (Entity* entity = state->FindEntity(entityId)) {
                    if (status == LEGACY_HURT) entity->lastHurtTime = std::chrono::steady_clock::now();
                    else if (status == DEATH)
                    {
                        entity->dead = true;
                        entity->deathTime = std::chrono::steady_clock::now();
                    }
                    else if (status == TOTEM_OF_UNDYING) entity->dead = false;
                    // Everything else (shield block/break, eating, taming
                    // hearts, op-level updates, ...) has no visual here yet.
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Entity Event: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::Animate) {
            try {
                uint32_t entityId = static_cast<uint32_t>(reader.ReadVarInt());
                uint8_t animation = reader.ReadByte();

                constexpr uint8_t SWING_MAIN_HAND = 0, SWING_OFF_HAND = 3, CRITICAL_HIT = 4, MAGIC_CRITICAL_HIT = 5;
                std::lock_guard lock(state->entitiesMutex);
                if (Entity* entity = state->FindEntity(entityId)) {
                    auto now = std::chrono::steady_clock::now();
                    if (animation == SWING_MAIN_HAND || animation == SWING_OFF_HAND)
                    {
                        entity->lastSwingTime = now;
                        entity->lastSwingOffHand = animation == SWING_OFF_HAND;
                    }
                    else if (animation == CRITICAL_HIT || animation == MAGIC_CRITICAL_HIT)
                    {
                        entity->lastCritTime = now;
                        if (state->particles != nullptr)
                        {
                            // A burst around the entity, as vanilla's tracking emitter makes over a few ticks.
                            ParticleSpawn burst;
                            burst.type = state->particles->TypeId(animation == MAGIC_CRITICAL_HIT ? "enchanted_hit" : "crit");
                            burst.position = glm::dvec3(entity->position) + glm::dvec3(0.0, entity->boundingBox.y * 0.5f, 0.0);
                            burst.spread = glm::vec3(entity->boundingBox.x * 0.4f, entity->boundingBox.y * 0.3f, entity->boundingBox.x * 0.4f);
                            burst.speed = 0.35f;
                            burst.count = 24;
                            state->particles->Spawn(burst);
                        }
                    }
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Animate: ") + e.what());
            }
            continue;
        }

        // A player's or mob's held items and armor. Entries are read until one
        // doesn't have the "more follow" bit (0x80) set on its slot byte -
        // or until a Slot carries data components, after which the rest of
        // the packet can't be located (see ParsedSlot::complete); whatever
        // was read up to that point still applies.
        if (packetId == PlayS2C::SetEquipment) {
            try {
                uint32_t entityId = static_cast<uint32_t>(reader.ReadVarInt());
                std::vector<std::pair<uint8_t, ItemStack>> changes;
                for (;;) {
                    uint8_t slotByte = reader.ReadByte();
                    bool more = (slotByte & 0x80u) != 0;
                    ParsedSlot parsed = ReadItemStack(reader);
                    changes.emplace_back(static_cast<uint8_t>(slotByte & 0x7Fu), parsed.item);
                    if (!more || !parsed.complete) break;
                }

                std::lock_guard lock(state->entitiesMutex);
                if (Entity* wearer = state->FindEntity(entityId)) {
                    for (const auto& [slot, item] : changes) {
                        if (slot < EQUIPMENT_SLOT_COUNT) wearer->equipment[slot] = item;
                    }
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Set Equipment: ") + e.what());
            }
            continue;
        }

        // Players' metadata (health, pose and shared flags), what items, frames and
        // displays show, and for every other entity its fire and an orb's value.
        if (packetId == PlayS2C::SetEntityData) {
            try {
                uint32_t entityId = static_cast<uint32_t>(reader.ReadVarInt());
                bool isPlayer;
                bool isItem = false;
                bool isFrame = false;
                bool isDisplay = false;
                bool isRocket = false;
                bool isObject = false; // Any other entity: only its fire and an orb's value are read.
                bool isBlaze = false;
                {
                    std::lock_guard lock(state->entitiesMutex);
                    isPlayer = state->FindPlayerEntity(entityId) != nullptr;
                    if (!isPlayer)
                    {
                        if (const Entity* entity = state->FindEntity(entityId))
                        {
                            const EntityRegistry::EntityTypeInfo* info = EntityRegistry::Lookup(entity->type);
                            isItem = info != nullptr && info->name == "item";
                            isFrame = info != nullptr && (info->name == "item_frame" || info->name == "glow_item_frame");
                            isDisplay = entity->display.has_value();
                            isObject = !isItem && !isFrame;
                            isBlaze = info != nullptr && info->name == "blaze";
                            isRocket = info != nullptr && info->name == "firework_rocket";
                        }
                    }
                }
                // Our own metadata: only the absorption is used (the health comes in Set Health).
                const bool isLocal = static_cast<int32_t>(entityId) == state->localEntityId.load();
                if (isDisplay)
                {
                    std::lock_guard lock(state->entitiesMutex);
                    if (Entity* entity = state->FindEntity(entityId); entity && entity->display)
                    {
                        ReadDisplayEntityData(reader, *entity->display);
                    }
                    continue;
                }
                if (!isPlayer && !isItem && !isFrame && !isLocal && !isObject) continue;

                PlayerDataUpdate update = ReadPlayerEntityData(reader,
                    isBlaze ? BLAZE_FLAGS_INDEX : isRocket ? ATTACHED_INDEX : isObject ? LAST_OBJECT_INDEX : uint8_t{0xFF});
                if (isLocal && update.sharedFlags) state->localOnFire.store((*update.sharedFlags & 0x01u) != 0);
                if (isLocal && update.sharedFlags && state->tickLoop != nullptr) {
                    state->tickLoop->SetGliding((*update.sharedFlags & 0x80u) != 0); // The server's word ends or starts a glide.
                }
                if (isLocal && update.ticksFrozen) state->localTicksFrozen.store(*update.ticksFrozen);
                if (isLocal && update.absorption)
                {
                    std::lock_guard<std::mutex> lock(state->healthMutex);
                    state->absorption = std::max(0.0f, *update.absorption);
                }

                std::lock_guard lock(state->entitiesMutex);
                if (Entity* entity = state->FindEntity(entityId))
                {
                    // A blaze burns while it is charged, whatever its fire flag says (Blaze.isOnFire).
                    if (isBlaze) { if (update.blazeFlags) entity->onFire = (*update.blazeFlags & 0x01u) != 0; }
                    else if (update.sharedFlags) entity->onFire = (*update.sharedFlags & 0x01u) != 0;
                    if (update.attachedEntity && isRocket) entity->attachedEntityId = *update.attachedEntity;
                    if (update.orbValue && entity->IsExperienceOrb()) entity->experienceValue = std::max(0, *update.orbValue);
                }
                if (isFrame)
                {
                    if (Entity* entity = state->FindEntity(entityId))
                    {
                        if (update.itemId) entity->itemId = *update.itemId;
                        if (update.mapId) entity->mapId = *update.mapId;
                    }
                    continue;
                }
                if (isItem)
                {
                    if (Entity* entity = state->FindEntity(entityId); entity != nullptr && update.itemStack)
                    {
                        entity->itemStack = *update.itemStack;
                        entity->itemId = entity->itemStack.IsEmpty() ? 0 : entity->itemStack.DisplayItemId();
                    }
                    continue;
                }
                if (PlayerEntity* player = state->FindPlayerEntity(entityId)) {
                    if (update.sharedFlags) {
                        player->sneaking = (*update.sharedFlags & 0x02u) != 0;
                        player->sprinting = (*update.sharedFlags & 0x08u) != 0;
                        player->swimming = (*update.sharedFlags & 0x10u) != 0;
                        player->invisible = (*update.sharedFlags & 0x20u) != 0;
                        player->fallFlying = (*update.sharedFlags & 0x80u) != 0;
                    }
                    if (update.pose) player->pose = *update.pose;
                    if (update.health) {
                        player->health = *update.health;
                        // A player at 0 health is dying even if the Entity
                        // Event for it hasn't arrived (or never will).
                        if (*update.health <= 0.0f) player->dead = true;
                        else player->dead = false;
                    }
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Set Entity Data: ") + e.what());
            }
            continue;
        }

        // Our own attributes, fully resolved (base value plus modifiers) the
        // way vanilla's AttributeInstance.calculateValue does, into
        // state->attributes - this is what makes the attack cooldown follow
        // the held weapon (generic.attack_speed), and reach, movement speed,
        // gravity, etc. follow the server. Other entities' attributes aren't
        // needed.
        if (packetId == PlayS2C::UpdateAttributes) {
            try {
                int32_t entityId = reader.ReadVarInt();
                // Other entities only keep what a mount rides on.
                bool isLocal = entityId == state->localEntityId.load();
                if (isLocal && state->attributes == nullptr) continue;

                int32_t count = reader.ReadVarInt();
                for (int32_t i = 0; i < count; i++) {
                    int32_t key = reader.ReadVarInt();
                    double base = reader.ReadDouble();
                    int32_t modifierCount = reader.ReadVarInt();

                    double addValue = 0.0, multiplyBase = 0.0, multiplyTotal = 1.0;
                    for (int32_t m = 0; m < modifierCount; m++) {
                        std::string modifierId = reader.ReadString();
                        double amount = reader.ReadDouble();
                        int8_t operation = static_cast<int8_t>(reader.ReadByte());
                        // TickLoop applies sprint speed itself
                        if (modifierId == "minecraft:sprinting") continue;
                        if (operation == 0) addValue += amount;
                        else if (operation == 1) multiplyBase += amount;
                        else if (operation == 2) multiplyTotal *= 1.0 + amount;
                    }

                    if (key < 0 || static_cast<size_t>(key) >= ATTRIBUTE_NAMES.size()) continue;
                    double value = base + addValue;
                    value = (value + value * multiplyBase) * multiplyTotal;
                    if (isLocal) {
                        state->attributes->SetDouble(ATTRIBUTE_NAMES[static_cast<size_t>(key)], value);
                    } else {
                        std::string_view name = ATTRIBUTE_NAMES[static_cast<size_t>(key)];
                        std::lock_guard lock(state->entitiesMutex);
                        if (Entity* entity = state->FindEntity(static_cast<uint32_t>(entityId))) {
                            if (name == "generic.movement_speed") entity->movementSpeed = static_cast<float>(value);
                            else if (name == "generic.jump_strength") entity->jumpStrength = static_cast<float>(value);
                        }
                    }
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Update Attributes: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::Commands) {
            try {
                std::shared_ptr<const CommandTree> tree = CommandTree::Read(reader);
                Log::Info("[NET] Command tree: " + std::to_string(tree->Size()) + " nodes");
                std::lock_guard<std::mutex> lock(state->commandsMutex);
                state->commands = std::move(tree);
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Commands: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::WorldParticles) {
            try {
                reader.ReadBool(); // long distance: nothing here depends on it
                ParticleSpawn spawn;
                spawn.alwaysShow = reader.ReadBool();
                double x = reader.ReadDouble();
                double y = reader.ReadDouble();
                double z = reader.ReadDouble();
                spawn.position = glm::dvec3(x, y, z);
                spawn.spread.x = reader.ReadFloat();
                spawn.spread.y = reader.ReadFloat();
                spawn.spread.z = reader.ReadFloat();
                spawn.speed = reader.ReadFloat();
                spawn.count = reader.ReadInt();
                spawn.type = reader.ReadVarInt();
                if (state->particles != nullptr) {
                    // Only the types that carry a color or size need their data read: it is the last thing in the packet.
                    const std::string& name = state->particles->TypeName(spawn.type);
                    if (name == "dust") {
                        spawn.color = static_cast<uint32_t>(reader.ReadInt());
                        spawn.scale = std::clamp(reader.ReadFloat(), 0.01f, 4.0f);
                    } else if (name == "dust_color_transition") {
                        spawn.color = static_cast<uint32_t>(reader.ReadInt());
                        reader.ReadInt(); // the color it fades to
                        spawn.scale = std::clamp(reader.ReadFloat(), 0.01f, 4.0f);
                    } else if (name == "entity_effect" || name == "tinted_leaves") {
                        // ARGB: the top byte is the alpha.
                        int32_t argb = reader.ReadInt();
                        spawn.color = static_cast<uint32_t>(argb) & 0x00FFFFFFu;
                        spawn.alpha = static_cast<float>((argb >> 24) & 0xFF) / 255.0f;
                    } else if (name == "effect" || name == "instant_effect") {
                        spawn.color = static_cast<uint32_t>(reader.ReadInt());
                        spawn.power = reader.ReadFloat();
                    }
                    state->particles->Spawn(spawn);
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Level Particles: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::PlayerInfoUpdate) {
            try {
                uint8_t actions = reader.ReadByte();
                constexpr uint8_t ADD_PLAYER = 0x01, INITIALIZE_CHAT = 0x02, UPDATE_GAME_MODE = 0x04,
                                   UPDATE_LISTED = 0x08, UPDATE_LATENCY = 0x10, UPDATE_DISPLAY_NAME = 0x20,
                                   UPDATE_HAT = 0x40, UPDATE_LIST_ORDER = 0x80;

                int32_t count = reader.ReadVarInt();
                for (int32_t i = 0; i < count; i++) {
                    std::array<uint8_t, 16> uuid{};
                    reader.ReadBytes(uuid.data(), uuid.size());

                    std::optional<std::string> name;
                    std::optional<GameMode> gameMode;
                    std::string textures;
                    if (actions & ADD_PLAYER) {
                        name = reader.ReadString();
                        int32_t propCount = reader.ReadVarInt();
                        for (int32_t p = 0; p < propCount; p++) {
                            std::string propertyName = reader.ReadString();
                            std::string propertyValue = reader.ReadString();
                            if (reader.ReadBool()) reader.ReadString(); // signature, when present
                            if (propertyName == "textures") textures = propertyValue;
                        }
                    }
                    if (actions & INITIALIZE_CHAT) {
                        if (reader.ReadBool()) { // chat session present
                            reader.Skip(16); // session uuid
                            reader.ReadLong(); // public key expire time
                            reader.Skip(static_cast<size_t>(reader.ReadVarInt())); // key bytes
                            reader.Skip(static_cast<size_t>(reader.ReadVarInt())); // key signature
                        }
                    }
                    if (actions & UPDATE_GAME_MODE) gameMode = static_cast<GameMode>(reader.ReadVarInt());
                    if (actions & UPDATE_LISTED) reader.ReadVarInt();
                    if (actions & UPDATE_LATENCY) {
                        int32_t latency = reader.ReadVarInt();
                        if (state->pvpTracker != nullptr && uuid == loginUuid) state->pvpTracker->SetPing(latency);
                    }
                    if (actions & UPDATE_DISPLAY_NAME) {
                        if (reader.ReadBool()) ReadTextComponent(reader); // display name NBT, unused
                    }
                    if (actions & UPDATE_LIST_ORDER) reader.ReadVarInt();
                    if (actions & UPDATE_HAT) reader.ReadBool();

                    // Skin from the server's profile: Mojang's own for online mode, or a skin plugin's for offline mode.
                    std::string skinUrl;
                    bool skinSlim = false;
                    if (!textures.empty() && SkinFetcher::ParseTexturesProperty(textures, skinUrl, skinSlim)) {
                        std::lock_guard<std::mutex> lock(state->skinSourcesMutex);
                        state->skinSources[FormatUuid(uuid)] = { skinUrl, skinSlim };
                    }

                    if (name.has_value() || gameMode.has_value()) {
                        std::lock_guard<std::mutex> lock(state->playerListMutex);
                        if (name.has_value()) state->playerList[FormatUuid(uuid)] = *name;
                        if (gameMode.has_value()) state->playerGameModes[FormatUuid(uuid)] = *gameMode;
                    }

                    // Keep an already-spawned PlayerEntity in step too
                    // (normally the tab-list entry comes first and Spawn
                    // Entity copies it
                    if (name.has_value() || gameMode.has_value()) {
                        std::lock_guard<std::mutex> lock(state->entitiesMutex);
                        for (auto& [id, player] : state->playerEntities) {
                            if (player.uuid != uuid) continue;
                            if (name.has_value()) player.username = *name;
                            if (gameMode.has_value()) player.gameMode = *gameMode;
                        }
                    }
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Player Info Update: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::BlockBreakAnimation) {
            try {
                uint32_t breaker = static_cast<uint32_t>(reader.ReadVarInt());
                int32_t x = 0, y = 0, z = 0;
                reader.ReadPosition(x, y, z);
                int stage = static_cast<int8_t>(reader.ReadByte());
                std::lock_guard<std::mutex> lock(state->blockBreaksMutex);
                if (stage < 0 || stage > 9) state->blockBreaks.erase(breaker);
                else state->blockBreaks[breaker] = { glm::ivec3(x, y, z), stage };
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Block Break Animation: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::UpdateTeams) {
            try {
                std::string teamName = reader.ReadString();
                int8_t mode = static_cast<int8_t>(reader.ReadByte());
                std::lock_guard<std::mutex> lock(state->teamsMutex);
                if (mode == 1) {
                    state->teams.erase(teamName);
                } else {
                    Application::TeamInfo& team = state->teams[teamName];
                    if (mode == 0 || mode == 2) {
                        ReadTextComponent(reader); // Display name, unused.
                        reader.ReadByte();         // Flags.
                        team.hideNameTag = reader.ReadVarInt() == 1;
                        reader.ReadVarInt();       // Collision rule.
                        int32_t formatting = reader.ReadVarInt();
                        team.color = formatting >= 0 && formatting <= 15 ? formatting : -1;
                        team.prefix = ReadTextComponent(reader);
                        team.suffix = ReadTextComponent(reader);
                    }
                    if (mode == 0 || mode == 3 || mode == 4) {
                        int32_t count = reader.ReadVarInt();
                        for (int32_t i = 0; i < count; i++) {
                            std::string member = reader.ReadString();
                            auto found = std::find(team.members.begin(), team.members.end(), member);
                            if (mode == 4) {
                                if (found != team.members.end()) team.members.erase(found);
                            } else if (found == team.members.end()) {
                                // A player is on one team at a time.
                                for (auto& [otherName, other] : state->teams) {
                                    if (&other == &team) continue;
                                    auto old = std::find(other.members.begin(), other.members.end(), member);
                                    if (old != other.members.end()) other.members.erase(old);
                                }
                                team.members.push_back(member);
                            }
                        }
                    }
                }
                state->teamsVersion.fetch_add(1);
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Update Teams: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::PlayerInfoRemove) {
            try {
                int32_t count = reader.ReadVarInt();
                std::lock_guard<std::mutex> lock(state->playerListMutex);
                for (int32_t i = 0; i < count; i++) {
                    std::array<uint8_t, 16> uuid{};
                    reader.ReadBytes(uuid.data(), uuid.size());
                    state->playerList.erase(FormatUuid(uuid));
                    state->playerGameModes.erase(FormatUuid(uuid));
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Player Info Remove: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::SystemChatMessage) {
            try {
                ChatEvent event;
                event.message = ReadTextComponent(reader);
                bool overlay = reader.ReadBool();
                if (overlay) GUI::HudState::Get().SetActionBar(event.message); // Not in the scrollback: the action bar widget shows it.
                else
                {
                    GUI::Chat::AddMessage(event);
                    FireChatReceived(state, event);
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse System Chat Message: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::PlayerChatMessage) {
            // Logged unconditionally, before parsing even starts
            Log::Info("[NET] Received PlayerChatMessage, " + std::to_string(payload.size()) + " bytes");

            try {
                PlayerChatHeader header = PlayerChatHeader::Read(reader);

                std::vector<ChatSegment> message;
                if (reader.ReadBool()) message = ReadTextComponent(reader); // Unsigned Content: preferred display form
                if (message.empty()) message = { ChatSegment{ header.content, 0xFFFFFFu } };

                // The filter mask is only read past: Client Information asks for no filtering, so it changes nothing.
                int32_t filterType = reader.ReadVarInt();
                if (filterType == 2) { // PARTIALLY_FILTERED
                    int32_t longCount = reader.ReadVarInt();
                    if (longCount < 0) throw std::runtime_error("negative filter mask length");
                    reader.Skip(static_cast<size_t>(longCount) * 8);
                }

                int32_t chatType = ReadChatType(reader);
                std::vector<ChatSegment> sender = ReadTextComponent(reader);
                std::vector<ChatSegment> target;
                bool hasTarget = reader.ReadBool();
                if (hasTarget) target = ReadTextComponent(reader); // Whisper or team message recipient.
                ChatEvent event = MakeChatEvent(chatType, std::move(sender), std::move(message), hasTarget ? &target : nullptr);
                event.signature = header.signature;

                GUI::Chat::AddMessage(event);
                FireChatReceived(state, event);
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Player Chat Message: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::DeleteChat) {
            try {
                if (state->secureChat != nullptr) {
                    if (auto deleted = state->secureChat->ReceiveDeleteChat(reader)) GUI::Chat::DeleteMessage(*deleted);
                }
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Delete Chat: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::DisguisedChatMessage) {
            // The server's own text under a chat type: /say, /me, /msg and plugin broadcasts.
            try {
                std::vector<ChatSegment> message = ReadTextComponent(reader);
                int32_t chatType = ReadChatType(reader);
                std::vector<ChatSegment> sender = ReadTextComponent(reader);
                std::vector<ChatSegment> target;
                bool hasTarget = reader.ReadBool();
                if (hasTarget) target = ReadTextComponent(reader);
                ChatEvent event = MakeChatEvent(chatType, std::move(sender), std::move(message), hasTarget ? &target : nullptr);
                GUI::Chat::AddMessage(event);
                FireChatReceived(state, event);
            } catch (const std::exception& e) {
                Log::Error(std::string("[NET] Failed to parse Disguised Chat Message: ") + e.what());
            }
            continue;
        }

        if (packetId == PlayS2C::Disconnect) {
            // Same anonymousNbt reason field as the Configuration-state
            // Disconnect above
            disconnectReason = DisconnectReason::FromNetwork(reader);
            lastError = disconnectReason.text;
            Log::Error("Server disconnected: " + lastError);
            return;
        }

        {
            // Logged once per distinct id, not once per occurrence
            static std::unordered_set<int32_t> loggedIds;
            if (loggedIds.insert(packetId).second) {
                std::ostringstream oss;
                oss << "\x1b[90mNetwork:\x1b[0m Unhandled Play packet id \x1b[38;2;130;180;140m0x" << std::hex << packetId
                    << std::dec << "\x1b[0m (" << payload.size() << " bytes).";
                Log::Info(oss.str());
            }
        }
    }
}

void SendChatMessage(Application* state, const std::string& message)
{
    if (state->activeConnection.load() == nullptr || state->secureChat == nullptr) {
        Log::Info("Dropped outgoing chat message, no active connection: " + message);
        return;
    }
    state->secureChat->QueueMessage(message);
    Log::Info("[NET] Queued chat message: " + message);
}

void SendChatCommand(Application* state, const std::string& command)
{
    if (state->activeConnection.load() == nullptr || state->secureChat == nullptr) {
        Log::Info("Dropped outgoing command, no active connection: /" + command);
        return;
    }
    state->secureChat->QueueCommand(command);
    Log::Info("[NET] Queued chat command: /" + command);
}

bool SendUnattendedCommand(Application* state, const std::string& command)
{
    std::shared_ptr<const CommandTree> tree;
    {
        std::lock_guard<std::mutex> lock(state->commandsMutex);
        tree = state->commands;
    }
    if (!CommandWalker(tree).SignableArguments(command).empty()) return false;
    SendChatCommand(state, command);
    return true;
}

void SendRespawnRequest(Application* state)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) {
        Log::Info("Dropped respawn request, no active connection.");
        return;
    }

    try {
        PacketWriter writer;
        writer.WriteVarInt(0); // action 0 = perform_respawn.
        connection->QueuePacket(PlayC2S::ClientCommand, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send respawn request: ") + e.what());
    }
}

void SendAttack(Application* state, uint32_t targetEntityId)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) {
        Log::Info("[NET] Dropped attack, no active connection.");
        return;
    }

    try {
        PacketWriter writer;
        writer.WriteVarInt(static_cast<int32_t>(targetEntityId));
        connection->QueuePacket(PlayC2S::Attack, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send attack: ") + e.what());
    }
}

void SendSwing(Application* state, int32_t hand)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) return; // Nothing to animate for anyone without a session

    try {
        PacketWriter writer;
        writer.WriteVarInt(hand);
        connection->QueuePacket(PlayC2S::SwingArm, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send arm swing: ") + e.what());
    }
}

void SendHeldItemSlot(Application* state, uint8_t slot)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) {
        Log::Info("Dropped held-item-slot report, no active connection.");
        return;
    }

    try {
        PacketWriter writer;
        writer.WriteShort(static_cast<int16_t>(slot));
        connection->QueuePacket(PlayC2S::SetHeldItem, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send held item slot: ") + e.what());
    }
}

void SendPlayerAbilities(Application* state, bool flying)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) {
        Log::Info("Dropped player-abilities report, no active connection.");
        return;
    }

    try {
        // Serverbound packet_abilities is flags i8 only: echo back every
        // ability bit this client tracks (flying, mayFly, instabuild) so the
        // server doesn't read the missing ones as revoked.
        uint8_t flags = static_cast<uint8_t>((state->mayFly.load() ? 0x04 : 0x00)
            | (flying ? 0x02 : 0x00)
            | (state->canInstabuild.load() ? 0x08 : 0x00));
        PacketWriter writer;
        writer.WriteBytes(&flags, 1);
        connection->QueuePacket(PlayC2S::PlayerAbilities, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send player abilities: ") + e.what());
    }
}

namespace {

void WriteHashedSlot(PacketWriter& writer, const ItemStack& item)
{
    writer.WriteVarInt(item.itemId);
    writer.WriteVarInt(item.count);
    writer.WriteVarInt(0); // No component hashes are tracked by ItemStack yet.
    writer.WriteVarInt(0); // No removed components.
}

void WriteOptionalHashedSlot(PacketWriter& writer, const ItemStack& item)
{
    bool present = !item.IsEmpty();
    writer.WriteBool(present);
    if (present) WriteHashedSlot(writer, item);
}

}

void SendInventoryClick(Application* state, int32_t windowId, int32_t stateId, int32_t slot,
                        uint8_t button, const ItemStack& slotItem, const ItemStack& carriedItem)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) return;

    try {
        PacketWriter writer;
        writer.WriteVarInt(windowId);
        writer.WriteVarInt(stateId);
        writer.WriteShort(static_cast<int16_t>(slot));
        uint8_t mouseButton = button;
        writer.WriteBytes(&mouseButton, 1);
        writer.WriteVarInt(0); // Mode 0: ordinary slot click.
        bool slotClicked = slot >= 0;
        writer.WriteVarInt(slotClicked ? 1 : 0);
        if (slotClicked) {
            writer.WriteShort(static_cast<int16_t>(slot));
            WriteOptionalHashedSlot(writer, slotItem);
        }
        WriteOptionalHashedSlot(writer, carriedItem);
        connection->QueuePacket(PlayC2S::WindowClick, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send inventory click: ") + e.what());
    }
}

void SendInventoryAction(Application* state, int32_t windowId, int32_t stateId, int32_t slot,
                         uint8_t button, int32_t mode, const ItemStack& carriedItem)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) return;

    try {
        PacketWriter writer;
        writer.WriteVarInt(windowId);
        writer.WriteVarInt(stateId);
        writer.WriteShort(static_cast<int16_t>(slot));
        uint8_t mouseButton = button;
        writer.WriteBytes(&mouseButton, 1);
        writer.WriteVarInt(mode);
        writer.WriteVarInt(0); // Changed slots: none claimed
        WriteOptionalHashedSlot(writer, carriedItem);
        connection->QueuePacket(PlayC2S::WindowClick, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send inventory action: ") + e.what());
    }
}

void SendContainerClick(Application* state, int32_t windowId, int32_t stateId, int32_t slot, uint8_t button,
                        int32_t mode, const std::vector<std::pair<int32_t, ItemStack>>& changed,
                        const ItemStack& carriedItem)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) return;

    try {
        PacketWriter writer;
        writer.WriteVarInt(windowId);
        writer.WriteVarInt(stateId);
        writer.WriteShort(static_cast<int16_t>(slot));
        uint8_t mouseButton = button;
        writer.WriteBytes(&mouseButton, 1);
        writer.WriteVarInt(mode);
        // The protocol caps the array at 128 entries; a window has far fewer slots.
        writer.WriteVarInt(static_cast<int32_t>(changed.size()));
        for (const auto& [index, item] : changed) {
            writer.WriteShort(static_cast<int16_t>(index));
            WriteOptionalHashedSlot(writer, item);
        }
        WriteOptionalHashedSlot(writer, carriedItem);
        connection->QueuePacket(PlayC2S::WindowClick, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send container click: ") + e.what());
    }
}

void SendCustomClickAction(Application* state, const std::string& id, const std::string& payloadJson)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) return;

    try {
        PacketWriter writer;
        writer.WriteString(id);
        nlohmann::json payload = payloadJson.empty() ? nlohmann::json(nullptr) : nlohmann::json::parse(payloadJson);
        writer.WriteBool(!payload.is_null());
        if (!payload.is_null()) {
            NBT::Tag tag = Dialogs::JsonToTag(payload);
            std::ostringstream bytes(std::ios::binary);
            uint8_t type = static_cast<uint8_t>(tag.type);
            bytes.write(reinterpret_cast<const char*>(&type), 1);
            NBT::WriteTag(bytes, "", tag, false); // Network NBT carries no root name.
            std::string data = bytes.str();
            writer.WriteBytes(reinterpret_cast<const uint8_t*>(data.data()), data.size());
        }
        if (state->connectionPhase.load() == ConnectionPhase::Configuring) connection->QueueConfigurationPacket(ConfigC2S::CustomClickAction, writer.Data());
        else connection->QueuePacket(PlayC2S::CustomClickAction, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send a custom click action: ") + e.what());
    }
}

void SendInventoryClose(Application* state, int32_t windowId)
{
    if (windowId == 0) return;
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) return;
    Log::Info("Sending close window id=" + std::to_string(windowId));

    try {
        PacketWriter writer;
        writer.WriteVarInt(windowId);
        connection->QueuePacket(PlayC2S::CloseWindow, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to close inventory window: ") + e.what());
    }
}

void SendInteractEntity(Application* state, uint32_t entityId, Hand hand, bool sneaking)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) {
        Log::Info("Dropped entity interact, no active connection.");
        return;
    }

    try {
        PacketWriter writer;
        writer.WriteVarInt(static_cast<int32_t>(entityId));
        writer.WriteVarInt(static_cast<int32_t>(hand));
        // location (lpVec3) - see PacketIds.hpp::UseEntity's own comment on
        // why this is always the entity's own origin for now.
        uint8_t zeroLpVec3 = 0; // lpVec3 encodes (0,0,0) as one zero byte
        writer.WriteBytes(&zeroLpVec3, 1);
        writer.WriteBool(sneaking);
        connection->QueuePacket(PlayC2S::UseEntity, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send entity interact: ") + e.what());
    }
}

void SendPlayerAction(Application* state, DigStatus status, glm::ivec3 position, glm::ivec3 face)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) {
        Log::Info("Dropped player action, no active connection.");
        return;
    }

    try {
        PacketWriter writer;
        writer.WriteVarInt(static_cast<int32_t>(status));
        writer.WritePosition(position.x, position.y, position.z);
        uint8_t faceByte = static_cast<uint8_t>(DirectionToProtocolId(face));
        writer.WriteBytes(&faceByte, 1);
        writer.WriteVarInt(state->interactionSequence.fetch_add(1, std::memory_order_relaxed) + 1);
        connection->QueuePacket(PlayC2S::BlockDig, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send player action: ") + e.what());
    }
}

void SendArmAnimation(Application* state, Hand hand)
{
    state->localSwing.Swing(hand == Hand::Off, state->GetSwingDuration());

    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) {
        Log::Info("Dropped arm animation, no active connection.");
        return;
    }

    try {
        PacketWriter writer;
        writer.WriteVarInt(static_cast<int32_t>(hand));
        connection->QueuePacket(PlayC2S::ArmAnimation, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send arm animation: ") + e.what());
    }
}

void SendBlockPlace(Application* state, Hand hand, glm::ivec3 position, glm::ivec3 face, glm::vec3 cursor)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) {
        Log::Info("Dropped block place, no active connection.");
        return;
    }

    try {
        PacketWriter writer;
        writer.WriteVarInt(static_cast<int32_t>(hand));
        writer.WritePosition(position.x, position.y, position.z);
        writer.WriteVarInt(DirectionToProtocolId(face));
        writer.WriteFloat(cursor.x);
        writer.WriteFloat(cursor.y);
        writer.WriteFloat(cursor.z);
        writer.WriteBool(false); // insideBlock
        writer.WriteBool(false); // worldBorderHit
        writer.WriteVarInt(state->interactionSequence.fetch_add(1, std::memory_order_relaxed) + 1);
        connection->QueuePacket(PlayC2S::BlockPlace, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send block place: ") + e.what());
    }
}

void SendPickItemFromBlock(Application* state, glm::ivec3 position)
{
	std::shared_ptr<Connection> connection = state->activeConnection.load();
	if (!connection) return;
	PacketWriter writer;
	writer.WritePosition(position.x, position.y, position.z);
	writer.WriteBool(true); // includeData.
	connection->QueuePacket(PlayC2S::PickItemFromBlock, writer.Data());
}

namespace {

// UntrustedSlot (protocol.json): itemCount varint; when nonzero, itemId,
// addedComponentCount, removedComponentCount, then both component arrays.
// ItemStack tracks no components yet, so both counts are always 0.
void WriteUntrustedSlot(PacketWriter& writer, const ItemStack& item)
{
    writer.WriteVarInt(item.IsEmpty() ? 0 : item.count);
    if (item.IsEmpty()) return;
    writer.WriteVarInt(item.itemId);
    writer.WriteVarInt(0); // addedComponentCount
    writer.WriteVarInt(0); // removedComponentCount
}

}

void SendSetCreativeSlot(Application* state, int16_t slot, const ItemStack& item)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) return;

    try {
        PacketWriter writer;
        writer.WriteShort(slot);
        WriteUntrustedSlot(writer, item);
        connection->QueuePacket(PlayC2S::SetCreativeSlot, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send creative slot: ") + e.what());
    }
}

void SendUseItem(Application* state, Hand hand, float yaw, float pitch)
{
    std::shared_ptr<Connection> connection = state->activeConnection.load();
    if (connection == nullptr) {
        Log::Info("Dropped use item, no active connection.");
        return;
    }

    try {
        PacketWriter writer;
        writer.WriteVarInt(static_cast<int32_t>(hand));
        writer.WriteVarInt(state->interactionSequence.fetch_add(1, std::memory_order_relaxed) + 1);
        writer.WriteFloat(yaw);
        writer.WriteFloat(pitch);
        connection->QueuePacket(PlayC2S::UseItem, writer.Data());
    } catch (const std::exception& e) {
        Log::Error(std::string("[NET] Failed to send use item: ") + e.what());
    }
}

} // namespace Volcano
