// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/screen_effects.rs, crates/horizon-client-render/src/hud_overlays.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_SCREEN_EFFECT_SCENE_H
#define VOLCANO_SCREEN_EFFECT_SCENE_H

#include <cstdint>
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include "../engine/SceneView.hpp"

namespace Volcano {

// Turns ScreenOverlays into textured quads over the frame, back to front: the block around the head, water, fire,
// vignette, pumpkin or spyglass, frost, nausea. Shared by the Vulkan and Direct3D 11 screen effect passes, which own
// only the GPU side. Textures come from the resource packs, each read the first time it is needed.
class ScreenEffectScene {
public:
    enum class Blend : uint8_t { Alpha, Vignette, Additive };
    static constexpr size_t BLEND_COUNT = 3;

    // What screen_effect.vert reads.
    struct Push
    {
        glm::vec4 corners[4]; // Clip space x, y and w.
        glm::vec4 uvs[2];     // Two corners' coordinates in each.
        glm::vec4 color;
    };
    static_assert(sizeof(Push) == 112);

    struct Quad
    {
        Push push;
        uint32_t texture = 0; // Into Textures().
        Blend blend = Blend::Alpha;
    };

    struct Texture
    {
        std::string path;
        int width = 0; // 0: the packs have no usable image.
        int height = 0;
        int frameHeight = 0;
        int frameTicks = 1;
        std::vector<int> frames; // Strip frames in the order they play.
        bool blur = false;       // Linear filtering, from the .mcmeta.
        std::vector<uint8_t> pixels;

        // Where the frame shown at `seconds` starts and ends, in v.
        glm::vec2 FrameSpan(float seconds) const;
    };

    // This frame's quads. `flipY` is Vulkan's Y-down clip space.
    const std::vector<Quad>& Build(const Engine::SceneView& scene, glm::vec2 extent, bool flipY);

    const std::vector<Texture>& Textures() const { return textures; }

    // Drops the textures, for another resource pack.
    void Reload() { textures.clear(); }

private:
    using Corners = glm::vec2[4];

    uint32_t TextureFor(const std::string& path);
    static Texture Load(const std::string& path);
    bool Usable(uint32_t texture) const { return textures[texture].width > 0; }

    void AddWall(uint16_t visualId);
    void AddWater(const Engine::ScreenOverlays& overlays);
    void AddFire(float drop, float seconds);
    void AddScope(float scale);
    void AddFullscreen(const std::string& path, const glm::vec4& color, Blend blend, float size = 1.0f);

    // A quad in front of the eye, in the hand's fixed view.
    void AddNear(const glm::vec3 (&points)[4], const Corners& uvs, uint32_t texture, const glm::vec4& color);
    // A quad in clip space, y up, its texture upright.
    void AddFlat(glm::vec2 min, glm::vec2 max, uint32_t texture, const glm::vec4& color, Blend blend);
    void Add(const glm::vec4 (&corners)[4], const Corners& uvs, uint32_t texture, const glm::vec4& color, Blend blend);

    std::vector<Texture> textures;
    std::vector<Quad> quads;
    glm::vec2 extent{1.0f};
    bool flipY = false;
};

} // namespace Volcano

#endif
