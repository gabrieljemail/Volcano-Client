#pragma once
#ifndef VOLCANO_SCRIPTED_INPUT_H
#define VOLCANO_SCRIPTED_INPUT_H

#include <map>
#include <optional>
#include <string>
#include <utility>
#include "game/PlayerInput.hpp"

namespace Volcano {

// A keyboard and mouse driven by text lines, for a client with neither.
class ScriptedInput {
public:
    // "key NAME down|up|tap", "mouse left|right|middle down|up|click" or
    // "look YAW PITCH" (Minecraft degrees). Returns why it wasn't understood,
    // or nothing.
    std::string Apply(const std::string& line);

    // This frame's input. Consumes the press and release edges.
    PlayerInput Take(float cameraYaw, float cameraPitch, float deltaSeconds);

    void ReleaseAll();

private:
    struct Button {
        bool down = false;
        bool pressed = false;
        bool released = false;
        bool tapped = false; // Comes back up after the next Take.
    };

    std::map<std::string, Button> buttons;
    std::optional<std::pair<float, float>> look; // Minecraft yaw and pitch.
};

} // namespace Volcano

#endif
