#include "TextComponent.hpp"
#include "Logger.hpp"
#include "resources/ResourceManager.hpp"
#include "../dialog/Dialog.hpp"
#include <nlohmann/json.hpp>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace Volcano {

namespace {

using LangMap = std::unordered_map<std::string, std::string>;

// The pack's flat key->format-string dictionary, used to turn a "translate"
// component's key (e.g. "gameMode.changed") into real text. Loaded lazily and
// swapped whole by ReloadLang(); readers (the network thread) keep a shared
// reference, so a reload never pulls the map out from under them.
std::mutex g_langMutex;
std::shared_ptr<const LangMap> g_lang;

std::shared_ptr<const LangMap> LoadLang()
{
    auto result = std::make_shared<LangMap>();
    auto bytes = ResourceManager::Instance().ReadBytes("assets/minecraft/lang/en_us.json");
    if (!bytes) {
        Log::Error("TextComponent: couldn't open en_us.json - translation keys will show raw.");
        return result;
    }
    try {
        nlohmann::json j = nlohmann::json::parse(bytes->begin(), bytes->end());
        for (const auto& [key, value] : j.items())
            if (value.is_string()) (*result)[key] = value.get<std::string>();
    } catch (const std::exception& e) {
        Log::Error(std::string("[ERROR] TextComponent: failed to parse en_us.json: ") + e.what());
    }
    return result;
}

std::shared_ptr<const LangMap> Lang()
{
    std::lock_guard<std::mutex> lock(g_langMutex);
    if (!g_lang) g_lang = LoadLang();
    return g_lang;
}

// VOLCANO_DEBUG_CHAT=1 dumps every incoming text component as JSON, for
// diagnosing what a server (or ViaVersion) actually sends.
bool DebugChatComponents()
{
    static const bool enabled = std::getenv("VOLCANO_DEBUG_CHAT") != nullptr;
    return enabled;
}

// What a component passes down to its children: they inherit everything unless they set it themselves.
struct Style {
    uint32_t color = 0xFFFFFFu;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strikethrough = false;
    std::shared_ptr<const ChatClick> click;
    std::shared_ptr<const ChatHover> hover;
};

ChatSegment Make(const std::string& text, const Style& style)
{
    ChatSegment segment;
    segment.text = text;
    segment.colorRGB = style.color;
    segment.bold = style.bold;
    segment.italic = style.italic;
    segment.underline = style.underline;
    segment.strikethrough = style.strikethrough;
    segment.click = style.click;
    segment.hover = style.hover;
    return segment;
}

// Expands a lang format string's Java-style %s / %1$s / %% placeholders,
// substituting each already-flattened "with" argument in order (plain %s)
// or by explicit 1-based index (%1$s, %2$s, ...)
void FormatTranslation(const std::string& format, const std::vector<std::vector<ChatSegment>>& args,
        const Style& style, std::vector<ChatSegment>& out)
{
    std::string literal;
    size_t implicitIndex = 0;
    auto flushLiteral = [&]() {
        if (!literal.empty()) { out.push_back(Make(literal, style)); literal.clear(); }
    };

    for (size_t i = 0; i < format.size(); i++) {
        if (format[i] != '%' || i + 1 >= format.size()) { literal += format[i]; continue; }

        size_t j = i + 1, numStart = j;
        while (j < format.size() && std::isdigit(static_cast<unsigned char>(format[j]))) j++;

        bool hasExplicitIndex = false;
        size_t explicitIndex = 0;
        if (j > numStart && j < format.size() && format[j] == '$') {
            hasExplicitIndex = true;
            explicitIndex = static_cast<size_t>(std::stoul(format.substr(numStart, j - numStart)));
            j++;
        }

        if (j < format.size() && format[j] == 's') {
            size_t argIndex = hasExplicitIndex ? explicitIndex - 1 : implicitIndex++;
            flushLiteral();
            if (argIndex < args.size())
                out.insert(out.end(), args[argIndex].begin(), args[argIndex].end());
            i = j;
        } else if (!hasExplicitIndex && j < format.size() && format[j] == '%') {
            literal += '%';
            i = j;
        } else {
            literal += format[i]; // Unrecognized specifier
        }
    }
    flushLiteral();
}

const std::unordered_map<std::string, uint32_t>& NamedColors()
{
    // The 16 legacy Minecraft chat colors, keyed by their component "color" name.
    static const std::unordered_map<std::string, uint32_t> colors = {
        {"black", 0x000000}, {"dark_blue", 0x0000AA}, {"dark_green", 0x00AA00},
        {"dark_aqua", 0x00AAAA}, {"dark_red", 0xAA0000}, {"dark_purple", 0xAA00AA},
        {"gold", 0xFFAA00}, {"gray", 0xAAAAAA}, {"dark_gray", 0x555555},
        {"blue", 0x5555FF}, {"green", 0x55FF55}, {"aqua", 0x55FFFF},
        {"red", 0xFF5555}, {"light_purple", 0xFF55FF}, {"yellow", 0xFFFF55},
        {"white", 0xFFFFFF},
    };
    return colors;
}

uint32_t ResolveColor(const std::string& value, uint32_t inherited)
{
    if (!value.empty() && value[0] == '#')
    {
        try { return static_cast<uint32_t>(std::stoul(value.substr(1), nullptr, 16)); }
        catch (const std::exception&) { return inherited; }
    }

    const auto& colors = NamedColors();
    auto it = colors.find(value);
    return it != colors.end() ? it->second : inherited;
}

// Adds `text` as segments, turning legacy "section sign + code" sequences into styles: 0-9 and a-f pick a color (and,
// as in vanilla, clear the other formatting), l, o, n and m turn on bold, italic, underline and strikethrough, r goes back
// to the inherited style, and k (obfuscated) is swallowed.
void AddLegacyText(const std::string& text, const Style& inherited, std::vector<ChatSegment>& out)
{
    static const char* digits = "0123456789abcdef";
    static const uint32_t legacy[16] = { 0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xFFAA00, 0xAAAAAA,
        0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF };

    Style style = inherited;
    std::string run;
    auto flush = [&]()
    {
        if (!run.empty()) out.push_back(Make(run, style));
        run.clear();
    };

    for (size_t i = 0; i < text.size(); i++)
    {
        bool sign = static_cast<unsigned char>(text[i]) == 0xC2 && i + 2 < text.size()
            && static_cast<unsigned char>(text[i + 1]) == 0xA7;
        if (!sign)
        {
            run += text[i];
            continue;
        }

        char code = static_cast<char>(std::tolower(static_cast<unsigned char>(text[i + 2])));
        const char* found = code != '\0' ? std::strchr(digits, code) : nullptr;
        flush();
        if (found != nullptr)
        {
            style.color = legacy[found - digits];
            style.bold = style.italic = style.underline = style.strikethrough = false;
        }
        else if (code == 'l') style.bold = true;
        else if (code == 'o') style.italic = true;
        else if (code == 'n') style.underline = true;
        else if (code == 'm') style.strikethrough = true;
        else if (code == 'r') style = inherited;
        i += 2; // The sign (two bytes) and its code; whatever follows is plain text.
    }
    flush();
}

const NBT::Tag* Find(const NBT::TagCompound& compound, const char* key)
{
    auto it = compound.find(key);
    return it != compound.end() ? &it->second : nullptr;
}

std::string StringOf(const NBT::TagCompound& compound, const char* key)
{
    const NBT::Tag* tag = Find(compound, key);
    return tag != nullptr && tag->type == NBT::TagType::String ? std::get<std::string>(tag->value) : std::string();
}

// A boolean style flag: sent as a byte, absent when the component leaves it to its parent.
void ApplyFlag(const NBT::TagCompound& compound, const char* key, bool& flag)
{
    const NBT::Tag* tag = Find(compound, key);
    if (tag != nullptr && tag->type == NBT::TagType::Byte) flag = std::get<int8_t>(tag->value) != 0;
}

void Flatten(const NBT::Tag& tag, const Style& inherited, std::vector<ChatSegment>& out);

std::shared_ptr<const ChatClick> ParseClick(const NBT::TagCompound& event)
{
    std::string action = StringOf(event, "action");
    auto click = std::make_shared<ChatClick>();
    if (action == "open_url") { click->kind = ChatClick::Kind::OpenUrl; click->value = StringOf(event, "url"); }
    else if (action == "run_command") { click->kind = ChatClick::Kind::RunCommand; click->value = StringOf(event, "command"); }
    else if (action == "suggest_command") { click->kind = ChatClick::Kind::SuggestCommand; click->value = StringOf(event, "command"); }
    else if (action == "copy_to_clipboard") { click->kind = ChatClick::Kind::CopyToClipboard; click->value = StringOf(event, "value"); }
    else if (action == "change_page")
    {
        click->kind = ChatClick::Kind::ChangePage;
        const NBT::Tag* page = Find(event, "page");
        if (page != nullptr && page->type == NBT::TagType::Int) click->value = std::to_string(std::get<int32_t>(page->value));
        else return nullptr;
    }
    else return nullptr; // show_dialog, custom: not something chat can do.
    return click->value.empty() ? nullptr : click;
}

// The name a registry id shows as: its lang entry under `prefix` ("item.minecraft.stone"), or the id itself.
std::string TranslatedId(const std::string& id, std::initializer_list<const char*> prefixes)
{
    std::string path = id.rfind("minecraft:", 0) == 0 ? id.substr(10) : id;
    if (path.find(':') == std::string::npos)
    {
        std::shared_ptr<const LangMap> lang = Lang();
        for (const char* prefix : prefixes)
        {
            auto it = lang->find(std::string(prefix) + ".minecraft." + path);
            if (it != lang->end()) return it->second;
        }
    }
    return id;
}

const NBT::Tag* FindComponent(const NBT::TagCompound& components, const char* name)
{
    if (const NBT::Tag* tag = Find(components, (std::string("minecraft:") + name).c_str())) return tag;
    return Find(components, name);
}

std::shared_ptr<const ChatHover> ParseHover(const NBT::TagCompound& event)
{
    std::string action = StringOf(event, "action");
    auto hover = std::make_shared<ChatHover>();
    Style plain;

    if (action == "show_text")
    {
        if (const NBT::Tag* value = Find(event, "value")) Flatten(*value, plain, hover->text);
    }
    else if (action == "show_item")
    {
        std::string id = StringOf(event, "id");
        const NBT::Tag* count = Find(event, "count");
        int32_t amount = count != nullptr && count->type == NBT::TagType::Int ? std::get<int32_t>(count->value) : 1;

        std::vector<ChatSegment> name;
        const NBT::Tag* components = Find(event, "components");
        const NBT::TagCompound* patch = components != nullptr && components->type == NBT::TagType::Compound
            ? std::get<std::unique_ptr<NBT::TagCompound>>(components->value).get() : nullptr;
        if (patch != nullptr)
        {
            for (const char* key : { "custom_name", "item_name" })
            {
                if (const NBT::Tag* named = FindComponent(*patch, key)) Flatten(*named, plain, name);
                if (!name.empty()) break;
            }
        }
        if (name.empty()) name.push_back(Make(TranslatedId(id, { "item", "block" }), plain));
        for (ChatSegment& segment : name) hover->text.push_back(std::move(segment));
        if (amount > 1) hover->text.push_back(Make(" x" + std::to_string(amount), Style{ 0xAAAAAAu }));

        if (patch != nullptr)
        {
            const NBT::Tag* lore = FindComponent(*patch, "lore");
            if (lore != nullptr && lore->type == NBT::TagType::List)
            {
                Style purple{ 0xAA00AAu };
                for (const NBT::Tag& line : std::get<std::unique_ptr<NBT::TagList>>(lore->value)->elements)
                {
                    hover->text.push_back(Make("\n", purple));
                    Flatten(line, purple, hover->text);
                }
            }
        }
    }
    else if (action == "show_entity")
    {
        std::string type = TranslatedId(StringOf(event, "id"), { "entity" });
        std::vector<ChatSegment> name;
        if (const NBT::Tag* named = Find(event, "name")) Flatten(*named, plain, name);
        if (name.empty()) name.push_back(Make(type, plain));
        for (ChatSegment& segment : name) hover->text.push_back(std::move(segment));
        hover->text.push_back(Make("\nType: " + type, Style{ 0xAAAAAAu }));
    }
    else return nullptr;

    return hover->text.empty() ? nullptr : hover;
}

void Flatten(const NBT::Tag& tag, const Style& inherited, std::vector<ChatSegment>& out)
{
    using namespace NBT;

    switch (tag.type)
    {
        case TagType::String:
            AddLegacyText(std::get<std::string>(tag.value), inherited, out);
            return;

        case TagType::List: {
            const TagList& list = *std::get<std::unique_ptr<TagList>>(tag.value);
            for (const Tag& element : list.elements) Flatten(element, inherited, out);
            return;
        }

        case TagType::Compound: {
            const TagCompound& compound = *std::get<std::unique_ptr<TagCompound>>(tag.value);

            // An NBT list holds one tag type, so when a list mixes plain values with styled components (a translate's
            // "with": a name, a coordinates component and a distance, say) vanilla wraps each plain value as
            // {"": value} (NbtOps' wrapper marker). Without this unwrap those arguments come out blank.
            if (auto wrapped = compound.find(""); wrapped != compound.end())
            {
                Flatten(wrapped->second, inherited, out);
                return;
            }

            Style style = inherited;
            if (auto it = compound.find("color"); it != compound.end() && it->second.type == TagType::String)
                style.color = ResolveColor(std::get<std::string>(it->second.value), inherited.color);
            ApplyFlag(compound, "bold", style.bold);
            ApplyFlag(compound, "italic", style.italic);
            ApplyFlag(compound, "underlined", style.underline);
            ApplyFlag(compound, "strikethrough", style.strikethrough);
            if (const Tag* click = Find(compound, "click_event"); click != nullptr && click->type == TagType::Compound)
                style.click = ParseClick(*std::get<std::unique_ptr<TagCompound>>(click->value));
            if (const Tag* hover = Find(compound, "hover_event"); hover != nullptr && hover->type == TagType::Compound)
                style.hover = ParseHover(*std::get<std::unique_ptr<TagCompound>>(hover->value));

            if (auto it = compound.find("text"); it != compound.end() && it->second.type == TagType::String)
                AddLegacyText(std::get<std::string>(it->second.value), style, out);
            else if (auto it = compound.find("translate"); it != compound.end() && it->second.type == TagType::String)
            {
                const std::string& key = std::get<std::string>(it->second.value);

                std::vector<std::vector<ChatSegment>> args;
                if (auto withIt = compound.find("with"); withIt != compound.end() && withIt->second.type == TagType::List)
                {
                    const TagList& withList = *std::get<std::unique_ptr<TagList>>(withIt->second.value);
                    for (const Tag& element : withList.elements)
                    {
                        std::vector<ChatSegment> argSegments;
                        Flatten(element, style, argSegments);
                        args.push_back(std::move(argSegments));
                    }
                }

                std::shared_ptr<const LangMap> lang = Lang();
                if (auto langIt = lang->find(key); langIt != lang->end())
                    FormatTranslation(langIt->second, args, style, out);
                else if (auto fallbackIt = compound.find("fallback"); fallbackIt != compound.end() && fallbackIt->second.type == TagType::String)
                    FormatTranslation(std::get<std::string>(fallbackIt->second.value), args, style, out); // What the sender wants shown for a key this client doesn't know.
                else
                    out.push_back(Make(key, style)); // Unknown key
            }
            else if (auto it = compound.find("selector"); it != compound.end() && it->second.type == TagType::String)
                AddLegacyText(std::get<std::string>(it->second.value), style, out); // The server resolves selectors for most senders; otherwise show the selector itself.
            else if (auto it = compound.find("score"); it != compound.end() && it->second.type == TagType::Compound)
            {
                // A score is resolved by the server; "value" is there when it was.
                const TagCompound& score = *std::get<std::unique_ptr<TagCompound>>(it->second.value);
                if (auto valueIt = score.find("value"); valueIt != score.end()) Flatten(valueIt->second, style, out);
            }

            if (auto it = compound.find("extra"); it != compound.end())
                Flatten(it->second, style, out);
            return;
        }

        // Raw numbers legitimately appear as "with" array entries (teleport
        // coordinates, scores, ...) - sent as bare NBT numbers, not wrapped
        // in a {"text": ...} component. Dropping these (the previous
        // behavior) is what left commands.teleport.success's coordinates
        // blank ("Teleported VoidDev to , ,").
        case TagType::Byte:
            out.push_back(Make(std::to_string(std::get<int8_t>(tag.value)), inherited));
            return;
        case TagType::Short:
            out.push_back(Make(std::to_string(std::get<int16_t>(tag.value)), inherited));
            return;
        case TagType::Int:
            out.push_back(Make(std::to_string(std::get<int32_t>(tag.value)), inherited));
            return;
        case TagType::Long:
            out.push_back(Make(std::to_string(std::get<int64_t>(tag.value)), inherited));
            return;
        case TagType::Float: {
            std::ostringstream oss;
            oss.precision(2);
            oss << std::fixed << std::get<float>(tag.value);
            out.push_back(Make(oss.str(), inherited));
            return;
        }
        case TagType::Double: {
            std::ostringstream oss;
            oss.precision(2);
            oss << std::fixed << std::get<double>(tag.value);
            out.push_back(Make(oss.str(), inherited));
            return;
        }

        default:
            return; // Booleans/End/array types don't appear as real-world component nodes.
    }
}

} // namespace

void ReloadLang()
{
    std::shared_ptr<const LangMap> fresh = LoadLang();
    std::lock_guard<std::mutex> lock(g_langMutex);
    g_lang = std::move(fresh);
}

uint32_t ResolveColorName(const std::string& name, uint32_t fallback)
{
    return ResolveColor(name, fallback);
}

std::vector<ChatSegment> Translate(const std::string& key, const std::vector<std::vector<ChatSegment>>& args,
    uint32_t color, bool italic)
{
    Style style;
    style.color = color;
    style.italic = italic;

    std::vector<std::vector<ChatSegment>> styled = args;
    for (std::vector<ChatSegment>& arg : styled) {
        for (ChatSegment& segment : arg) {
            if (segment.colorRGB == 0xFFFFFFu) segment.colorRGB = color;
            if (italic) segment.italic = true;
        }
    }

    std::vector<ChatSegment> out;
    std::shared_ptr<const LangMap> lang = Lang();
    if (auto it = lang->find(key); it != lang->end()) FormatTranslation(it->second, styled, style, out);
    else out.push_back(Make(key, style));
    return out;
}

std::vector<ChatSegment> ParseTextComponent(const NBT::Tag& tag)
{
    std::vector<ChatSegment> segments;
    Flatten(tag, Style{}, segments);
    return segments;
}

std::vector<ChatSegment> ReadTextComponent(PacketReader& reader)
{
    auto type = static_cast<NBT::TagType>(reader.ReadByte());
    if (type == NBT::TagType::End) return {};

    // Network NBT (used for packet fields like this one) omits the tag
    // name that file NBT always carries
    std::string buffer(reinterpret_cast<const char*>(reader.Cursor()), reader.Remaining());
    std::istringstream stream(buffer, std::ios::binary);
    NBT::TagValue value = NBT::ReadPayload(stream, type);
    reader.Skip(static_cast<size_t>(stream.tellg()));

    NBT::Tag tag{ type, std::move(value) };
    if (DebugChatComponents())
    {
        try
        {
            std::string dump = Dialogs::NbtToJson(tag).dump();
            if (dump.size() > 4000) dump.resize(4000);
            Log::Info("[CHATDBG] component: " + dump);
        }
        catch (...)
        {
        }
    }
    return ParseTextComponent(tag);
}

std::string PlainText(const std::vector<ChatSegment>& segments)
{
    std::string result;
    for (const ChatSegment& segment : segments) result += segment.text;
    return result;
}

} // namespace Volcano
