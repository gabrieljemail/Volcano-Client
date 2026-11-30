#include <GLFW/glfw3.h>
#include <optional>
#include <string>
#include <vector>
#include "KeyBindsScreen.hpp"
#include "../GUIController.hpp"
#include "../models/Button.hpp"
#include "../../../Config.hpp"
#include "../../../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "../../../InputHandler.hpp"
#include "../../../KeyBindings.hpp"

namespace Volcano::GUI {

namespace {

using Pincel::Element;
using Pincel::Orientation;

class KeyBindsPane : public SettingsPane {
public:
    explicit KeyBindsPane(Application* application) : state(application) {}

    void Build(ControlRenderer& ui, Element parent) override
    {
        rows.clear();
        Element hint = parent.AddText("Click a key, then press the new one. Esc cancels; Backspace or Delete unbinds.");
        ApplyAttributes(hint, { { "foreground", "#999999" } });

        std::string category;
        for (const KeyBindingDef& def : KeyBindings::All())
        {
            if (def.category != category)
            {
                category = def.category;
                ApplyAttributes(parent.AddText(category), { { "foreground", "#ffaa00" }, { "margin", "6 0 0 0" } });
            }

            Row row;
            row.id = def.id;
            row.label = def.label;
            Element line = parent.AddStack(Orientation::Horizontal);
            ApplyAttributes(line, { { "width", "fill" }, { "gap", "8" }, { "alignItems:y", "center" } });
            Element labelCell = line.AddStack(Orientation::Vertical);
            ApplyAttributes(labelCell, { { "width", "1" }, { "weight", "1" } });
            labelCell.AddText(def.label);
            row.key = AddSettingsButton(line, "", "170");
            row.reset = AddSettingsButton(line, "Reset", "70");
            rows.push_back(row);
        }

        Element resetAll = AddSettingsButton(parent, "Reset All", "170");
        ApplyAttributes(resetAll, { { "margin", "8 0 0 0" } });
        resetAllButton = resetAll;
        (void)ui;
    }

    void Update(ControlRenderer& ui) override
    {
        helpTitle.clear();
        helpText.clear();
        Config& config = *state->config;
        CaptureKey();

        for (Row& row : rows)
        {
            bool listening = listeningId == row.id;
            std::vector<std::string> conflicts = KeyBindings::Conflicts(config, row.id);
            std::string caption = listening ? "> Press a key <" : KeyBindings::GetKey(config, row.id);

            if (row.shownCaption != caption)
            {
                if (std::optional<Element> text = row.key.Child(0)) text->SetText(caption);
                row.shownCaption = caption;
            }
            // A key shared with another control gets a red outline.
            bool conflicting = !conflicts.empty() && !listening;
            if (row.shownConflict != conflicting)
            {
                row.key.Set("borderColor", conflicting ? "#ff5a5a" : "#464646");
                row.shownConflict = conflicting;
            }

            if (row.key.IsHovered() || row.reset.IsHovered())
            {
                helpTitle = row.label;
                helpText = "Click the key, then press the new key or mouse button. Esc cancels; Backspace or Delete unbinds.";
                if (conflicting)
                {
                    helpText += "\n\nAlso used by:";
                    for (const std::string& label : conflicts) helpText += "\n  " + label;
                }
            }

            if (row.key.WasClicked() && !listening)
            {
                ui.PlayClick();
                listeningId = row.id;
                skipFrames = 1;
            }
            else if (row.reset.WasClicked())
            {
                ui.PlayClick();
                KeyBindings::Reset(config, *state->input, row.id);
                if (listening) listeningId.clear();
            }
        }

        if (resetAllButton.IsValid() && resetAllButton.WasClicked())
        {
            ui.PlayClick();
            KeyBindings::ResetAll(config, *state->input);
            listeningId.clear();
        }
        if (resetAllButton.IsValid() && resetAllButton.IsHovered())
        {
            helpTitle = "Reset All";
            helpText = "Puts every key back to its default.";
        }
    }

    void Leave() override { listeningId.clear(); }

private:
    struct Row {
        std::string id;
        std::string label;
        Element key;
        Element reset;
        std::string shownCaption;
        bool shownConflict = false;
    };

    // While a binding listens, takes the next key or mouse button for it.
    void CaptureKey()
    {
        if (listeningId.empty()) return;
        if (skipFrames > 0) // The click that started listening must not bind itself.
        {
            skipFrames--;
            return;
        }

        InputHandler& input = *state->input;
        if (input.IsKeyPressed(GLFW_KEY_ESCAPE))
        {
            listeningId.clear();
            return;
        }
        if (input.IsKeyPressed(GLFW_KEY_BACKSPACE) || input.IsKeyPressed(GLFW_KEY_DELETE))
        {
            KeyBindings::Rebind(*state->config, input, listeningId, "None");
            listeningId.clear();
            return;
        }
        for (uint16_t code : KeyBindings::BindableCodes())
        {
            if (!input.IsKeyPressed(code)) continue;
            KeyBindings::Rebind(*state->config, input, listeningId, KeyBindings::KeyName(code));
            listeningId.clear();
            return;
        }
    }

    Application* state;
    std::vector<Row> rows;
    Element resetAllButton;
    std::string listeningId; // Id of the binding waiting for a key; empty when none.
    int skipFrames = 0;
};

} // namespace

std::shared_ptr<SettingsPane> CreateKeyBindsPane(Application* state)
{
    return std::make_shared<KeyBindsPane>(state);
}

Screen* CreateKeyBindsScreen(Application* state, std::function<void()> onDone)
{
    Screen* screen = GUIController::CreateScreen("KeyBinds.xml");
    screen->title = "Key Binds";

    auto pane = CreateKeyBindsPane(state);
    auto done = std::make_shared<std::optional<Element>>();
    screen->build = [pane, done](ControlRenderer& ui)
    {
        *done = ui.Find("done");
        if (std::optional<Element> content = ui.Find("content")) pane->Build(ui, *content);
    };
    screen->update = [pane, done, onDone](ControlRenderer& ui)
    {
        pane->Update(ui);
        if (*done && (*done)->WasClicked())
        {
            ui.PlayClick();
            pane->Leave();
            if (onDone) onDone();
        }
    };

    // Used instead of the layout if layouts/KeyBinds.xml can't be loaded, so the screen can still be left.
    auto* button = new Button("Done");
    button->AddClickHandler(new std::function<void()>([pane, onDone]
    {
        pane->Leave();
        if (onDone) onDone();
    }));
    screen->components.push_back(button);
    return screen;
}

} // namespace Volcano::GUI
