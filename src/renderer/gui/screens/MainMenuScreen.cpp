#include <functional>
#include <memory>
#include "MainMenuScreen.hpp"
#include "../ControlRenderer.hpp"
#include "SettingsScreen.hpp"
#include "../GUIController.hpp"
#include "../models/Button.hpp"
#include "../models/GUIComponent.hpp"

namespace Volcano::GUI {

Screen* CreateMainMenuScreen(Application* state, Screen* singleplayerScreen, Screen* multiplayerScreen,
    Screen* settingsScreen)
{
    Screen* mainMenuScreen = GUIController::CreateScreen("Volcano Client", /* closable */ false);
    mainMenuScreen->showLogo = true; // The logo, with the title text below it.
    mainMenuScreen->mainMenu = true;

    auto* singleplayerButton = new Button("Singleplayer");
    singleplayerButton->AddClickHandler(new std::function<void()>(
        [singleplayerScreen] { GUIController::OpenScreen(singleplayerScreen); }));

    auto* multiplayerButton = new Button("Multiplayer");
    multiplayerButton->AddClickHandler(new std::function<void()>(
        [multiplayerScreen] { GUIController::OpenScreen(multiplayerScreen); }));

    auto* settingsButton = new Button("Settings");
    settingsButton->AddClickHandler(new std::function<void()>(
        [settingsScreen, mainMenuScreen] { OpenSettingsScreen(settingsScreen, mainMenuScreen); }));

    mainMenuScreen->components.push_back(singleplayerButton);
    mainMenuScreen->components.push_back(multiplayerButton);
    mainMenuScreen->components.push_back(settingsButton);

    // Quit is a button in the top right corner, as in the design, with the account button to its left.
    auto quitButton = std::make_shared<Pincel::Element>();
    mainMenuScreen->build = [quitButton](ControlRenderer& ui)
    {
        Pincel::Element corner = ui.Overlay().AddStack(Pincel::Orientation::Vertical);
        int margin = ui.Units(ControlRenderer::MENU_CORNER_MARGIN);
        corner.SetPosition(Pincel::Position::Fixed).SetInsets(Pincel::Insets{ .top = margin, .right = margin });
        *quitButton = ui.AddMenuButton(corner, "Quit", ControlRenderer::MENU_QUIT_WIDTH);
    };
    mainMenuScreen->update = [state, quitButton](ControlRenderer& ui)
    {
        if (!quitButton->IsValid() || !quitButton->WasClicked()) return;
        ui.PlayClick();
        state->shouldClose = true;
    };

    return mainMenuScreen;
}

} // namespace Volcano::GUI
