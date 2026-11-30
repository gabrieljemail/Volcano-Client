#pragma once
#ifndef VOLCANO_GUI_SCREENS_SETTINGS_PANE_H
#define VOLCANO_GUI_SCREENS_SETTINGS_PANE_H

#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <Pincel/Pincel.hpp>
#include "../ControlRenderer.hpp"
#include "../../../Logger.hpp"

namespace Volcano::GUI {

// Sets layout attributes by name, as the same attributes of an XML layout would.
inline void ApplyAttributes(Pincel::Element element, std::initializer_list<std::pair<const char*, const char*>> attributes)
{
    for (const auto& [name, value] : attributes)
    {
        if (!element.Set(name, value))
            Log::Warn(std::string("Settings: ") + name + "=\"" + value + "\": " + std::string(Pincel::LastError()));
    }
}

// A dark button `width` units wide (as wide as its label if null), like the layout's Back button. Check WasClicked() on it; its label is Child(0).
inline Pincel::Element AddSettingsButton(Pincel::Element parent, const std::string& label, const char* width = nullptr)
{
    Pincel::Element button = parent.AddButton(label);
    ApplyAttributes(button, { { "background", "#1e1e1e" }, { "padding", "6 10 6 10" }, { "cornerRadius", "8" },
        { "borderWidth", "1" }, { "borderColor", "#464646" }, { "background:hover", "#2C2C2C" },
        { "background:pressed", "#141414" }, { "alignItems", "center" } });
    if (width != nullptr) ApplyAttributes(button, { { "width", width } });
    if (std::optional<Pincel::Element> text = button.Child(0))
        ApplyAttributes(*text, { { "foreground", "#f7f7f7" }, { "fontWeight", "semibold" } });
    return button;
}

// A block of settings the settings screen can't make from plain components (Key Binds, Resource Packs): it builds
// its own Pincel elements under a heading and reacts to them. The settings screen builds it whenever its tab is
// built, calls Update every frame while it is showing, and Leave when the tab is left or the screen is closed.
class SettingsPane {
public:
    virtual ~SettingsPane() = default;

    // Adds the pane's elements to `parent` (the screen's content column). Runs again on every rebuild, so
    // look up and keep elements here.
    virtual void Build(ControlRenderer& ui, Pincel::Element parent) = 0;
    // Runs every frame after drawing. Set helpTitle and helpText for the sidebar while something is hovered,
    // or leave them empty.
    virtual void Update(ControlRenderer& ui) = 0;
    virtual void Leave() {}

    std::string helpTitle;
    std::string helpText;
};

} // namespace Volcano::GUI

#endif
