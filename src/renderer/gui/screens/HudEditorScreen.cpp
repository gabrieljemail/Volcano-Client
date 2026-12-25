// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/interface/hud_editor.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "HudEditorScreen.hpp"
#include <algorithm>
#include <cmath>
#include <utility>
#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "InputHandler.hpp"
#include "Logger.hpp"
#include "../ControlRenderer.hpp"
#include "../GUIController.hpp"
#include "../HudRenderer.hpp"
#include "../hud/PvpStats.hpp"
#include "../hud/PvpStyle.hpp"

namespace Volcano::GUI {

using Pincel::Element;

namespace {

constexpr const char* FRAME = "#ffffffb0";
constexpr const char* FRAME_HOT = "#ffff55";
constexpr float MIN_SCALE = 0.5f;
constexpr float MAX_SCALE = 2.0f;
constexpr float SCALE_STEP = 0.1f;
// The box of a widget that has nothing to show, in HUD units.
constexpr float NOMINAL_WIDTH = 80.0f;
constexpr float NOMINAL_HEIGHT = 12.0f;
constexpr uint32_t OPACITIES[] = { 20, 30, PvpStyle::DEFAULT_OPACITY, 60, 80, 100 };

// Which third of the screen a box is in decides the edge it hangs from, so it stays there in another window size.
int Third(float fraction)
{
    return fraction < 1.0f / 3.0f ? 0 : fraction > 2.0f / 3.0f ? 2 : 1;
}

float HalfUnits(float value) { return std::round(value * 2.0f) / 2.0f; }

// The start of a box on one axis, as WidgetManager and LayoutOverlay place it.
float StartOf(int anchor, int pivot, float offset, float length, float screen)
{
    float start = static_cast<float>(anchor) * 0.5f * screen + offset - static_cast<float>(pivot) * 0.5f * length;
    return std::clamp(start, 0.0f, std::max(0.0f, screen - length));
}

void PutAt(Element element, float left, float top, float width, float height)
{
    Pincel::Insets insets;
    insets.left = static_cast<int>(std::lround(left));
    insets.top = static_cast<int>(std::lround(top));
    element.SetInsets(insets).SetSize(static_cast<std::uint16_t>(std::max(1L, std::lround(width))),
        static_cast<std::uint16_t>(std::max(1L, std::lround(height))));
}

} // namespace

HudEditorScreen::HudEditorScreen(Application* application) : state(application)
{
    screen = GUIController::CreateScreen("HudEditor.xml");
    screen->showHud = true;
    screen->floatingTooltips = false;
    screen->build = [this](ControlRenderer& ui) { Build(ui); };
    screen->update = [this](ControlRenderer& ui) { Update(ui); };
    screen->closed = [this]
    {
        dragged.clear();
        HudRenderer* hud = GUIController::Hud();
        if (hud != nullptr && !hud->Widgets().SaveLayouts(WidgetManager::LAYOUT_FILE))
        {
            Log::Error(std::string("HUD editor: could not write ") + WidgetManager::LAYOUT_FILE);
        }
    };
}

bool HudEditorScreen::CanOpen(const Application* state)
{
    return GUIController::Hud() != nullptr && state->connectionPhase.load() == ConnectionPhase::Playing;
}

void HudEditorScreen::Open(Application* state, Screen* returnTo)
{
    if (!CanOpen(state)) return;
    static HudEditorScreen* editor = new HudEditorScreen(state); // Kept for the run, like every screen.
    editor->returnTo = returnTo;
    editor->lastButtons = 0xFF;
    GUIController::OpenScreen(editor->screen);
}

void HudEditorScreen::Finish()
{
    if (returnTo != nullptr) GUIController::OpenScreen(returnTo);
    else GUIController::CloseScreen();
}

void HudEditorScreen::Build(ControlRenderer& /*ui*/)
{
    frames.clear(); // Their elements went with the old layout.
}

std::vector<HudEditorScreen::Box> HudEditorScreen::Boxes(float screenWidth, float screenHeight) const
{
    const float unit = static_cast<float>(std::max(1L, std::lround(GUIController::GetGUIScale())) + 1);
    std::vector<Box> boxes;
    for (WidgetManager::Placement& placement : GUIController::Hud()->Widgets().List())
    {
        if (!placement.enabled) continue;
        Box box;
        box.id = std::move(placement.id);
        box.name = std::move(placement.name);
        box.layout = placement.layout;
        box.shown = placement.shown && placement.width > 0 && placement.height > 0;
        if (box.shown)
        {
            box.x = static_cast<float>(placement.x) / unit;
            box.y = static_cast<float>(placement.y) / unit;
            box.width = static_cast<float>(placement.width) / unit;
            box.height = static_cast<float>(placement.height) / unit;
        }
        else
        {
            int anchor = static_cast<int>(box.layout.anchor);
            int pivot = static_cast<int>(box.layout.pivot);
            box.width = NOMINAL_WIDTH * box.layout.scale;
            box.height = NOMINAL_HEIGHT * box.layout.scale;
            box.x = StartOf(anchor % 3, pivot % 3, box.layout.x, box.width, screenWidth);
            box.y = StartOf(anchor / 3, pivot / 3, box.layout.y, box.height, screenHeight);
        }
        boxes.push_back(std::move(box));
    }
    return boxes;
}

// The smallest box under the mouse: the chat's is large and lies under others.
const HudEditorScreen::Box* HudEditorScreen::Under(const std::vector<Box>& boxes, float x, float y) const
{
    const Box* best = nullptr;
    for (const Box& box : boxes)
    {
        if (x < box.x || x >= box.x + box.width || y < box.y || y >= box.y + box.height) continue;
        if (best == nullptr || box.width * box.height <= best->width * best->height) best = &box;
    }
    return best;
}

void HudEditorScreen::Drag(std::vector<Box>& boxes, float mouseX, float mouseY, float screenWidth, float screenHeight)
{
    auto held = std::find_if(boxes.begin(), boxes.end(), [this](const Box& box) { return box.id == dragged; });
    if (held == boxes.end())
    {
        dragged.clear();
        return;
    }

    std::vector<PvpStats::Span> columns, rows;
    for (const Box& box : boxes)
    {
        if (box.id == dragged) continue;
        columns.push_back({ box.x, box.width });
        rows.push_back({ box.y, box.height });
    }
    PvpStats::Snapped x = PvpStats::Snap(mouseX - grabX, held->width, screenWidth, columns);
    PvpStats::Snapped y = PvpStats::Snap(mouseY - grabY, held->height, screenHeight, rows);
    guideX = x.line;
    guideY = y.line;
    held->x = x.start;
    held->y = y.start;

    int column = Third(PvpStats::ToFraction(x.start, held->width, screenWidth));
    int row = Third(PvpStats::ToFraction(y.start, held->height, screenHeight));
    WidgetLayout layout = held->layout;
    layout.anchor = layout.pivot = static_cast<Anchor>(row * 3 + column);
    layout.x = HalfUnits(x.start - static_cast<float>(column) * 0.5f * (screenWidth - held->width));
    layout.y = HalfUnits(y.start - static_cast<float>(row) * 0.5f * (screenHeight - held->height));
    if (!(layout == held->layout)) GUIController::Hud()->Widgets().SetLayout(held->id, layout);
}

void HudEditorScreen::DrawFrames(ControlRenderer& ui, const std::vector<Box>& boxes, const std::string& hot, float hudToUi)
{
    std::optional<Element> area = ui.Find("hudArea");
    if (!area) return;

    // One frame for each widget, made again when the list changes.
    bool same = frames.size() == boxes.size()
        && std::equal(frames.begin(), frames.end(), boxes.begin(), [](const Frame& frame, const Box& box) { return frame.id == box.id; });
    if (!same)
    {
        area->RemoveChildren();
        frames.clear();
        for (const Box& box : boxes)
        {
            Frame frame;
            frame.id = box.id;
            frame.box = area->AddStack(Pincel::Orientation::Vertical);
            frame.box.SetPosition(Pincel::Position::Fixed).SetPointerEvents(Pincel::PointerEvents::None);
            frame.box.Set("borderWidth", "1");
            frame.box.Set("alignItems", "center");
            frame.label = frame.box.AddText(box.name);
            frame.label.Set("fontSize", "15");
            frame.label.Set("textShadow", "1 1 #000000bf");
            frames.push_back(std::move(frame));
        }
    }

    for (size_t i = 0; i < boxes.size(); i++)
    {
        const Box& box = boxes[i];
        const char* color = box.id == hot ? FRAME_HOT : FRAME;
        frames[i].box.Set("borderColor", color);
        frames[i].label.Set("foreground", color);
        frames[i].label.SetVisible(!box.shown);
        PutAt(frames[i].box, box.x * hudToUi - 1.0f, box.y * hudToUi - 1.0f, box.width * hudToUi + 2.0f,
            box.height * hudToUi + 2.0f);
    }
    area->Set("cursor", hot.empty() ? "default" : "move");

    float width = static_cast<float>(ui.Width());
    float height = static_cast<float>(ui.Height());
    if (std::optional<Element> line = ui.Find("hudGuideX"))
    {
        line->SetVisible(guideX.has_value());
        if (guideX) PutAt(*line, std::min(*guideX * hudToUi, width - 1.0f), 0.0f, 1.0f, height);
    }
    if (std::optional<Element> line = ui.Find("hudGuideY"))
    {
        line->SetVisible(guideY.has_value());
        if (guideY) PutAt(*line, 0.0f, std::min(*guideY * hudToUi, height - 1.0f), width, 1.0f);
    }
}

void HudEditorScreen::ReactToolbar(ControlRenderer& ui)
{
    Config& config = *state->config;
    auto clicked = [&ui](const char* id)
    {
        std::optional<Element> button = ui.Find(id);
        if (!button || !button->WasClicked()) return false;
        ui.PlayClick();
        return true;
    };

    PvpStyle style = PvpStyle::Read(config);
    if (clicked("hudTextColor"))
    {
        config.Set("Hud.Style.TextColor", static_cast<uint32_t>((style.textColor + 1) % PvpColor::ALL.size()));
    }
    if (clicked("hudTextShadow")) config.Set("Hud.Style.TextShadow", !style.textShadow);
    if (clicked("hudBackground")) config.Set("Hud.Style.Background", !style.background);
    // Does nothing without a background to show it on.
    if (style.background && clicked("hudOpacity"))
    {
        auto next = std::upper_bound(std::begin(OPACITIES), std::end(OPACITIES), style.opacity);
        config.Set("Hud.Style.Opacity", next == std::end(OPACITIES) ? OPACITIES[0] : *next);
    }
    if (clicked("hudReset"))
    {
        WidgetManager& widgets = GUIController::Hud()->Widgets();
        for (const WidgetManager::Placement& placement : widgets.List())
        {
            // One that was hidden stays hidden.
            WidgetLayout fresh = placement.defaultLayout;
            fresh.visible = placement.layout.visible;
            widgets.SetLayout(placement.id, fresh);
        }
    }

    style = PvpStyle::Read(config);
    auto show = [&ui](const char* id, const std::string& text)
    {
        if (std::optional<Element> value = ui.Find(id)) value->SetText(text);
    };
    show("hudTextColorValue", PvpColor::At(style.textColor).name);
    show("hudTextShadowValue", style.textShadow ? "On" : "Off");
    show("hudBackgroundValue", style.background ? "On" : "Off");
    show("hudOpacityValue", std::to_string(style.opacity) + "%");
    if (std::optional<Element> button = ui.Find("hudOpacity")) button->SetOpacity(style.background ? 1.0f : 0.5f);

    if (clicked("hudDone")) Finish();
}

void HudEditorScreen::Update(ControlRenderer& ui)
{
    if (!CanOpen(state)) return; // The world is going away; whoever does that opens the next screen.
    if (state->input->IsKeyPressed(GLFW_KEY_ESCAPE))
    {
        Finish();
        return;
    }

    // The mouse is in screen pixels, the layouts in HUD units, this screen in UI units.
    const float guiScale = std::max(1.0f, GUIController::GetGUIScale());
    const float unit = static_cast<float>(std::max(1L, std::lround(guiScale)) + 1);
    const float hudToUi = unit / guiScale;
    const float screenWidth = static_cast<float>(ui.Width()) / hudToUi;
    const float screenHeight = static_cast<float>(ui.Height()) / hudToUi;
    const Pincel::MouseInput& mouse = ui.Mouse();
    const float mouseX = mouse.x / unit; // NaN outside the window, which is over nothing.
    const float mouseY = mouse.y / unit;

    bool onToolbar = false;
    if (std::optional<Element> toolbar = ui.Find("hudToolbar"))
    {
        Element::Rect rect = toolbar->GetRect();
        float x = mouse.x / guiScale, y = mouse.y / guiScale;
        onToolbar = x >= static_cast<float>(rect.x) && x < static_cast<float>(rect.x + rect.w)
            && y >= static_cast<float>(rect.y) && y < static_cast<float>(rect.y + rect.h);
    }

    const unsigned left = static_cast<unsigned>(Pincel::MouseButton::Left);
    const unsigned right = static_cast<unsigned>(Pincel::MouseButton::Right);
    const unsigned pressed = mouse.buttons & ~lastButtons;
    lastButtons = mouse.buttons;

    WidgetManager& widgets = GUIController::Hud()->Widgets();
    std::vector<Box> boxes = Boxes(screenWidth, screenHeight);
    guideX.reset();
    guideY.reset();
    if ((mouse.buttons & left) == 0) dragged.clear();

    const Box* under = onToolbar || !dragged.empty() ? nullptr : Under(boxes, mouseX, mouseY);
    if (under != nullptr)
    {
        if ((pressed & left) != 0)
        {
            dragged = under->id;
            grabX = mouseX - under->x;
            grabY = mouseY - under->y;
        }
        else if ((pressed & right) != 0)
        {
            widgets.ResetLayout(under->id);
        }
        else if (mouse.scrollY != 0.0f)
        {
            WidgetLayout layout = under->layout;
            float scale = layout.scale + (mouse.scrollY > 0.0f ? SCALE_STEP : -SCALE_STEP);
            layout.scale = std::clamp(std::round(scale * 10.0f) / 10.0f, MIN_SCALE, MAX_SCALE);
            widgets.SetLayout(under->id, layout);
        }
    }
    std::string hot = !dragged.empty() ? dragged : under != nullptr ? under->id : std::string();
    if (!dragged.empty() && !std::isnan(mouseX) && !std::isnan(mouseY))
    {
        Drag(boxes, mouseX, mouseY, screenWidth, screenHeight);
    }

    std::string title = "HUD Editor";
    for (const Box& box : boxes)
    {
        if (box.id != hot) continue;
        int percent = static_cast<int>(std::lround(widgets.GetLayout(box.id).scale * 100.0f));
        title = box.name + " (" + std::to_string(percent) + "%)";
    }
    if (std::optional<Element> name = ui.Find("hudWidgetName")) name->SetText(title);
    DrawFrames(ui, boxes, hot, hudToUi);
    ReactToolbar(ui);
}

} // namespace Volcano::GUI
