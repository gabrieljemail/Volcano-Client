// The toasts' look is ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/interface/advancements/mod.rs and crates/horizon-client/src/toasts.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#include "ToastOverlay.hpp"
#include <algorithm>
#include <cmath>
#include <iterator>
#include "../../audio/ServerSounds.hpp"
#include "ControlRenderer.hpp"
#include "GUIController.hpp"
#include "Logger.hpp"
#include "PincelSprite.hpp"
#include "TextWrap.hpp"

namespace Volcano::GUI {

namespace {

using namespace ToastRules;

constexpr const char* SPRITES = "assets/minecraft/textures/gui/sprites/toast/";
constexpr uint32_t LABEL_COLOR = 0xFFFF00u;
constexpr uint32_t CHALLENGE_COLOR = 0xFF88FFu;
constexpr uint32_t RECIPE_TITLE_COLOR = 0x500050u;
constexpr uint32_t RECIPE_TEXT_COLOR = 0x000000u;

// Vanilla places text by the top of its capitals, which are this far down in one of Pincel's lines.
constexpr int TEXT_TOP = 3;
constexpr int TITLE_LINE = 9;
constexpr int TEXT_LEFT = 30;
constexpr int SYSTEM_LEFT = 18;

std::vector<Pincel::TextSpan> ToSpans(const std::vector<ChatSegment>& text)
{
    std::vector<Pincel::TextSpan> spans;
    for (const ChatSegment& segment : text)
    {
        Pincel::TextSpan span;
        span.text = segment.text;
        span.color = Pincel::Color{ static_cast<uint8_t>(segment.colorRGB >> 16), static_cast<uint8_t>(segment.colorRGB >> 8),
            static_cast<uint8_t>(segment.colorRGB) };
        if (segment.bold) span.weight = 700;
        if (segment.italic) span.style = Pincel::FontStyle::Italic;
        span.underline = segment.underline;
        span.strikethrough = segment.strikethrough;
        spans.push_back(std::move(span));
    }
    return spans;
}

// `top` is that of the capitals.
void SetTop(Pincel::Element element, int top, int left = 0)
{
    Pincel::Insets insets;
    insets.top = top - TEXT_TOP;
    insets.left = left;
    element.SetPosition(Pincel::Position::Absolute).SetInsets(insets);
}

// The system toast's background at any size: vanilla's nine-slice, its middles tiled.
Sprite SystemBackground(int width, int height, int art)
{
    constexpr int SOURCE_WIDTH = 160, SOURCE_HEIGHT = 64;
    const Sprite source = Sprite::Cached(std::string(SPRITES) + "system.png")
        .Region(SOURCE_WIDTH, SOURCE_HEIGHT, 0, 0, SOURCE_WIDTH, SOURCE_HEIGHT, art);
    Sprite result;
    if (source.IsEmpty()) return result;

    // Where a pixel of the target comes from on one axis.
    auto from = [art](int at, int size, int sourceSize, int before, int after)
    {
        before = std::min(before, size / 2) * art;
        after = std::min(after, size / 2) * art;
        size *= art;
        sourceSize *= art;
        if (at < before) return at;
        if (at >= size - after) return sourceSize - (size - at);
        return before + (at - before) % (sourceSize - before - after);
    };

    result.width = width * art;
    result.height = height * art;
    result.rgba.resize(static_cast<size_t>(result.width) * result.height * 4);
    for (int y = 0; y < result.height; y++)
    {
        const int sourceY = from(y, height, SOURCE_HEIGHT, 30, 4);
        for (int x = 0; x < result.width; x++)
        {
            const int sourceX = from(x, width, SOURCE_WIDTH, 17, 4);
            std::copy_n(source.rgba.data() + (static_cast<size_t>(sourceY) * source.width + sourceX) * 4, 4,
                result.rgba.data() + (static_cast<size_t>(y) * result.width + x) * 4);
        }
    }
    return result;
}

} // namespace

// ---- Text widths ----

int CharacterWidths::Measure(const std::string& characters, bool bold)
{
    if (canvas == nullptr)
    {
        canvas = std::make_unique<Pincel::Canvas>();
        canvas->SetSize(4096, 64);
        canvas->Root().SetFontFamily(ControlRenderer::UiFont()).SetFontSize(8);
        text = canvas->Root().AddRichText({});
    }
    Pincel::TextSpan span;
    span.text = characters;
    if (bold) span.weight = 700;
    text->SetSpans({ span });
    canvas->DrawCommands();
    return text->GetRect().w;
}

float CharacterWidths::Of(const std::string& character, bool bold)
{
    std::string key = (bold ? "*" : "") + character;
    if (auto found = known.find(key); found != known.end()) return found->second;

    // Between two others, so that a space counts; four times over, for widths that aren't whole.
    std::string repeated = "|";
    for (int i = 0; i < 4; i++) repeated += character;
    const float width = static_cast<float>(Measure(repeated + "|", bold) - Measure("||", bold)) / 4.0f;
    known[key] = width;
    return width;
}

// ---- Toasts ----

void ToastOverlay::Bind(Pincel::Canvas& canvas)
{
    slots.clear();
    for (int i = 0; i < SLOT_COUNT; i++)
    {
        const std::string id = "toast" + std::to_string(i);
        auto root = canvas.Find(id), background = canvas.Find(id + "Art"), label = canvas.Find(id + "Label"),
             title = canvas.Find(id + "Title"), rows = canvas.Find(id + "Rows"), station = canvas.Find(id + "Station"),
             icon = canvas.Find(id + "Icon");
        if (!root || !background || !label || !title || !rows || !station || !icon)
        {
            Log::Error("ToastOverlay: layouts/overlay/Toasts.xml is missing a part of " + id + "; no toasts are shown");
            slots.clear();
            return;
        }
        root->SetVisible(false);
        slots.push_back({ *root, *background, *label, *title, *rows, *station, *icon });
    }
    for (Toast& toast : toasts) toast.dirty = true;
}

void ToastOverlay::Take(ToastEvent event)
{
    using Kind = ToastEvent::Kind;
    if (event.kind == Kind::Clear)
    {
        toasts.clear();
        return;
    }

    // Recipes join the recipe toast, and a system toast replaces the text of the one with its id.
    auto existing = std::find_if(toasts.begin(), toasts.end(), [&](const Toast& toast)
    {
        if (event.kind == Kind::Recipe) return toast.content.kind == Kind::Recipe;
        if (event.kind == Kind::Advancement || event.id.empty()) return false;
        return toast.content.kind == Kind::System && toast.content.id == event.id && !toast.timer.hidden;
    });
    if (event.kind == Kind::HideSystem)
    {
        if (existing != toasts.end()) existing->timer.hidden = true;
        return;
    }

    const bool isNew = existing == toasts.end();
    if (isNew)
    {
        toasts.emplace_back();
        existing = std::prev(toasts.end());
    }
    Toast& toast = *existing;
    if (event.kind == Kind::Recipe) toast.recipes.emplace_back(event.station, event.icon);
    if (event.kind == Kind::System) toast.timer.displayMs = event.displayMs;
    toast.content = std::move(event);
    toast.timer.Restart();
    toast.dirty = true;
    Measure(toast);
}

void ToastOverlay::Measure(Toast& toast)
{
    auto widthOf = [this](const std::string& character, bool bold) { return widths.Of(character, bold); };
    if (toast.content.kind == ToastEvent::Kind::Advancement)
    {
        toast.titleRows = WrapText(toast.content.title, TITLE_WRAP, widthOf);
        return;
    }
    if (toast.content.kind != ToastEvent::Kind::System) return;

    toast.titleRows = WrapText(toast.content.title, SYSTEM_WRAP, widthOf);
    toast.messageRows = WrapText(toast.content.message, SYSTEM_WRAP, widthOf);
    float widest = toast.titleRows.empty() && toast.messageRows.empty() ? static_cast<float>(SYSTEM_WRAP) : 0.0f;
    for (const auto& row : toast.titleRows) widest = std::max(widest, TextWidth(row, widthOf));
    for (const auto& row : toast.messageRows) widest = std::max(widest, TextWidth(row, widthOf));
    toast.width = SystemWidth(widest);
    toast.height = SystemHeight(static_cast<int>(toast.titleRows.size()), static_cast<int>(toast.messageRows.size()));
    // A toast that is up keeps the slots it has.
    if (toast.slot < 0) toast.slotCount = std::min(SlotsFor(toast.height), SLOT_COUNT);
}

void ToastOverlay::Advance(int64_t now)
{
    bool played = false;
    for (auto toast = toasts.begin(); toast != toasts.end();)
    {
        if (toast->slot < 0)
        {
            ++toast;
            continue;
        }
        ToastSlide::Step step = toast->slide.Update(now, [&](int64_t fullyFor) { return toast->timer.WantsShow(fullyFor); });
        if (step.finished)
        {
            toast = toasts.erase(toast);
            continue;
        }
        // Several moving at once make one sound.
        if (step.switched.has_value() && !std::exchange(played, true)) PlaySound(*step.switched ? "ui.toast.in" : "ui.toast.out");
        ++toast;
    }
}

void ToastOverlay::Admit()
{
    uint32_t used = 0;
    for (const Toast& toast : toasts)
    {
        if (toast.slot >= 0) used |= ((1u << toast.slotCount) - 1u) << toast.slot;
    }

    bool challenge = false;
    for (Toast& toast : toasts)
    {
        if (toast.slot >= 0) continue;
        toast.slot = FreeSlot(used, toast.slotCount);
        if (toast.slot < 0) continue;
        used |= ((1u << toast.slotCount) - 1u) << toast.slot;
        challenge |= toast.content.kind == ToastEvent::Kind::Advancement && toast.content.frame == ToastFrame::Challenge;
    }
    if (challenge) PlaySound("ui.toast.challenge_complete");
}

bool ToastOverlay::Update(const OverlayFrame& frame)
{
    if (state->toasts != nullptr)
    {
        for (ToastEvent& event : state->toasts->Take()) Take(std::move(event));
    }
    if (toasts.empty() && slots.empty()) return false;

    const int newArt = std::max(1, static_cast<int>(std::lround(frame.scale)));
    if (std::exchange(art, newArt) != newArt)
    {
        for (Toast& toast : toasts) toast.dirty = true;
    }

    Advance(static_cast<int64_t>(frame.seconds * 1000.0));
    Admit();

    bool shown = false;
    std::array<bool, SLOT_COUNT> taken{};
    for (Toast& toast : toasts)
    {
        if (toast.slot < 0 || static_cast<size_t>(toast.slot) >= slots.size()) continue;
        Slot& slot = slots[static_cast<size_t>(toast.slot)];
        taken[static_cast<size_t>(toast.slot)] = true;
        shown = true;

        const int64_t fullyFor = toast.slide.fullyFor;
        const size_t recipe = DisplayedRecipe(fullyFor, toast.recipes.size());
        if (toast.dirty || recipe != toast.shownRecipe)
        {
            toast.shownRecipe = recipe;
            toast.dirty = false;
            Fill(slot, toast);
        }
        if (toast.content.kind == ToastEvent::Kind::Advancement && toast.titleRows.size() != 1)
        {
            slot.label.SetOpacity(LabelAlpha(fullyFor));
            slot.rows.SetOpacity(TitleAlpha(fullyFor));
        }
        slot.root.SetTranslate(static_cast<float>(toast.width) * (1.0f - toast.slide.portion), 0.0f);
        slot.root.SetVisible(true);
    }
    for (size_t i = 0; i < slots.size(); i++)
    {
        if (!taken[i]) slots[i].root.SetVisible(false);
    }
    return shown;
}

void ToastOverlay::Fill(Slot& slot, Toast& toast)
{
    using Kind = ToastEvent::Kind;
    const Kind kind = toast.content.kind;
    slot.root.SetSize(static_cast<uint16_t>(toast.width), static_cast<uint16_t>(toast.height));
    slot.art.SetSize(static_cast<uint16_t>(toast.width), static_cast<uint16_t>(toast.height));
    slot.rows.RemoveChildren();

    const bool wrapped = kind == Kind::Advancement && toast.titleRows.size() != 1;
    slot.label.SetVisible(kind != Kind::System);
    slot.title.SetVisible(kind == Kind::Recipe || (kind == Kind::Advancement && !wrapped));
    slot.rows.SetVisible(kind == Kind::System || wrapped);
    slot.station.SetVisible(kind == Kind::Recipe);
    slot.icon.SetVisible(kind != Kind::System);
    slot.label.SetOpacity(1.0f);
    slot.rows.SetOpacity(1.0f);

    auto addRows = [&](const std::vector<std::vector<ChatSegment>>& rows, int top, int line)
    {
        for (const std::vector<ChatSegment>& row : rows)
        {
            SetTop(slot.rows.AddRichText(ToSpans(row)), top);
            top += line;
        }
        return top;
    };
    auto background = [&](const char* name)
    {
        Sprite::Cached(std::string(SPRITES) + name).Region(WIDTH, SLOT_HEIGHT, 0, 0, WIDTH, SLOT_HEIGHT, art).SetOn(slot.art);
    };

    if (kind == Kind::Advancement)
    {
        const ToastFrame frame = toast.content.frame;
        const char* key = frame == ToastFrame::Goal ? "advancements.toast.goal"
            : frame == ToastFrame::Challenge ? "advancements.toast.challenge" : "advancements.toast.task";
        background("advancement.png");
        slot.label.SetSpans(ToSpans(Translate(key, {}, frame == ToastFrame::Challenge ? CHALLENGE_COLOR : LABEL_COLOR)));
        SetIcon(slot.icon, toast.content.icon);
        // A title of several rows takes the label's place after a while, centered.
        if (wrapped) addRows(toast.titleRows, 16 - static_cast<int>(toast.titleRows.size()) * TITLE_LINE / 2, TITLE_LINE);
        else slot.title.SetSpans(ToSpans(toast.titleRows.front()));
    }
    else if (kind == Kind::Recipe)
    {
        background("recipe.png");
        slot.label.SetSpans(ToSpans(Translate("recipe.toast.title", {}, RECIPE_TITLE_COLOR)));
        slot.title.SetSpans(ToSpans(Translate("recipe.toast.description", {}, RECIPE_TEXT_COLOR)));
        SetIcon(slot.station, toast.recipes[toast.shownRecipe].first);
        SetIcon(slot.icon, toast.recipes[toast.shownRecipe].second);
    }
    else
    {
        SystemBackground(toast.width, toast.height, art).SetOn(slot.art);
        const int top = addRows(toast.titleRows, toast.messageRows.empty() ? 12 : 7, SYSTEM_LINE);
        addRows(toast.messageRows, top, SYSTEM_LINE);
    }
    SetTop(slot.label, wrapped ? 11 : 7, TEXT_LEFT); // Centered while it stands alone.
    SetTop(slot.rows, TEXT_TOP, kind == Kind::System ? SYSTEM_LEFT : TEXT_LEFT);
}

void ToastOverlay::SetIcon(Pincel::Element image, const ItemStack& item)
{
    const Sprite* sprite = GUIController::GetItemSprite(item);
    if (sprite == nullptr || !sprite->Region(16, 16, 0, 0, 16, 16, art).SetOn(image)) image.SetVisible(false);
}

void ToastOverlay::PlaySound(const char* event)
{
    ServerSounds::PlayUi(state, event);
}

} // namespace Volcano::GUI
