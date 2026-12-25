#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <GLFW/glfw3.h>
#include <nlohmann/json.hpp>
#include "SettingsScreen.hpp"
#include "../GUIScale.hpp"
#include "HudEditorScreen.hpp"
#include "KeyBindsScreen.hpp"
#include "ResourcePacksScreen.hpp"
#include "../ControlRenderer.hpp"
#include "../GUIController.hpp"
#include "../HudRenderer.hpp"
#include "../hud/CrosshairShape.hpp"
#include "../hud/PvpStyle.hpp"
#include "../models/Button.hpp"
#include "../models/GUIComponent.hpp"
#include "../models/NumberInput.hpp"
#include "../models/OptionButton.hpp"
#include "../models/Slider.hpp"
#include "../../../ApplicationDeps.hpp"
#include "../../../Logger.hpp"
#include "../../../audio/SoundCategory.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif

namespace Volcano::GUI {

namespace
{
constexpr const char* SETTINGS_TEXT_FILE = "resources/volcano/settings.json";
constexpr int BODY_GAP = 16; // Between the tab content and the sidebar: the `body` row's gap in Settings.xml.
constexpr const char* INFO_PLACEHOLDER = "Hover over a setting to read about it.";

Screen* returnScreen = nullptr;

// What a setting is called and says about itself, from resources/volcano/settings.json: an object keyed by the
// setting's config key (or, for a control that writes several, a name of its own) with "label" and "tooltip".
struct SettingText
{
    std::string label;
    std::string tooltip;
};

const SettingText& TextFor(const std::string& id)
{
    static std::map<std::string, SettingText> texts = []
    {
        std::map<std::string, SettingText> loaded;
        std::ifstream file(SETTINGS_TEXT_FILE);
        nlohmann::json json = file ? nlohmann::json::parse(file, nullptr, false) : nlohmann::json();
        if (!json.is_object())
        {
            Log::Error(std::string("Settings: could not read ") + SETTINGS_TEXT_FILE);
            return loaded;
        }
        for (auto& [key, value] : json.items())
        {
            if (!value.is_object()) continue;
            loaded[key] = { value.value("label", key), value.value("tooltip", std::string()) };
        }
        return loaded;
    }();

    auto found = texts.find(id);
    if (found == texts.end())
    {
        Log::Warn(std::string("Settings: ") + SETTINGS_TEXT_FILE + " has no entry for " + id);
        found = texts.emplace(id, SettingText{ id, "" }).first;
    }
    return found->second;
}

// Names a component and gives it its tooltip, both from the text file.
template<typename T>
T* WithText(T* component, const std::string& id)
{
    component->SetLabel(TextFor(id).label);
    component->SetTooltip(TextFor(id).tooltip);
    return component;
}

// Adds a component to the container of layouts/Settings.xml with this id. It also goes in the screen's own
// component list, which is what is drawn (as one plain column) if the layout can't be loaded.
void AddTo(Screen* screen, const std::string& slotId, GUIComponent* component)
{
    screen->components.push_back(component);
    for (Screen::LayoutSlot& slot : screen->slots)
    {
        if (slot.id == slotId)
        {
            slot.components.push_back(component);
            return;
        }
    }
    screen->slots.push_back({ slotId, { component } });
}

Button* MakeNavButton(const std::string& label, std::function<void()> onClick)
{
    auto* button = new Button(label);
    button->AddClickHandler(new std::function<void()>(std::move(onClick)));
    return button;
}

// The setting's config key doubles as its id in settings.json.
Slider* MakeSlider(Config* config, const std::string& key,
                   int32_t min, int32_t max, uint32_t fallback, const std::string& suffix = "",
                   std::function<void(int32_t)> onChange = nullptr)
{
    return WithText(new Slider("", min, max,
        [config, key, fallback] { return static_cast<int32_t>(std::get<uint32_t>(config->Get(key, fallback))); },
        [config, key, onChange](int32_t value)
        {
            config->Set(key, static_cast<uint32_t>(value));
            if (onChange) onChange(value);
        },
        suffix), key);
}

OptionButton* MakeToggle(Config* config, const std::string& key, bool fallback)
{
    return WithText(new OptionButton("", { "Off", "On" },
        [config, key, fallback] { return std::get<bool>(config->Get(key, fallback)) ? size_t{1} : size_t{0}; },
        [config, key](size_t index) { config->Set(key, index == 1); }), key);
}

// A choice among named options stored as its index.
OptionButton* MakeChoice(Config* config, const std::string& key, std::vector<std::string> options, uint32_t fallback)
{
    size_t last = options.size() - 1;
    return WithText(new OptionButton("", std::move(options),
        [config, key, fallback, last] { return static_cast<size_t>(std::min<uint32_t>(std::get<uint32_t>(config->Get(key, fallback)), static_cast<uint32_t>(last))); },
        [config, key](size_t index) { config->Set(key, static_cast<uint32_t>(index)); }), key);
}

NumberInput* MakeNumber(Config* config, const std::string& key,
                        int32_t min, int32_t max, uint32_t fallback)
{
    return WithText(new NumberInput("", min, max,
        [config, key, fallback] { return static_cast<int32_t>(std::get<uint32_t>(config->Get(key, fallback))); },
        [config, key](int32_t value) { config->Set(key, static_cast<uint32_t>(value)); }), key);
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

    auto* option = new OptionButton("", {},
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
    return WithText(option, "Window.FullscreenMode");
}

void AddDisplay(Screen* screen, Config* config)
{
    AddTo(screen, "videoDisplay", WithText(new OptionButton("", GUIScale::Labels(),
        [config] { return GUIScale::Index(config); },
        [config](size_t index) { GUIScale::SetIndex(config, index); }), "Graphics.GUIScale"));
    AddTo(screen, "videoDisplay", MakeSlider(config, "Graphics.FOV", 30, 110, 100));
    AddTo(screen, "videoDisplay", MakeSlider(config, "Graphics.FOVEffects", 0, 20, 10));
    AddTo(screen, "videoDisplay", MakeSlider(config, "Graphics.DistortionEffects", 0, 100, 100, "%"));
    AddTo(screen, "videoDisplay", MakeSlider(config, "Graphics.DarknessPulsing", 0, 100, 100, "%"));
    AddTo(screen, "videoDisplay", MakeToggle(config, "Graphics.Vignette", true));
    AddTo(screen, "videoDisplay", MakeToggle(config, "Graphics.ViewBobbing", true));
    AddTo(screen, "videoDisplay", MakeToggle(config, "Graphics.BodyView", false));
    AddTo(screen, "videoDisplay", MakeSlider(config, "Graphics.DamageTilt", 0, 100, 100, "%"));
    AddTo(screen, "videoDisplay", MakeSlider(config, "Graphics.HandScale", 25, 200, 100, "%"));
    AddTo(screen, "videoDisplay", MakeToggle(config, "Graphics.LeftHanded", false));
    AddTo(screen, "videoDisplay", MakeToggle(config, "Graphics.ExpandesStatusEffects", false));
    AddTo(screen, "videoDisplay", MakeSlider(config, "Graphics.Brightness", 0, 100, 50, "%"));
    AddTo(screen, "videoDisplay", MakeToggle(config, "Graphics.Nametags", true));
}

// What vanilla doesn't have. The zoom does nothing until its key is set in Controls.
void AddVisualTweaks(Screen* screen, Config* config)
{
    AddTo(screen, "videoTweaks", MakeSlider(config, "Graphics.Zoom.Level", 2, 10, 4, "x"));
    AddTo(screen, "videoTweaks", MakeToggle(config, "Graphics.Zoom.Smooth", true));
    AddTo(screen, "videoTweaks", MakeToggle(config, "Graphics.Zoom.LowerSensitivity", true));
    AddTo(screen, "videoTweaks", MakeSlider(config, "Graphics.LowerFire", 0, 80, 0, "%"));
    AddTo(screen, "videoTweaks", MakeToggle(config, "Graphics.ClearWater", false));
    AddTo(screen, "videoTweaks", MakeToggle(config, "Graphics.ClearLava", false));
}

// The outline and fill drawn on the block you are looking at.
void AddBlockSelection(Screen* screen, Config* config)
{
    struct Part
    {
        const char* slot;
        const char* key;
        uint32_t red, green, blue, alpha;
    };
    const Part parts[] = {
        { "videoOutline", "Graphics.BlockSelection.Outline", 0, 0, 0, 48 },
        { "videoFill", "Graphics.BlockSelection.Fill", 255, 255, 255, 16 },
    };
    for (const Part& part : parts)
    {
        std::string key = part.key;
        AddTo(screen, part.slot, MakeSlider(config, key + ".Red", 0, 255, part.red));
        AddTo(screen, part.slot, MakeSlider(config, key + ".Green", 0, 255, part.green));
        AddTo(screen, part.slot, MakeSlider(config, key + ".Blue", 0, 255, part.blue));
        AddTo(screen, part.slot, MakeSlider(config, key + ".Alpha", 0, 100, part.alpha, "%"));
    }
}

void AddQuality(Screen* screen, Config* config)
{
    AddTo(screen, "videoQuality", MakeSlider(config, "Graphics.RenderDistance", 2, 32, 8, " chunks"));
    AddTo(screen, "videoQuality", MakeSlider(config, "Graphics.BiomeBlend", 0, 7, 2, " blocks"));
    AddTo(screen, "videoQuality", MakeChoice(config, "Graphics.Clouds", { "Off", "Fast", "Fancy" }, 2));
    AddTo(screen, "videoQuality", MakeSlider(config, "Graphics.CloudHeight", 64, 512, 192, " blocks"));
    AddTo(screen, "videoQuality", MakeSlider(config, "Graphics.WeatherRadius", 3, 10, 10, " blocks"));
    AddTo(screen, "videoQuality", MakeSlider(config, "Graphics.PlantDistance", 25, 100, 75, "%"));
    AddTo(screen, "videoQuality", MakeChoice(config, "Graphics.Particles", { "All", "Decreased", "Minimal" }, 0));
    AddTo(screen, "videoQuality", MakeToggle(config, "Graphics.SmoothLighting", true));
    AddTo(screen, "videoQuality", MakeSlider(config, "Graphics.Specular", 0, 100, 50, "%"));
    AddTo(screen, "videoQuality", MakeToggle(config, "Graphics.Lighting", true));
    AddTo(screen, "videoQuality", MakeToggle(config, "Graphics.DynamicLights", false));
}

void AddShadows(Screen* screen, Config* config)
{
    AddTo(screen, "videoShadows", MakeToggle(config, "Graphics.Shadows.Enabled", false));
    AddTo(screen, "videoShadows", MakeChoice(config, "Graphics.Shadows.Resolution", { "512", "1024", "2048", "4096" }, 1));
    AddTo(screen, "videoShadows", MakeSlider(config, "Graphics.Shadows.Distance", 16, 512, 128, " blocks"));
    AddTo(screen, "videoShadows", MakeChoice(config, "Graphics.Shadows.RecomputeOn", { "Every Frame", "Client Tick", "Server Tick" }, 0));
}

void AddPerformance(Screen* screen, Application* state)
{
    Config* config = state->config;
    Slider* maxFps = MakeSlider(config, "Graphics.TargetFPS", 30, Application::FPS_UNLIMITED, 60, "",
        [state](int32_t value) { state->targetFPS = static_cast<uint16_t>(value); });
    maxFps->SetMaxLabel("Unlimited");
    AddTo(screen, "videoPerformance", maxFps);
    AddTo(screen, "videoPerformance", MakeToggle(config, "Graphics.VSync", true));
#ifdef _WIN32
    AddTo(screen, "videoPerformance", WithText(new OptionButton("", { "Vulkan", "Direct3D 11" },
        [config]
        {
            std::string name = std::get<std::string>(config->Get("Graphics.PreferredRenderer", std::string("Vulkan")));
            return name == "Vulkan" ? size_t{0} : size_t{1};
        },
        [config](size_t index) { config->Set("Graphics.PreferredRenderer", std::string(index == 0 ? "Vulkan" : "Direct3D 11")); }),
        "Graphics.PreferredRenderer"));
#endif
    AddTo(screen, "videoPerformance", WithText(new OptionButton("", { "Double", "Triple" },
        [config] { return std::get<uint32_t>(config->Get("Graphics.BufferCount", uint32_t{2})) >= 3 ? size_t{1} : size_t{0}; },
        [config](size_t index) { config->Set("Graphics.BufferCount", static_cast<uint32_t>(index + 2)); }), "Graphics.BufferCount"));
    AddTo(screen, "videoPerformance", MakeToggle(config, "Graphics.IndirectDraw", true));
    AddTo(screen, "videoPerformance", WithText(new OptionButton("", { "Auto", "1", "2", "3", "4", "6", "8" },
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
        }), "Graphics.MeshWorkers"));
    AddTo(screen, "videoPerformance", MakeToggle(config, "Debug.EntityTags", false));
    AddTo(screen, "videoPerformance", MakeToggle(config, "Graphics.EntityOcclusionCulling", false));
}

void AddWindow(Screen* screen, Config* config)
{
    AddTo(screen, "windowMode", MakeChoice(config, "Window.Mode", { "Windowed", "Borderless", "Fullscreen" }, 0));
    AddTo(screen, "windowMode", MakeFullscreenModeOption(config));
    AddTo(screen, "windowSize", MakeNumber(config, "Window.Width", 320, 7680, 854));
    AddTo(screen, "windowSize", MakeNumber(config, "Window.Height", 240, 4320, 480));
}

// A 0 to 100% slider for one sound category.
void AddVolume(Screen* screen, Config* config, const std::string& slotId,
    SoundCategory category)
{
    AddTo(screen, slotId, MakeSlider(config,
        SoundCategories::ConfigKey(category), 0, 100,
        SoundCategories::DefaultPercent(category), "%"));
}

void AddAudio(Screen* screen, Config* config)
{
    AddVolume(screen, config, "audioVolume", SoundCategory::Master);
    AddVolume(screen, config, "audioMusic", SoundCategory::Music);
    AddVolume(screen, config, "audioMusic", SoundCategory::Records);
    AddVolume(screen, config, "audioWorld", SoundCategory::Weather);
    AddVolume(screen, config, "audioWorld", SoundCategory::Blocks);
    AddVolume(screen, config, "audioWorld", SoundCategory::Ambient);
    AddVolume(screen, config, "audioCreatures", SoundCategory::Hostile);
    AddVolume(screen, config, "audioCreatures", SoundCategory::Neutral);
    AddVolume(screen, config, "audioCreatures", SoundCategory::Players);
}

// Key Binds and Resource Packs are screens of their own, with lists the layout can't hold; each returns here.
void AddControls(Screen* screen, Application* state)
{
    Config* config = state->config;
    AddTo(screen, "controlsMouse", MakeSlider(config, "Controls.Mouse.Sensitivity", 10, 300, 100, "%"));
    AddTo(screen, "controlsMouse", MakeToggle(config, "Controls.Mouse.RawInput", true));
    AddTo(screen, "controlsMouse", MakeToggle(config, "Controls.ScrollDirection", false));
    AddTo(screen, "controlsMovement", MakeToggle(config, "Controls.ToggleSprint", false));

    Screen* keyBindsScreen = CreateKeyBindsScreen(state, [screen] { GUIController::OpenScreen(screen); });
    AddTo(screen, "controlsKeys", WithText(MakeNavButton("", [keyBindsScreen] { GUIController::OpenScreen(keyBindsScreen); }),
        "Controls.Keys"));
}

void AddChat(Screen* screen, Config* config)
{
    AddTo(screen, "chatAppearance", MakeToggle(config, "Chat.Visible", true));
    AddTo(screen, "chatAppearance", MakeSlider(config, "Chat.TextSize", 50, 200, 100, "%"));
    AddTo(screen, "chatAppearance", MakeSlider(config, "Chat.Width", 240, 800, 480));
    AddTo(screen, "chatAppearance", MakeSlider(config, "Chat.Height", 100, 500, 220));
    AddTo(screen, "chatAppearance", MakeSlider(config, "Chat.Opacity", 0, 100, 90, "%"));
    AddTo(screen, "chatTyping", MakeToggle(config, "Chat.Suggestions", true));
    for (const char* key : { "Chat.Timestamps", "Chat.Compact", "Chat.CopyOnClick", "Chat.Search" })
    {
        AddTo(screen, "chatExtras", MakeToggle(config, key, false));
    }
}

void AddNetwork(Screen* screen, Config* config)
{
    AddTo(screen, "networkConnection", MakeToggle(config, "Network.AutoReconnect", false));
}

// Turns on what helps in a fight and changes nothing else.
void ApplyPvpPreset(Config* config)
{
    for (const char* key : { "Crosshair.Custom", "Hud.Keystrokes", "Hud.FPS", "Controls.ToggleSprint" }) config->Set(key, true);
    if (std::get<uint32_t>(config->Get("Graphics.LowerFire", uint32_t{0})) == 0) config->Set("Graphics.LowerFire", uint32_t{40});

    // Armor and effects are HUD widgets of their own, hidden only by their layout.
    HudRenderer* hud = GUIController::Hud();
    if (hud == nullptr) return;
    WidgetManager& widgets = hud->Widgets();
    for (const char* id : { "volcano:armor", "volcano:status_effects" })
    {
        WidgetLayout layout = widgets.GetLayout(id);
        layout.visible = true;
        widgets.SetLayout(id, layout);
    }
    widgets.SaveLayouts(WidgetManager::LAYOUT_FILE);
}

Button* editHudButton = nullptr; // Says so while there is no HUD to edit.

void AddPvp(Screen* screen, Application* state)
{
    Config* config = state->config;
    AddTo(screen, "pvpActions", WithText(MakeNavButton("", [config] { ApplyPvpPreset(config); }), "Hud.Preset"));
    editHudButton = WithText(MakeNavButton("", [state, screen] { HudEditorScreen::Open(state, screen); }), "Hud.Edit");
    AddTo(screen, "pvpActions", editHudButton);

    for (const char* key : { "Hud.Keystrokes", "Hud.Clicks", "Hud.Reach", "Hud.Combo", "Hud.Speed", "Hud.Ping",
        "Hud.Coordinates", "Hud.Server", "Hud.FPS", "Hud.Clock", "Hud.HeldCount" })
    {
        AddTo(screen, "pvpWidgets", MakeToggle(config, key, false));
    }

    AddTo(screen, "pvpStyle", MakeToggle(config, "Hud.Style.Background", true));
    AddTo(screen, "pvpStyle", MakeSlider(config, "Hud.Style.Opacity", 0, 100, PvpStyle::DEFAULT_OPACITY, "%"));
    AddTo(screen, "pvpStyle", MakeChoice(config, "Hud.Style.TextColor", PvpColor::Names(), 0));
    AddTo(screen, "pvpStyle", MakeToggle(config, "Hud.Style.TextShadow", true));

    AddTo(screen, "pvpCrosshair", MakeToggle(config, "Crosshair.Custom", false));
    AddTo(screen, "pvpCrosshair", MakeChoice(config, "Crosshair.Shape", { "Cross", "T", "X", "Circle", "Square", "Dot" }, 0));
    AddTo(screen, "pvpCrosshair", MakeSlider(config, "Crosshair.Size", CrosshairShape::MIN_SIZE, CrosshairShape::MAX_SIZE, 7));
    AddTo(screen, "pvpCrosshair", MakeSlider(config, "Crosshair.Gap", 0, CrosshairShape::MAX_GAP, 0));
    AddTo(screen, "pvpCrosshair", MakeSlider(config, "Crosshair.Thickness", 1, CrosshairShape::MAX_THICKNESS, 1));
    AddTo(screen, "pvpCrosshair", MakeToggle(config, "Crosshair.Dot", false));
    AddTo(screen, "pvpCrosshair", MakeToggle(config, "Crosshair.Outline", false));
    AddTo(screen, "pvpCrosshair", MakeChoice(config, "Crosshair.Color", PvpColor::Names({ "Inverted" }), 0));
    AddTo(screen, "pvpCrosshair", MakeChoice(config, "Crosshair.EntityColor", PvpColor::Names({ "Same", "Inverted" }), 0));

    // What EntityScene tints a hurt entity with.
    AddTo(screen, "pvpHitColor", MakeSlider(config, "Graphics.EntityHurt.Color.Red", 0, 255, 255));
    AddTo(screen, "pvpHitColor", MakeSlider(config, "Graphics.EntityHurt.Color.Green", 0, 255, 0));
    AddTo(screen, "pvpHitColor", MakeSlider(config, "Graphics.EntityHurt.Color.Blue", 0, 255, 0));
    AddTo(screen, "pvpHitColor", MakeSlider(config, "Graphics.EntityHurt.Color.Alpha", 0, 255, 64));
}

void AddResourcePacks(Screen* screen, Application* state)
{
    Screen* resourcePacksScreen = CreateResourcePacksScreen(state, [screen] { GUIController::OpenScreen(screen); });
    AddTo(screen, "resourcePacks", WithText(MakeNavButton("", [resourcePacksScreen] { GUIController::OpenScreen(resourcePacksScreen); }),
        "Graphics.ResourcePacks"));
}

// A tab of the tab bar: its button, the label inside it, and the section column it shows. Names are the ids' suffixes.
struct Tab
{
    std::string name;
    std::string sectionId;
    std::optional<Pincel::Element> button;
    std::optional<Pincel::Element> label;
    std::optional<Pincel::Element> section;
};

// The picked tab survives leaving and reopening Settings.
size_t selectedTab = 0;

// Shows the picked tab's section only, and marks its button.
void ShowTab(std::vector<Tab>& tabs)
{
    for (size_t i = 0; i < tabs.size(); i++)
    {
        bool picked = i == selectedTab;
        if (tabs[i].section) tabs[i].section->SetVisible(picked);
        if (tabs[i].button)
        {
            tabs[i].button->SetBackground(picked ? Pincel::Color::Hex("#f97636") : Pincel::Color::Hex("#2b2b2b"))
                .SetHoverBackground(picked ? Pincel::Color::Hex("#FB8A4F") : Pincel::Color::Hex("#3a3a3a"))
                .SetPressedBackground(picked ? Pincel::Color::Hex("#DC5F26") : Pincel::Color::Hex("#1e1e1e"));
        }
        if (tabs[i].label) tabs[i].label->SetForeground(picked ? Pincel::Color::Hex("#000000") : Pincel::Color::Hex("#f7f7f7"));
    }
}

// The sidebar: the setting the mouse is over, or the last one it was over.
struct InfoPanel
{
    std::optional<Pincel::Element> title;
    std::optional<Pincel::Element> text;
    GUIComponent* hovered = nullptr;
    GUIComponent* shown = nullptr;
    bool placeholderShown = false;

    void Show()
    {
        if (!title || !text) return;
        if (hovered == nullptr)
        {
            if (placeholderShown) return;
            placeholderShown = true;
            shown = nullptr;
            title->SetText("");
            text->SetText(INFO_PLACEHOLDER);
            return;
        }
        if (hovered == shown) return;
        shown = hovered;
        placeholderShown = false;
        title->SetText(hovered->GetLabel());
        text->SetText(hovered->GetTooltip());
    }
};

void GoBack()
{
    if (returnScreen != nullptr) GUIController::OpenScreen(returnScreen);
}
}

Screen* CreateSettingsScreen(Application* state)
{
    // Not closable: Esc would leave no screen open when reached from the main menu.
    Screen* screen = GUIController::CreateScreen("Settings.xml");
    Config* config = state->config;

    AddDisplay(screen, config);
    AddVisualTweaks(screen, config);
    AddQuality(screen, config);
    AddShadows(screen, config);
    AddBlockSelection(screen, config);
    AddPerformance(screen, state);
    AddWindow(screen, config);
    AddAudio(screen, config);
    AddControls(screen, state);
    AddChat(screen, config);
    AddPvp(screen, state);
    AddResourcePacks(screen, state);
    AddNetwork(screen, config);

    // The info sidebar replaces the floating tooltip.
    auto info = std::make_shared<InfoPanel>();
    screen->floatingTooltips = false;
    screen->hover = [info](GUIComponent* component)
    {
        if (component != nullptr) info->hovered = component;
    };

    // The tab bar and the layout's Back button.
    auto tabs = std::make_shared<std::vector<Tab>>(std::vector<Tab>{
        { "Video", "videoSection", {}, {}, {} },
        { "Window", "windowSection", {}, {}, {} },
        { "Audio", "audioSection", {}, {}, {} },
        { "Controls", "controlsSection", {}, {}, {} },
        { "Chat", "chatSection", {}, {}, {} },
        { "Pvp", "pvpSection", {}, {}, {} },
        { "ResourcePacks", "resourcePacksSection", {}, {}, {} },
        { "Network", "networkSection", {}, {}, {} },
    });
    auto back = std::make_shared<std::optional<Pincel::Element>>();
    screen->build = [tabs, back, info](ControlRenderer& ui)
    {
        *back = ui.Find("back");
        for (Tab& tab : *tabs)
        {
            tab.button = ui.Find("tab" + tab.name);
            tab.label = ui.Find("tab" + tab.name + "Label");
            tab.section = ui.Find(tab.sectionId);
        }
        ShowTab(*tabs);

        info->title = ui.Find("infoTitle");
        info->text = ui.Find("infoText");
        info->shown = nullptr;
        info->placeholderShown = false;
        info->hovered = nullptr;
    };
    screen->update = [tabs, back, info, state](ControlRenderer& ui)
    {
        editHudButton->SetLabel(TextFor(HudEditorScreen::CanOpen(state) ? "Hud.Edit" : "Hud.Edit.NoWorld").label);
        info->Show();

        // The tab content gets the room the sidebar leaves. Pincel can't work that out itself: a `fill` inside a row
        // makes the row as wide as its parent, so the sidebar would be pushed off the screen.
        std::optional<Pincel::Element> body = ui.Find("body");
        std::optional<Pincel::Element> panel = ui.Find("infoPanel");
        std::optional<Pincel::Element> sections = ui.Find("sections");
        if (body && panel && sections)
        {
            uint16_t width = static_cast<uint16_t>(std::max(1, body->GetRect().w - panel->GetRect().w - BODY_GAP));
            sections->SetSize(width, 0);
            for (Tab& tab : *tabs)
            {
                if (tab.section) tab.section->SetSize(width, 0);
            }
        }

        if (*back && (*back)->WasClicked())
        {
            ui.PlayClick();
            GoBack();
            return;
        }
        for (size_t i = 0; i < tabs->size(); i++)
        {
            Tab& tab = (*tabs)[i];
            if (!tab.button || !tab.button->WasClicked() || i == selectedTab) continue;
            ui.PlayClick();
            selectedTab = i;
            ShowTab(*tabs);
            if (std::optional<Pincel::Element> sections = ui.Find("sections")) sections->SetScroll(0, 0);
            return;
        }
    };

    // Used instead of the layout if layouts/Settings.xml can't be loaded.
    screen->components.push_back(MakeNavButton("Back", GoBack));
    return screen;
}

void OpenSettingsScreen(Screen* settingsScreen, Screen* returnTo)
{
    returnScreen = returnTo;
    GUIController::OpenScreen(settingsScreen);
}

} // namespace Volcano::GUI
