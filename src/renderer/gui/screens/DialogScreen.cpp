#include "DialogScreen.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <imgui.h>
#include "../GUIController.hpp"
#include "../models/Button.hpp"
#include "../models/OptionButton.hpp"
#include "../models/Slider.hpp"
#include "../models/TextInput.hpp"
#include "ModLoader.hpp"
#include "platform/OS.hpp"
#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif

// The network side, declared here rather than including NetworkClient.hpp (see GUIController.cpp for why).
namespace Volcano {
bool SendUnattendedCommand(Application* state, const std::string& command);
void SendCustomClickAction(Application* state, const std::string& id, const std::string& payloadJson);
}

namespace Volcano::GUI {

namespace {

using Dialogs::Action;
using Dialogs::ActionKind;
using Dialogs::AfterAction;
using Dialogs::Dialog;
using Dialogs::DialogManager;
using Dialogs::Input;
using Dialogs::Source;
using nlohmann::json;

// What one input of the open dialog holds right now.
struct Control {
    const Input* input = nullptr;
    TextInput* text = nullptr;
    bool flag = false;
    size_t option = 0;
    int32_t slider = 0;  // Number range, in 1/scale units.
    int32_t scale = 1;
    GUIComponent* sliderComponent = nullptr;
};

struct Session {
    Application* state = nullptr;
    std::shared_ptr<const Dialog> dialog;
    Source source = Source::Server;
    std::vector<Control> controls;
    Screen* screen = nullptr;
};

std::shared_ptr<Session> active;

std::string FormatNumber(double value)
{
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.4f", value);
    std::string text = buffer;
    while (!text.empty() && text.back() == '0') text.pop_back();
    if (!text.empty() && text.back() == '.') text.pop_back();
    return text.empty() ? "0" : text;
}

double NumberValue(const Control& control)
{
    return static_cast<double>(control.slider) / static_cast<double>(control.scale);
}

// The text of an input as templates and payloads see it.
std::string ValueString(const Control& control)
{
    const Input& input = *control.input;
    switch (input.kind)
    {
    case Input::Kind::Text: return control.text != nullptr ? control.text->GetValue() : std::string();
    case Input::Kind::Boolean: return control.flag ? input.onTrue : input.onFalse;
    case Input::Kind::NumberRange: return FormatNumber(NumberValue(control));
    case Input::Kind::SingleOption: return control.option < input.options.size() ? input.options[control.option].id : std::string();
    }
    return {};
}

// The inputs as the extra fields of a dynamic/custom payload (vanilla: text and options are strings, a boolean
// a byte, a number a float).
json InputsAsJson(const Session& session)
{
    json object = json::object();
    for (const Control& control : session.controls)
    {
        const Input& input = *control.input;
        switch (input.kind)
        {
        case Input::Kind::Boolean: object[input.key] = control.flag; break;
        case Input::Kind::NumberRange: object[input.key] = NumberValue(control); break;
        default: object[input.key] = ValueString(control); break;
        }
    }
    return object;
}

std::string FillTemplate(const Session& session, const std::string& text)
{
    std::string out;
    for (size_t i = 0; i < text.size(); i++)
    {
        if (text[i] == '$' && i + 1 < text.size() && text[i + 1] == '(')
        {
            size_t close = text.find(')', i + 2);
            if (close != std::string::npos)
            {
                std::string key = text.substr(i + 2, close - i - 2);
                for (const Control& control : session.controls)
                {
                    if (control.input->key == key) out += ValueString(control);
                }
                i = close;
                continue;
            }
        }
        out += text[i];
    }
    return out;
}

void Fire(Application* state, EventType type, const std::string& text, int32_t a, int32_t b)
{
    if (state->modLoader == nullptr) return;
    VC_EventData data{ sizeof(VC_EventData), text.c_str(), a, b, 0, 0 };
    state->modLoader->Fire(type, &data);
}

void ShowWaiting(Application* state)
{
    Screen* screen = GUIController::CreateScreen("Waiting for response", true);
    screen->components.push_back(new GUIComponent(GUIComponentType::TEXT, "Waiting for the server to respond..."));
    auto* back = new Button("Back");
    back->AddClickHandler(new std::function<void()>([state] { CloseDialogScreen(state); }));
    screen->components.push_back(back);
    active = std::make_shared<Session>();
    active->state = state;
    active->screen = screen;
    GUIController::OpenScreen(screen);
}

void RunAction(const std::shared_ptr<Session>& session, const Action& action)
{
    Application* state = session->state;
    Fire(state, EventType::DIALOG_ACTION, action.value, static_cast<int32_t>(action.kind), static_cast<int32_t>(session->source));

    bool opensDialog = false;
    switch (action.kind)
    {
    case ActionKind::RunCommand:
    case ActionKind::DynamicRunCommand:
    {
        std::string command = action.kind == ActionKind::DynamicRunCommand ? FillTemplate(*session, action.value) : action.value;
        if (!command.empty() && command.front() == '/') command.erase(0, 1);
        if (command.empty() || SendUnattendedCommand(state, command)) break;

        // It has a message to sign: into the chat box, for the player to read and send.
        GUIController::CloseScreen();
        active.reset();
        GUIController::OpenChatInput(("/" + command).c_str());
        return;
    }
    case ActionKind::SuggestCommand:
        GUIController::CloseScreen();
        active.reset();
        GUIController::OpenChatInput(action.value.c_str());
        return;
    case ActionKind::OpenUrl:
        if (Platform::OS::ShowYesNoDialog("Open link", "Open this link in your browser?\n\n" + action.value))
        {
            Platform::OS::OpenUrl(action.value);
        }
        break;
    case ActionKind::CopyToClipboard:
        ImGui::SetClipboardText(action.value.c_str());
        break;
    case ActionKind::Custom:
    case ActionKind::DynamicCustom:
    {
        json payload = action.payload;
        if (action.kind == ActionKind::DynamicCustom)
        {
            json merged = payload.is_object() ? payload : json::object();
            for (auto& [key, value] : InputsAsJson(*session).items()) merged[key] = value;
            payload = std::move(merged);
        }
        if (session->source == Source::Mod)
        {
            DialogManager::Instance().DeliverToMod(action.value, payload.dump());
        }
        else
        {
            SendCustomClickAction(state, action.value, payload.is_null() ? std::string() : payload.dump());
        }
        break;
    }
    case ActionKind::ShowDialog:
    {
        std::shared_ptr<const Dialog> next = action.dialog;
        if (next == nullptr && !action.dialogName.empty()) next = DialogManager::Instance().FindByName(action.dialogName);
        if (next != nullptr)
        {
            opensDialog = true;
            ShowDialogScreen(state, std::move(next), session->source);
        }
        break;
    }
    case ActionKind::ChangePage:
    case ActionKind::None:
        break;
    }

    if (opensDialog || active != session) return;
    switch (session->dialog->afterAction)
    {
    case AfterAction::Close: CloseDialogScreen(state); break;
    case AfterAction::WaitForResponse: ShowWaiting(state); break;
    case AfterAction::None: break;
    }
}

Button* AddActionButton(const std::shared_ptr<Session>& session, const Dialogs::Button& definition, const std::string& fallbackLabel)
{
    auto* button = new Button(definition.label.empty() ? fallbackLabel : definition.label);
    if (!definition.tooltip.empty()) button->SetTooltip(definition.tooltip);
    Action action = definition.action;
    button->AddClickHandler(new std::function<void()>([session, action] { RunAction(session, action); }));
    session->screen->components.push_back(button);
    return button;
}

void AddInput(const std::shared_ptr<Session>& session, size_t index)
{
    Control& control = session->controls[index];
    const Input& input = *control.input;
    Screen* screen = session->screen;
    std::string label = input.labelVisible ? input.label : "";

    switch (input.kind)
    {
    case Input::Kind::Text:
    {
        auto* field = new TextInput(label, input.initialText, static_cast<size_t>(input.maxLength) + 1);
        control.text = field;
        screen->components.push_back(field);
        break;
    }
    case Input::Kind::Boolean:
    {
        control.flag = input.initialBool;
        std::weak_ptr<Session> weak = session;
        auto* option = new OptionButton(input.label, { input.onFalse, input.onTrue },
            [weak, index]() -> size_t { auto s = weak.lock(); return s != nullptr && s->controls[index].flag ? 1 : 0; },
            [weak, index](size_t value) { if (auto s = weak.lock()) s->controls[index].flag = value == 1; });
        screen->components.push_back(option);
        break;
    }
    case Input::Kind::SingleOption:
    {
        std::vector<std::string> names;
        for (size_t i = 0; i < input.options.size(); i++)
        {
            names.push_back(input.options[i].display);
            if (input.options[i].initial) control.option = i;
        }
        if (names.empty()) names.push_back("-");
        std::weak_ptr<Session> weak = session;
        auto* option = new OptionButton(input.label, names,
            [weak, index]() -> size_t { auto s = weak.lock(); return s != nullptr ? s->controls[index].option : 0; },
            [weak, index](size_t value) { if (auto s = weak.lock()) s->controls[index].option = value; });
        screen->components.push_back(option);
        break;
    }
    case Input::Kind::NumberRange:
    {
        // The slider is whole numbers, so fractional ranges run in tenths, hundredths or thousandths.
        auto whole = [](double v) { return std::abs(v - std::round(v)) < 1e-9; };
        int32_t scale = 1;
        while (scale < 1000 && !(whole(input.start * scale) && whole(input.end * scale) && (input.step <= 0.0 || whole(input.step * scale)))) scale *= 10;
        control.scale = scale;
        int32_t low = static_cast<int32_t>(std::lround(input.start * scale));
        int32_t high = static_cast<int32_t>(std::lround(input.end * scale));
        if (high < low) std::swap(low, high);
        control.slider = std::clamp(static_cast<int32_t>(std::lround(input.initialNumber * scale)), low, high);
        std::weak_ptr<Session> weak = session;
        std::string baseLabel = input.label;
        bool fractional = scale > 1;
        auto* slider = new Slider(baseLabel, low, high,
            [weak, index]() -> int32_t { auto s = weak.lock(); return s != nullptr ? s->controls[index].slider : 0; },
            [weak, index, low, baseLabel, fractional](int32_t value)
            {
                auto s = weak.lock();
                if (s == nullptr) return;
                Control& c = s->controls[index];
                double step = c.input->step * c.scale;
                if (step >= 1.0) value = low + static_cast<int32_t>(std::lround(static_cast<double>(value - low) / step) * step);
                c.slider = value;
                // The track shows the scaled whole number; the label carries the real value of a fractional range.
                if (c.sliderComponent != nullptr && fractional) c.sliderComponent->SetLabel(baseLabel + ": " + FormatNumber(NumberValue(c)));
            });
        control.sliderComponent = slider;
        if (fractional) slider->SetLabel(baseLabel + ": " + FormatNumber(NumberValue(control)));
        screen->components.push_back(slider);
        break;
    }
    }
}

} // namespace

void ShowDialogScreen(Application* state, std::shared_ptr<const Dialog> dialog, Source source)
{
    if (dialog == nullptr) return;

    auto session = std::make_shared<Session>();
    session->state = state;
    session->dialog = dialog;
    session->source = source;
    session->screen = GUIController::CreateScreen(dialog->title.empty() ? "Dialog" : dialog->title, dialog->canCloseWithEscape);
    session->screen->columns = 1;

    for (const Dialogs::BodyElement& body : dialog->body)
    {
        std::string text = body.text;
        if (body.kind == Dialogs::BodyElement::Kind::Item && text.empty()) text = body.itemId;
        session->screen->components.push_back(new GUIComponent(GUIComponentType::TEXT, text));
    }

    session->controls.resize(dialog->inputs.size());
    for (size_t i = 0; i < dialog->inputs.size(); i++) session->controls[i].input = &dialog->inputs[i];
    for (size_t i = 0; i < dialog->inputs.size(); i++) AddInput(session, i);

    switch (dialog->type)
    {
    case Dialog::Type::Notice:
    case Dialog::Type::Confirmation:
    case Dialog::Type::MultiAction:
        for (const Dialogs::Button& button : dialog->buttons) AddActionButton(session, button, "?");
        break;
    case Dialog::Type::DialogList:
        for (const Dialogs::DialogRef& ref : dialog->dialogs)
        {
            std::shared_ptr<const Dialog> target = ref.dialog;
            if (target == nullptr && !ref.name.empty() && ref.name.front() != '#') target = DialogManager::Instance().FindByName(ref.name);
            if (target == nullptr) continue;
            Dialogs::Button button;
            button.label = target->externalTitle.empty() ? target->title : target->externalTitle;
            button.width = dialog->buttonWidth;
            button.action.kind = ActionKind::ShowDialog;
            button.action.dialog = target;
            AddActionButton(session, button, "?");
        }
        break;
    case Dialog::Type::ServerLinks:
        session->screen->components.push_back(new GUIComponent(GUIComponentType::TEXT, "This server has not shared any links."));
        break;
    }
    if (dialog->exit.has_value()) AddActionButton(session, *dialog->exit, "Back");
    else if (dialog->type == Dialog::Type::DialogList || dialog->type == Dialog::Type::ServerLinks)
    {
        Dialogs::Button back;
        back.label = "Back";
        AddActionButton(session, back, "Back");
    }

    active = session;
    GUIController::OpenScreen(session->screen);
    Fire(state, EventType::DIALOG_SHOWN, dialog->title, 0, static_cast<int32_t>(source));
}

void CloseDialogScreen(Application* state)
{
    (void)state;
    if (active != nullptr && GUIController::GetActiveScreen() == active->screen) GUIController::CloseScreen();
    active.reset();
}

void PollDialogs(Application* state)
{
    DialogManager::Pending request;
    while (DialogManager::Instance().TakePending(request))
    {
        if (request.kind == DialogManager::Pending::Kind::Show) ShowDialogScreen(state, request.dialog, request.source);
        else CloseDialogScreen(state);
    }
    // The player closed it with Escape, or another screen took over.
    if (active != nullptr && GUIController::GetActiveScreen() != active->screen) active.reset();
}

} // namespace Volcano::GUI
