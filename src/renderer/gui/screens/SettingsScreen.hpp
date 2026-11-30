#pragma once
#ifndef VOLCANO_GUI_SCREENS_SETTINGS_SCREEN_H
#define VOLCANO_GUI_SCREENS_SETTINGS_SCREEN_H

#include "../models/Screen.hpp"

namespace Volcano {
struct Application;
}

namespace Volcano::GUI {

// One screen laid out by layouts/Settings.xml: a column per section (Video,
// Window, Audio, Controls, Resource Packs) with headed sub-sections, the
// controls added into the layout's containers by id. Key Binds and Resource
// Packs stay screens of their own, opened from buttons here.
// Every control writes straight to settings.json through Config::Set, and
// the systems that own each setting pick the change up live. Back returns
// to whichever screen opened it, hence OpenSettingsScreen.
Screen* CreateSettingsScreen(Application* state);
void OpenSettingsScreen(Screen* settingsScreen, Screen* returnTo);

} // namespace Volcano::GUI

#endif
