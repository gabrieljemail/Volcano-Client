#pragma once
#ifndef VOLCANO_GUI_HUD_WIDGETS_H
#define VOLCANO_GUI_HUD_WIDGETS_H

namespace Volcano {
struct Application;
}

namespace Volcano::GUI {

class WidgetManager;

// Registers the HUD elements that are widgets of their own: the armor slots, the movement state, the action bar, the
// title and subtitle, the status effects and the scoreboard. The chat is registered by HudRenderer, which owns it.
void RegisterBuiltInWidgets(WidgetManager& manager, Application* state);

} // namespace Volcano::GUI

#endif
