#include "SignTextAtlas.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <Pincel/Canvas.hpp>
#include <Pincel/Pincel.hpp>
#include <glm/gtc/constants.hpp>
#include "../../Logger.hpp"
#include "../gui/ControlRenderer.hpp"
#include "../terrain/models/Block.hpp"

namespace Volcano {

namespace {

// Text size on the board, in blocks: vanilla's 90 x 40 font pixels at 1/96 of a block each.
constexpr float BOARD_TEXT_WIDTH = 90.0f / 96.0f;
constexpr float BOARD_TEXT_HEIGHT = 40.0f / 96.0f;
// Hanging signs are narrower: the same text scaled down evenly to fit the 14-pixel board (a slot stretched to the
// vanilla 60 x 36 squeezed the letters by a fifth).
constexpr float HANGING_TEXT_WIDTH = 0.75f;
constexpr float HANGING_TEXT_HEIGHT = BOARD_TEXT_HEIGHT * (HANGING_TEXT_WIDTH / BOARD_TEXT_WIDTH);

enum Variant { STANDING, WALL, HANGING, WALL_HANGING };

std::string Escape(const std::string& text)
{
    std::string out;
    for (char c : text)
    {
        switch (c)
        {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += c; break;
        }
    }
    return out;
}

std::string Hex(uint32_t rgb)
{
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "#%06x", rgb & 0xFFFFFF);
    return buffer;
}

} // namespace

SignTextAtlas::SignTextAtlas()
    : pixels(static_cast<size_t>(WIDTH) * HEIGHT * 4, 0), slots(SLOTS)
{
}

SignTextAtlas::~SignTextAtlas() = default;

void SignTextAtlas::BuildMesh(std::vector<EntityJsonModel::Vertex>& vertices, std::vector<uint32_t>& indices)
{
    const float texelU = 0.5f / WIDTH;
    const float texelV = 0.5f / HEIGHT;
    for (int variant = 0; variant < 2; variant++)
    {
        float halfWidth = (variant == 0 ? BOARD_TEXT_WIDTH : HANGING_TEXT_WIDTH) * 0.5f;
        float halfHeight = (variant == 0 ? BOARD_TEXT_HEIGHT : HANGING_TEXT_HEIGHT) * 0.5f;
        for (int slot = 0; slot < SLOTS; slot++)
        {
            float u0 = static_cast<float>((slot % COLUMNS) * SLOT_WIDTH) / WIDTH + texelU;
            float u1 = static_cast<float>((slot % COLUMNS + 1) * SLOT_WIDTH) / WIDTH - texelU;
            float v0 = static_cast<float>((slot / COLUMNS) * SLOT_HEIGHT) / HEIGHT + texelV;
            float v1 = static_cast<float>((slot / COLUMNS + 1) * SLOT_HEIGHT) / HEIGHT - texelV;
            const glm::vec3 normal(0.0f, 0.0f, 1.0f);

            uint32_t base = static_cast<uint32_t>(vertices.size());
            vertices.push_back({ { -halfWidth, -halfHeight, 0.0f }, normal, { u0, v1 } });
            vertices.push_back({ { halfWidth, -halfHeight, 0.0f }, normal, { u1, v1 } });
            vertices.push_back({ { halfWidth, halfHeight, 0.0f }, normal, { u1, v0 } });
            vertices.push_back({ { -halfWidth, halfHeight, 0.0f }, normal, { u0, v0 } });
            indices.insert(indices.end(), { base, base + 1, base + 2, base, base + 2, base + 3 });
        }
    }
}

void SignTextAtlas::BeginFrame()
{
    frame++;
    rendersThisFrame = 0;
}

int SignTextAtlas::Acquire(const Key& key, const SignSide& side, uint64_t textVersion)
{
    auto found = entries.find(key);
    if (found != entries.end())
    {
        slots[static_cast<size_t>(found->second.slot)].lastFrame = frame;
        if (found->second.textVersion == textVersion) return found->second.slot;
        if (rendersThisFrame >= MAX_RENDERS_PER_FRAME) return found->second.slot; // Old text until there's budget.
        RenderSlot(found->second.slot, side);
        found->second.textVersion = textVersion;
        rendersThisFrame++;
        return found->second.slot;
    }
    if (rendersThisFrame >= MAX_RENDERS_PER_FRAME) return -1;

    // A free slot, else the one unused the longest (never one used this frame).
    int pick = -1;
    for (int i = 0; i < SLOTS; i++)
    {
        const SlotInfo& info = slots[static_cast<size_t>(i)];
        if (!info.assigned) { pick = i; break; }
        if (info.lastFrame != frame && (pick < 0 || info.lastFrame < slots[static_cast<size_t>(pick)].lastFrame)) pick = i;
    }
    if (pick < 0) return -1;

    SlotInfo& info = slots[static_cast<size_t>(pick)];
    if (info.assigned) entries.erase(info.key);
    info.assigned = true;
    info.key = key;
    info.lastFrame = frame;
    entries[key] = { pick, textVersion };
    RenderSlot(pick, side);
    rendersThisFrame++;
    return pick;
}

void SignTextAtlas::RenderSlot(int slot, const SignSide& side)
{
    if (canvas == nullptr)
    {
        canvas = std::make_unique<Pincel::Canvas>();
        canvas->SetSize(SLOT_WIDTH, SLOT_HEIGHT);
    }

    // Four fixed-height rows, each line's runs side by side and centered.
    std::string xml = "<Canvas background=\"#00000000\">\n<Column gap=\"0\">\n";
    for (const auto& line : side.lines)
    {
        xml += "<Row width=\"" + std::to_string(SLOT_WIDTH) + "\" height=\"" + std::to_string(SLOT_HEIGHT / 4)
            + "\" alignItems:x=\"center\" alignItems:y=\"center\" overflow=\"hidden\">";
        for (const ChatSegment& segment : line)
        {
            if (segment.text.empty()) continue;
            uint32_t color = segment.colorRGB == 0xFFFFFFu ? side.dyeColor : segment.colorRGB;
            xml += "<Text fontSize=\"16\" foreground=\"" + Hex(color) + "\">" + Escape(segment.text) + "</Text>";
        }
        xml += "</Row>\n";
    }
    xml += "</Column>\n</Canvas>";

    if (!canvas->LoadFromString(xml))
    {
        Log::Error("[WARN] Sign text layout failed: " + std::string(Pincel::LastError()));
        return;
    }
    canvas->Root().SetFontFamily(GUI::ControlRenderer::UiFont());
    const Pincel::Texture* texture = canvas->Draw();
    if (texture == nullptr || texture->data == nullptr) return;

    // Pincel's pixels are premultiplied; the entity shader wants straight alpha.
    const int originX = (slot % COLUMNS) * SLOT_WIDTH;
    const int originY = (slot / COLUMNS) * SLOT_HEIGHT;
    const uint32_t copyWidth = std::min<uint32_t>(texture->width, SLOT_WIDTH);
    const uint32_t copyHeight = std::min<uint32_t>(texture->height, SLOT_HEIGHT);
    for (uint32_t y = 0; y < copyHeight; y++)
    {
        const uint8_t* source = texture->data + static_cast<size_t>(y) * texture->width * 4;
        uint8_t* destination = pixels.data() + (static_cast<size_t>(originY + static_cast<int>(y)) * WIDTH + originX) * 4;
        for (uint32_t x = 0; x < copyWidth; x++)
        {
            uint32_t alpha = source[x * 4 + 3];
            for (int channel = 0; channel < 3; channel++)
                destination[x * 4 + channel] = alpha == 0 ? 0 : static_cast<uint8_t>(std::min<uint32_t>(255, source[x * 4 + channel] * 255u / alpha));
            destination[x * 4 + 3] = static_cast<uint8_t>(alpha);
        }
    }
    version++;
}

void SignTextAtlas::Collect(const std::vector<EntityRenderer::ModeledBEDraw>& draws, std::vector<Quad>& out)
{
    for (const EntityRenderer::ModeledBEDraw& draw : draws)
    {
        if (draw.sign == nullptr) continue;

        const int rotation = draw.data & 15;
        const int variant = (draw.data >> 4) & 3;
        const bool hanging = variant == HANGING || variant == WALL_HANGING;

        // Where the board's faces sit relative to the block centre (in blocks, along the facing) and the text's height.
        float frontOffset, backOffset, height;
        if (variant == STANDING) { frontOffset = 0.04167f; backOffset = -0.04167f; height = 0.8333f; }
        else if (variant == WALL) { frontOffset = -0.3958f; backOffset = -0.4792f; height = 0.5208f; }
        else { frontOffset = 0.0625f; backOffset = -0.0625f; height = 0.3125f; }

        // Clockwise from south, as the blockstates turn: normal (-sin, 0, cos); the shader's yaw is the negative.
        const float angle = static_cast<float>(rotation) * glm::pi<float>() / 8.0f;
        const glm::vec3 normal(-std::sin(angle), 0.0f, std::cos(angle));
        const glm::vec3 center = glm::vec3(draw.block) + glm::vec3(0.5f, height, 0.5f);

        for (int side = 0; side < 2; side++)
        {
            const SignSide& text = side == 0 ? draw.sign->front : draw.sign->back;
            if (text.IsBlank()) continue;
            int slot = Acquire({ draw.block, side == 1 }, text, draw.sign->version);
            if (slot < 0) continue;

            // The quad sits a hair in front of the board so it never z-fights it.
            const float push = (side == 0 ? frontOffset : backOffset) + (side == 0 ? 0.003f : -0.003f);
            Quad quad;
            quad.position = center + normal * push;
            quad.yaw = -angle + (side == 0 ? 0.0f : glm::pi<float>());
            quad.firstIndex = static_cast<uint32_t>((hanging ? SLOTS : 0) + slot) * 6;
            quad.glowing = text.glowing;
            out.push_back(quad);
        }
    }
}

} // namespace Volcano
