#include <functional>
#include <memory>
#include <optional>
#include <vector>
#include "MainMenuScreen.hpp"
#include "SettingsScreen.hpp"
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
    };
    mainMenuScreen->update = [buttons](ControlRenderer& ui)
    {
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
