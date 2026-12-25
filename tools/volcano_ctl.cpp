// Sends one command to a client started with -Headless and prints its JSON
// reply:  volcano-ctl [--file volcano-control.txt] COMMAND [ARGS...]
#include <asio.hpp>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

int main(int argc, char** argv)
{
    // The client writes the file beside itself, which is where this is built.
    std::filesystem::path file = std::filesystem::path(argv[0]).parent_path()
            / "volcano-control.txt";
    int first = 1;
    if (argc > 2 && std::string(argv[1]) == "--file")
    {
        file = argv[2];
        first = 3;
    }
    if (first >= argc)
    {
        std::cerr << "usage: volcano-ctl [--file PATH] COMMAND [ARGS...]\n"
                     "  connect HOST[:PORT] [USERNAME] | disconnect | quit\n"
                     "  wait-for loaded|disconnected [--timeout SECONDS]\n"
                     "  key NAME down|up|tap | mouse left|right|middle "
                     "down|up|click | look YAW PITCH\n"
                     "  command TEXT | respawn | state | run-script PATH\n";
        return 2;
    }

    std::string line = argv[first];
    for (int i = first + 1; i < argc; i++)
    {
        std::string word = argv[i];
        // The client runs from its own folder.
        if (line == "run-script")
        {
            word = std::filesystem::absolute(word).string();
        }
        line += " " + word;
    }

    std::ifstream in(file);
    unsigned short port = 0;
    std::string token;
    if (!(in >> port >> token))
    {
        std::cerr << "No client: can't read " << file.string() << "\n";
        return 2;
    }

    try
    {
        asio::io_context io;
        asio::ip::tcp::socket socket(io);
        socket.connect({ asio::ip::address_v4::loopback(), port });
        std::string request = token + "\n" + line + "\n";
        asio::write(socket, asio::buffer(request));

        std::string reply;
        asio::read_until(socket, asio::dynamic_buffer(reply), '\n');
        std::cout << reply;
        return reply.starts_with("{\"error\"") ? 1 : 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << "No reply: " << e.what() << "\n";
        return 2;
    }
}
