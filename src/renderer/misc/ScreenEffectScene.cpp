// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client-render/src/screen_effects.rs, crates/horizon-client-render/src/hud_overlays.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "ScreenEffectScene.hpp"
#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include "../../Logger.hpp"
#include "../../resources/ImageLoad.hpp"
#include "../terrain/models/BlockRegistry.hpp"

namespace Volcano {

namespace {

const std::string TEXTURES = "assets/minecraft/textures/";
const std::string WHITE; // No path: one white pixel, for plain color.

constexpr float NEAR_Z = -0.5f; // How far in front of the eye vanilla holds its overlays.

} // namespace

glm::vec2 ScreenEffectScene::Texture::FrameSpan(float seconds) const
{
    if (frames.empty() || height <= 0) return { 0.0f, 1.0f };
    size_t tick = static_cast<size_t>(std::max(seconds, 0.0f) * 20.0f);
    int frame = frames[tick / static_cast<size_t>(frameTicks) % frames.size()];
    float span = static_cast<float>(frameHeight) / static_cast<float>(height);
    return { static_cast<float>(frame) * span, static_cast<float>(frame + 1) * span };
}

uint32_t ScreenEffectScene::TextureFor(const std::string& path)
{
    for (size_t i = 0; i < textures.size(); i++)
    {
        if (textures[i].path == path) return static_cast<uint32_t>(i);
    }
    textures.push_back(Load(path));
    return static_cast<uint32_t>(textures.size() - 1);
}

ScreenEffectScene::Texture ScreenEffectScene::Load(const std::string& path)
{
    Texture texture;
    texture.path = path;
    if (path.empty())
    {
        texture.width = texture.height = texture.frameHeight = 1;
        texture.pixels.assign(4, 255);
        return texture;
    }

    stbi_uc* pixels = LoadImageRGBA(path, texture.width, texture.height);
    if (pixels == nullptr)
    {
        texture.width = texture.height = 0;
        Log::Warn("Screen overlay unavailable: no usable " + path);
        return texture;
    }
    texture.pixels.assign(pixels, pixels + static_cast<size_t>(texture.width) * texture.height * 4);
    stbi_image_free(pixels);
    texture.frameHeight = texture.height;

    auto meta = ResourceManager::Instance().ReadBytes(path + ".mcmeta");
    if (!meta) return texture;
    nlohmann::json json = nlohmann::json::parse(meta->begin(), meta->end(), nullptr, false);
    if (!json.is_object()) return texture;
    if (json.contains("texture") && json["texture"].is_object())
    {
        const nlohmann::json& blur = json["texture"].value("blur", nlohmann::json(false));
        texture.blur = blur.is_boolean() && blur.get<bool>();
    }
    if (!json.contains("animation") || !json["animation"].is_object()) return texture;

    const nlohmann::json& animation = json["animation"];
    auto number = [&animation](const char* key, int fallback) {
        return animation.contains(key) && animation[key].is_number_integer() ? animation[key].get<int>() : fallback;
    };
    texture.frameTicks = std::max(number("frametime", 1), 1);
    texture.frameHeight = std::clamp(number("height", std::min(texture.width, texture.height)), 1, texture.height);

    const int count = texture.height / texture.frameHeight;
    if (animation.contains("frames") && animation["frames"].is_array())
    {
        for (const nlohmann::json& frame : animation["frames"])
        {
            const nlohmann::json& index = frame.is_object() && frame.contains("index") ? frame["index"] : frame;
            if (index.is_number_integer() && index.get<int>() >= 0 && index.get<int>() < count)
                texture.frames.push_back(index.get<int>());
        }
    }
    if (texture.frames.empty())
    {
        for (int i = 0; i < count; i++) texture.frames.push_back(i);
    }
    return texture;
}

const std::vector<ScreenEffectScene::Quad>& ScreenEffectScene::Build(const Engine::SceneView& scene, glm::vec2 size,
    bool yDown)
{
    quads.clear();
    if (scene.menuBackground || size.x < 1.0f || size.y < 1.0f) return quads;
    extent = size;
    flipY = yDown;

    const Engine::ScreenOverlays& overlays = scene.overlays;
    if (overlays.wallVisualId != 0) AddWall(overlays.wallVisualId);
    if (overlays.underwater) AddWater(overlays);
    if (overlays.fire) AddFire(overlays.fireDrop, scene.time);

    if (overlays.vignette > 0.0f)
        AddFullscreen(TEXTURES + "misc/vignette.png", glm::vec4(glm::vec3(overlays.vignette), 1.0f), Blend::Vignette);
    if (overlays.scopeScale > 0.0f) AddScope(overlays.scopeScale);
    else if (overlays.pumpkin) AddFullscreen(TEXTURES + "misc/pumpkinblur.png", glm::vec4(1.0f), Blend::Alpha);
    if (overlays.frost > 0.0f)
        AddFullscreen(TEXTURES + "misc/powder_snow_outline.png", glm::vec4(1.0f, 1.0f, 1.0f, overlays.frost), Blend::Alpha);
    if (overlays.nausea > 0.0f)
    {
        glm::vec3 green = glm::vec3(0.2f, 0.4f, 0.2f) * overlays.nausea;
        AddFullscreen(TEXTURES + "misc/nausea.png", glm::vec4(green, 1.0f), Blend::Additive, 2.0f - overlays.nausea);
    }
    return quads;
}

// ScreenEffectRenderer.renderTex: the block's own texture, dark, across the view.
void ScreenEffectScene::AddWall(uint16_t visualId)
{
    constexpr float SHADE = 25.0f / 255.0f;
    constexpr int BOTTOM = 1, SIDE = 2;
    // Grass and its like break into dirt, which is what their bottom shows.
    const std::string& bottom = BlockRegistry::GetFaceTextureName(visualId, BOTTOM);
    const std::string& name = bottom == "dirt" ? bottom : BlockRegistry::GetFaceTextureName(visualId, SIDE);
    uint32_t texture = TextureFor(TEXTURES + "block/" + name + ".png");

    const glm::vec2 span = textures[texture].FrameSpan(0.0f);
    const glm::vec3 points[4] = { { -1, -1, NEAR_Z }, { 1, -1, NEAR_Z }, { 1, 1, NEAR_Z }, { -1, 1, NEAR_Z } };
    const Corners uvs = { { 1, span.y }, { 0, span.y }, { 0, span.x }, { 1, span.x } };
    AddNear(points, uvs, texture, glm::vec4(glm::vec3(SHADE), 1.0f));
}

void ScreenEffectScene::AddWater(const Engine::ScreenOverlays& overlays)
{
    constexpr float REPEATS = 4.0f, ALPHA = 0.1f;
    const glm::vec2 at = overlays.underwaterScroll;
    const glm::vec3 points[4] = { { -1, -1, NEAR_Z }, { 1, -1, NEAR_Z }, { 1, 1, NEAR_Z }, { -1, 1, NEAR_Z } };
    const Corners uvs = { at + glm::vec2(REPEATS), { at.x, at.y + REPEATS }, at, { at.x + REPEATS, at.y } };
    AddNear(points, uvs, TextureFor(TEXTURES + "misc/underwater.png"),
        glm::vec4(glm::vec3(overlays.underwaterLight), ALPHA));
}

// ScreenEffectRenderer.renderFire: two sheets of flame, one to each side, turned a little toward the middle.
void ScreenEffectScene::AddFire(float drop, float seconds)
{
    constexpr float HALF = 0.5f, SIDE = 0.24f, DOWN = 0.3f, ALPHA = 229.0f / 255.0f;
    uint32_t texture = TextureFor(TEXTURES + "block/fire_1.png");
    const glm::vec2 span = textures[texture].FrameSpan(seconds);
    const Corners uvs = { { 1, span.y }, { 0, span.y }, { 0, span.x }, { 1, span.x } };

    for (int i = 0; i < 2; i++)
    {
        const float side = i == 0 ? 1.0f : -1.0f;
        const float angle = glm::radians(-10.0f * side);
        const float s = std::sin(angle), c = std::cos(angle);
        const glm::vec2 corners[4] = { { -HALF, -HALF }, { HALF, -HALF }, { HALF, HALF }, { -HALF, HALF } };
        glm::vec3 points[4];
        for (int corner = 0; corner < 4; corner++)
        {
            const float x = corners[corner].x, y = corners[corner].y;
            points[corner] = { x * c + NEAR_Z * s + side * SIDE, y - DOWN - drop, -x * s + NEAR_Z * c };
        }
        AddNear(points, uvs, texture, glm::vec4(1.0f, 1.0f, 1.0f, ALPHA));
    }
}

// Gui.renderSpyglassOverlay: the scope in a centred square, black around it.
void ScreenEffectScene::AddScope(float scale)
{
    uint32_t scope = TextureFor(TEXTURES + "misc/spyglass_scope.png");
    if (!Usable(scope)) return;
    const glm::vec2 half = glm::vec2(std::floor(std::min(extent.x, extent.y) * scale)) / extent;
    AddFlat(-half, half, scope, glm::vec4(1.0f), Blend::Alpha);

    const uint32_t white = TextureFor(WHITE);
    const glm::vec4 black(0.0f, 0.0f, 0.0f, 1.0f);
    if (half.y < 1.0f)
    {
        AddFlat({ -1.0f, half.y }, { 1.0f, 1.0f }, white, black, Blend::Alpha);
        AddFlat({ -1.0f, -1.0f }, { 1.0f, -half.y }, white, black, Blend::Alpha);
    }
    if (half.x < 1.0f)
    {
        AddFlat({ -1.0f, -half.y }, { -half.x, half.y }, white, black, Blend::Alpha);
        AddFlat({ half.x, -half.y }, { 1.0f, half.y }, white, black, Blend::Alpha);
    }
}

void ScreenEffectScene::AddFullscreen(const std::string& path, const glm::vec4& color, Blend blend, float size)
{
    AddFlat(glm::vec2(-size), glm::vec2(size), TextureFor(path), color, blend);
}

void ScreenEffectScene::AddNear(const glm::vec3 (&points)[4], const Corners& uvs, uint32_t texture, const glm::vec4& color)
{
    // GameRenderer's 70 degree view for the hand.
    const float scaleY = 1.0f / std::tan(glm::radians(35.0f));
    const float scaleX = scaleY * extent.y / extent.x;
    glm::vec4 corners[4];
    for (int i = 0; i < 4; i++) corners[i] = { points[i].x * scaleX, points[i].y * scaleY, -points[i].z, 0.0f };
    Add(corners, uvs, texture, color, Blend::Alpha);
}

void ScreenEffectScene::AddFlat(glm::vec2 min, glm::vec2 max, uint32_t texture, const glm::vec4& color, Blend blend)
{
    const glm::vec4 corners[4] = { { min.x, min.y, 1, 0 }, { max.x, min.y, 1, 0 }, { max.x, max.y, 1, 0 }, { min.x, max.y, 1, 0 } };
    const Corners uvs = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
    Add(corners, uvs, texture, color, blend);
}

void ScreenEffectScene::Add(const glm::vec4 (&corners)[4], const Corners& uvs, uint32_t texture, const glm::vec4& color,
    Blend blend)
{
    if (!Usable(texture)) return;
    Quad quad;
    for (int i = 0; i < 4; i++)
    {
        quad.push.corners[i] = corners[i];
        if (flipY) quad.push.corners[i].y = -corners[i].y;
    }
    quad.push.uvs[0] = { uvs[0], uvs[1] };
    quad.push.uvs[1] = { uvs[2], uvs[3] };
    quad.push.color = color;
    quad.texture = texture;
    quad.blend = blend;
    quads.push_back(quad);
}

} // namespace Volcano
