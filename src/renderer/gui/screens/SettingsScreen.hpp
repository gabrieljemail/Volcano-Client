#pragma once
#ifndef VOLCANO_GUI_SCREENS_SETTINGS_SCREEN_H
#define VOLCANO_GUI_SCREENS_SETTINGS_SCREEN_H

#include "../models/Screen.hpp"

namespace Volcano {
struct Application;
}

namespace Volcano::GUI {

// One settings screen (layouts/Settings.xml): a tab bar across the top (Video, Window, Audio, Controls,
// Resource Packs), a heading for each group of settings in the tab, and a right sidebar that explains the
// setting under the mouse. Every control writes straight to settings.json through Config::Set, and the
// systems that own each setting pick the change up live. Back returns to whichever screen opened it, hence
// OpenSettingsScreen.
Screen* CreateSettingsScreen(Application* state);
void OpenSettingsScreen(Screen* settingsScreen, Screen* returnTo);

} // namespace Volcano::GUI

#endif
