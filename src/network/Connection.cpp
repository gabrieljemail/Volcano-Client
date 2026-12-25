#include "Connection.hpp"
#include "VarInt.hpp"
#include "../Config.hpp"
#include "../Logger.hpp"
#include "NetworkStats.hpp"
#include "PacketIds.hpp"
#include "models/PacketEvent.hpp"
#include <openssl/evp.h>
#include <zlib.h>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace Volcano {

namespace {

// Vanilla's own MAX_PACKET_SIZE, applied to both the wire frame length and a
// compressed packet's declared uncompressed size. Both numbers come straight
// off the socket before a single byte of them has been validated, and both
// are fed directly to a vector's sizing constructor
constexpr int32_t MAX_PACKET_SIZE = 2097152;

// Packets whose body the packet log leaves out, so chat signatures never reach the disk. Play state ids.
bool CarriesChatSignature(const char* direction, int32_t packetId)
{
    if (!PacketEvents::IsPlayActive()) return false;
    if (direction[0] == 'S') return packetId == PlayS2C::PlayerChatMessage || packetId == PlayS2C::DeleteChat;
    return packetId == PlayC2S::ChatMessage || packetId == PlayC2S::ChatCommandSigned || packetId == PlayC2S::ChatSessionUpdate;
}

// Validates a length field read off the wire before it's used to size a
// buffer. Negative is always malformed (a 5-byte VarInt can encode one, and
// static_cast<size_t> of it is SIZE_MAX).
int32_t CheckedLength(int32_t length, const char* what)
{
    if (length < 0 || length > MAX_PACKET_SIZE)
    {
        throw std::runtime_error(std::string("Malformed ") + what + " (" + std::to_string(length)
            + ") - stream is desynced or the server is not speaking this protocol");
    }
    return length;
}

std::vector<uint8_t> ZlibCompress(const std::vector<uint8_t>& data)
{
    uLongf destLen = compressBound(static_cast<uLong>(data.size()));
    std::vector<uint8_t> dest(destLen);
    int result = compress2(dest.data(), &destLen, data.data(), static_cast<uLong>(data.size()), Z_DEFAULT_COMPRESSION);
    if (result != Z_OK) throw std::runtime_error("zlib compress2 failed");
    dest.resize(destLen);
    return dest;
}

std::vector<uint8_t> ZlibDecompress(const uint8_t* data, size_t size, int32_t uncompressedSize)
{
    CheckedLength(uncompressedSize, "compressed packet's declared uncompressed size");
    std::vector<uint8_t> dest(static_cast<size_t>(uncompressedSize));
    uLongf destLen = static_cast<uLongf>(uncompressedSize);
    int result = uncompress(dest.data(), &destLen, data, static_cast<uLong>(size));
    if (result != Z_OK) throw std::runtime_error("zlib uncompress failed");
    dest.resize(destLen);
    return dest;
}

} // namespace

struct Connection::Cipher
{
    EVP_CIPHER_CTX* encrypt = EVP_CIPHER_CTX_new();
    EVP_CIPHER_CTX* decrypt = EVP_CIPHER_CTX_new();
    ~Cipher()
    {
        EVP_CIPHER_CTX_free(encrypt);
        EVP_CIPHER_CTX_free(decrypt);
    }
};

Connection::Connection(asio::io_context& ioContext) : socket(ioContext) {}

Connection::~Connection() = default;

void Connection::EnableEncryption(const std::array<uint8_t, 16>& sharedSecret)
{
    auto created = std::make_unique<Cipher>();
    if (EVP_EncryptInit_ex(created->encrypt, EVP_aes_128_cfb8(), nullptr, sharedSecret.data(), sharedSecret.data()) != 1
        || EVP_DecryptInit_ex(created->decrypt, EVP_aes_128_cfb8(), nullptr, sharedSecret.data(), sharedSecret.data()) != 1)
    {
        throw std::runtime_error("Couldn't start the connection's encryption");
    }
    cipher = std::move(created);
    // Anything already buffered arrived after the key exchange, so it is ciphertext too.
    DecryptInPlace(readBuffer.data() + readPos, readEnd - readPos);
}

void Connection::DecryptInPlace(uint8_t* data, size_t count)
{
    if (cipher == nullptr || count == 0) return;
    int written = 0;
    EVP_DecryptUpdate(cipher->decrypt, data, &written, data, static_cast<int>(count));
}

void Connection::ReadExact(uint8_t* destination, size_t count)
{
    while (count > 0)
    {
        if (readPos == readEnd)
        {
            // A read as big as the buffer goes straight to the caller; anything smaller refills the buffer.
            if (count >= READ_BUFFER_SIZE)
            {
                asio::read(socket, asio::buffer(destination, count));
                DecryptInPlace(destination, count);
                return;
            }
            size_t received = socket.read_some(asio::buffer(readBuffer.data(), readBuffer.size()));
            DecryptInPlace(readBuffer.data(), received);
            readPos = 0;
            readEnd = received;
        }
        size_t take = std::min(count, readEnd - readPos);
        std::memcpy(destination, readBuffer.data() + readPos, take);
        readPos += take;
        destination += take;
        count -= take;
    }
}

void Connection::WriteAll(const std::vector<uint8_t>& data)
{
    if (cipher == nullptr)
    {
        asio::write(socket, asio::buffer(data));
        return;
    }
    std::vector<uint8_t> sealed(data.size());
    int written = 0;
    EVP_EncryptUpdate(cipher->encrypt, sealed.data(), &written, data.data(), static_cast<int>(data.size()));
    asio::write(socket, asio::buffer(sealed));
}

void Connection::SendPacket(int32_t packetId, const std::vector<uint8_t>& payload)
{
    LogPacket("C2S", packetId, payload.data(), payload.size());
    if (threshold < 0) SendUncompressed(packetId, payload);
    else SendCompressed(packetId, payload);
    networkStats.RecordOut(packetId, payload.size()); // After the write, so only packets that went out count.
}

void Connection::QueuePacket(int32_t packetId, std::vector<uint8_t> payload)
{
    // Serverbound tap: listeners may edit the packet or drop it.
    PacketEvent event{ PacketEvent::Direction::SERVERBOUND, packetId, payload };
    if (!PacketEvents::Dispatch(event)) return;

    std::lock_guard<std::mutex> lock(outboundMutex);
    outbound.push_back({ packetId, std::move(payload), false });
}

void Connection::QueueConfigurationPacket(int32_t packetId, std::vector<uint8_t> payload)
{
    PacketEvent event{ PacketEvent::Direction::SERVERBOUND, packetId, payload };
    if (!PacketEvents::Dispatch(event)) return;

    std::lock_guard<std::mutex> lock(outboundMutex);
    outbound.push_back({ packetId, std::move(payload), true });
}

void Connection::FlushOutbound(bool configuration)
{
    // Swap the queue out under the lock and write outside it, so a
    // cross-thread QueuePacket() never blocks behind a socket write
    std::vector<QueuedPacket> pending;
    {
        std::lock_guard<std::mutex> lock(outboundMutex);
        if (outbound.empty()) return;
        pending.swap(outbound);
    }

    for (const QueuedPacket& packet : pending)
    {
        if (packet.configuration != configuration) continue; // Meant for the other state: its IDs would mean something else here.
        SendPacket(packet.packetId, packet.payload);
    }
}

void Connection::SendUncompressed(int32_t packetId, const std::vector<uint8_t>& payload)
{
    PacketWriter idAndPayload;
    idAndPayload.WriteVarInt(packetId);
    idAndPayload.WriteBytes(payload.data(), payload.size());

    PacketWriter framed;
    framed.WriteVarInt(static_cast<int32_t>(idAndPayload.Data().size()));
    framed.WriteBytes(idAndPayload.Data().data(), idAndPayload.Data().size());

    WriteAll(framed.Data());
}

void Connection::SendCompressed(int32_t packetId, const std::vector<uint8_t>& payload)
{
    PacketWriter idAndPayload;
    idAndPayload.WriteVarInt(packetId);
    idAndPayload.WriteBytes(payload.data(), payload.size());
    const auto& uncompressed = idAndPayload.Data();

    PacketWriter body;
    if (static_cast<int32_t>(uncompressed.size()) >= threshold)
    {
        auto compressed = ZlibCompress(uncompressed);
        body.WriteVarInt(static_cast<int32_t>(uncompressed.size())); // dataLength = uncompressed size
        body.WriteBytes(compressed.data(), compressed.size());
    }
    else
    {
        body.WriteVarInt(0); // dataLength == 0 means "not compressed"
        body.WriteBytes(uncompressed.data(), uncompressed.size());
    }

    PacketWriter framed;
    framed.WriteVarInt(static_cast<int32_t>(body.Data().size()));
    framed.WriteBytes(body.Data().data(), body.Data().size());

    WriteAll(framed.Data());
}

uint8_t Connection::ReadByteBlocking()
{
    uint8_t byte;
    ReadExact(&byte, 1);
    return byte;
}

int32_t Connection::ReadPacket(std::vector<uint8_t>& outPayload)
{
    int32_t packetId = threshold < 0 ? ReadPacketRaw(outPayload) : ReadPacketCompressed(outPayload);
    LogPacket("S2C", packetId, outPayload.data(), outPayload.size());
    networkStats.RecordIn(packetId, outPayload.size());
    return packetId;
}

bool Connection::WaitForReadable(std::chrono::milliseconds timeout)
{
    // Bytes already read ahead count as readable; the socket itself would report nothing for them.
    if (readPos < readEnd) return true;

    auto& ctx = static_cast<asio::io_context&>(socket.get_executor().context());
    asio::steady_timer timer(ctx);
    timer.expires_after(timeout);

    bool dataReady = false;
    // Both handlers below are guaranteed to fire exactly once each (asio
    // completes every async op, successfully or with operation_aborted) -
    // waiting for both before returning means neither is left posted to
    // this io_context with a dangling reference into this stack frame,
    // which a later WaitForReadable() call's ctx.run_one() could otherwise
    // service after these locals no longer exist.
    int pending = 2;

    socket.async_wait(asio::socket_base::wait_read, [&](const asio::error_code& ec) {
        if (!ec) dataReady = true;
        timer.cancel();
        --pending;
    });
    timer.async_wait([&](const asio::error_code&) {
        socket.cancel();
        --pending;
    });

    // This io_context is otherwise never run (see the class comment) -
    // only this thread ever touches this socket, so driving it with
    // run_one() here just to service the two handlers above is safe.
    ctx.restart();
    while (pending > 0)
    {
        ctx.run_one();
    }

    return dataReady;
}

int32_t Connection::ReadPacketRaw(std::vector<uint8_t>& outPayload)
{
    // The length-prefix VarInt precedes everything else in the frame, so it
    // has to be read one byte at a time straight off the socket
    int32_t length = 0;
    int shift = 0;
    while (true) {
        uint8_t byte = ReadByteBlocking();
        length |= static_cast<int32_t>(byte & 0x7Fu) << shift;
        if ((byte & 0x80u) == 0) break;
        shift += 7;
        if (shift >= 35) throw std::runtime_error("VarInt is too big reading packet length");
    }

    std::vector<uint8_t> body(static_cast<size_t>(CheckedLength(length, "packet length")));
    ReadExact(body.data(), body.size());

    PacketReader reader(body.data(), body.size());
    int32_t packetId = reader.ReadVarInt();
    outPayload.assign(body.data() + (body.size() - reader.Remaining()), body.data() + body.size());
    return packetId;
}

int32_t Connection::ReadPacketCompressed(std::vector<uint8_t>& outPayload)
{
    int32_t packetLength = 0;
    int shift = 0;
    while (true) {
        uint8_t byte = ReadByteBlocking();
        packetLength |= static_cast<int32_t>(byte & 0x7Fu) << shift;
        if ((byte & 0x80u) == 0) break;
        shift += 7;
        if (shift >= 35) throw std::runtime_error("VarInt is too big reading packet length");
    }

    std::vector<uint8_t> body(static_cast<size_t>(CheckedLength(packetLength, "packet length")));
    ReadExact(body.data(), body.size());

    PacketReader outer(body.data(), body.size());
    int32_t dataLength = outer.ReadVarInt();
    const uint8_t* rest = body.data() + (body.size() - outer.Remaining());
    size_t restSize = outer.Remaining();

    std::vector<uint8_t> idAndPayload;
    if (dataLength == 0)
    {
        idAndPayload.assign(rest, rest + restSize);
    }
    else
    {
        idAndPayload = ZlibDecompress(rest, restSize, dataLength);
    }

    PacketReader inner(idAndPayload.data(), idAndPayload.size());
    int32_t packetId = inner.ReadVarInt();
    outPayload.assign(idAndPayload.data() + (idAndPayload.size() - inner.Remaining()),
                       idAndPayload.data() + idAndPayload.size());
    return packetId;
}

void Connection::LogPacket(const char* direction, int32_t packetId, const uint8_t* data, size_t size)
{
    if (!packetLoggingChecked)
    {
        packetLoggingChecked = true;
        packetLogStartTime = std::chrono::steady_clock::now();

        Config* config = Config::Active();
        std::string relativePath = config
            ? std::get<std::string>(config->Get("Network.LogPackets", std::string("")))
            : std::string();

        if (!relativePath.empty())
        {
            std::string fullPath = config->ResolvePath(relativePath);
            std::error_code ec;
            std::filesystem::create_directories(std::filesystem::path(fullPath).parent_path(), ec);

            packetLogFile.emplace(fullPath, std::ios::out | std::ios::app);
            if (!packetLogFile->is_open())
            {
                Log::Error("[NET] Failed to open Network.LogPackets file: " + fullPath);
                packetLogFile.reset();
            }
        }
    }

    if (!packetLogFile.has_value()) return;

    auto now = std::chrono::steady_clock::now();
    double elapsedMs = std::chrono::duration<double, std::milli>(now - packetLogStartTime).count();

    // Only the first LOG_BYTES of a payload are dumped (len= still gives the real size): the chunk and light packets
    // are most of the traffic, and hex-formatting them whole stalled the network thread.
    constexpr size_t LOG_BYTES = 256;
    static constexpr char HEX[] = "0123456789abcdef";
    std::string line;
    line.reserve(64 + std::min(size, LOG_BYTES) * 3);
    char head[96];
    std::snprintf(head, sizeof(head), "t=%.2fms %s id=0x%02x len=%zu ", elapsedMs, direction,
        static_cast<unsigned>(packetId), size);
    line += head;
    size_t shown = CarriesChatSignature(direction, packetId) ? 0 : std::min(size, LOG_BYTES);
    for (size_t i = 0; i < shown; i++)
    {
        line += HEX[data[i] >> 4];
        line += HEX[data[i] & 15];
        line += ' ';
    }
    if (shown < size) line += "...";
    line += "\n";
    *packetLogFile << line;

    // Flushing every packet was a disk write per packet; a quarter-second is soon enough for a log read afterwards.
    if (now - packetLogLastFlush >= std::chrono::milliseconds(250))
    {
        packetLogFile->flush();
        packetLogLastFlush = now;
    }
}

} // namespace Volcano
