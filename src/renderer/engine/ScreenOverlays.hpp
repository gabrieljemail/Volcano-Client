#pragma once
#ifndef VOLCANO_ENGINE_SCREEN_OVERLAYS_H
#define VOLCANO_ENGINE_SCREEN_OVERLAYS_H

#include <cstdint>
#include <glm/glm.hpp>

namespace Volcano::Engine {

// What lies over the finished world and hand this frame, in vanilla's drawing order. CameraEffects fills it in and
// ScreenEffectScene turns it into quads. Everything is off by default.
struct ScreenOverlays {
    uint16_t wallVisualId = 0;       // The block the player's head is in (BlockRegistry visual id).
    bool underwater = false;
    float underwaterLight = 1.0f;    // Brightness at the eye.
    glm::vec2 underwaterScroll{0.0f};
    bool fire = false;
    float fireDrop = 0.0f;           // How far down the flames sit, in their own heights.
    float vignette = 0.0f;           // Darkening of the corners, 0-1.
    bool pumpkin = false;
    float scopeScale = 0.0f;         // Spyglass view; 0 = not scoping.
    float frost = 0.0f;              // Powder snow, 0-1.
    float nausea = 0.0f;             // Strength of the green swirl, 0-1.
};

} // namespace Volcano::Engine

#endif
