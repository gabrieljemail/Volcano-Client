#include <chrono>
#include "ControlRenderer.hpp"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <optional>
#include <imgui.h>
#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "network/microsoft/MSAccountManager.hpp"
#include "Logger.hpp"
#include "audio/SoundCategory.hpp"
#include "audio/SoundRegistry.hpp"
#include "platform/OS.hpp"
#include "../VulkanInit.hpp"
#include "PincelSprite.hpp"
#include "Theme.hpp"
#include "models/Button.hpp"
#include "models/NumberInput.hpp"
#include "models/OptionButton.hpp"
#include "models/Slider.hpp"

namespace Volcano::GUI {

namespace {

using Pincel::Align;
using Pincel::Color;
using Pincel::Element;
using Pincel::Orientation;
using Pincel::PointerEvents;
using Pincel::Position;

using namespace Theme;

// Sizes are in UI units, which Units() multiplies by the GUI scale.
constexpr float FONT_SIZE = 20.0f;
constexpr float TITLE_SIZE = 28.0f;
constexpr float BUTTON_WIDTH = 280.0f;
constexpr float CONTROL_WIDTH = 160.0f;
constexpr float CONTROL_HEIGHT = 40.0f; // Sliders, fields and dropdowns.
constexpr float BUTTON_PADDING_Y = 8.0f; // Above and below a button's text.
constexpr float BUTTON_PADDING_X = 12.0f; // Left and right of it.
constexpr float ITEM_GAP = 4.0f;
constexpr float COLUMN_GAP = 16.0f;
constexpr float LABEL_GAP = 12.0f;
constexpr float TITLE_GAP = 12.0f;
constexpr float SCREEN_MARGIN = 24.0f;
constexpr float BUTTON_RADIUS = 0.0f;
constexpr const char* BUTTON_SHADOW = "0 3 0 #000000"; // A hard shade under the button, no blur.
constexpr float FRAME_RADIUS = 0.0f;
constexpr float BUTTON_BORDER_SIZE = 1.0f;
constexpr float ICON_HEIGHT = 16.0f; // Of a button's icon, beside its label.
constexpr float ICON_GAP = 6.0f;
constexpr float FRAME_BORDER_SIZE = 2.0f;
constexpr float FIELD_PADDING = 12.0f;
constexpr float GRAB_WIDTH = 6.0f;
constexpr float LOGO_SIZE = 128.0f;
constexpr float TOOLTIP_WIDTH = 220.0f;
constexpr float TOOLTIP_PADDING = 8.0f;
constexpr float TOOLTIP_GAP = 12.0f;
constexpr float OPTION_HEIGHT = 26.0f;
constexpr size_t OPTIONS_SHOWN = 8;
constexpr float FADE_SECONDS = 0.1f;

constexpr const char* CLICK_SOUND = "minecraft:random/click_stereo";
constexpr const char* LOGO_PATH = "resources/logo.png";
constexpr const char* LAYOUTS_DIR = "layouts/";
constexpr const char* FONT_PATH = "resources/fonts/Minecraft.ttf";
constexpr const char* FONT_NAME = "Minecraft";
constexpr const char* MENU_FONT_PATH = "resources/fonts/Inter.ttc";
constexpr const char* MENU_FONT_NAME = "Inter";

constexpr std::nullopt_t OMIT = std::nullopt;

// Insets from the sides given (OMIT leaves one out).
Pincel::Insets MakeInsets(std::optional<int> left, std::optional<int> top, std::optional<int> right,
                          std::optional<int> bottom, bool centerX = false, bool centerY = false)
{
    Pincel::Insets insets;
    insets.left = left;
    insets.top = top;
    insets.right = right;
    insets.bottom = bottom;
    insets.centerX = centerX;
    insets.centerY = centerY;
    return insets;
}

bool IsLabeled(GUIComponent* component)
{
    GUIComponentType type = component->GetType();
    return type == GUIComponentType::SLIDER || type == GUIComponentType::NUMBER || type == GUIComponentType::OPTION;
}

// Chains the system fonts behind `family` for characters it lacks. Pincel looks through a few families deep.
void AddFallbackFonts(Pincel::FontFamily family, const std::string& name)
{
    Pincel::FontFamily last = family;
    int index = 0;
    for (const std::string& path : Platform::OS::GetFallbackFontPaths())
    {
        if (index == 3) break;
        auto fallback = Pincel::LoadFontFamilyFiles(name + " Fallback " + std::to_string(index), path);
        if (!fallback) continue;
        Pincel::SetFontFallback(last, *fallback);
        last = *fallback;
        index++;
    }
}

// Loads the pixel font the HUD, signs and splash use, with the system fonts as fallbacks for characters it lacks.
// Families are shared by everything using Pincel and can't be removed, so a second
// call (after a restart of the GUI) reuses what is there.
Pincel::FontFamily LoadUiFont()
{
    if (auto existing = Pincel::FindFontFamily(FONT_NAME)) return *existing;

    auto family = Pincel::LoadFontFamilyFiles(FONT_NAME, FONT_PATH);
    if (!family)
    {
        Log::Error(std::string("ControlRenderer: could not load ") + FONT_PATH + ": " + std::string(Pincel::LastError()));
        return Pincel::FontFamily::Sans;
    }
    AddFallbackFonts(*family, FONT_NAME);
    return *family;
}

// The font of the menus: Inter, all its weights from the collection. Falls back to the pixel font if it can't load.
Pincel::FontFamily LoadMenuFont()
{
    if (auto existing = Pincel::FindFontFamily(MENU_FONT_NAME)) return *existing;

    auto family = Pincel::LoadFontFamilyCollectionFile(MENU_FONT_NAME, MENU_FONT_PATH, "Inter");
    if (!family)
    {
        Log::Error(std::string("ControlRenderer: could not load ") + MENU_FONT_PATH + ": " + std::string(Pincel::LastError()));
        return LoadUiFont();
    }
    AddFallbackFonts(*family, MENU_FONT_NAME);
    return *family;
}

} // namespace

Pincel::FontFamily ControlRenderer::UiFont()
{
    return LoadUiFont();
}

int ControlRenderer::Units(float units) const
{
    return std::max(0, static_cast<int>(std::lround(layoutLoaded ? units : units * scale)));
}

bool ControlRenderer::Init(Engine::RenderEngine& engine)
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
    canvas->SetForeground(LABEL_TEXT);
    canvas->SetClipboard(
        [] { const char* text = ImGui::GetClipboardText(); return std::string(text != nullptr ? text : ""); },
        [](const std::string& text) { ImGui::SetClipboardText(text.c_str()); });

    // The default text style for everything under the canvas.
    Element root = canvas->Root();
    root.SetFontFamily(LoadMenuFont());
    root.SetFontSize(static_cast<std::uint16_t>(FONT_SIZE));

    ready = true;
    return true;
}

void ControlRenderer::Shutdown()
{
    ready = false;
    controls.clear();
    popupRows.clear();
    canvas.reset();
    if (rasterizer != nullptr)
    {
        rasterizer->Destroy();
        rasterizer.reset();
    }
    builtScreen = nullptr;
    builtComponents.clear();
    layoutLoaded = false;
}

void ControlRenderer::ReloadResources()
{
    builtScreen = nullptr;
}

void ControlRenderer::PlayClick()
{
    if (state->soundRegistry == nullptr) return;
    float volume = SoundCategories::Volume(state->config, SoundCategory::Master);
    state->soundRegistry->Play(state->audioManager, CLICK_SOUND, volume);
}

// ---- Building ----

void ControlRenderer::Build(Screen& screen)
{
    builtScreen = &screen;
    builtComponents = screen.components;
    controls.clear();
    popupRows.clear();
    extraButtons.clear();
    extraFields.clear();
    openDropdown = -1;

    Element root = canvas->Root();
    root.RemoveChildren();
    wrapper = column = title = Element();

    // The layout's sizes are in UI units and Pincel scales them; the components are sized in pixels here.
    layoutLoaded = !screen.layoutPath.empty() && LoadLayout(screen);
    canvas->SetScale(layoutLoaded ? scale : 1.0f);
    if (!layoutLoaded) BuildComponents(screen, root);
    else
    {
        for (const Screen::LayoutSlot& slot : screen.slots)
        {
            if (std::optional<Element> container = canvas->Find(slot.id))
            {
                container->Set("width", "fill");
                BuildList(*container, slot.components, 1, true);
            }
            else Log::Error("ControlRenderer: " + screen.layoutPath + " has no element \"" + slot.id + "\"");
        }
    }

    if (screen.build) screen.build(*this);
    accountPanel.Build(*this, state->accountManager, state->skinFetcher);

    // Over everything else, and never in the mouse's way.
    tooltip = root.AddStack(Orientation::Vertical);
    tooltip.SetPosition(Position::Fixed)
        .SetPointerEvents(PointerEvents::None)
        .SetSize(static_cast<std::uint16_t>(Units(TOOLTIP_WIDTH)), 0)
        .SetPadding(static_cast<std::uint16_t>(Units(TOOLTIP_PADDING)))
        .SetBackground(PANEL_DARK)
        .SetBorder(static_cast<std::uint16_t>(Units(FRAME_BORDER_SIZE)), PANEL_LIGHT)
        .SetCornerRadius(static_cast<std::uint16_t>(Units(FRAME_RADIUS)))
        .SetVisible(false);
    tooltipText = tooltip.AddText("");
}

// Replaces the canvas's content with the screen's layout file. The canvas keeps what a file doesn't say, so each
// one starts from the same defaults. On failure nothing was loaded and the components are drawn instead.
bool ControlRenderer::LoadLayout(const Screen& screen)
{
    canvas->SetBackground(Color{ 0, 0, 0, 0.0f });
    canvas->SetForeground(LABEL_TEXT);
    canvas->SetTextShadow(Color{ 0, 0, 0, 0.0f });
    canvas->Root().SetFontSize(static_cast<std::uint16_t>(FONT_SIZE));

    if (!canvas->LoadFrom(std::string(LAYOUTS_DIR) + screen.layoutPath))
    {
        Log::Error("ControlRenderer: could not load " + std::string(LAYOUTS_DIR) + screen.layoutPath + ": "
            + std::string(Pincel::LastError()));
        return false;
    }
    canvas->Root().SetFontFamily(screen.pixelFont ? LoadUiFont()
            : LoadMenuFont());
    return true;
}

void ControlRenderer::BuildComponents(Screen& screen, Element root)
{
    int fontPixels = Units(FONT_SIZE);
    if (screen.fontSize > 0.0f) fontPixels = static_cast<int>(std::lround(screen.fontSize * (screen.fontInArtPixels ? scale + 1.0f : scale)));
    root.SetFontSize(static_cast<std::uint16_t>(fontPixels));
    int shadow = screen.fontInArtPixels ? static_cast<int>(std::lround(scale + 1.0f)) : Units(2.0f);
    canvas->SetTextShadow(SHADOW, shadow, shadow);

    // The darkened backdrop, as tall as the screen: what doesn't fit scrolls.
    wrapper = root.AddStack(Orientation::Vertical);
    wrapper.SetSize(static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height))
        .SetBackground(SCREEN_DIM)
        .SetOverflow(Pincel::Overflow::Scroll)
        .SetAlign(Align::Center, Align::Center)
        .SetPadding(static_cast<std::uint16_t>(Units(SCREEN_MARGIN)), 0, static_cast<std::uint16_t>(Units(SCREEN_MARGIN)), 0);

    column = wrapper.AddStack(Orientation::Vertical);
    column.SetAlign(Align::Center, Align::Start).SetGap(static_cast<std::uint16_t>(Units(ITEM_GAP)));

    if (screen.showTitle)
    {
        if (screen.showLogo) AddLogo(column);
        if (!screen.showLogo || column.ChildCount() == 0)
        {
            title = column.AddText(screen.title);
            title.SetFontSize(static_cast<std::uint16_t>(Units(TITLE_SIZE)));
        }
        column.AddStack(Orientation::Vertical).SetSize(1, static_cast<std::uint16_t>(Units(TITLE_GAP)));
    }

    BuildList(column, screen.components, screen.columns);
}

// Runs of labeled controls share a grid; everything else is its own row.
void ControlRenderer::BuildList(Element column, const std::vector<GUIComponent*>& components, int columns, bool stretch)
{
    size_t i = 0;
    while (i < components.size())
    {
        if (IsLabeled(components[i]))
        {
            size_t end = i;
            while (end < components.size() && IsLabeled(components[end])) end++;
            BuildRun(column, components, i, end, columns, stretch);
            i = end;
        }
        else
        {
            BuildSingle(column, components[i]);
            i++;
        }
    }
}

// The logo is a big image that Pincel would shrink every time it drew, so it is
// shrunk once here, to the size it is shown at, and drawn as a plain copy.
void ControlRenderer::AddLogo(Element parent)
{
    int target = std::max(1, Units(LOGO_SIZE));
    Sprite::Load(LOGO_PATH).Resized(target, target).AddTo(parent);
}

Element ControlRenderer::MakeButton(Element parent, const std::string& label, float buttonWidth, Element& text,
    const std::string& icon)
{
    Element body = parent.AddStack(Orientation::Vertical);
    // The height is the text's plus the padding, so bigger text or padding makes a bigger button.
    body.SetSize(static_cast<uint16_t>(Units(buttonWidth)), 0)
        .SetPadding(static_cast<uint16_t>(Units(BUTTON_PADDING_Y)), static_cast<uint16_t>(Units(BUTTON_PADDING_X)),
            static_cast<uint16_t>(Units(BUTTON_PADDING_Y)), static_cast<uint16_t>(Units(BUTTON_PADDING_X)))
        .SetAlign(Align::Center, Align::Center)
        .SetBackground(BUTTON_FILL)
        .SetBorder(static_cast<uint16_t>(Units(BUTTON_BORDER_SIZE)), BUTTON_BORDER)
        .SetCornerRadius(static_cast<uint16_t>(Units(BUTTON_RADIUS)))
        .SetTransition(FADE_SECONDS);
    body.Set("shadow", BUTTON_SHADOW);
    text = body.AddText(label);
    text.SetForeground(BUTTON_TEXT);

    // An icon goes left of the label, in a row with it.
    if (!icon.empty())
    {
        if (std::optional<Element> image = body.AddImageFile(icon))
        {
            Element line = body.AddStack(Orientation::Horizontal);
            line.SetAlign(Align::Center, Align::Center).SetGap(static_cast<uint16_t>(Units(ICON_GAP)));
            image->MoveTo(line);
            text.MoveTo(line);
            image->SetSize(0, static_cast<uint16_t>(Units(ICON_HEIGHT))).SetImageFilter(Pincel::ImageFilter::Smooth);
        }
    }
    return body;
}

ControlRenderer::Field ControlRenderer::MakeField(Element parent, float fieldWidth)
{
    uint16_t border = static_cast<uint16_t>(Units(FRAME_BORDER_SIZE));
    uint16_t padding = static_cast<uint16_t>(Units(FIELD_PADDING));

    Field field;
    field.body = parent.AddStack(Orientation::Horizontal);
    field.body.SetSize(static_cast<uint16_t>(Units(fieldWidth)), static_cast<uint16_t>(Units(CONTROL_HEIGHT)))
        .SetAlign(Align::Start, Align::Center)
        .SetPadding(0, padding, 0, padding)
        .SetBackground(PANEL_MID)
        .SetBorder(border, PANEL_LIGHT)
        .SetCornerRadius(static_cast<uint16_t>(Units(FRAME_RADIUS)))
        .SetTransition(FADE_SECONDS);
    field.input = field.body.AddInput(Pincel::InputKind::Text);
    field.input.SetSize(static_cast<uint16_t>(std::max(1, Units(fieldWidth) - 2 * (border + padding))), 0);
    return field;
}

Element ControlRenderer::AddButton(Element parent, const std::string& label, float buttonWidth, const std::string& icon)
{
    Element text;
    Element body = MakeButton(parent, label, buttonWidth, text, icon);
    extraButtons.push_back(body);
    return body;
}

Element ControlRenderer::AddField(Element parent, float fieldWidth, const std::string& hint)
{
    Field field = MakeField(parent, fieldWidth);
    field.input.SetPlaceholder(hint);
    extraFields.push_back(field);
    return field.input;
}

void ControlRenderer::StyleButton(Element body)
{
    bool pressed = body.IsPressed(Pincel::MouseButton::Left);
    bool hovered = body.IsHovered();
    body.SetBackground(hovered || pressed ? BUTTON_HOVER : BUTTON_FILL);
    body.SetBorder(static_cast<uint16_t>(Units(BUTTON_BORDER_SIZE)), BUTTON_BORDER);
    body.Set("shadow", pressed ? "0 0 0 #000000" : BUTTON_SHADOW); // Pressed, the shade sinks into the button.
}

void ControlRenderer::StyleField(Field field)
{
    if (field.body.WasClicked(Pincel::MouseButton::Left) && !field.input.IsFocused()) field.input.Focus();
    bool focused = field.input.IsFocused();
    field.body.SetBackground(focused || field.body.IsHovered() ? PANEL_LIGHT : PANEL_MID);
    field.body.SetBorder(static_cast<uint16_t>(Units(FRAME_BORDER_SIZE)), focused ? ORANGE : PANEL_LIGHT);
}

// A run of labeled controls as columns of labels beside columns of controls, so
// each column's labels take the width of its longest and the controls line up.
void ControlRenderer::BuildRun(Element column, const std::vector<GUIComponent*>& components, size_t first, size_t last,
    int columnCount, bool stretch)
{
    int columns = std::clamp(columnCount, 1, static_cast<int>(last - first));
    uint16_t gap = static_cast<uint16_t>(Units(ITEM_GAP));

    Element grid = column.AddStack(Orientation::Horizontal);
    grid.SetGap(static_cast<uint16_t>(Units(COLUMN_GAP)));
    if (stretch) grid.Set("width", "fill");

    std::vector<Element> labelColumns;
    std::vector<Element> controlColumns;
    for (int c = 0; c < columns; c++)
    {
        Element group = grid.AddStack(Orientation::Horizontal);
        group.SetGap(static_cast<uint16_t>(Units(LABEL_GAP)));
        Element labelColumn = group.AddStack(Orientation::Vertical).SetGap(gap);
        if (stretch)
        {
            group.Set("width", "fill");
            labelColumn.Set("width", "fill");
        }
        labelColumns.push_back(labelColumn);
        controlColumns.push_back(group.AddStack(Orientation::Vertical).SetGap(gap));
    }

    for (size_t k = first; k < last; k++)
    {
        int c = static_cast<int>((k - first) % static_cast<size_t>(columns));
        BuildLabeled(labelColumns[c], controlColumns[c], components[k], c);
    }
}

void ControlRenderer::BuildSingle(Element column, GUIComponent* component)
{
    Control control;
    control.component = component;

    switch (component->GetType())
    {
        case GUIComponentType::BUTTON:
        {
            std::string icon = static_cast<Button*>(component)->GetIcon();
            control.row = control.body = MakeButton(column, component->GetLabel(), BUTTON_WIDTH, control.text, icon);
            break;
        }
        case GUIComponentType::INPUT:
        {
            if (component->GetTextBuffer() == nullptr) return;
            control.row = column.AddStack(Orientation::Vertical);
            control.row.SetSize(static_cast<uint16_t>(Units(BUTTON_WIDTH)), 0).SetGap(static_cast<uint16_t>(Units(2.0f)));
            control.text = control.row.AddText(component->GetLabel());
            control.text.SetForeground(TEXT_DIM);

            Field field = MakeField(control.row, BUTTON_WIDTH);
            control.body = field.body;
            control.input = field.input;
            break;
        }
        case GUIComponentType::TEXT:
        default:
        {
            control.row = control.text = column.AddText(component->GetLabel());
            break;
        }
    }
    controls.push_back(control);
}

void ControlRenderer::BuildLabeled(Element labels, Element controlsColumn, GUIComponent* component, int columnIndex)
{
    Control control;
    control.component = component;
    control.column = columnIndex;

    uint16_t height = static_cast<uint16_t>(Units(CONTROL_HEIGHT));
    uint16_t border = static_cast<uint16_t>(Units(FRAME_BORDER_SIZE));
    uint16_t padding = static_cast<uint16_t>(Units(FIELD_PADDING));

    control.labelCell = labels.AddStack(Orientation::Horizontal);
    control.labelCell.SetSize(0, height).SetAlign(Align::Start, Align::Center);
    control.labelCell.AddText(component->GetLabel());

    control.row = control.body = controlsColumn.AddStack(Orientation::Vertical);
    control.body.SetSize(static_cast<uint16_t>(Units(CONTROL_WIDTH)), height)
        .SetBackground(PANEL_MID)
        .SetBorder(border, PANEL_LIGHT)
        .SetCornerRadius(static_cast<uint16_t>(Units(FRAME_RADIUS)))
        .SetTransition(FADE_SECONDS);

    switch (component->GetType())
    {
        case GUIComponentType::SLIDER:
        {
            control.grab = control.body.AddStack(Orientation::Vertical);
            control.grab.SetPosition(Position::Absolute)
                .SetInsets(MakeInsets(0, 0, OMIT, 0))
                .SetSize(static_cast<uint16_t>(std::max(1, Units(GRAB_WIDTH))), 0)
                .SetBackground(ORANGE)
                .SetPointerEvents(PointerEvents::None);
            control.text = control.body.AddText("");
            control.text.SetPosition(Position::Absolute)
                .SetInsets(MakeInsets(OMIT, OMIT, OMIT, OMIT, true, true))
                .SetPointerEvents(PointerEvents::None);
            break;
        }
        case GUIComponentType::NUMBER:
        {
            control.body.SetAlign(Align::Start, Align::Center).SetPadding(0, padding, 0, padding);
            control.input = control.body.AddInput(Pincel::InputKind::Number);
            control.input.SetSize(static_cast<uint16_t>(Units(CONTROL_WIDTH) - 2 * (border + padding)), 0);
            break;
        }
        case GUIComponentType::OPTION:
        default:
        {
            control.text = control.body.AddText("");
            control.text.SetPosition(Position::Absolute)
                .SetInsets(MakeInsets(padding, OMIT, OMIT, OMIT, false, true))
                .SetPointerEvents(PointerEvents::None);
            Element arrow = control.body.AddText("v");
            arrow.SetPosition(Position::Absolute)
                .SetInsets(MakeInsets(OMIT, OMIT, padding, OMIT, false, true))
                .SetForeground(TEXT_DIM)
                .SetPointerEvents(PointerEvents::None);
            break;
        }
    }
    controls.push_back(control);
}

// ---- Per frame ----

void ControlRenderer::FeedInput()
{
    input.Feed(*canvas, scale);
}

// What the components say now: labels, visibility and values. Safe to call
// every frame, since setting what is already there costs nothing.
void ControlRenderer::Refresh(Screen& screen)
{
    if (title.IsValid()) title.SetText(screen.title);

    for (Control& control : controls)
    {
        GUIComponent* component = control.component;
        bool visible = component->IsVisible();
        control.row.SetVisible(visible);
        if (control.labelCell.IsValid()) control.labelCell.SetVisible(visible);

        switch (component->GetType())
        {
            case GUIComponentType::TEXT:
            case GUIComponentType::BUTTON:
                control.text.SetText(component->GetLabel());
                break;
            case GUIComponentType::INPUT:
                control.text.SetText(component->GetLabel());
                if (!control.input.IsFocused()) control.input.SetText(component->GetTextBuffer());
                break;
            case GUIComponentType::NUMBER:
                if (!control.input.IsFocused())
                {
                    control.input.SetText(std::to_string(static_cast<NumberInput*>(component)->GetValue()));
                }
                break;
            case GUIComponentType::OPTION:
                control.text.SetText(static_cast<OptionButton*>(component)->GetValueText());
                break;
            default:
                break;
        }
    }
}

void ControlRenderer::Update(Screen& screen, float guiScale, const Engine::RenderExtent& extent)
{
    if (!ready || extent.width == 0 || extent.height == 0) return;

    width = extent.width;
    height = extent.height;
    canvas->SetSize(width, height);

    float newScale = std::max(1.0f, guiScale);
    if (builtScreen != &screen || newScale != scale || builtComponents != screen.components)
    {
        scale = newScale;
        Build(screen);
    }
    wrapper.SetSize(static_cast<std::uint16_t>(width), static_cast<std::uint16_t>(height));

    Refresh(screen);
    FeedInput();

    // Where the UI's time goes, logged once a second while the debug menu is open: Pincel's layout and draw-data
    // generation, then the GPU resource upload.
    using Clock = std::chrono::steady_clock;
    auto drawStart = Clock::now();
    Pincel::DrawData drawData = canvas->BuildDrawData();
    auto drawEnd = Clock::now();
    React(screen);
    ApplyCursor();
    if (rasterizer == nullptr) return;
    uint64_t versionBefore = rasterizer->UploadedVersion();
    rasterizer->Upload(drawData);
    auto uploadEnd = Clock::now();

    if (state != nullptr && state->debugHudVisible)
    {
        static float drawMs = 0.0f, uploadMs = 0.0f;
        static uint32_t frames = 0, uploads = 0;
        static Clock::time_point windowStart = Clock::now();
        drawMs += std::chrono::duration<float, std::milli>(drawEnd - drawStart).count();
        if (rasterizer->UploadedVersion() != versionBefore)
        {
            uploads++;
            uploadMs += std::chrono::duration<float, std::milli>(uploadEnd - drawEnd).count();
        }
        frames++;
        if (uploadEnd - windowStart >= std::chrono::seconds(1))
        {
            Log::Info("[UI] " + std::to_string(frames) + " frames, " + std::to_string(uploads) + " uploads; Pincel draw "
                + std::to_string(drawMs / static_cast<float>(frames)) + " ms/frame, upload "
                + std::to_string(uploads > 0 ? uploadMs / static_cast<float>(uploads) : 0.0f) + " ms each ("
                + std::to_string(drawData.width) + "x" + std::to_string(drawData.height) + ")");
            drawMs = uploadMs = 0.0f;
            frames = uploads = 0;
            windowStart = uploadEnd;
        }
    }
}

void ControlRenderer::ApplyCursor()
{
    if (state == nullptr || state->window == nullptr) return;

    // Always the custom arrow, unless Pincel wants something other than its default or the hand (both ignored).
    int shape = 0;
    switch (canvas->GetCursor())
    {
        case Pincel::Cursor::Text: shape = GLFW_IBEAM_CURSOR; break;
        case Pincel::Cursor::Crosshair: shape = GLFW_CROSSHAIR_CURSOR; break;
        case Pincel::Cursor::ResizeHorizontal: shape = GLFW_RESIZE_EW_CURSOR; break;
        case Pincel::Cursor::ResizeVertical: shape = GLFW_RESIZE_NS_CURSOR; break;
        case Pincel::Cursor::ResizeNwse: shape = GLFW_RESIZE_NWSE_CURSOR; break;
        case Pincel::Cursor::ResizeNesw: shape = GLFW_RESIZE_NESW_CURSOR; break;
        case Pincel::Cursor::Move: shape = GLFW_RESIZE_ALL_CURSOR; break;
        case Pincel::Cursor::NotAllowed: shape = GLFW_NOT_ALLOWED_CURSOR; break;
        default: break;
    }
    if (shape == appliedCursorShape) return;
    appliedCursorShape = shape;
    Platform::OS::SetStandardCursor(state->window, shape);
}

void ControlRenderer::Record(Engine::FrameContext& frame)
{
    if (ready && rasterizer != nullptr) rasterizer->Record(frame);
}

// ---- Reacting to the mouse ----

void ControlRenderer::React(Screen& screen)
{
    // A popup, if open, is all the mouse can reach.
    ReactPopup();

    // A click can open another screen, which is built on the next Update; this one's controls stay valid until then.
    for (size_t i = 0; i < controls.size(); i++)
    {
        if (openDropdown >= 0) break;
        Control& control = controls[i];
        if (!control.component->IsVisible()) continue;

        switch (control.component->GetType())
        {
            case GUIComponentType::BUTTON: ReactButton(control); break;
            case GUIComponentType::INPUT: ReactInput(control); break;
            case GUIComponentType::NUMBER: ReactNumber(control); break;
            case GUIComponentType::SLIDER: ReactSlider(control); break;
            case GUIComponentType::OPTION: ReactDropdown(control, i); break;
            default: break;
        }
    }
    UpdateTooltip(screen);

    for (Element& button : extraButtons) StyleButton(button);
    for (const Field& field : extraFields) StyleField(field);
    if (screen.update) screen.update(*this);
    accountPanel.Update(*this, state->accountManager, state->skinFetcher, state->connectionPhase.load() != ConnectionPhase::Playing);
}

void ControlRenderer::ReactButton(Control& control)
{
    StyleButton(control.body);

    if (control.body.WasClicked(Pincel::MouseButton::Left))
    {
        PlayClick();
        control.component->Click();
    }
}

void ControlRenderer::ReactInput(Control& control)
{
    // What was typed goes back into the component's buffer.
    if (control.input.InputChanged())
    {
        std::string text = control.input.GetText();
        char* buffer = control.component->GetTextBuffer();
        size_t capacity = control.component->GetTextBufferCapacity();
        if (buffer != nullptr && capacity > 0)
        {
            size_t length = std::min(text.size(), capacity - 1);
            std::copy_n(text.begin(), length, buffer);
            buffer[length] = '\0';
        }
    }

    StyleField({ control.body, control.input });
}

void ControlRenderer::ReactNumber(Control& control)
{
    auto* number = static_cast<NumberInput*>(control.component);
    if (control.body.WasClicked(Pincel::MouseButton::Left) && !control.input.IsFocused()) control.input.Focus();

    // Committed when editing finishes (Enter or leaving the field), not on every keystroke.
    bool focused = control.input.IsFocused();
    bool submitted = control.input.InputSubmitted();
    if (submitted || (control.wasFocused && !focused))
    {
        try
        {
            number->SetValue(std::clamp(std::stoi(control.input.GetText()), number->GetMin(), number->GetMax()));
        }
        catch (const std::exception&)
        {
            // Nothing usable typed ("" or "-"): keep the value, which the field shows again.
        }
        if (submitted)
        {
            control.input.Blur();
            focused = false;
        }
    }
    control.wasFocused = focused;

    control.body.SetBackground(focused || control.body.IsHovered() ? PANEL_LIGHT : PANEL_MID);
    control.body.SetBorder(static_cast<uint16_t>(Units(FRAME_BORDER_SIZE)), focused ? ORANGE : PANEL_LIGHT);
}

void ControlRenderer::ReactSlider(Control& control)
{
    auto* slider = static_cast<Slider*>(control.component);
    Element::Rect rect = control.body.GetRect();
    int border = Units(FRAME_BORDER_SIZE);
    int grabWidth = std::max(1, Units(GRAB_WIDTH));
    int track = rect.w - 2 * border - grabWidth;
    int32_t span = slider->GetMax() - slider->GetMin();

    // Dragging only previews the value; letting go commits it, so a setting that rebuilds the swapchain doesn't do so every frame.
    bool pressed = control.body.IsPressed(Pincel::MouseButton::Left);
    if (pressed && track > 0 && !std::isnan(input.Mouse().x))
    {
        // The mouse is in pixels; the rect is in UI units while a layout is drawn.
        float mouseX = layoutLoaded ? input.Mouse().x / scale : input.Mouse().x;
        float t = (mouseX - static_cast<float>(rect.x + border + grabWidth / 2)) / static_cast<float>(track);
        slider->editing = true;
        slider->editValue = slider->GetMin() + static_cast<int32_t>(std::lround(std::clamp(t, 0.0f, 1.0f) * static_cast<float>(span)));
    }
    else if (slider->editing)
    {
        slider->editing = false;
        PlayClick();
        slider->SetValue(slider->editValue);
    }
    if (!slider->editing) slider->editValue = slider->GetValue();

    float fraction = span > 0 ? static_cast<float>(slider->editValue - slider->GetMin()) / static_cast<float>(span) : 0.0f;
    control.grab.SetInsets(MakeInsets(
        static_cast<int>(std::lround(fraction * static_cast<float>(std::max(0, track)))), 0, OMIT, 0));
    control.text.SetText(slider->editValue == slider->GetMax() && !slider->GetMaxLabel().empty()
        ? slider->GetMaxLabel() : std::to_string(slider->editValue) + slider->GetSuffix());

    control.body.SetBackground(control.body.IsHovered() || pressed ? PANEL_LIGHT : PANEL_MID);
}

void ControlRenderer::ReactDropdown(Control& control, size_t index)
{
    control.body.SetBackground(control.body.IsHovered() ? PANEL_LIGHT : PANEL_MID);
    if (control.body.WasClicked(Pincel::MouseButton::Left)) OpenDropdown(index);
}

// ---- Dropdown list ----

void ControlRenderer::OpenDropdown(size_t controlIndex)
{
    auto* option = static_cast<OptionButton*>(controls[controlIndex].component);
    const std::vector<std::string>& options = option->GetOptions();
    if (options.empty()) return;

    Element::Rect anchor = controls[controlIndex].body.GetRect();
    int rowHeight = Units(OPTION_HEIGHT);
    int padding = Units(FRAME_BORDER_SIZE);
    int shown = static_cast<int>(std::min(options.size(), OPTIONS_SHOWN));
    int listHeight = shown * rowHeight + 2 * padding;

    // Below the control, or above it when there is no room.
    int top = anchor.y + anchor.h + Units(2.0f);
    if (top + listHeight > Height()) top = std::max(0, anchor.y - Units(2.0f) - listHeight);

    Element root = canvas->Root();

    // A click anywhere else closes it, and doesn't reach what is behind.
    popupBackdrop = root.AddStack(Orientation::Vertical);
    popupBackdrop.SetPosition(Position::Fixed).SetInsets(MakeInsets(0, 0, 0, 0));

    popupList = root.AddStack(Orientation::Vertical);
    popupList.SetPosition(Position::Fixed)
        .SetInsets(MakeInsets(anchor.x, top, OMIT, OMIT))
        .SetSize(static_cast<uint16_t>(anchor.w), static_cast<uint16_t>(listHeight))
        .SetPadding(static_cast<uint16_t>(padding))
        .SetBackground(PANEL_DARK)
        .SetBorder(static_cast<uint16_t>(Units(FRAME_BORDER_SIZE)), PANEL_LIGHT)
        .SetCornerRadius(static_cast<uint16_t>(Units(FRAME_RADIUS)))
        .SetOverflow(Pincel::Overflow::Scroll);

    size_t current = option->GetIndex();
    int rowWidth = anchor.w - 4 * padding;
    popupRows.clear();
    for (size_t i = 0; i < options.size(); i++)
    {
        Element row = popupList.AddStack(Orientation::Horizontal);
        row.SetSize(static_cast<uint16_t>(rowWidth), static_cast<uint16_t>(rowHeight))
            .SetAlign(Align::Start, Align::Center)
            .SetPadding(0, static_cast<uint16_t>(Units(FIELD_PADDING)), 0, static_cast<uint16_t>(Units(FIELD_PADDING)))
            .SetCornerRadius(static_cast<uint16_t>(Units(BUTTON_RADIUS)));
        row.AddText(options[i]).SetForeground(i == current ? ORANGE : LABEL_TEXT);
        popupRows.push_back(row);
    }
    openDropdown = static_cast<int>(controlIndex);
}

void ControlRenderer::CloseDropdown()
{
    popupBackdrop.Remove();
    popupList.Remove();
    popupRows.clear();
    openDropdown = -1;
}

void ControlRenderer::ReactPopup()
{
    if (openDropdown < 0) return;
    auto* option = static_cast<OptionButton*>(controls[static_cast<size_t>(openDropdown)].component);

    for (size_t i = 0; i < popupRows.size(); i++)
    {
        popupRows[i].SetBackground(popupRows[i].IsHovered() ? PANEL_LIGHT : Color{ 0, 0, 0, 0.0f });
        if (popupRows[i].WasClicked(Pincel::MouseButton::Left))
        {
            option->Select(i);
            CloseDropdown();
            return;
        }
    }
    if (popupBackdrop.WasClicked(Pincel::MouseButton::Left)) CloseDropdown();
}

// ---- Tooltip ----

// Beside the hovered control rather than under the cursor, so it never covers its neighbors.
void ControlRenderer::UpdateTooltip(const Screen& screen)
{
    const Control* hovered = nullptr;
    if (openDropdown < 0)
    {
        for (const Control& control : controls)
        {
            if (control.component->GetTooltip().empty() || !control.component->IsVisible()) continue;
            if (control.body.IsHovered() || (control.labelCell.IsValid() && control.labelCell.IsHovered()))
            {
                hovered = &control;
                break;
            }
        }
    }
    if (!screen.floatingTooltips)
    {
        if (screen.hover) screen.hover(hovered != nullptr ? hovered->component : nullptr);
        tooltip.SetVisible(false);
        return;
    }
    if (hovered == nullptr)
    {
        tooltip.SetVisible(false);
        return;
    }

    tooltipText.SetText(hovered->component->GetTooltip());

    // The control and its label together.
    Element::Rect item = hovered->body.GetRect();
    if (hovered->labelCell.IsValid())
    {
        Element::Rect label = hovered->labelCell.GetRect();
        int right = item.x + item.w;
        item.x = std::min(item.x, label.x);
        item.w = right - item.x;
    }

    int tooltipWidth = Units(TOOLTIP_WIDTH);
    int tooltipHeight = tooltip.GetRect().h;
    int gap = Units(TOOLTIP_GAP);
    int roomLeft = item.x - gap;
    int roomRight = Width() - (item.x + item.w) - gap;

    // The outer side of a multi-column grid is preferred, unless it doesn't fit there.
    bool onLeft = screen.columns > 1 && hovered->labelCell.IsValid() && hovered->column == 0;
    if (onLeft && roomLeft < tooltipWidth && roomRight > roomLeft) onLeft = false;
    else if (!onLeft && roomRight < tooltipWidth && roomLeft > roomRight) onLeft = true;

    int x = onLeft ? item.x - gap - tooltipWidth : item.x + item.w + gap;
    int y = item.y + (item.h - tooltipHeight) / 2;
    x = std::clamp(x, 0, std::max(0, Width() - tooltipWidth));
    y = std::clamp(y, 0, std::max(0, Height() - tooltipHeight));

    tooltip.SetInsets(MakeInsets(x, y, OMIT, OMIT));
    tooltip.SetVisible(true);
}

} // namespace Volcano::GUI
