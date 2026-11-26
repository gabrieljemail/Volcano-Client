#include "HudWidgets.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "InputHandler.hpp"
#include "Logger.hpp"
#include "TickLoop.hpp"
#include "../ItemSlotView.hpp"
#include "../PincelSprite.hpp"
#include "../Theme.hpp"
#include "../models/HudState.hpp"
#include "WidgetManager.hpp"

namespace Volcano::GUI {

namespace {

using Pincel::Color;
using Pincel::Element;
using Pincel::Orientation;
using namespace Theme;

using TickClock = HudState::Clock;

// Vanilla's HUD geometry, in texture pixels.
constexpr float HOTBAR_WIDTH = 182.0f;
constexpr float HOTBAR_HEIGHT = 22.0f;
constexpr float HOTBAR_SLOT_STRIDE = 20.0f;
constexpr float ITEM_SIZE = 16.0f;
constexpr float HOTBAR_GAP = 10.0f;      // Between the hotbar and the panels beside it.
constexpr float HOTBAR_MARGIN = 2.0f;    // Under the hotbar.

constexpr int ARMOR_SLOT_COUNT = 4;
constexpr float MOVEMENT_WIDTH = 140.0f; // UI units.
constexpr float PANEL_BORDER = 2.0f;
constexpr float PANEL_RADIUS = 8.0f;

constexpr double TICKS_PER_SECOND = 20.0;
constexpr float ACTION_BAR_TICKS = 60.0f;  // Gui.overlayMessageTime
constexpr float ACTION_BAR_FADE = 20.0f;
constexpr float EFFECT_ICON_STRIDE = 25.0f;
constexpr float EFFECT_BACKGROUND_SIZE = 24.0f;
constexpr size_t SIDEBAR_LINES = 15;
constexpr float SIDEBAR_PADDING = 2.0f;
constexpr float SIDEBAR_COLUMN_GAP = 6.0f;
const Color SIDEBAR_FILL{ 0, 0, 0, 0.3f };
const Color SIDEBAR_SCORE{ 255, 85, 85 }; // StyledFormat.SIDEBAR_DEFAULT: red.

double TicksSince(TickClock::time_point moment)
{
    return std::chrono::duration<double>(TickClock::now() - moment).count() * TICKS_PER_SECOND;
}

// A flattened component as Pincel spans, drawn at `alpha`.
std::vector<Pincel::TextSpan> SpansOf(const std::vector<ChatSegment>& segments, float alpha)
{
    std::vector<Pincel::TextSpan> spans;
    spans.reserve(segments.size());
    for (const ChatSegment& segment : segments)
    {
        Pincel::TextSpan span;
        span.text = segment.text;
        span.color = Color{ static_cast<uint8_t>((segment.colorRGB >> 16) & 0xFF),
            static_cast<uint8_t>((segment.colorRGB >> 8) & 0xFF), static_cast<uint8_t>(segment.colorRGB & 0xFF), alpha };
        spans.push_back(std::move(span));
    }
    return spans;
}

// An empty run keeps the element rich text, which SetSpans needs, and gives it a line's height.
std::vector<Pincel::TextSpan> BlankSpans()
{
    Pincel::TextSpan span;
    span.text = " ";
    return { span };
}

// ---- Armor ----

class ArmorWidget : public Widget {
public:
    explicit ArmorWidget(Application* application) : state(application) {}

    const char* Id() const override { return "volcano:armor"; }
    const char* Name() const override { return "Armor"; }
    WidgetLayout DefaultLayout() const override
    {
        // Left of the hotbar, its bottom edge level with it.
        WidgetLayout layout;
        layout.anchor = Anchor::BottomCenter;
        layout.pivot = Anchor::BottomRight;
        layout.x = -(HOTBAR_WIDTH * 0.5f + HOTBAR_GAP);
        layout.y = -HOTBAR_MARGIN;
        return layout;
    }

    void Build(Element box, const HudMetrics& m) override
    {
        // The hotbar art cut down to four slots: its first 81 columns, and its one column border.
        int width = ARMOR_SLOT_COUNT * static_cast<int>(HOTBAR_SLOT_STRIDE) + 2;
        int art = m.ArtScale();
        box.SetSize(static_cast<uint16_t>(m.Art(static_cast<float>(width))), static_cast<uint16_t>(m.Art(HOTBAR_HEIGHT)));

        const Sprite& hotbar = Sprite::Cached(HudSpritePath("hotbar.png"));
        if (auto body = hotbar.Region(182, 22, 0, 0, width - 1, 22, art).AddTo(box)) PlaceAt(*body, 0, 0);
        if (auto edge = hotbar.Region(182, 22, 181, 0, 1, 22, art).AddTo(box)) PlaceAt(*edge, m.Art(static_cast<float>(width - 1)), 0);

        for (int i = 0; i < ARMOR_SLOT_COUNT; i++)
        {
            slots[static_cast<size_t>(i)] = ItemSlotView::Add(box, m.Art(3.0f + static_cast<float>(i) * HOTBAR_SLOT_STRIDE),
                m.Art(3.0f), m.Art(ITEM_SIZE), m.FontPixels(SMALL_FONT_SIZE));
        }
    }

    bool Update(const HudMetrics&) override
    {
        std::array<ItemStack, ARMOR_SLOT_COUNT> items;
        {
            std::lock_guard<std::mutex> lock(state->inventory.mutex);
            for (size_t i = 0; i < items.size(); i++) items[i] = state->inventory.armor.Get(i);
        }
        for (size_t i = 0; i < items.size(); i++) slots[i].Set(items[i]);
        return true;
    }

    std::pair<int, int> PreferredSize(const HudMetrics& m) const override
    {
        return { m.Art(static_cast<float>(ARMOR_SLOT_COUNT * 20 + 2)), m.Art(HOTBAR_HEIGHT) };
    }

private:
    Application* state;
    std::array<ItemSlotView, ARMOR_SLOT_COUNT> slots;
};

// ---- Movement state ----

class MovementWidget : public Widget {
public:
    explicit MovementWidget(Application* application) : state(application) {}

    const char* Id() const override { return "volcano:movement"; }
    const char* Name() const override { return "Movement State"; }
    WidgetLayout DefaultLayout() const override
    {
        // Right of the hotbar, its bottom edge level with it.
        WidgetLayout layout;
        layout.anchor = Anchor::BottomCenter;
        layout.pivot = Anchor::BottomLeft;
        layout.x = HOTBAR_WIDTH * 0.5f + HOTBAR_GAP;
        layout.y = -HOTBAR_MARGIN;
        return layout;
    }

    void Build(Element box, const HudMetrics& m) override
    {
        box.SetSize(static_cast<uint16_t>(m.Units(MOVEMENT_WIDTH)), static_cast<uint16_t>(m.Art(HOTBAR_HEIGHT)))
            .SetAlign(Pincel::Align::Center, Pincel::Align::Center)
            .SetBackground(Color{ PANEL_DARK.r, PANEL_DARK.g, PANEL_DARK.b, 0.96f })
            .SetBorder(static_cast<uint16_t>(m.Units(PANEL_BORDER)), PANEL_LIGHT)
            .SetCornerRadius(static_cast<uint16_t>(m.Units(PANEL_RADIUS)));
        text = box.AddText("Idle");
        text.SetForeground(Color{ 89, 235, 255 });
    }

    bool Update(const HudMetrics&) override
    {
        TickLoop::MovementSnapshot movement = state->tickLoop->GetMovementSnapshot();
        bool flying = movement.mode == MoveMode::Fly;
        bool swimming = movement.mode == MoveMode::Swim || movement.mode == MoveMode::SwimSprint;
        bool sneaking = state->input->IsActive("Sneak");
        bool moving = std::fabs(state->input->GetAxis("Move.Forward")) > 0.01f
            || std::fabs(state->input->GetAxis("Move.Right")) > 0.01f;

        const char* label = "Idle";
        if (flying) label = "Flying";
        else if (swimming) label = "Swimming";
        else if (sneaking) label = "Sneaking";
        else if (movement.sprinting) label = "Sprinting";
        else if (moving) label = "Walking";
        text.SetText(label);
        return true;
    }

    std::pair<int, int> PreferredSize(const HudMetrics& m) const override
    {
        return { m.Units(MOVEMENT_WIDTH), m.Art(HOTBAR_HEIGHT) };
    }

private:
    Application* state;
    Element text;
};

// ---- Action bar ----

class ActionBarWidget : public Widget {
public:
    const char* Id() const override { return "volcano:action_bar"; }
    const char* Name() const override { return "Action Bar"; }
    WidgetLayout DefaultLayout() const override
    {
        // Gui.extractOverlayMessage: centered, its middle 68 units above the bottom.
        WidgetLayout layout;
        layout.anchor = Anchor::BottomCenter;
        layout.pivot = Anchor::BottomCenter;
        layout.y = -63.0f;
        return layout;
    }

    void Build(Element box, const HudMetrics&) override
    {
        text = box.AddRichText(BlankSpans());
        shownId = 0;
        shownAlpha = -1;
    }

    bool Update(const HudMetrics&) override
    {
        std::optional<HudState::ActionBarMessage> message = HudState::Get().ActionBar();
        if (!message) return false;

        // The message lasts 60 ticks and fades out over the last 20.
        float remaining = ACTION_BAR_TICKS - static_cast<float>(TicksSince(message->shownAt));
        if (remaining <= 0.0f) return false;
        int alpha = remaining > ACTION_BAR_FADE ? 255 : static_cast<int>(remaining * 255.0f / ACTION_BAR_FADE);
        if (alpha <= 8) return false;

        if (message->id != shownId || alpha != shownAlpha)
        {
            text.SetSpans(SpansOf(message->text, static_cast<float>(alpha) / 255.0f));
            shownId = message->id;
            shownAlpha = alpha;
        }
        return true;
    }

    std::pair<int, int> PreferredSize(const HudMetrics& m) const override { return { 0, m.FontPixels(9.0f) }; }

private:
    Element text;
    uint64_t shownId = 0;
    int shownAlpha = -1;
};

// ---- Title and subtitle ----

// Both read the same countdown, as in vanilla: the subtitle is only drawn while the title is.
class TitleWidget : public Widget {
public:
    explicit TitleWidget(bool subtitleOnly) : subtitle(subtitleOnly) {}

    const char* Id() const override { return subtitle ? "volcano:subtitle" : "volcano:title"; }
    const char* Name() const override { return subtitle ? "Subtitle" : "Title"; }
    WidgetLayout DefaultLayout() const override
    {
        // Gui.extractTitle: the title is four times the size with its text just above the middle of the screen, the
        // subtitle twice the size just below it.
        WidgetLayout layout;
        layout.anchor = Anchor::Center;
        layout.pivot = subtitle ? Anchor::TopCenter : Anchor::BottomCenter;
        layout.y = subtitle ? 3.0f : -1.0f;
        return layout;
    }

    void Build(Element box, const HudMetrics& m) override
    {
        box.SetFontSize(static_cast<uint16_t>(m.FontPixels(SMALL_FONT_SIZE * (subtitle ? 2.0f : 4.0f))));
        text = box.AddRichText(BlankSpans());
        shownId = 0;
        shownAlpha = -1;
    }

    bool Update(const HudMetrics&) override
    {
        HudState::TitleState titles = HudState::Get().Titles();
        if (!titles.active) return false;

        float total = static_cast<float>(titles.fadeIn + titles.stay + titles.fadeOut);
        float remaining = total - static_cast<float>(TicksSince(titles.shownAt));
        if (remaining <= 0.0f) return false;

        float alpha = 255.0f;
        if (remaining > static_cast<float>(titles.fadeOut + titles.stay) && titles.fadeIn > 0)
        {
            alpha = (total - remaining) * 255.0f / static_cast<float>(titles.fadeIn);
        }
        else if (remaining <= static_cast<float>(titles.fadeOut) && titles.fadeOut > 0)
        {
            alpha = remaining * 255.0f / static_cast<float>(titles.fadeOut);
        }
        int step = std::clamp(static_cast<int>(alpha), 0, 255);
        const std::vector<ChatSegment>& words = subtitle ? titles.subtitle : titles.title;
        if (step <= 8 || words.empty()) return false;

        if (titles.id != shownId || step != shownAlpha)
        {
            text.SetSpans(SpansOf(words, static_cast<float>(step) / 255.0f));
            shownId = titles.id;
            shownAlpha = step;
        }
        return true;
    }

private:
    bool subtitle;
    Element text;
    uint64_t shownId = 0;
    int shownAlpha = -1;
};

// ---- Status effects ----

struct EffectInfo {
    std::string icon;       // The texture's name under textures/mob_effect.
    bool beneficial = false;
};

// minecraft-data's effects.json: id, CamelCase name and type ("good" is vanilla's BENEFICIAL category).
const std::map<int, EffectInfo>& EffectTable()
{
    static const std::map<int, EffectInfo> table = []
    {
        std::map<int, EffectInfo> result;
        std::ifstream file("resources/minecraft-data/data/pc/26.1/effects.json");
        if (!file) return result;
        try
        {
            nlohmann::json list = nlohmann::json::parse(file);
            for (const nlohmann::json& item : list)
            {
                std::string name = item.value("name", std::string());
                std::string snake;
                for (char c : name)
                {
                    if (c >= 'A' && c <= 'Z')
                    {
                        if (!snake.empty()) snake += '_';
                        snake += static_cast<char>(c - 'A' + 'a');
                    }
                    else
                    {
                        snake += c;
                    }
                }
                EffectInfo info;
                info.icon = snake;
                info.beneficial = item.value("type", std::string()) == "good";
                result[item.value("id", -1)] = std::move(info);
            }
        }
        catch (const std::exception& e)
        {
            Log::Warn(std::string("[HUD] Couldn't read effects.json: ") + e.what());
        }
        return result;
    }();
    return table;
}

class StatusEffectsWidget : public Widget {
public:
    const char* Id() const override { return "volcano:status_effects"; }
    const char* Name() const override { return "Status Effects"; }
    WidgetLayout DefaultLayout() const override
    {
        // Gui.extractEffects: the top right corner, beneficial effects in one row and the rest in the row under it.
        WidgetLayout layout;
        layout.anchor = Anchor::TopRight;
        layout.pivot = Anchor::TopRight;
        layout.x = -1.0f;
        return layout;
    }

    void Build(Element box, const HudMetrics& m) override
    {
        host = box;
        metrics = m;
        builtRevision = ~0ull;
    }

    bool Update(const HudMetrics& m) override
    {
        uint64_t revision = HudState::Get().Revision();
        if (revision != builtRevision || m.scale != metrics.scale || m.factor != metrics.factor)
        {
            metrics = m;
            builtRevision = revision;
            Rebuild();
        }
        if (icons.empty()) return false;

        // An effect with under ten seconds left dims and then flickers. Pincel has no opacity for an element, so the
        // flicker hides the icon whenever vanilla's alpha would be low.
        TickClock::time_point now = TickClock::now();
        for (Icon& icon : icons)
        {
            int ticks = icon.effect.RemainingTicks(now);
            bool visible = true;
            if (ticks >= 0 && ticks <= 200)
            {
                float t = static_cast<float>(ticks);
                float alpha = std::clamp(t / 10.0f / 5.0f * 0.5f, 0.0f, 0.5f)
                    + std::cos(t * 3.14159265f / 5.0f) * std::clamp((10.0f - t / 20.0f) / 10.0f * 0.25f, 0.0f, 0.25f);
                visible = alpha >= 0.4f;
            }
            if (visible != icon.visible)
            {
                icon.background.SetVisible(visible);
                icon.image.SetVisible(visible);
                icon.visible = visible;
            }
        }
        return true;
    }

private:
    struct Icon {
        HudState::Effect effect;
        Element background;
        Element image;
        bool visible = true;
    };

    void Rebuild()
    {
        host.RemoveChildren();
        icons.clear();

        const std::map<int, EffectInfo>& table = EffectTable();
        std::vector<HudState::Effect> effects = HudState::Get().Effects();
        std::vector<const HudState::Effect*> beneficial;
        std::vector<const HudState::Effect*> other;
        for (const HudState::Effect& effect : effects)
        {
            if (!effect.ShowIcon()) continue;
            auto info = table.find(effect.id);
            (info != table.end() && info->second.beneficial ? beneficial : other).push_back(&effect);
        }

        size_t columns = std::max(beneficial.size(), other.size());
        if (columns == 0)
        {
            host.SetSize(0, 0);
            return;
        }

        int art = metrics.ArtScale();
        int rowHeight = metrics.Art(EFFECT_BACKGROUND_SIZE + 2.0f);
        host.SetSize(static_cast<uint16_t>(metrics.Art(EFFECT_ICON_STRIDE * static_cast<float>(columns) - 1.0f)),
            static_cast<uint16_t>(other.empty() ? rowHeight : rowHeight * 2));

        auto place = [&](const std::vector<const HudState::Effect*>& row, int top)
        {
            for (size_t k = 0; k < row.size(); k++)
            {
                const HudState::Effect& effect = *row[k];
                // The first one is the right-most, 25 units from the edge, and they go left from there.
                int left = metrics.Art(EFFECT_ICON_STRIDE * static_cast<float>(columns - 1 - k));
                Icon icon;
                icon.effect = effect;
                icon.background = AddHudSprite(host, HudSpritePath(effect.Ambient() ? "effect_background_ambient.png" : "effect_background.png"),
                    24, 24, left, top, art);
                auto info = table.find(effect.id);
                if (info != table.end())
                {
                    icon.image = AddHudSprite(host, "assets/minecraft/textures/mob_effect/" + info->second.icon + ".png", 18, 18,
                        left + metrics.Art(3.0f), top + metrics.Art(3.0f), art);
                }
                icons.push_back(std::move(icon));
            }
        };
        place(beneficial, metrics.Art(1.0f));
        place(other, metrics.Art(1.0f) + rowHeight);
    }

    Element host;
    HudMetrics metrics;
    uint64_t builtRevision = ~0ull;
    std::vector<Icon> icons;
};

// ---- Scoreboard ----

constexpr uint32_t LEGACY_COLORS[16] = { 0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xFFAA00, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF };

class ScoreboardWidget : public Widget {
public:
    explicit ScoreboardWidget(Application* application) : state(application) {}

    const char* Id() const override { return "volcano:scoreboard"; }
    const char* Name() const override { return "Scoreboard"; }
    WidgetLayout DefaultLayout() const override
    {
        // Gui.extractScoreboardSidebar: against the right edge, around the middle of the screen.
        return WidgetLayout::At(Anchor::MiddleRight, -3.0f, 0.0f);
    }

    void Build(Element box, const HudMetrics& m) override
    {
        host = box;
        metrics = m;
        builtRevision = ~0ull;
    }

    bool Update(const HudMetrics& m) override
    {
        // The sidebar of the local player's team color if the server set one, else the plain sidebar.
        int slot = HudState::SLOT_SIDEBAR;
        {
            std::lock_guard<std::mutex> lock(state->teamsMutex);
            for (const auto& [name, team] : state->teams)
            {
                if (team.color < 0 || team.color > 15) continue;
                if (std::find(team.members.begin(), team.members.end(), state->localUsername) == team.members.end()) continue;
                int teamSlot = HudState::SLOT_TEAM_SIDEBAR + team.color;
                if (HudState::Get().GetSidebar(teamSlot, 0).present) slot = teamSlot;
                break;
            }
        }

        HudState::Sidebar sidebar = HudState::Get().GetSidebar(slot, SIDEBAR_LINES);
        if (!sidebar.present) return false;

        uint64_t revision = HudState::Get().Revision();
        uint32_t teams = state->teamsVersion.load();
        if (revision != builtRevision || teams != builtTeams || slot != builtSlot || m.scale != metrics.scale
            || m.factor != metrics.factor)
        {
            metrics = m;
            builtRevision = revision;
            builtTeams = teams;
            builtSlot = slot;
            Rebuild(sidebar);
        }
        return true;
    }

private:
    // The text of an entry's name: its display name, or the owner with its team's prefix and suffix around it.
    std::vector<ChatSegment> NameOf(const HudState::ScoreEntry& entry) const
    {
        if (entry.hasDisplayName) return entry.displayName;

        std::vector<ChatSegment> name;
        std::lock_guard<std::mutex> lock(state->teamsMutex);
        for (const auto& [teamName, team] : state->teams)
        {
            if (std::find(team.members.begin(), team.members.end(), entry.owner) == team.members.end()) continue;
            name.insert(name.end(), team.prefix.begin(), team.prefix.end());
            uint32_t color = team.color >= 0 && team.color <= 15 ? LEGACY_COLORS[team.color] : 0xFFFFFFu;
            std::vector<ChatSegment> owner = ParseLegacyText(entry.owner, color);
            name.insert(name.end(), owner.begin(), owner.end());
            name.insert(name.end(), team.suffix.begin(), team.suffix.end());
            return name;
        }
        return ParseLegacyText(entry.owner);
    }

    void Rebuild(const HudState::Sidebar& sidebar)
    {
        host.RemoveChildren();
        int pad = metrics.Art(SIDEBAR_PADDING);
        host.SetBackground(SIDEBAR_FILL)
            .SetPadding(static_cast<uint16_t>(pad))
            .SetAlign(Pincel::Align::Center, Pincel::Align::Start);

        // The title centered over the lines, then the names and the numbers in two columns, the numbers lined up on
        // the right as in vanilla. Both columns have the same line height, so their rows stay level.
        host.AddRichText(sidebar.objective.title.empty() ? BlankSpans() : SpansOf(sidebar.objective.title, 1.0f));

        Element table = host.AddStack(Orientation::Horizontal);
        table.SetGap(static_cast<uint16_t>(metrics.Art(SIDEBAR_COLUMN_GAP)));
        Element names = table.AddStack(Orientation::Vertical);
        names.SetAlign(Pincel::Align::Start, Pincel::Align::Start);
        Element numbers = table.AddStack(Orientation::Vertical);
        numbers.SetAlign(Pincel::Align::End, Pincel::Align::Start);

        for (const HudState::ScoreEntry& entry : sidebar.entries)
        {
            names.AddRichText(SpansOf(NameOf(entry), 1.0f));

            if (entry.blank)
            {
                numbers.AddRichText(BlankSpans());
            }
            else if (entry.hasFixed)
            {
                numbers.AddRichText(SpansOf(entry.fixed, 1.0f));
            }
            else
            {
                Pincel::TextSpan span;
                span.text = std::to_string(entry.value);
                span.color = SIDEBAR_SCORE;
                numbers.AddRichText({ span });
            }
        }
    }

    Application* state;
    Element host;
    HudMetrics metrics;
    uint64_t builtRevision = ~0ull;
    uint32_t builtTeams = ~0u;
    int builtSlot = -1;
};

} // namespace

void RegisterBuiltInWidgets(WidgetManager& manager, Application* state)
{
    manager.Register(std::make_unique<ArmorWidget>(state));
    manager.Register(std::make_unique<MovementWidget>(state));
    manager.Register(std::make_unique<StatusEffectsWidget>());
    manager.Register(std::make_unique<ScoreboardWidget>(state));
    manager.Register(std::make_unique<ActionBarWidget>());
    manager.Register(std::make_unique<TitleWidget>(false));
    manager.Register(std::make_unique<TitleWidget>(true));
}

} // namespace Volcano::GUI
