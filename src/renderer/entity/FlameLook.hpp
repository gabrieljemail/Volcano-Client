// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/fire_render.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_FLAME_LOOK_H
#define VOLCANO_FLAME_LOOK_H

#include <vector>
#include <glm/glm.hpp>

namespace Volcano {

// The stacked quads vanilla draws over a burning entity: each layer narrower and further back than the one below.
class FlameLook {
public:
    // One quad, in blocks. It stands upright and turns to the camera around the vertical axis.
    struct Layer {
        float bottom = 0.0f; // Above the entity's feet.
        float width = 0.0f;
        float height = 0.0f;
        float toCamera = 0.0f;       // Moved this far toward the camera, horizontally.
        bool secondTexture = false;  // fire_1 instead of fire_0.
        bool mirrored = false;
    };

    // Fills `out` (which it clears) with the layers for an entity box of this size.
    static void Layers(float boxWidth, float boxHeight, std::vector<Layer>& out)
    {
        constexpr size_t MAX_LAYERS = 64; // Keeps a sliver of a box from stacking without end.
        out.clear();
        const float scale = boxWidth * 1.4f;
        if (scale <= 0.0f) return;

        float remaining = boxHeight / scale;
        float half = 0.5f;
        float bottom = 0.0f;
        float depth = 0.3f - static_cast<float>(static_cast<int>(remaining)) * 0.02f;
        while (remaining > 0.0f && out.size() < MAX_LAYERS)
        {
            const size_t index = out.size();
            out.push_back({ bottom * scale, half * 2.0f * scale, 1.4f * scale, depth * scale,
                index % 2 == 1, (index / 2) % 2 == 1 });
            remaining -= 0.45f;
            bottom += 0.45f;
            half *= 0.9f;
            depth -= 0.03f;
        }
    }
};

} // namespace Volcano

#endif
