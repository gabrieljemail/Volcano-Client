#pragma once
#ifndef VOLCANO_GUI_SCREENS_KEY_BINDS_SCREEN_H
#define VOLCANO_GUI_SCREENS_KEY_BINDS_SCREEN_H

#include <functional>
#include <memory>
#include "SettingsPane.hpp"
#include "../models/Screen.hpp"

namespace Volcano {
struct Application;
}

namespace Volcano::GUI {

// Lists every KeyBindings entry by category, for the Controls tab of the settings screen. Click a key, then
// press the new key or mouse button (Esc cancels, Backspace/Delete unbinds); a key shared with another control
// is outlined in red and the sidebar says who else uses it. Changes apply at once and are saved to
// settings.json (Controls.Keys.*).
std::shared_ptr<SettingsPane> CreateKeyBindsPane(Application* state);

// The same list as a screen of its own (layouts/KeyBinds.xml), for the first-run setup. `onDone` runs for Done.
Screen* CreateKeyBindsScreen(Application* state, std::function<void()> onDone);

} // namespace Volcano::GUI

#endif
