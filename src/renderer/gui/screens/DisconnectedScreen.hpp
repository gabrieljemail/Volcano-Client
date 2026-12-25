#pragma once
#ifndef VOLCANO_GUI_SCREENS_DISCONNECTED_SCREEN_H
#define VOLCANO_GUI_SCREENS_DISCONNECTED_SCREEN_H

#include <functional>
#include <string>
#include "../models/Screen.hpp"
#include "network/DisconnectReason.hpp"

namespace Volcano {
class AutoReconnect;
}

namespace Volcano::GUI {

// Says why a connection ended or couldn't be made (layouts/Disconnected.xml), with auto-reconnect's countdown when it has
// planned an attempt. The attempt is made from here, so only while this screen is open. Render thread only.
class DisconnectedScreen {
public:
    struct Actions
    {
        std::function<void(const std::string& address)> reconnect; // Connects to the server again.
        std::function<void()> serverList;                          // Back, after a server.
        std::function<void()> worldList;                           // Back, after a local world.
    };

    DisconnectedScreen(AutoReconnect* reconnect, Actions actions);

    // `wasPlaying`: the connection was lost, rather than never made.
    void Open(const DisconnectReason& reason, bool wasPlaying);
    void Back();

    Screen* GetScreen() const { return screen; }

private:
    void Build(ControlRenderer& ui);
    void Update(ControlRenderer& ui);

    AutoReconnect* autoReconnect;
    Actions actions;
    Screen* screen;
    GUIComponent* fallbackText; // Shown with a Back button if the layout can't be loaded.
    DisconnectReason shownReason;
    bool lost = false;
};

} // namespace Volcano::GUI

#endif
