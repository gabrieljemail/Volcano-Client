#include "Dialog.hpp"
#include <algorithm>
#include <stdexcept>
#include "../network/TextComponent.hpp"

namespace Volcano::Dialogs {

namespace {

using nlohmann::json;

std::string ShortName(const std::string& id)
{
    return id.rfind("minecraft:", 0) == 0 ? id.substr(10) : id;
}

std::string StringOf(const json& object, const char* key, const std::string& fallback = "")
{
    auto it = object.find(key);
    return it != object.end() && it->is_string() ? it->get<std::string>() : fallback;
}

int IntOf(const json& object, const char* key, int fallback)
{
    auto it = object.find(key);
    return it != object.end() && it->is_number() ? static_cast<int>(it->get<double>()) : fallback;
}

double NumberOf(const json& object, const char* key, double fallback)
{
    auto it = object.find(key);
    return it != object.end() && it->is_number() ? it->get<double>() : fallback;
}

// NBT writes booleans as bytes.
bool BoolOf(const json& object, const char* key, bool fallback)
{
    auto it = object.find(key);
    if (it == object.end()) return fallback;
    if (it->is_boolean()) return it->get<bool>();
    if (it->is_number()) return it->get<double>() != 0.0;
    return fallback;
}

std::string TextField(const json& object, const char* key, const std::string& fallback = "")
{
    auto it = object.find(key);
    return it == object.end() ? fallback : TextOf(*it);
}

Action ParseAction(const json& json_)
{
    Action action;
    if (!json_.is_object()) return action;
    std::string type = ShortName(StringOf(json_, "type"));
    if (type == "open_url") { action.kind = ActionKind::OpenUrl; action.value = StringOf(json_, "url"); }
    else if (type == "run_command") { action.kind = ActionKind::RunCommand; action.value = StringOf(json_, "command"); }
    else if (type == "suggest_command") { action.kind = ActionKind::SuggestCommand; action.value = StringOf(json_, "command"); }
    else if (type == "change_page") { action.kind = ActionKind::ChangePage; action.value = std::to_string(IntOf(json_, "page", 1)); }
    else if (type == "copy_to_clipboard") { action.kind = ActionKind::CopyToClipboard; action.value = StringOf(json_, "value"); }
    else if (type == "show_dialog")
    {
        action.kind = ActionKind::ShowDialog;
        auto it = json_.find("dialog");
        if (it != json_.end())
        {
            if (it->is_string()) action.dialogName = it->get<std::string>();
            else if (it->is_object()) action.dialog = ParseDialog(*it);
        }
    }
    else if (type == "custom")
    {
        action.kind = ActionKind::Custom;
        action.value = StringOf(json_, "id");
        auto it = json_.find("payload");
        if (it != json_.end()) action.payload = *it;
    }
    else if (type == "dynamic/run_command") { action.kind = ActionKind::DynamicRunCommand; action.value = StringOf(json_, "template"); }
    else if (type == "dynamic/custom")
    {
        action.kind = ActionKind::DynamicCustom;
        action.value = StringOf(json_, "id");
        auto it = json_.find("additions");
        if (it != json_.end()) action.payload = *it;
    }
    return action;
}

Button ParseButton(const json& json_, const std::string& defaultLabel)
{
    Button button;
    button.label = TextField(json_, "label", defaultLabel);
    button.tooltip = TextField(json_, "tooltip");
    button.width = std::clamp(IntOf(json_, "width", 150), 1, 1024);
    auto action = json_.find("action");
    if (action != json_.end()) button.action = ParseAction(*action);
    return button;
}

Input ParseInput(const json& json_)
{
    Input input;
    std::string type = ShortName(StringOf(json_, "type"));
    input.key = StringOf(json_, "key");
    input.label = TextField(json_, "label");
    input.labelVisible = BoolOf(json_, "label_visible", true);
    input.width = std::clamp(IntOf(json_, "width", 200), 1, 1024);
    if (type == "text")
    {
        input.kind = Input::Kind::Text;
        input.initialText = StringOf(json_, "initial");
        input.maxLength = std::clamp(IntOf(json_, "max_length", 32), 1, 4096);
    }
    else if (type == "boolean")
    {
        input.kind = Input::Kind::Boolean;
        input.initialBool = BoolOf(json_, "initial", false);
        input.onTrue = StringOf(json_, "on_true", "true");
        input.onFalse = StringOf(json_, "on_false", "false");
    }
    else if (type == "number_range")
    {
        input.kind = Input::Kind::NumberRange;
        input.start = NumberOf(json_, "start", 0.0);
        input.end = NumberOf(json_, "end", 1.0);
        input.step = NumberOf(json_, "step", 0.0);
        input.initialNumber = NumberOf(json_, "initial", input.start);
    }
    else if (type == "single_option")
    {
        input.kind = Input::Kind::SingleOption;
        auto options = json_.find("options");
        if (options != json_.end() && options->is_array())
        {
            for (const json& entry : *options)
            {
                OptionEntry option;
                if (entry.is_string())
                {
                    option.id = entry.get<std::string>();
                    option.display = option.id;
                }
                else if (entry.is_object())
                {
                    option.id = StringOf(entry, "id");
                    option.display = TextField(entry, "display", option.id);
                    option.initial = BoolOf(entry, "initial", false);
                }
                input.options.push_back(std::move(option));
            }
        }
    }
    else throw std::runtime_error("unknown dialog input type '" + type + "'");
    return input;
}

BodyElement ParseBody(const json& json_)
{
    BodyElement body;
    std::string type = ShortName(StringOf(json_, "type"));
    body.width = std::clamp(IntOf(json_, "width", 200), 1, 1024);
    if (type == "item")
    {
        body.kind = BodyElement::Kind::Item;
        auto item = json_.find("item");
        if (item != json_.end() && item->is_object()) body.itemId = StringOf(*item, "id");
        body.text = TextField(json_, "description");
    }
    else
    {
        body.text = TextField(json_, "contents");
    }
    return body;
}

} // namespace

json NbtToJson(const NBT::Tag& tag)
{
    using NBT::TagType;
    switch (tag.type)
    {
    case TagType::Byte: return static_cast<int>(std::get<int8_t>(tag.value));
    case TagType::Short: return static_cast<int>(std::get<int16_t>(tag.value));
    case TagType::Int: return std::get<int32_t>(tag.value);
    case TagType::Long: return std::get<int64_t>(tag.value);
    case TagType::Float: return static_cast<double>(std::get<float>(tag.value));
    case TagType::Double: return std::get<double>(tag.value);
    case TagType::String: return std::get<std::string>(tag.value);
    case TagType::ByteArray:
    {
        json array = json::array();
        for (int8_t v : std::get<std::vector<int8_t>>(tag.value)) array.push_back(static_cast<int>(v));
        return array;
    }
    case TagType::IntArray: return std::get<std::vector<int32_t>>(tag.value);
    case TagType::LongArray: return std::get<std::vector<int64_t>>(tag.value);
    case TagType::List:
    {
        json array = json::array();
        const auto& list = std::get<std::unique_ptr<NBT::TagList>>(tag.value);
        if (list) for (const NBT::Tag& element : list->elements) array.push_back(NbtToJson(element));
        return array;
    }
    case TagType::Compound:
    {
        json object = json::object();
        const auto& compound = std::get<std::unique_ptr<NBT::TagCompound>>(tag.value);
        if (compound) for (const auto& [name, child] : *compound) object[name] = NbtToJson(child);
        return object;
    }
    default: return nullptr;
    }
}

NBT::Tag JsonToTag(const json& json_)
{
    using NBT::Tag;
    using NBT::TagType;
    if (json_.is_string()) return Tag(TagType::String, json_.get<std::string>());
    if (json_.is_boolean()) return Tag(TagType::Byte, static_cast<int8_t>(json_.get<bool>() ? 1 : 0));
    if (json_.is_number_integer() || json_.is_number_unsigned())
    {
        int64_t value = json_.get<int64_t>();
        if (value >= INT32_MIN && value <= INT32_MAX) return Tag(TagType::Int, static_cast<int32_t>(value));
        return Tag(TagType::Long, value);
    }
    if (json_.is_number_float()) return Tag(TagType::Float, static_cast<float>(json_.get<double>()));
    if (json_.is_array())
    {
        auto list = std::make_unique<NBT::TagList>();
        for (const json& element : json_) list->elements.push_back(JsonToTag(element));
        list->elementType = list->elements.empty() ? TagType::End : list->elements.front().type;
        return Tag(TagType::List, std::move(list));
    }
    if (json_.is_object())
    {
        auto compound = std::make_unique<NBT::TagCompound>();
        for (auto it = json_.begin(); it != json_.end(); ++it) compound->emplace(it.key(), JsonToTag(it.value()));
        return Tag(TagType::Compound, std::move(compound));
    }
    return Tag(TagType::String, std::string());
}

std::string TextOf(const json& component)
{
    if (component.is_null()) return "";
    return PlainText(ParseTextComponent(JsonToTag(component)));
}

std::shared_ptr<const Dialog> ParseDialog(const json& json_)
{
    if (!json_.is_object()) throw std::runtime_error("a dialog must be an object");
    auto dialog = std::make_shared<Dialog>();
    std::string type = ShortName(StringOf(json_, "type"));

    dialog->title = TextField(json_, "title");
    dialog->externalTitle = TextField(json_, "external_title");
    dialog->canCloseWithEscape = BoolOf(json_, "can_close_with_escape", true);
    dialog->pause = BoolOf(json_, "pause", true);
    std::string after = ShortName(StringOf(json_, "after_action", "close"));
    dialog->afterAction = after == "none" ? AfterAction::None : after == "wait_for_response" ? AfterAction::WaitForResponse : AfterAction::Close;

    auto body = json_.find("body");
    if (body != json_.end())
    {
        if (body->is_array()) for (const json& element : *body) dialog->body.push_back(ParseBody(element));
        else if (body->is_object()) dialog->body.push_back(ParseBody(*body));
    }
    auto inputs = json_.find("inputs");
    if (inputs != json_.end() && inputs->is_array())
    {
        for (const json& element : *inputs) dialog->inputs.push_back(ParseInput(element));
    }

    dialog->columns = std::clamp(IntOf(json_, "columns", 2), 1, 16);
    dialog->buttonWidth = std::clamp(IntOf(json_, "button_width", 150), 1, 1024);
    auto exit = json_.find("exit_action");
    if (exit != json_.end() && exit->is_object()) dialog->exit = ParseButton(*exit, "Back");

    if (type == "notice")
    {
        dialog->type = Dialog::Type::Notice;
        auto action = json_.find("action");
        dialog->buttons.push_back(action != json_.end() && action->is_object() ? ParseButton(*action, "OK") : Button{ "OK", "", 150, {} });
    }
    else if (type == "confirmation")
    {
        dialog->type = Dialog::Type::Confirmation;
        auto yes = json_.find("yes");
        auto no = json_.find("no");
        dialog->buttons.push_back(yes != json_.end() ? ParseButton(*yes, "Yes") : Button{ "Yes", "", 150, {} });
        dialog->buttons.push_back(no != json_.end() ? ParseButton(*no, "No") : Button{ "No", "", 150, {} });
    }
    else if (type == "multi_action")
    {
        dialog->type = Dialog::Type::MultiAction;
        auto actions = json_.find("actions");
        if (actions != json_.end() && actions->is_array())
        {
            for (const json& element : *actions) dialog->buttons.push_back(ParseButton(element, ""));
        }
    }
    else if (type == "server_links")
    {
        dialog->type = Dialog::Type::ServerLinks;
    }
    else if (type == "dialog_list")
    {
        dialog->type = Dialog::Type::DialogList;
        auto list = json_.find("dialogs");
        if (list != json_.end())
        {
            auto add = [&](const json& entry)
            {
                DialogRef ref;
                if (entry.is_string()) ref.name = entry.get<std::string>();
                else if (entry.is_object()) ref.dialog = ParseDialog(entry);
                dialog->dialogs.push_back(std::move(ref));
            };
            if (list->is_array()) for (const json& entry : *list) add(entry);
            else add(*list);
        }
    }
    else throw std::runtime_error("unknown dialog type '" + type + "'");

    return dialog;
}

} // namespace Volcano::Dialogs
