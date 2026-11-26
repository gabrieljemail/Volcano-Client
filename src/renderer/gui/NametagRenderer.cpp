#include "NametagRenderer.hpp"
#include "ControlRenderer.hpp"
#include "Logger.hpp"
#include <algorithm>
#include <cmath>

namespace Volcano::GUI {

using Pincel::Color;

namespace {

constexpr float MIN_FONT_SIZE = 8.0f;
constexpr float FONT_STEP = 2.0f;           // Sizes are rounded to this, so the glyph atlas holds a few sizes, not hundreds.
constexpr float LINE_HEIGHT_FACTOR = 1.5f;  // Room reserved for a line, over its font size. Only sets the box; text sits at its bottom.
constexpr float WIDTH_FACTOR = 48.0f;       // Width of a tag's box, in font sizes: wider than any name, text wraps inside it.
constexpr float LIFT = 4.0f;                // Pixels between the head and the tag at scale 1, so a head tilted up doesn't cover it.
constexpr uint64_t UNUSED_FRAMES_BEFORE_REMOVAL = 120;
constexpr float ALPHA_STEP = 1.0f / 16.0f;  // Fades move in steps, so the spans are the same for several frames.

uint16_t QuantizedFontSize(float base, float scale)
{
    float size = std::round(base * scale / FONT_STEP) * FONT_STEP;
    return static_cast<uint16_t>(std::max(size, MIN_FONT_SIZE));
}

float QuantizedAlpha(float alpha)
{
    return std::clamp(std::round(alpha / ALPHA_STEP) * ALPHA_STEP, 0.0f, 1.0f);
}

Color SegmentColor(uint32_t rgb, float alpha)
{
    return Color{ static_cast<uint8_t>((rgb >> 16) & 0xFF), static_cast<uint8_t>((rgb >> 8) & 0xFF),
        static_cast<uint8_t>(rgb & 0xFF), alpha };
}

} // namespace

bool NametagRenderer::Init(Engine::RenderEngine& engine)
{
    Pincel::Init();
    rasterizer = CreatePincelRasterizer(engine);
    if (!rasterizer || !rasterizer->Create(engine))
    {
        rasterizer.reset();
        return false;
    }

    canvas = std::make_unique<Pincel::Canvas>();
    canvas->SetBackground(Color{ 0, 0, 0, 0.0f });
    canvas->SetForeground(Color{ 255, 255, 255 });
    canvas->Root().SetFontFamily(ControlRenderer::UiFont());
    ready = true;
    return true;
}

void NametagRenderer::Shutdown()
{
    ready = false;
    drawn = false;
    entries.clear();
    canvas.reset();
    if (rasterizer != nullptr)
    {
        rasterizer->Destroy();
        rasterizer.reset();
    }
}

void NametagRenderer::Update(const Engine::RenderExtent& extent, const std::vector<Tag>& tags, float baseFontSize)
{
    drawn = false;
    if (!ready || extent.width == 0 || extent.height == 0) return;

    if (extent.width != width || extent.height != height)
    {
        width = extent.width;
        height = extent.height;
        canvas->SetSize(width, height);
    }

    frameNumber++;
    Pincel::Element root = canvas->Root();

    for (const Tag& tag : tags)
    {
        if (tag.segments.empty()) continue;

        const uint16_t fontSize = QuantizedFontSize(baseFontSize, tag.scale);
        const uint16_t lines = tag.detail.empty() ? 1 : 2;
        const float alpha = QuantizedAlpha(tag.alpha);
        if (alpha <= 0.0f) continue;

        Entry& entry = entries[tag.id];
        if (!entry.wrapper.IsValid())
        {
            entry.wrapper = root.AddStack(Pincel::Orientation::Vertical);
            entry.wrapper.SetPosition(Pincel::Position::Fixed)
                .SetPointerEvents(Pincel::PointerEvents::None)
                .SetAlign(Pincel::Align::Center, Pincel::Align::End);
            entry.name = entry.wrapper.AddRichText({});
            entry.fontSize = 0; // Forces the layout below.
        }
        entry.lastUsed = frameNumber;

        const float lift = std::round(LIFT * tag.scale);
        const int lineHeight = static_cast<int>(std::ceil(fontSize * LINE_HEIGHT_FACTOR));
        const int boxWidth = static_cast<int>(fontSize * WIDTH_FACTOR);
        const int boxHeight = lineHeight * lines + static_cast<int>(lift);

        if (entry.fontSize != fontSize || entry.lines != lines)
        {
            entry.fontSize = fontSize;
            entry.lines = lines;
            entry.wrapper.SetFontSize(fontSize)
                .SetSize(static_cast<uint16_t>(boxWidth), static_cast<uint16_t>(boxHeight))
                .SetPadding(0, 0, static_cast<uint16_t>(lift), 0);
            entry.shadowAlpha = -1.0f; // The shadow's offset follows the size.
        }
        if (entry.shadowAlpha != alpha)
        {
            entry.shadowAlpha = alpha;
            const int shadow = fontSize >= 20 ? 2 : 1;
            entry.wrapper.SetTextShadow(Color{ 0, 0, 0, 0.75f * alpha }, shadow, shadow);
        }

        // The tag's box is centered on x, with its bottom edge at y.
        entry.wrapper.SetInsets(Pincel::Insets{
            .left = static_cast<int>(std::floor(tag.x)) - boxWidth / 2,
            .top = static_cast<int>(std::floor(tag.y)) - boxHeight });

        std::vector<Pincel::TextSpan> spans;
        spans.reserve(tag.segments.size());
        for (const ChatSegment& segment : tag.segments)
        {
            spans.push_back(Pincel::TextSpan{ segment.text, SegmentColor(segment.colorRGB, alpha) });
        }
        entry.name.SetSpans(spans);

        if (lines == 2)
        {
            if (!entry.detail.IsValid()) entry.detail = entry.wrapper.AddText(tag.detail);
            entry.detail.SetVisible(true).SetForeground(Color{ 255, 255, 255, alpha });
            entry.detail.SetText(tag.detail);
        }
        else if (entry.detail.IsValid())
        {
            entry.detail.SetVisible(false);
        }

        if (!entry.shown)
        {
            entry.wrapper.SetVisible(true);
            entry.shown = true;
        }
    }

    // What wasn't on screen this frame is hidden, and removed once it has stayed that way a while.
    for (auto it = entries.begin(); it != entries.end();)
    {
        Entry& entry = it->second;
        if (entry.lastUsed == frameNumber)
        {
            ++it;
            continue;
        }
        if (frameNumber - entry.lastUsed > UNUSED_FRAMES_BEFORE_REMOVAL)
        {
            entry.wrapper.Remove();
            it = entries.erase(it);
            continue;
        }
        if (entry.shown)
        {
            entry.wrapper.SetVisible(false);
            entry.shown = false;
        }
        ++it;
    }

    Pincel::DrawData drawData = canvas->BuildDrawData();
    rasterizer->Upload(drawData);
    drawn = !drawData.commands.empty();
}

void NametagRenderer::Record(Engine::FrameContext& frame)
{
    if (ready && drawn && rasterizer != nullptr) rasterizer->Record(frame);
}

} // namespace Volcano::GUI
