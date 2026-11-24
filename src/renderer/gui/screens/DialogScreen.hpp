#pragma once
#ifndef VOLCANO_GUI_DIALOG_SCREEN_H
#define VOLCANO_GUI_DIALOG_SCREEN_H

#include <memory>
#include "../../../dialog/DialogManager.hpp"

namespace Volcano {
struct Application;
}

namespace Volcano::GUI {

// Opens `dialog` as the active screen, replacing any dialog already shown. Render thread only.
void ShowDialogScreen(Application* state, std::shared_ptr<const Dialogs::Dialog> dialog, Dialogs::Source source);

// Closes the dialog screen if one is up.
void CloseDialogScreen(Application* state);

// Opens or closes the dialogs the network thread and the mods asked for since the last frame, and notices when the
// player closed one with Escape. Call once per frame on the render thread.
void PollDialogs(Application* state);

} // namespace Volcano::GUI

#endif
