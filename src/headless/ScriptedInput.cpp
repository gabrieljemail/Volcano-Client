#include "ScriptedInput.hpp"
#include <cmath>
#include <set>
#include <sstream>

namespace Volcano {

std::string ScriptedInput::Apply(const std::string& line)
{
    static const std::set<std::string> KEYS = { "w", "a", "s", "d", "space",
            "shift", "ctrl", "q", "1", "2", "3", "4", "5", "6", "7", "8", "9" };
    static const std::set<std::string> MOUSE = { "left", "right", "middle" };

    std::istringstream words(line);
    std::string kind;
    words >> kind;

    if (kind == "look")
    {
        float yaw = 0.0f, pitch = 0.0f;
        if (!(words >> yaw >> pitch)) return "usage: look YAW PITCH";
        look = { yaw, pitch };
        return {};
    }
    if (kind != "key" && kind != "mouse") return "unknown input: " + line;

    std::string name, action;
    words >> name >> action;
    const bool isKey = kind == "key";
    if (!(isKey ? KEYS : MOUSE).contains(name)) return "unknown " + kind + ": " + name;

    Button& button = buttons[isKey ? name : "mouse " + name];
    if (action == "down" || action == (isKey ? "tap" : "click"))
    {
        button.pressed = button.pressed || !button.down;
        button.down = true;
        button.tapped = action != "down";
    }
    else if (action == "up")
    {
        button.released = button.released || button.down;
        button.down = false;
        button.tapped = false;
    }
    else
    {
        return "usage: " + kind + " NAME down|up|" + (isKey ? "tap" : "click");
    }
    return {};
}

PlayerInput ScriptedInput::Take(float cameraYaw, float cameraPitch,
        float deltaSeconds)
{
    PlayerInput input;
    input.deltaSeconds = deltaSeconds;

    auto get = [this](const std::string& name) { return buttons[name]; };

    input.moveForward = static_cast<float>(get("w").down)
            - static_cast<float>(get("s").down);
    input.moveRight = static_cast<float>(get("d").down)
            - static_cast<float>(get("a").down);
    input.sneak = get("shift").down;
    input.sprint = get("ctrl").down;
    input.flyBoost = input.sprint;
    input.jumpPressed = get("space").pressed;
    input.jumpHeld = get("space").down;

    for (int slot = 0; slot < 9; slot++)
    {
        if (!get(std::to_string(slot + 1)).pressed) continue;
        input.hotbarSlot = slot;
        break;
    }

    input.dropPressed = get("q").pressed;
    input.dropHeld = get("q").down;
    input.dropReleased = get("q").released;
    input.dropWholeStack = get("ctrl").down;

    input.attackPressed = get("mouse left").pressed;
    input.attackHeld = get("mouse left").down;
    input.usePressed = get("mouse right").pressed;
    input.useHeld = get("mouse right").down;
    input.useReleased = get("mouse right").released;
    input.pickBlockPressed = get("mouse middle").pressed;

    if (look.has_value())
    {
        // The camera turns the opposite way from Minecraft's yaw and pitch.
        input.lookX = std::remainder(-look->first - cameraYaw, 360.0f);
        input.lookY = -look->second - cameraPitch;
        look.reset();
    }

    for (auto& [name, button] : buttons)
    {
        button.pressed = false;
        button.released = false;
        if (button.tapped)
        {
            button.tapped = false;
            button.down = false;
            button.released = true;
        }
    }
    return input;
}

void ScriptedInput::ReleaseAll()
{
    buttons.clear();
    look.reset();
}

} // namespace Volcano
