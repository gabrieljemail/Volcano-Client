#include "DisconnectedScreen.hpp"
#include <optional>
#include <utility>
#include "../../../network/AutoReconnect.hpp"
#include "../../../network/TextComponent.hpp"
#include "../ControlRenderer.hpp"
#include "../GUIController.hpp"
#include "../models/Button.hpp"
#include "../models/GUIComponent.hpp"

namespace Volcano::GUI {

namespace {

// The reason's lines, each with its styled runs.
std::vector<std::vector<Pincel::TextSpan>> ReasonLines(const DisconnectReason& reason)
{
    std::vector<ChatSegment> segments = reason.styled;
    if (segments.empty()) segments.push_back(ChatSegment{ reason.text });

    std::vector<std::vector<Pincel::TextSpan>> lines(1);
    for (const ChatSegment& segment : segments)
    {
        size_t start = 0;
        while (true)
        {
            const size_t end = segment.text.find('\n', start);
            Pincel::TextSpan span;
            span.text = segment.text.substr(start, end == std::string::npos ? end : end - start);
            // Text without a colour of its own keeps the layout's.
            if (segment.colorRGB != 0xFFFFFFu)
            {
                span.color = Pincel::Color{ static_cast<uint8_t>(segment.colorRGB >> 16),
                    static_cast<uint8_t>(segment.colorRGB >> 8), static_cast<uint8_t>(segment.colorRGB) };
            }
            if (segment.bold) span.weight = 700;
            if (segment.italic) span.style = Pincel::FontStyle::Italic;
            span.underline = segment.underline;
            span.strikethrough = segment.strikethrough;
            if (!span.text.empty()) lines.back().push_back(std::move(span));
            if (end == std::string::npos) break;
            lines.emplace_back();
            start = end + 1;
        }
    }
    return lines;
}

} // namespace

DisconnectedScreen::DisconnectedScreen(AutoReconnect* reconnect, Actions actionsIn)
    : autoReconnect(reconnect), actions(std::move(actionsIn)), screen(GUIController::CreateScreen("Disconnected.xml"))
{
    screen->closable = false;
    screen->build = [this](ControlRenderer& ui) { Build(ui); };
    screen->update = [this](ControlRenderer& ui) { Update(ui); };

    fallbackText = new GUIComponent(GUIComponentType::TEXT, "");
    auto* back = new Button("Back");
    back->AddClickHandler(new std::function<void()>([this] { Back(); }));
    screen->components = { fallbackText, back };
}

void DisconnectedScreen::Open(const DisconnectReason& reason, bool wasPlaying)
{
    shownReason = reason;
    lost = wasPlaying;
    fallbackText->SetLabel(reason.text);
    GUIController::OpenScreen(screen);
}

void DisconnectedScreen::Back()
{
    const bool wasServer = !autoReconnect->GetAddress().empty();
    autoReconnect->Cancel();
    if (wasServer) actions.serverList();
    else actions.worldList();
}

void DisconnectedScreen::Build(ControlRenderer& ui)
{
    if (auto title = ui.Find("title")) title->SetText(PlainText(Translate(lost ? "disconnect.lost" : "connect.failed", {})));
    if (auto reason = ui.Find("reason"))
    {
        reason->RemoveChildren();
        for (const std::vector<Pincel::TextSpan>& line : ReasonLines(shownReason))
        {
            if (line.empty()) reason->AddText(" ");
            else reason->AddRichText(line);
        }
    }
    if (auto text = ui.Find("backText"))
    {
        text->SetText(PlainText(Translate(autoReconnect->GetAddress().empty() ? "gui.toWorld" : "gui.toMenu", {})));
    }
}

void DisconnectedScreen::Update(ControlRenderer& ui)
{
    auto clicked = [&ui](const char* id)
    {
        auto button = ui.Find(id);
        if (!button || !button->WasClicked()) return false;
        ui.PlayClick();
        return true;
    };

    const std::string address = autoReconnect->GetAddress();
    if (clicked("back"))
    {
        Back();
        return;
    }
    if (clicked("reconnect") || autoReconnect->IsDue())
    {
        actions.reconnect(address);
        return;
    }
    if (clicked("cancel")) autoReconnect->Cancel();

    const std::optional<ReconnectPolicy::Retry>& retry = autoReconnect->GetRetry();
    if (auto countdown = ui.Find("countdown"))
    {
        countdown->SetVisible(retry.has_value());
        if (retry.has_value())
        {
            countdown->SetText("Reconnecting in " + std::to_string(retry->SecondsLeft(AutoReconnect::Clock::now()))
                + " s (attempt " + std::to_string(retry->attempt) + " of " + std::to_string(retry->attempts) + ")");
        }
    }
    if (auto button = ui.Find("cancel")) button->SetVisible(retry.has_value());
    if (auto button = ui.Find("reconnect")) button->SetVisible(autoReconnect->IsEnabled() && !address.empty());
}

} // namespace Volcano::GUI
