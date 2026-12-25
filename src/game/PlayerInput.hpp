#pragma once
#ifndef VOLCANO_PLAYER_INPUT_H
#define VOLCANO_PLAYER_INPUT_H

namespace Volcano {

// Everything the player is asking for this frame, whatever it came from: keys
// and mouse, or a script. "Pressed"/"released" are edges, "held" is a level.
struct PlayerInput {
    bool allowed = true; // False while a screen or the chat box has the input.
    float deltaSeconds = 0.0f;

    float moveForward = 0.0f;
    float moveRight = 0.0f;
    bool sneak = false;
    bool sprint = false;
    bool flyBoost = false;
    bool jumpPressed = false;
    bool jumpHeld = false;
    bool flyToggled = false;

    float lookX = 0.0f; // Camera degrees, sensitivity applied.
    float lookY = 0.0f;

    int hotbarSlot = -1;   // 0-8 when a slot key was pressed.
    int hotbarScroll = 0;  // Slots to step, -1 or 1.
    bool dropPressed = false;
    bool dropHeld = false;
    bool dropReleased = false;
    bool dropWholeStack = false; // Ctrl.

    bool attackPressed = false;
    bool attackHeld = false;
    bool usePressed = false;
    bool useHeld = false;
    bool useReleased = false;
    bool pickBlockPressed = false;
};

} // namespace Volcano

#endif
