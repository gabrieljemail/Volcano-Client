#include "AccountPanel.hpp"
#include "ControlRenderer.hpp"
#include "Theme.hpp"
#include "../../network/SkinFetcher.hpp"
#include "../../network/microsoft/MSAccountManager.hpp"
#include <imgui.h>

namespace Volcano::GUI {

namespace
{
using Pincel::Align;
using Pincel::Element;
using Pincel::Orientation;
using Pincel::Position;
using namespace Theme;

constexpr float EDGE_MARGIN = 8.0f;
constexpr float ROW_WIDTH = 220.0f;
constexpr float REMOVE_WIDTH = 24.0f;
constexpr float CHEVRON_HEIGHT = 20.0f;
constexpr float CHEVRON_GAP = 6.0f;
constexpr const char* CHEVRON_UP = "resources/volcano/icons/chevron-up.png";
constexpr const char* CHEVRON_DOWN = "resources/volcano/icons/chevron-down.png";
constexpr float PANEL_PADDING = 8.0f;
constexpr float PANEL_GAP = 4.0f;
constexpr float FULL_WIDTH = ROW_WIDTH + REMOVE_WIDTH + PANEL_GAP; // A whole account row.
constexpr float PANEL_RADIUS = 12.0f;

bool Signing(const DeviceLoginState& login)
{
    return login.phase == DeviceLoginState::Phase::WaitingForCode || login.phase == DeviceLoginState::Phase::WaitingForUser
        || login.phase == DeviceLoginState::Phase::SigningIn;
}
} // namespace

std::string AccountPanel::Signature(MSAccountManager* accounts, SkinFetcher* skins) const
{
    std::string text = open ? "o" : "c";
    std::optional<size_t> current = accounts->CurrentIndex();
    text += current.has_value() ? std::to_string(*current) : "-";
    std::vector<uint8_t> head;
    for (const MicrosoftAccount& account : accounts->Snapshot())
    {
        text += "|" + account.GetProfileName();
        if (skins != nullptr && skins->TryGetHead("head:" + account.GetUuid(), head)) text += "+"; // Its face arrived.
    }

    DeviceLoginState login = accounts->GetDeviceLogin();
    text += "#" + std::to_string(static_cast<int>(login.phase)) + login.userCode + login.error;
    return text;
}

void AccountPanel::Build(ControlRenderer& ui, MSAccountManager* accounts, SkinFetcher* skins)
{
    selectButtons.clear();
    removeButtons.clear();
    toggleButton = addButton = cancelButton = copyCodeButton = copyPageButton = Element();
    offlineInput = Element();
    root = Element();
    layoutToggle = false;
    if (accounts == nullptr) return;

    std::vector<MicrosoftAccount> list = accounts->Snapshot();
    std::optional<size_t> current = accounts->CurrentIndex();
    DeviceLoginState login = accounts->GetDeviceLogin();
    builtSignature = Signature(accounts, skins);
    userCode = login.userCode;
    verificationUri = login.verificationUri;

    auto units = [&ui](float value) { return static_cast<std::uint16_t>(ui.Units(value)); };

    // Only a layout's own "accountsMenu" button places the switcher (the main menu); other screens have none.
    std::optional<Element> layoutButton = ui.Find("accountsMenu");
    if (!layoutButton.has_value()) return;

    root = ui.Overlay().AddStack(Orientation::Vertical);
    root.SetPosition(Position::Fixed)
        .SetInsets(Pincel::Insets{ .top = ui.Units(EDGE_MARGIN), .right = ui.Units(EDGE_MARGIN) })
        .SetAlign(Align::End, Align::Start)
        .SetGap(units(PANEL_GAP));

    std::string label = current.has_value() && *current < list.size() ? list[*current].GetProfileName()
                                                                      : accounts->OfflineUsername() + " (offline)";
    // The list opens under the button, once Update has found where it went.
    layoutToggle = true;
    toggleButton = *layoutButton;
    if (std::optional<Element> name = ui.Find("username")) name->SetText(label);
    if (std::optional<Element> chevron = toggleButton.AddImageFile(open ? CHEVRON_UP : CHEVRON_DOWN))
    {
        chevron->SetSize(0, units(CHEVRON_HEIGHT)).SetImageFilter(Pincel::ImageFilter::Smooth);
        toggleButton.SetAlign(Align::Center, Align::Center).SetGap(units(CHEVRON_GAP));
    }
    root.SetVisible(false);
    if (!open && !Signing(login)) return;

    Element panel = root.AddStack(Orientation::Vertical);
    panel.SetPadding(units(PANEL_PADDING))
        .SetGap(units(PANEL_GAP))
        .SetAlign(Align::Center, Align::Start)
        .SetBackground(PANEL_DARK)
        .SetBorder(units(2.0f), PANEL_LIGHT)
        .SetCornerRadius(units(PANEL_RADIUS));

    panel.AddText(current.has_value() ? "Offline username" : "> Offline username");
    offlineInput = ui.AddField(panel, FULL_WIDTH, "Offline username");
    offlineInput.SetText(accounts->OfflineUsername());
    for (size_t i = 0; i < list.size(); i++)
    {
        Element row = panel.AddStack(Orientation::Horizontal);
        row.SetGap(units(PANEL_GAP));
        selectButtons.push_back(ui.AddButton(row, (current == i ? "> " : "") + list[i].GetProfileName(), ROW_WIDTH));
        removeButtons.push_back(ui.AddButton(row, "x", REMOVE_WIDTH));
    }

    if (Signing(login))
    {
        if (login.phase == DeviceLoginState::Phase::WaitingForUser)
        {
            panel.AddText("Open " + login.verificationUri);
            panel.AddText("and enter: " + login.userCode);
            copyCodeButton = ui.AddButton(panel, "Copy code", FULL_WIDTH);
            copyPageButton = ui.AddButton(panel, "Copy page", FULL_WIDTH);
        }
        else
        {
            panel.AddText(login.phase == DeviceLoginState::Phase::SigningIn ? "Signing in..." : "Contacting Microsoft...");
        }
        cancelButton = ui.AddButton(panel, "Cancel", FULL_WIDTH);
    }
    else
    {
        if (login.phase == DeviceLoginState::Phase::Failed)
        {
            Element error = panel.AddText(login.error);
            error.SetSize(units(FULL_WIDTH), 0).SetForeground(Theme::Syntax::INVALID_WORD);
        }
        addButton = ui.AddButton(panel, "Add account", FULL_WIDTH);
    }
}

void AccountPanel::Update(ControlRenderer& ui, MSAccountManager* accounts, SkinFetcher* skins, bool visible)
{
    if (accounts == nullptr || !root.IsValid()) return;
    if (layoutToggle)
    {
        toggleButton.SetVisible(visible);
        Element::Rect rect = toggleButton.GetRect();
        root.SetInsets(Pincel::Insets{ .top = rect.y + rect.h + ui.Units(PANEL_GAP), .right = ui.Width() - (rect.x + rect.w) });
        root.SetVisible(visible && rect.w > 0);
    }
    else
    {
        root.SetVisible(visible);
    }
    if (!visible) return;

    bool changed = false;
    auto click = [&ui, &changed](Element& button)
    {
        if (!button.IsValid() || !button.WasClicked()) return false;
        ui.PlayClick();
        changed = true;
        return true;
    };

    if (click(toggleButton))
    {
        open = !open;
        if (!open) accounts->SaveSettings();
    }
    if (offlineInput.IsValid() && offlineInput.InputChanged())
    {
        // Typing a name means playing offline as it. Saved when the panel closes.
        accounts->SetOfflineUsername(offlineInput.GetText());
        if (accounts->CurrentIndex().has_value())
        {
            accounts->SetCurrent(std::nullopt);
            changed = true;
        }
    }
    if (click(addButton)) accounts->BeginDeviceLogin();
    if (click(cancelButton)) accounts->CancelDeviceLogin();
    if (click(copyCodeButton)) ImGui::SetClipboardText(userCode.c_str());
    if (click(copyPageButton)) ImGui::SetClipboardText(verificationUri.c_str());

    // At most one of these happens per click, and a removal shifts the rows, so act on the first.
    for (size_t i = 0; i < removeButtons.size(); i++)
    {
        if (click(removeButtons[i]))
        {
            accounts->Remove(i);
            break;
        }
        if (click(selectButtons[i]))
        {
            accounts->SetCurrent(i);
            break;
        }
    }

    if (changed || Signature(accounts, skins) != builtSignature) ui.Rebuild();
}

} // namespace Volcano::GUI
