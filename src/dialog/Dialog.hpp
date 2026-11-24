#pragma once
#ifndef VOLCANO_DIALOG_H
#define VOLCANO_DIALOG_H

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "../network/NBT.hpp"

namespace Volcano::Dialogs {

// The data model of vanilla's dialogs (the minecraft:dialog registry and the Show Dialog packets), read from the same
// JSON/NBT shape: https://minecraft.wiki/w/Dialog. Text is kept as plain strings (translations resolved, styling
// dropped). The mod API takes dialogs in this same JSON shape.

struct Dialog;

enum class ActionKind : uint8_t {
    None,
    OpenUrl,
    RunCommand,
    SuggestCommand,
    ChangePage,
    CopyToClipboard,
    ShowDialog,
    Custom,
    DynamicRunCommand, // `value` is a template with $(key) holes filled from the inputs.
    DynamicCustom,     // `payload` holds extra fields; the inputs are added to them.
};

struct Action {
    ActionKind kind = ActionKind::None;
    std::string value;   // URL, command, template, clipboard text, or the custom action's id.
    nlohmann::json payload;           // Custom: the payload (null for none). DynamicCustom: the extra compound.
    std::string dialogName;           // ShowDialog by registry name ("minecraft:quick_actions")...
    std::shared_ptr<const Dialog> dialog; // ...or inline.
};

struct Button {
    std::string label;
    std::string tooltip;
    int width = 150;
    Action action;
};

struct BodyElement {
    enum class Kind : uint8_t { Message, Item } kind = Kind::Message;
    std::string text;      // The message, or the item's description.
    int width = 200;
    std::string itemId;    // Item bodies only ("minecraft:apple"); drawn as its description.
};

struct OptionEntry {
    std::string id;
    std::string display;
    bool initial = false;
};

struct Input {
    enum class Kind : uint8_t { Text, Boolean, NumberRange, SingleOption } kind = Kind::Text;
    std::string key;
    std::string label;
    bool labelVisible = true;
    int width = 200;
    // Text
    std::string initialText;
    int maxLength = 32;
    // Boolean
    bool initialBool = false;
    std::string onTrue = "true";   // What the template/payload gets for each state.
    std::string onFalse = "false";
    // NumberRange
    double start = 0.0;
    double end = 1.0;
    double step = 0.0;     // 0: continuous.
    double initialNumber = 0.0;
    // SingleOption
    std::vector<OptionEntry> options;
};

enum class AfterAction : uint8_t { Close, None, WaitForResponse };

struct DialogRef {
    std::string name;                       // A registry name, or empty when inline.
    std::shared_ptr<const Dialog> dialog;
};

struct Dialog {
    enum class Type : uint8_t { Notice, Confirmation, MultiAction, ServerLinks, DialogList } type = Type::Notice;
    std::string title;
    std::string externalTitle;
    std::vector<BodyElement> body;
    std::vector<Input> inputs;
    bool canCloseWithEscape = true;
    bool pause = true;
    AfterAction afterAction = AfterAction::Close;

    // Notice: one button. Confirmation: yes, no. MultiAction: the actions.
    std::vector<Button> buttons;
    std::optional<Button> exit;       // Multi action, dialog list and server links.
    int columns = 2;
    int buttonWidth = 150;
    std::vector<DialogRef> dialogs;   // Dialog list.
};

// NBT <-> JSON, so one parser serves the packet NBT, the data pack JSON and mod-supplied JSON.
nlohmann::json NbtToJson(const NBT::Tag& tag);
NBT::Tag JsonToTag(const nlohmann::json& json);

// Plain text of a text component in JSON/NBT form (a string, an object, or a list).
std::string TextOf(const nlohmann::json& component);

// Reads a dialog from its JSON form. Throws std::runtime_error when it isn't one.
std::shared_ptr<const Dialog> ParseDialog(const nlohmann::json& json);

} // namespace Volcano::Dialogs

#endif
