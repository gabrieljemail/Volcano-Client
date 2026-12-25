#include "LaunchOptions.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>

namespace Volcano {

namespace {

std::string Lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

enum class Option { None, Override, SettingsFile, AutoJoin, Renderer, Headless };

Option Identify(const std::string& name)
{
    if (name == "o" || name == "key" || name == "option") return Option::Override;
    if (name == "s" || name == "settingsfile" || name == "settings") return Option::SettingsFile;
    if (name == "j" || name == "autojoin" || name == "join") return Option::AutoJoin;
    if (name == "r" || name == "renderer") return Option::Renderer;
    if (name == "h" || name == "headless") return Option::Headless;
    return Option::None;
}

// The value Graphics.PreferredRenderer takes for a backend named on the command line, or empty if unknown.
std::string RendererName(const std::string& value)
{
    std::string name = Lower(value);
    name.erase(std::remove(name.begin(), name.end(), ' '), name.end());
    if (name == "vulkan") return "Vulkan";
    if (name == "direct3d11" || name == "d3d11" || name == "directx11" || name == "dx11") return "Direct3D 11";
    return {};
}

} // namespace

LaunchOptions LaunchOptions::Parse(int argc, char** argv, const std::string& workingDirectory)
{
    LaunchOptions options;
    for (int i = 1; i < argc; i++)
    {
        std::string argument = argv[i];
        if (argument == "--stdout") continue;
        if (argument.size() < 2 || argument[0] != '-')
        {
            options.problems.push_back("Ignored \"" + argument + "\": not an option.");
            continue;
        }

        // "-Name value" or "-Name=value"; any number of leading dashes.
        size_t nameStart = argument.find_first_not_of('-');
        size_t equals = argument.find('=', nameStart == std::string::npos ? 0 : nameStart);
        std::string name = Lower(argument.substr(nameStart == std::string::npos ? argument.size() : nameStart,
            equals == std::string::npos ? std::string::npos : equals - nameStart));
        Option option = Identify(name);
        if (option == Option::None)
        {
            if (name != "stdout") options.problems.push_back("Ignored unknown option \"" + argument + "\".");
            continue;
        }

        if (option == Option::Headless) // Takes no value.
        {
            options.headless = true;
            continue;
        }

        std::string value;
        if (equals != std::string::npos)
        {
            value = argument.substr(equals + 1);
        }
        else if (i + 1 < argc)
        {
            value = argv[++i];
        }
        else
        {
            options.problems.push_back("Option \"" + argument + "\" needs a value.");
            continue;
        }

        switch (option)
        {
        case Option::Override:
        {
            size_t split = value.find('=');
            if (split == std::string::npos || split == 0)
            {
                options.problems.push_back("Ignored \"" + value + "\": expected Section.Name=value.");
                break;
            }
            options.overrides.emplace_back(value.substr(0, split), value.substr(split + 1));
            break;
        }
        case Option::SettingsFile:
        {
            std::filesystem::path path(value);
            if (path.is_relative() && !workingDirectory.empty()) path = std::filesystem::path(workingDirectory) / path;
            options.settingsFile = path.lexically_normal().string();
            break;
        }
        case Option::AutoJoin:
        {
            // "server:host[:port]"; the kind is spelled out so other kinds (a world, say) can join it later.
            size_t colon = value.find(':');
            std::string kind = colon == std::string::npos ? std::string() : Lower(value.substr(0, colon));
            std::string target = colon == std::string::npos ? std::string() : value.substr(colon + 1);
            if (kind != "server" || target.empty())
            {
                options.problems.push_back("Ignored auto-join \"" + value + "\": expected server:host[:port].");
                break;
            }
            options.autoJoinServer = target;
            break;
        }
        case Option::Renderer:
        {
            std::string renderer = RendererName(value);
            if (renderer.empty())
            {
                options.problems.push_back("Ignored renderer \"" + value + "\": expected Vulkan or Direct3D 11.");
                break;
            }
            // Overrides apply in the order given, so whichever of -r and -o comes last wins.
            options.overrides.emplace_back("Graphics.PreferredRenderer", renderer);
            break;
        }
        case Option::Headless:
        case Option::None:
            break;
        }
    }
    return options;
}

} // namespace Volcano
