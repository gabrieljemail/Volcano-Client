#pragma once
#ifndef VOLCANO_CONTROL_SERVER_H
#define VOLCANO_CONTROL_SERVER_H

#include <asio.hpp>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <nlohmann/json.hpp>

namespace Volcano {

// Loopback-only command socket: one text line in, one JSON line out. The first
// line of a connection must be the token from the control file.
class ControlServer {
public:
    using Reply = std::function<void(const nlohmann::json&)>;
    using Handler = std::function<void(const std::string& line, Reply reply)>;

    explicit ControlServer(Handler handler);
    ~ControlServer();

    // Listens on a free port and writes "PORT TOKEN" to `controlFile`.
    // Throws if it can't.
    void Start(const std::filesystem::path& controlFile);

    // Runs whatever is ready, on the calling thread. Handlers run here.
    void Poll();

private:
    struct Session;

    asio::io_context io;
    asio::ip::tcp::acceptor acceptor{ io };
    Handler handler;
    std::string token;
    std::filesystem::path file;

    void Accept();
    void Read(const std::shared_ptr<Session>& session);
};

} // namespace Volcano

#endif
