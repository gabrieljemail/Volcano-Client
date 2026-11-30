#include <functional>
#include <memory>
#include <optional>
#include <vector>
#include "MainMenuScreen.hpp"
#include "SettingsScreen.hpp"
#include "../../../UpdateChecker.hpp"
#include "../../../platform/OS.hpp"
#include "../ControlRenderer.hpp"
#include "../GUIController.hpp"
#include "../models/Button.hpp"
#include "../models/GUIComponent.hpp"

namespace Volcano::GUI {

namespace {

// A button of layouts/MainMenu.xml, found by its id, and what clicking it does.
struct LayoutButton {
    const char* id;
    std::function<void()> action;
    std::optional<Pincel::Element> element;
};

} // namespace

Screen* CreateMainMenuScreen(Application* state, Screen* singleplayerScreen, Screen* multiplayerScreen,
    Screen* settingsScreen)
{
    Screen* mainMenuScreen = GUIController::CreateScreen("MainMenu.xml");
    mainMenuScreen->mainMenu = true;

    std::function<void()> singleplayer = [singleplayerScreen] { GUIController::OpenScreen(singleplayerScreen); };
    std::function<void()> multiplayer = [multiplayerScreen] { GUIController::OpenScreen(multiplayerScreen); };
    std::function<void()> settings =
        [settingsScreen, mainMenuScreen] { OpenSettingsScreen(settingsScreen, mainMenuScreen); };
    std::function<void()> quit = [state] { state->shouldClose = true; };

    // The layout's buttons. (The account button is the account panel's, and finds "accountsMenu" itself.)
    auto buttons = std::make_shared<std::vector<LayoutButton>>(std::vector<LayoutButton>{
        { "singleplayer", singleplayer, std::nullopt },
        { "multiplayer", multiplayer, std::nullopt },
        { "settings", settings, std::nullopt },
        { "quit", quit, std::nullopt },
    });
    mainMenuScreen->build = [buttons](ControlRenderer& ui)
    {
        for (LayoutButton& button : *buttons) button.element = ui.Find(button.id);

        // At startup only, the splash screen's fade to black is followed by the panorama fading in, with the menu a
        // moment behind it. The layout defines the animations; later builds (coming back from Settings) show it plain.
        static bool startup = true;
        if (startup)
        {
            startup = false;
            if (std::optional<Pincel::Element> curtain = ui.Find("curtain"))
            {
                curtain->SetVisible(true);
                curtain->Set("animation", "curtainOut");
            }
            if (std::optional<Pincel::Element> column = ui.Find("menuColumn")) column->Set("animation", "menuIn 0.6s 0.35s");
            if (std::optional<Pincel::Element> row = ui.Find("accountRow")) row->Set("animation", "menuIn 0.6s 0.5s");
        }
    };
    // The update banner: hidden until the background check (UpdateChecker::Start) finds a newer version.
    auto banner = std::make_shared<std::optional<Pincel::Element>>();
    auto bannerShown = std::make_shared<bool>(false);
    mainMenuScreen->update = [buttons, banner, bannerShown](ControlRenderer& ui)
    {
        *banner = ui.Find("updateBanner");
        if (*banner)
        {
            if (!*bannerShown)
            {
                if (std::optional<UpdateInfo> update = UpdateChecker::Available())
                {
                    if (std::optional<Pincel::Element> text = ui.Find("updateText"))
                        text->SetText("Update available: " + update->version);
                    (*banner)->SetVisible(true);
                    *bannerShown = true;
                }
            }
            else if ((*banner)->WasClicked())
            {
                ui.PlayClick();
                if (!std::string(UPDATE_DOWNLOAD_URL).empty()) Platform::OS::OpenUrl(UPDATE_DOWNLOAD_URL);
                return;
            }
        }

        for (LayoutButton& button : *buttons)
        {
            if (!button.element || !button.element->WasClicked()) continue;
            ui.PlayClick();
            button.action();
            return;
        }
    };

    // Used instead of the layout if layouts/MainMenu.xml can't be loaded, so the game can still be started and quit.
    mainMenuScreen->title = "Volcano Client";
    mainMenuScreen->showLogo = true;
    auto addButton = [mainMenuScreen](const char* label, const std::function<void()>& action)
    {
        auto* button = new Button(label);
        button->AddClickHandler(new std::function<void()>(action));
        mainMenuScreen->components.push_back(button);
    };
    addButton("Singleplayer", singleplayer);
    addButton("Multiplayer", multiplayer);
    addButton("Settings", settings);
    addButton("Quit Game", quit);

    return mainMenuScreen;
}

} // namespace Volcano::GUI
