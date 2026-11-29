#pragma once
#ifndef VOLCANO_SPLASH_SCREEN_H
#define VOLCANO_SPLASH_SCREEN_H

#include <string>

namespace Volcano {
class Config;
}

namespace Volcano::Engine {
class RenderEngine;
}

namespace Volcano::SplashScreen {

// Starts Pincel, makes its canvas and draws layouts/SplashScreen.xml. The layout's ids are what the splash
// fills in: "loadingBar" (its width is the progress) and "loadingState" (the status text).
// Its Vulkan objects stay alive until Hide() so SetProgress() can redraw.
//
// Call once, synchronously, after the render engine is created and before the slow synchronous startup work.
// Vulkan only for now; with another backend (or a missing layout) there is no splash, and the other functions
// still work.
//
// Never throws: a missing or broken layout, or any Vulkan call along the way failing, is logged and skipped.
void Show(Engine::RenderEngine& engine, Config* config);

// Pumps the GLFW event queue (keeps the window from going "Not Responding")
// and redraws the progress bar. progress is 0..1, and the bar eases toward it (ease-out, as Minecraft's does) rather
// than jumping, so call it often - every loop iteration while waiting is right. Cheap; redraws are rate-limited.
// Main thread only. Safe to call with no splash up.
void SetProgress(float progress);

// Lets the bar run on to 100% (for at most `maxSeconds`), so the end of loading doesn't cut it short.
void Settle(float maxSeconds = 1.5f);

// Shows a status line ("Downloading game files (240 MB)...") in the splash's "loadingState" text, which is drawn
// with the next SetProgress(). An empty string goes back to "Loading...". Without a splash it goes in the window
// title instead. Only changes anything when the text does.
void SetStatus(const std::string& status);

// Plays the layout's "fadeOut" animation on the splash's elements and keeps drawing until it has finished, so the splash
// fades to black instead of vanishing. Blocks for `seconds` (the animation's own length). Safe with no splash up.
void FadeOut(float seconds = 0.45f);

// Destroys everything Show() created. Safe to call if Show() failed or was
// never called. Call before the real frame loop starts.
void Hide();

} // namespace Volcano::SplashScreen

#endif
