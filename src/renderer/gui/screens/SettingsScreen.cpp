#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <GLFW/glfw3.h>
#include "SettingsScreen.hpp"
#include "../GUIScale.hpp"
#include "KeyBindsScreen.hpp"
#include "ResourcePacksScreen.hpp"
#include "SettingsPane.hpp"
#include "../ControlRenderer.hpp"
#include "../GUIController.hpp"
#include "../models/Button.hpp"
#include "../models/GUIComponent.hpp"
#include "../models/NumberInput.hpp"
#include "../models/OptionButton.hpp"
#include "../models/Slider.hpp"
#include "../../../Logger.hpp"
#include "../../../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif

namespace Volcano::GUI {

namespace
{
Screen* returnScreen = nullptr;

template<typename T>
T* WithTooltip(T* component, const std::string& text)
{
    component->SetTooltip(text);
    return component;
}

Slider* MakeSlider(Config* config, const std::string& label, const std::string& key,
                   int32_t min, int32_t max, uint32_t fallback, const std::string& suffix = "",
                   std::function<void(int32_t)> onChange = nullptr)
{
    return new Slider(label, min, max,
        [config, key, fallback] { return static_cast<int32_t>(std::get<uint32_t>(config->Get(key, fallback))); },
        [config, key, onChange](int32_t value)
        {
            config->Set(key, static_cast<uint32_t>(value));
            if (onChange) onChange(value);
        },
        suffix);
}

OptionButton* MakeToggle(Config* config, const std::string& label, const std::string& key, bool fallback)
{
    return new OptionButton(label, { "Off", "On" },
        [config, key, fallback] { return std::get<bool>(config->Get(key, fallback)) ? size_t{1} : size_t{0}; },
        [config, key](size_t index) { config->Set(key, index == 1); });
}

NumberInput* MakeNumber(Config* config, const std::string& label, const std::string& key,
                        int32_t min, int32_t max, uint32_t fallback)
{
    return new NumberInput(label, min, max,
        [config, key, fallback] { return static_cast<int32_t>(std::get<uint32_t>(config->Get(key, fallback))); },
        [config, key](int32_t value) { config->Set(key, static_cast<uint32_t>(value)); });
}

// Fullscreen resolution picker: "Desktop" (0x0@0, the monitor's current
// mode), then the primary monitor's own mode list, so it can't produce an
// unsupported mode. A saved mode not in the list shows as Desktop, since
// that's what fullscreen falls back to. Writes all three FullscreenMode keys.
OptionButton* MakeFullscreenModeOption(Config* config)
{
    auto modes = std::make_shared<std::vector<GLFWvidmode>>();
    auto loadModes = [modes]
    {
        if (!modes->empty()) return;
        GLFWmonitor* monitor = glfwGetPrimaryMonitor();
        int count = 0;
        const GLFWvidmode* list = monitor ? glfwGetVideoModes(monitor, &count) : nullptr;
        for (int i = count - 1; i >= 0; i--) modes->push_back(list[i]); // largest first
    };

    auto* option = new OptionButton("Fullscreen", {},
        [config, modes, loadModes]
        {
            loadModes();
            uint32_t width = std::get<uint32_t>(config->Get("Window.FullscreenMode.Width", uint32_t{0}));
            uint32_t height = std::get<uint32_t>(config->Get("Window.FullscreenMode.Height", uint32_t{0}));
            uint32_t refresh = std::get<uint32_t>(config->Get("Window.FullscreenMode.RefreshRate", uint32_t{0}));
            for (size_t i = 0; i < modes->size(); i++)
            {
                const GLFWvidmode& mode = (*modes)[i];
                if (static_cast<uint32_t>(mode.width) == width && static_cast<uint32_t>(mode.height) == height
                    && static_cast<uint32_t>(mode.refreshRate) == refresh)
                {
                    return i + 1;
                }
            }
            return size_t{0};
        },
        [config, modes](size_t index)
        {
            uint32_t width = 0, height = 0, refresh = 0;
            if (index > 0 && index <= modes->size())
            {
                const GLFWvidmode& mode = (*modes)[index - 1];
                width = static_cast<uint32_t>(mode.width);
                height = static_cast<uint32_t>(mode.height);
                refresh = static_cast<uint32_t>(mode.refreshRate);
            }
            config->Set("Window.FullscreenMode.Width", width);
            config->Set("Window.FullscreenMode.Height", height);
            config->Set("Window.FullscreenMode.RefreshRate", refresh);
        });

    option->SetOptionProvider([modes, loadModes]
    {
        loadModes();
        std::vector<std::string> names{ "Desktop" };
        for (const GLFWvidmode& mode : *modes)
        {
            names.push_back(std::to_string(mode.width) + "x" + std::to_string(mode.height)
                + " @ " + std::to_string(mode.refreshRate) + " Hz");
        }
        return names;
    });
    return option;
}

struct Section {
    std::string heading;
    std::vector<GUIComponent*> controls;
    std::shared_ptr<SettingsPane> pane; // Instead of controls, for what plain components can't express.
};

struct Page {
    std::string name;
    std::vector<Section> sections;
};

// Everything the settings screen needs between builds and frames.
struct SettingsState {
    std::vector<Page> pages;
    size_t active = 0;
    std::vector<Pincel::Element> tabButtons; // One per page, found again on every build.
    std::optional<Pincel::Element> back;
    std::optional<Pincel::Element> helpTitle;
    std::optional<Pincel::Element> helpText;
    std::string shownTitle;
    std::string shownText;
};

constexpr const char* DEFAULT_HELP_TITLE = "Help";
constexpr const char* DEFAULT_HELP_TEXT = "Hover a setting to see what it does.";

// Tells every pane of the page that its tab is being left.
void LeavePage(Page& page)
{
    for (Section& section : page.sections)
    {
        if (section.pane) section.pane->Leave();
    }
}

Page CreateVideoPage(Application* state)
{
    Config* config = state->config;
    Page page;
    page.name = "Video";
    {
        Section section;
        section.heading = "Display";
        section.controls.push_back(WithTooltip(new OptionButton("GUI Scale", GUIScale::Labels(),
            [config] { return GUIScale::Index(config); },
            [config](size_t index) { GUIScale::SetIndex(config, index); }),
            "Size of menus and the HUD. Auto matches your display's scale (125% on a display set to 125%)."));
        section.controls.push_back(WithTooltip(MakeSlider(config, "FOV", "Graphics.FOV", 30, 110, 100),
            "Field of view in degrees. Higher shows more around you; lower zooms in."));
        section.controls.push_back(WithTooltip(MakeSlider(config, "FOV Effects", "Graphics.FOVEffects", 0, 20, 5),
            "How many degrees the view widens while sprinting. 0 turns the effect off."));
        section.controls.push_back(WithTooltip(MakeToggle(config, "View Bobbing", "Graphics.ViewBobbing", true),
            "Sways the view and your hand with each step as you walk."));
        section.controls.push_back(WithTooltip(MakeToggle(config, "Body View (Experimental)", "Graphics.BodyView", false),
            "Shows your own animated body and arms in first person, as others see you in third person, instead of the floating hand."));
        section.controls.push_back(WithTooltip(MakeSlider(config, "Damage Tilt", "Graphics.DamageTilt", 0, 100, 100, "%"),
            "How far the view rolls when you take a hit. 0 turns it off."));
        section.controls.push_back(WithTooltip(MakeSlider(config, "Hand Scale", "Graphics.HandScale", 25, 200, 100, "%"),
            "Size of the held item and hand in first person."));
        section.controls.push_back(WithTooltip(MakeToggle(config, "Left Handed", "Graphics.LeftHanded", false),
            "Swaps your main hand and off hand. The held item and hand move to the left side."));
        section.controls.push_back(WithTooltip(MakeToggle(config, "Expanded Status Effects", "Graphics.ExpandesStatusEffects", false),
            "Lists your potion effects down the left side with their names and time left, instead of icons with a time bar in the top right corner."));
        section.controls.push_back(WithTooltip(MakeSlider(config, "Brightness", "Graphics.Brightness", 0, 100, 50, "%"),
            "Brightens dark areas like caves and night without washing out daylight."));
        page.sections.push_back(std::move(section));
    }
    {
        Section section;
        section.heading = "Quality";
        section.controls.push_back(WithTooltip(MakeSlider(config, "Render Distance", "Graphics.RenderDistance", 2, 32, 8, " chunks"),
            "How far away chunks load. Higher costs more memory and FPS. Applies when you next join a world."));
        section.controls.push_back(WithTooltip(new OptionButton("Clouds", { "Off", "Fast", "Fancy" },
            [config] { return static_cast<size_t>(std::min<uint32_t>(std::get<uint32_t>(config->Get("Graphics.Clouds", uint32_t{2})), 2)); },
            [config](size_t index) { config->Set("Graphics.Clouds", static_cast<uint32_t>(index)); }),
            "Fast draws flat clouds, Fancy draws them with thickness."));
        section.controls.push_back(WithTooltip(MakeSlider(config, "Plant Distance", "Graphics.PlantDistance", 25, 100, 75, "%"),
            "How far out grass, flowers and ferns are drawn, as a share of the render distance (rounded up to whole chunks). 100% draws them all the way. Lower is faster."));
        section.controls.push_back(WithTooltip(new OptionButton("Particles", { "All", "Decreased", "Minimal" },
            [config] { return static_cast<size_t>(std::min<uint32_t>(std::get<uint32_t>(config->Get("Graphics.Particles", uint32_t{0})), 2)); },
            [config](size_t index) { config->Set("Graphics.Particles", static_cast<uint32_t>(index)); }),
            "How many particles are drawn. The server is told too, and sends fewer. Decreased keeps about a third, Minimal about a tenth."));
        section.controls.push_back(WithTooltip(MakeToggle(config, "Smooth Lighting", "Graphics.SmoothLighting", true),
            "Blends light across block corners instead of lighting each face flat. Applies to chunks as they re-mesh."));
        section.controls.push_back(WithTooltip(MakeSlider(config, "Specular", "Graphics.Specular", 0, 100, 50, "%"),
            "Sun and moon glints on shiny blocks like glass, ice, metal blocks and obsidian. 0 turns it off."));
        section.controls.push_back(WithTooltip(MakeToggle(config, "Lighting", "Graphics.Lighting", true),
            "Off renders everything fully lit, ignoring light levels."));
        page.sections.push_back(std::move(section));
    }
    {
        Section section;
        section.heading = "Shadows";
        section.controls.push_back(WithTooltip(MakeToggle(config, "Shadows (Experimental)", "Graphics.Shadows.Enabled", false),
            "Casts the sun's shadows from terrain, plants, mobs and players. Experimental: costs GPU time."));
        section.controls.push_back(WithTooltip(new OptionButton("Shadow Resolution", { "512", "1024", "2048", "4096" },
            [config] { return static_cast<size_t>(std::min<uint32_t>(std::get<uint32_t>(config->Get("Graphics.Shadows.Resolution", uint32_t{1})), 3)); },
            [config](size_t index) { config->Set("Graphics.Shadows.Resolution", static_cast<uint32_t>(index)); }),
            "Shadow map size in pixels. Higher is sharper and costs more memory and time."));
        section.controls.push_back(WithTooltip(MakeSlider(config, "Shadow Distance", "Graphics.Shadows.Distance", 16, 512, 128, " blocks"),
            "How far from you shadows are drawn."));
        section.controls.push_back(WithTooltip(new OptionButton("Shadow Updates", { "Every Frame", "Client Tick", "Server Tick" },
            [config] { return static_cast<size_t>(std::min<uint32_t>(std::get<uint32_t>(config->Get("Graphics.Shadows.RecomputeOn", uint32_t{0})), 2)); },
            [config](size_t index) { config->Set("Graphics.Shadows.RecomputeOn", static_cast<uint32_t>(index)); }),
            "How often the shadow map is redrawn. Every Frame is smoothest. Client Tick (20 a second) costs far less GPU time, but moving shadows update in small steps. Server Tick follows the server's tick rate."));
        page.sections.push_back(std::move(section));
    }
    {
        Section section;
        section.heading = "Performance";
        Slider* maxFps = MakeSlider(config, "Max FPS", "Graphics.TargetFPS", 30, Application::FPS_UNLIMITED, 60, "",
            [state](int32_t value) { state->targetFPS = static_cast<uint16_t>(value); });
        maxFps->SetMaxLabel("Unlimited");
        section.controls.push_back(WithTooltip(maxFps,
            "Frame rate limit. All the way right is unlimited: no waiting between frames. With VSync on, your monitor's refresh rate also caps it."));
        section.controls.push_back(WithTooltip(MakeToggle(config, "VSync", "Graphics.VSync", true),
            "Syncs frames to your monitor to prevent tearing. Off gives the lowest input lag."));
        section.controls.push_back(WithTooltip(new OptionButton("Buffering", { "Double", "Triple" },
            [config] { return std::get<uint32_t>(config->Get("Graphics.BufferCount", uint32_t{2})) >= 3 ? size_t{1} : size_t{0}; },
            [config](size_t index) { config->Set("Graphics.BufferCount", static_cast<uint32_t>(index + 2)); }),
            "Triple can smooth out frame pacing at the cost of slightly more input lag."));
        section.controls.push_back(WithTooltip(MakeToggle(config, "Indirect Draw", "Graphics.IndirectDraw", true),
            "Draws the world with far fewer GPU commands, which cuts CPU use. Turn off if you see missing or glitched terrain."));
        section.controls.push_back(WithTooltip(new OptionButton("Mesh Workers", { "Auto", "1", "2", "3", "4", "6", "8" },
            [config]
            {
                static constexpr uint32_t counts[] = { 0, 1, 2, 3, 4, 6, 8 };
                uint32_t value = std::get<uint32_t>(config->Get("Graphics.MeshWorkers", uint32_t{0}));
                for (size_t i = 0; i < std::size(counts); i++) if (counts[i] >= value) return i;
                return std::size(counts) - 1;
            },
            [config](size_t index)
            {
                static constexpr uint32_t counts[] = { 0, 1, 2, 3, 4, 6, 8 };
                config->Set("Graphics.MeshWorkers", counts[std::min(index, std::size(counts) - 1)]);
            }),
            "Threads that build chunk geometry. Auto uses your cores minus two (up to 6). Fewer frees CPU for other programs, more loads terrain faster. Applies the next time you join a world."));
        section.controls.push_back(WithTooltip(MakeToggle(config, "Debug Entity Tags", "Debug.EntityTags", false),
            "Shows a tag with the type and coordinates above every entity. Off shows only player names, like vanilla."));
        section.controls.push_back(WithTooltip(MakeToggle(config, "Entity Occlusion", "Graphics.EntityOcclusionCulling", false),
            "Skips mobs, items and nametags hidden behind terrain, which saves GPU time. Off by default while mobs vanishing is investigated."));
        page.sections.push_back(std::move(section));
    }
    return page;
}

Page CreateWindowPage(Application* state)
{
    Config* config = state->config;
    Page page;
    page.name = "Window";
    {
        Section section;
        section.heading = "Display Mode";
        section.controls.push_back(WithTooltip(new OptionButton("Mode", { "Windowed", "Borderless", "Fullscreen" },
            [config] { return static_cast<size_t>(std::get<uint32_t>(config->Get("Window.Mode", uint32_t{0}))); },
            [config](size_t index) { config->Set("Window.Mode", static_cast<uint32_t>(index)); }),
            "Fullscreen takes exclusive control of the display for the lowest input lag. Borderless switches apps instantly."));
        section.controls.push_back(WithTooltip(MakeFullscreenModeOption(config),
            "Resolution and refresh rate used in Fullscreen mode. Desktop keeps your current display mode."));
        page.sections.push_back(std::move(section));
    }
    {
        Section section;
        section.heading = "Windowed Size";
        section.controls.push_back(WithTooltip(MakeNumber(config, "Windowed Width", "Window.Width", 320, 7680, 854),
            "Window width in Windowed mode. Press Enter to apply."));
        section.controls.push_back(WithTooltip(MakeNumber(config, "Windowed Height", "Window.Height", 240, 4320, 480),
            "Window height in Windowed mode. Press Enter to apply."));
        page.sections.push_back(std::move(section));
    }
    return page;
}

Page CreateAudioPage(Application* state)
{
    Config* config = state->config;
    Page page;
    page.name = "Audio";
    {
        Section section;
        section.heading = "Volume";
        section.controls.push_back(WithTooltip(MakeSlider(config, "Master Volume", "Audio.Volume", 0, 100, 100, "%"),
            "Overall volume of everything the client plays."));
        section.controls.push_back(WithTooltip(MakeSlider(config, "Music", "Audio.Music.Volume", 0, 100, 40, "%"),
            "Volume of the background music, on top of Master Volume. 0 silences it."));
        page.sections.push_back(std::move(section));
    }
    return page;
}

Page CreateControlsPage(Application* state)
{
    Config* config = state->config;
    Page page;
    page.name = "Controls";
    {
        Section section;
        section.heading = "Mouse";
        section.controls.push_back(WithTooltip(MakeSlider(config, "Mouse Sensitivity", "Controls.Mouse.Sensitivity", 10, 300, 100, "%"),
            "How far the camera turns per mouse movement."));
        section.controls.push_back(WithTooltip(MakeToggle(config, "Raw Input", "Controls.Mouse.RawInput", true),
            "Reads the mouse directly, skipping Windows pointer acceleration, in one batch per frame. Takes effect after a restart."));
        page.sections.push_back(std::move(section));
    }
    {
        Section section;
        section.heading = "Movement";
        section.controls.push_back(WithTooltip(MakeToggle(config, "Toggle Sprint", "Controls.ToggleSprint", false),
            "Press sprint once to start sprinting instead of holding it."));
        page.sections.push_back(std::move(section));
    }
    {
        Section section;
        section.heading = "Key Binds";
            section.pane = CreateKeyBindsPane(state);
        page.sections.push_back(std::move(section));
    }
    return page;
}

Page CreateResourcePacksPage(Application* state)
{
    Page page;
    page.name = "Resource Packs";
    Section section;
    section.heading = "Resource Packs";
    section.pane = CreateResourcePacksPane(state);
    page.sections.push_back(std::move(section));
    return page;
}

// Fills the layout's tab bar and content column with the active page, and finds the rest of its elements.
void BuildSettings(SettingsState& settings, ControlRenderer& ui)
{
    settings.tabButtons.clear();
    settings.back = ui.Find("back");
    settings.helpTitle = ui.Find("helpTitle");
    settings.helpText = ui.Find("helpText");
    settings.shownTitle = DEFAULT_HELP_TITLE;
    settings.shownText = DEFAULT_HELP_TEXT;

    std::optional<Pincel::Element> tabs = ui.Find("tabs");
    std::optional<Pincel::Element> content = ui.Find("content");
    if (!tabs || !content)
    {
        Log::Error("Settings: layouts/Settings.xml is missing its tabs or content element");
        return;
    }

    for (size_t i = 0; i < settings.pages.size(); i++)
    {
        Pincel::Element button = AddSettingsButton(*tabs, settings.pages[i].name);
        if (i == settings.active)
        {
            ApplyAttributes(button, { { "background", "#f97636" }, { "borderColor", "#f97636" },
                { "background:hover", "#FB8A4F" }, { "background:pressed", "#DC5F26" } });
            if (std::optional<Pincel::Element> text = button.Child(0)) ApplyAttributes(*text, { { "foreground", "#000000" } });
        }
        settings.tabButtons.push_back(button);
    }

    for (Section& section : settings.pages[settings.active].sections)
    {
        // A heading for each group of settings.
        Pincel::Element heading = content->AddText(section.heading);
        ApplyAttributes(heading, { { "foreground", "#f97636" }, { "fontSize", "24" }, { "fontWeight", "semibold" },
            { "margin", "8 0 2 0" } });
        if (section.pane) section.pane->Build(ui, *content);
        else ui.AddControls(*content, section.controls, 1);
    }
}

void SetHelp(SettingsState& settings, const std::string& title, const std::string& text)
{
    if (title == settings.shownTitle && text == settings.shownText) return;
    settings.shownTitle = title;
    settings.shownText = text;
    if (settings.helpTitle) settings.helpTitle->SetText(title);
    if (settings.helpText) settings.helpText->SetText(text);
}

// Reacts to the tabs and Back, and puts what the mouse is over in the sidebar.
void UpdateSettings(SettingsState& settings, ControlRenderer& ui)
{
    for (size_t i = 0; i < settings.tabButtons.size(); i++)
    {
        if (!settings.tabButtons[i].WasClicked()) continue;
        ui.PlayClick();
        if (i != settings.active)
        {
            LeavePage(settings.pages[settings.active]);
            settings.active = i;
            ui.Rebuild();
        }
        return;
    }
    if (settings.back && settings.back->WasClicked())
    {
        ui.PlayClick();
        LeavePage(settings.pages[settings.active]);
        if (returnScreen != nullptr) GUIController::OpenScreen(returnScreen);
        return;
    }

    std::string title;
    std::string text;
    if (const GUIComponent* hovered = ui.HoveredComponent(); hovered != nullptr && !hovered->GetTooltip().empty())
    {
        title = const_cast<GUIComponent*>(hovered)->GetLabel();
        text = hovered->GetTooltip();
    }
    for (Section& section : settings.pages[settings.active].sections)
    {
        if (!section.pane) continue;
        section.pane->Update(ui);
        if (title.empty() && !section.pane->helpText.empty())
        {
            title = section.pane->helpTitle;
            text = section.pane->helpText;
        }
    }
    if (title.empty() && text.empty())
    {
        title = DEFAULT_HELP_TITLE;
        text = DEFAULT_HELP_TEXT;
    }
    SetHelp(settings, title, text);
}
}

Screen* CreateSettingsScreen(Application* state)
{
    // Not closable: Esc would leave no screen open when reached from the main menu.
    Screen* screen = GUIController::CreateScreen("Settings.xml");
    screen->title = "Settings";
    // The sidebar shows what a setting does, so nothing floats beside it.
    screen->floatingTooltips = false;

    auto settings = std::make_shared<SettingsState>();
    settings->pages.push_back(CreateVideoPage(state));
    settings->pages.push_back(CreateWindowPage(state));
    settings->pages.push_back(CreateAudioPage(state));
    settings->pages.push_back(CreateControlsPage(state));
    settings->pages.push_back(CreateResourcePacksPage(state));

    screen->build = [settings](ControlRenderer& ui) { BuildSettings(*settings, ui); };
    screen->update = [settings](ControlRenderer& ui) { UpdateSettings(*settings, ui); };

    // Used instead of the layout if layouts/Settings.xml can't be loaded, so the screen can still be left.
    auto* back = new Button("Back");
    back->AddClickHandler(new std::function<void()>([]
    {
        if (returnScreen != nullptr) GUIController::OpenScreen(returnScreen);
    }));
    screen->components.push_back(back);
    return screen;
}

void OpenSettingsScreen(Screen* settingsScreen, Screen* returnTo)
{
    returnScreen = returnTo;
    GUIController::OpenScreen(settingsScreen);
}

} // namespace Volcano::GUI
