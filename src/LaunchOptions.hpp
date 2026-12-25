#pragma once
#ifndef VOLCANO_LAUNCH_OPTIONS_H
#define VOLCANO_LAUNCH_OPTIONS_H

#include <string>
#include <utility>
#include <vector>

namespace Volcano {

// What the command line asks for. Each option has a Unix-style and a Windows-style spelling, matched without regard
// to case and with one or two leading dashes, and takes its value as the next argument or after an '=':
//   -o,  -Key          "Section.Name=value"  Overrides a setting for this run only (never written to settings.json,
//                                            until the player changes it in the game). May be repeated.
//   -s,  -SettingsFile path                  Uses this settings file instead of the one next to the executable.
//   -j,  -AutoJoin     "server:host[:port]"  Connects to a server as soon as the main menu is up.
//   -r,  -Renderer     Vulkan | Direct3D 11  Picks the graphics backend (same as Graphics.PreferredRenderer).
//   -h,  -Headless                           No window, GPU or sound; played through volcano-ctl.
// --stdout and the crash reporter's own flag are handled elsewhere and are skipped here.
struct LaunchOptions {
    std::vector<std::pair<std::string, std::string>> overrides; // Setting key and its raw text, in order given.
    std::string settingsFile;   // Absolute, or empty for the default.
    std::string autoJoinServer; // "host[:port]", or empty.
    bool headless = false;
    std::vector<std::string> problems; // Arguments that couldn't be used, for the log.

    // `workingDirectory` is where a relative settings file is looked for: the directory the client was launched
    // from, which main() leaves before anything else runs.
    static LaunchOptions Parse(int argc, char** argv, const std::string& workingDirectory);
};

} // namespace Volcano

#endif
