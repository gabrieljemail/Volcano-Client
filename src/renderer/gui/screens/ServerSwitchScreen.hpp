#pragma once
#ifndef VOLCANO_GUI_SCREENS_SERVER_SWITCH_SCREEN_H
#define VOLCANO_GUI_SCREENS_SERVER_SWITCH_SCREEN_H

#include "../models/Screen.hpp"

namespace Volcano {
struct Application;
class ServerSwitchTransition;
}

namespace Volcano::GUI {

// Shown while a proxy moves the player to another server: the old world's last frame, blurred, with the connection
// status over it, fading away once the new world is ready (see ServerSwitchTransition). Opened by the main loop
// when a switch begins; it closes itself, through the transition, when the fade ends.
Screen* CreateServerSwitchScreen(Application* state, ServerSwitchTransition* transition);

} // namespace Volcano::GUI

#endif
