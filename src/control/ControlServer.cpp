#include "ControlServer.hpp"
#include <cstdio>
#include <fstream>
#include <random>
#include <stdexcept>

namespace Volcano {

struct ControlServer::Session {
    explicit Session(asio::ip::tcp::socket socket) : socket(std::move(socket)) {}

    asio::ip::tcp::socket socket;
    std::string buffer;
    std::string out;
    bool authorized = false;
};

namespace {

// Bounds what an unauthenticated peer can make us buffer.
constexpr size_t MAX_LINE = 64 * 1024;

std::string MakeToken()
{
    std::random_device random;
    std::string token;
    for (int i = 0; i < 4; i++)
    {
        char part[9];
        std::snprintf(part, sizeof(part), "%08x",
                static_cast<unsigned>(random()));
        token += part;
    }
    return token;
}

} // namespace

ControlServer::ControlServer(Handler handler) : handler(std::move(handler)) {}

ControlServer::~ControlServer()
{
    std::error_code ignored;
    if (!file.empty()) std::filesystem::remove(file, ignored);
}

void ControlServer::Start(const std::filesystem::path& controlFile)
{
    asio::ip::tcp::endpoint endpoint(asio::ip::address_v4::loopback(), 0);
    acceptor.open(endpoint.protocol());
    acceptor.bind(endpoint);
    acceptor.listen();
    token = MakeToken();

    // Owner-only before the token goes in.
    std::ofstream(controlFile, std::ios::trunc).close();
    std::error_code ignored;
    std::filesystem::permissions(controlFile,
            std::filesystem::perms::owner_read
                    | std::filesystem::perms::owner_write, ignored);
    std::ofstream out(controlFile, std::ios::trunc);
    out << acceptor.local_endpoint().port() << ' ' << token << '\n';
    if (!out) throw std::runtime_error("can't write " + controlFile.string());
    file = controlFile;

    Accept();
}

void ControlServer::Poll()
{
    io.restart();
    io.poll();
}

void ControlServer::Accept()
{
    acceptor.async_accept(
            [this](std::error_code error, asio::ip::tcp::socket socket)
    {
        if (error == asio::error::operation_aborted) return;
        if (!error) Read(std::make_shared<Session>(std::move(socket)));
        Accept();
    });
}

void ControlServer::Read(const std::shared_ptr<Session>& session)
{
    asio::async_read_until(session->socket,
            asio::dynamic_buffer(session->buffer, MAX_LINE), '\n',
            [this, session](std::error_code error, size_t length)
    {
        if (error) return; // Closed, or a line too long.
        std::string line = session->buffer.substr(0, length - 1);
        session->buffer.erase(0, length);
        if (!line.empty() && line.back() == '\r') line.pop_back();

        if (!session->authorized)
        {
            if (line != token) return; // Drops the connection.
            session->authorized = true;
            Read(session);
            return;
        }

        // The next line is read once this one has been answered.
        handler(line, [this, session](const nlohmann::json& reply)
        {
            session->out = reply.dump(-1, ' ', false,
                    nlohmann::json::error_handler_t::replace) + "\n";
            asio::async_write(session->socket, asio::buffer(session->out),
                    [this, session](std::error_code writeError, size_t)
            {
                if (!writeError) Read(session);
            });
        });
    });
}

} // namespace Volcano
