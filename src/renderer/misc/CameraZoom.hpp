// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/extras.rs (Zoom).
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_CAMERA_ZOOM_H
#define VOLCANO_CAMERA_ZOOM_H

#include <algorithm>
#include <cmath>

namespace Volcano {

// The zoom key: held or not, and the factor the wheel has set since it went down. Render thread only.
class CameraZoom {
public:
    static constexpr float MIN = 1.25f;
    static constexpr float MAX = 10.0f; // FovModifier::MIN allows no more.
    static constexpr float STEP = 1.25f;

    bool held = false;
    float factor = 1.0f;

    // Once a frame. Each press starts again at `level`.
    void SetHeld(bool down, float level)
    {
        if (down && !held) factor = std::clamp(level, MIN, MAX);
        held = down;
    }

    // Wheel steps, positive zooms in. False when the wheel is not the zoom's to take.
    bool Scroll(float steps)
    {
        if (!held) return false;
        factor = std::clamp(factor * std::pow(STEP, steps), MIN, MAX);
        return true;
    }

    // The spyglass keeps its own view.
    float Factor(bool scoping) const { return held && !scoping ? factor : 1.0f; }
};

} // namespace Volcano

#endif
