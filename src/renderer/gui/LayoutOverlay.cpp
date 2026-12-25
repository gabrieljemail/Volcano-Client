#include "LayoutOverlay.hpp"
#include <algorithm>
#include <cmath>
#include <utility>
#include <imgui.h>
#include "ControlRenderer.hpp"
#include "Logger.hpp"

namespace Volcano::GUI {

namespace {

constexpr const char* LAYOUT_PATH = "layouts/Overlay.xml";

// Where an anchor sits in a rectangle, 0 to 1 on each axis.
std::pair<float, float> Fraction(Anchor anchor)
{
    int index = static_cast<int>(anchor);
    return { static_cast<float>(index % 3) * 0.5f, static_cast<float>(index / 3) * 0.5f };
}

} // namespace

bool LayoutOverlay::Init(Engine::RenderEngine& engine)
{
    Pincel::Init();
    rasterizer = CreatePincelRasterizer(engine);
    if (!rasterizer || !rasterizer->Create(engine))
    {
        rasterizer.reset();
        return false;
    }
    canvas = std::make_unique<Pincel::Canvas>();
    canvas->SetBackground(Pincel::Color{ 0, 0, 0, 0.0f });
    return true;
}

void LayoutOverlay::Shutdown()
{
    parts.clear();
    canvas.reset();
    if (rasterizer == nullptr) return;
    rasterizer->Destroy();
    rasterizer.reset();
}

void LayoutOverlay::AddPart(std::unique_ptr<OverlayPart> part)
{
    parts.push_back(std::move(part));
    loaded = false; // Bound with the rest on the next load.
}

bool LayoutOverlay::Load()
{
    loaded = true;
    failed = !canvas->LoadFrom(LAYOUT_PATH);
    if (failed)
    {
        Log::Error(std::string("LayoutOverlay: could not load ") + LAYOUT_PATH + ": " + std::string(Pincel::LastError()));
        return false;
    }
    canvas->Root().SetFontFamily(ControlRenderer::UiFont());
    for (const std::unique_ptr<OverlayPart>& part : parts) part->Bind(*canvas);
    return true;
}

void LayoutOverlay::Update(float guiScale, const Engine::RenderExtent& extent, bool screenOpen)
{
    shown = false;
    if (canvas == nullptr || parts.empty() || extent.width == 0 || extent.height == 0) return;
    if (!loaded) Load();
    if (failed) return;

    // The HUD's art scale, so a layout unit is one of vanilla's GUI pixels, as in hud.json.
    float scale = static_cast<float>(std::max(1L, std::lround(guiScale)) + 1);
    canvas->SetSize(extent.width, extent.height);
    canvas->SetScale(scale);

    OverlayFrame frame;
    frame.scale = scale;
    frame.width = static_cast<int>(static_cast<float>(extent.width) / scale);
    frame.height = static_cast<int>(static_cast<float>(extent.height) / scale);
    frame.seconds = ImGui::GetTime();
    frame.screenOpen = screenOpen;
    for (const std::unique_ptr<OverlayPart>& part : parts) shown |= part->Update(frame);

    if (shown) rasterizer->Upload(canvas->BuildDrawData());
}

void LayoutOverlay::Record(Engine::FrameContext& frame)
{
    if (shown && rasterizer != nullptr) rasterizer->Record(frame);
}

void LayoutOverlay::Place(Pincel::Element element, const WidgetLayout& layout, const OverlayFrame& frame)
{
    // The rectangle is the scaled one, but the insets place the box as laid out, which scales about its center.
    Pincel::Element::Rect rect = element.GetRect();
    float drawnWidth = static_cast<float>(rect.w);
    float drawnHeight = static_cast<float>(rect.h);
    auto [anchorX, anchorY] = Fraction(layout.anchor);
    auto [pivotX, pivotY] = Fraction(layout.pivot);
    float left = anchorX * static_cast<float>(frame.width) + layout.x - pivotX * drawnWidth;
    float top = anchorY * static_cast<float>(frame.height) + layout.y - pivotY * drawnHeight;
    left = std::clamp(left, 0.0f, std::max(0.0f, static_cast<float>(frame.width) - drawnWidth));
    top = std::clamp(top, 0.0f, std::max(0.0f, static_cast<float>(frame.height) - drawnHeight));

    float scale = std::max(layout.scale, 0.01f);
    Pincel::Insets insets;
    insets.left = static_cast<int>(std::lround(left - (drawnWidth / scale - drawnWidth) * 0.5f));
    insets.top = static_cast<int>(std::lround(top - (drawnHeight / scale - drawnHeight) * 0.5f));
    element.SetPosition(Pincel::Position::Fixed).SetInsets(insets).SetScale(scale);
}

} // namespace Volcano::GUI
