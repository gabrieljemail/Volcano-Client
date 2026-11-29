#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "ServerSwitchScreen.hpp"
#include "../ControlRenderer.hpp"
#include "../GUIController.hpp"
#include "../../../ServerSwitchTransition.hpp"

namespace Volcano::GUI {

namespace {

constexpr float FADE_IN_SECONDS = 0.2f;
constexpr float FADE_OUT_SECONDS = 0.6f;

using Clock = std::chrono::steady_clock;

struct SwitchState {
    uint32_t generation = 0;                 // Which switch the timings below belong to.
    Clock::time_point started = Clock::now();
    std::optional<Clock::time_point> ready;  // When the new world was ready, once it was.
    Pincel::Element image;
    Pincel::Element status;
};

std::string StatusText(Application* state)
{
    std::string detail = state->GetConnectionDetail();
    switch (state->connectionPhase.load())
    {
        case ConnectionPhase::Connecting: return detail.empty() ? "Switching servers..." : "Connecting to " + detail + "...";
        case ConnectionPhase::LoadingTerrain: return "Loading terrain...";
        default: return "Switching servers...";
    }
}

void BuildSwitch(ControlRenderer& ui, ServerSwitchTransition& transition, SwitchState& switching)
{
    switching.image = Pincel::Element();
    switching.status = ui.Find("status").value_or(Pincel::Element());

    std::vector<uint8_t> pixels;
    uint32_t width = 0, height = 0;
    if (!transition.GetSnapshot(pixels, width, height)) return;

    Pincel::Element root = ui.Overlay();
    if (std::optional<Pincel::Element> image = root.AddImage(pixels.data(), width, height))
    {
        image->SetPosition(Pincel::Position::Fixed)
            .SetInsets(Pincel::Insets{ .left = 0, .top = 0, .right = 0, .bottom = 0 })
            .SetSize(static_cast<uint16_t>(ui.Width()), static_cast<uint16_t>(ui.Height()))
            .SetImageFilter(Pincel::ImageFilter::Smooth)
            .SetPointerEvents(Pincel::PointerEvents::None);
        image->MoveTo(root, 0); // Behind the status text.
        switching.image = *image;
    }
}

void UpdateSwitch(ControlRenderer& ui, Application* state, ServerSwitchTransition& transition, SwitchState& switching)
{
    // A new switch starts its timeline over.
    if (switching.generation != transition.Generation())
    {
        switching.generation = transition.Generation();
        switching.started = Clock::now();
        switching.ready.reset();
        ui.Rebuild(); // Picks up the new snapshot.
    }

    auto now = Clock::now();
    if (transition.IsWorldReady() && !switching.ready) switching.ready = now;

    float alpha = std::clamp(std::chrono::duration<float>(now - switching.started).count() / FADE_IN_SECONDS, 0.0f, 1.0f);
    if (switching.ready)
    {
        float fade = std::chrono::duration<float>(now - *switching.ready).count() / FADE_OUT_SECONDS;
        alpha = std::min(alpha, 1.0f - std::clamp(fade, 0.0f, 1.0f));
        if (fade >= 1.0f) transition.Finish();
    }

    if (switching.image.IsValid()) switching.image.SetOpacity(alpha);
    if (switching.status.IsValid())
    {
        switching.status.SetText(StatusText(state));
        switching.status.SetOpacity(alpha);
    }
}

} // namespace

Screen* CreateServerSwitchScreen(Application* state, ServerSwitchTransition* transition)
{
    Screen* screen = GUIController::CreateScreen("ServerSwitch.xml");

    auto switching = std::make_shared<SwitchState>();
    screen->build = [transition, switching](ControlRenderer& ui) { BuildSwitch(ui, *transition, *switching); };
    screen->update = [state, transition, switching](ControlRenderer& ui) { UpdateSwitch(ui, state, *transition, *switching); };
    return screen;
}

} // namespace Volcano::GUI
