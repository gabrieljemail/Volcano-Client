#pragma once
#ifndef VOLCANO_GUI_SCREENS_RESOURCE_PACKS_SCREEN_H
#define VOLCANO_GUI_SCREENS_RESOURCE_PACKS_SCREEN_H

#include <memory>
#include "SettingsPane.hpp"

namespace Volcano {
struct Application;
}

namespace Volcano::GUI {

// Manages Graphics.ResourcePacks, for the Resource Packs tab of the settings screen: packs found in
// resourcepacks/ on the left, the active ones on the right in priority order (top wins), and the base pack
// pinned at the bottom since nothing renders without it. Changes are written to settings.json at once and the
// packs reload when the tab is left.
std::shared_ptr<SettingsPane> CreateResourcePacksPane(Application* state);

} // namespace Volcano::GUI

#endif
