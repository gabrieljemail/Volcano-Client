#include "HudRenderer.hpp"
#include <algorithm>
#include <cmath>
#include <mutex>
#include <utility>
#include <imgui.h>
#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "InputHandler.hpp"
#include "Logger.hpp"
#include "PlayerAttributes.hpp"
#include "TickLoop.hpp"
#include "ControlRenderer.hpp"
#include "PincelSprite.hpp"
#include "Theme.hpp"
#include "models/Chat.hpp"
#include "GUIController.hpp"
#include "hud/HudWidgets.hpp"
#include "../VulkanInit.hpp"

namespace Volcano::GUI {

namespace {

using Pincel::Color;
using Pincel::Element;
using Pincel::Orientation;
using Pincel::PointerEvents;
using Pincel::Position;
using namespace Theme;

[[maybe_unused]] Color TokenColor(const CommandToken& token)
{
    switch (token.kind)
    {
    case CommandToken::Kind::Literal: return LABEL_TEXT;
    case CommandToken::Kind::Partial: return TEXT_DIM;
    case CommandToken::Kind::Invalid: return Color{ 255, 85, 85 };
    case CommandToken::Kind::Argument: break;
    }
    switch (token.parser)
    {
    case CommandParser::Integer:
    case CommandParser::Long:
    case CommandParser::Float:
    case CommandParser::Double:
    case CommandParser::Time:
    case CommandParser::Angle: return ORANGE;
    case CommandParser::Entity:
    case CommandParser::GameProfile:
    case CommandParser::ScoreHolder:
    case CommandParser::Team: return Color{ 89, 235, 255 };
    case CommandParser::BlockPos:
    case CommandParser::ColumnPos:
    case CommandParser::Vec2:
    case CommandParser::Vec3:
    case CommandParser::Rotation: return Color{ 128, 255, 32 };
    default: return Color{ 255, 236, 128 };
    }
}

// Vanilla's HUD geometry, in texture pixels; Art() turns them into screen pixels.
constexpr float HOTBAR_WIDTH = 182.0f;
constexpr float HOTBAR_HEIGHT = 22.0f;
constexpr float HOTBAR_SLOT_STRIDE = 20.0f;
constexpr float ITEM_SIZE = 16.0f;
constexpr float HUD_BOTTOM_MARGIN = 2.0f;
constexpr float ICON_SIZE = 9.0f;
constexpr float ICON_STRIDE = 8.0f;
constexpr float ROW_HEIGHT = 10.0f;
constexpr float ROW_OFFSET = 17.0f;    // Icon top above the hotbar's top.
constexpr float EXPERIENCE_HEIGHT = 5.0f;
constexpr float EXPERIENCE_OFFSET = 7.0f;

// In UI units, which Units() scales.
constexpr float CHAT_MARGIN = 8.0f;
constexpr float CHAT_GAP = 4.0f;
constexpr float CHAT_TEXT_SIZE = 16.0f;
constexpr float CHAT_PAD_Y = 6.0f;
constexpr size_t CHAT_HISTORY_MAX = 100;
constexpr float CHAT_PAGE_FRACTION = 0.8f;
constexpr float CHAT_BADGE_WIDTH = 22.0f;   // The "/" slot at the left of the box in command mode.
constexpr float CHAT_TOOLTIP_WIDTH = 440.0f;
constexpr uint32_t CHAT_MAX_LENGTH = 256; // Vanilla's limit on a chat line or command.
constexpr float CHAT_LIST_WIDTH = 150.0f;
constexpr size_t CHAT_QUEUE_SHOWN = 5;
constexpr size_t CHAT_SUGGESTIONS_SHOWN = 8;
constexpr double SEND_INTERVAL = 0.05;      // Seconds between queued lines, a server tick.
constexpr const char* CHAT_WRAP_MARKER = "\xE2\x86\x92"; // An arrow, at the start of a command's wrapped rows.
const Color CHAT_LOG_FILL{ 54, 54, 54, 0.9f };
constexpr float FRAME_BORDER_SIZE = 1.0f;
constexpr float FRAME_RADIUS = 0.0f;
constexpr float FIELD_PADDING = 8.0f;

constexpr const char* HUD_ART = "assets/minecraft/textures/gui/sprites/hud/";

// AppleSkin's saturation outline: the hunger icon's black outline in gold, the rest clear.
Sprite OutlineOf(const Sprite& source)
{
    Sprite outline = source;
    for (size_t i = 0; i + 3 < outline.rgba.size(); i += 4)
    {
        uint8_t* pixel = outline.rgba.data() + i;
        bool edge = pixel[3] > 0 && pixel[0] < 24 && pixel[1] < 24 && pixel[2] < 24;
        pixel[0] = 255;
        pixel[1] = 205;
        pixel[2] = 40;
        pixel[3] = edge ? 255 : 0;
    }
    return outline;
}

} // namespace

int HudRenderer::Art(float pixels) const
{
    return static_cast<int>(std::lround(pixels * static_cast<float>(scale + 1)));
}

// A font's pixels are drawn one art pixel at vanilla's scale (GUI scale + 1), which images no longer use.
int HudRenderer::FontPixels(float pixels) const
{
    return static_cast<int>(std::lround(pixels * static_cast<float>(scale + 1)));
}

int HudRenderer::Units(float units) const
{
    return static_cast<int>(std::lround(units * static_cast<float>(scale) * chatFactor)); // Only the chat uses UI units now.
}

bool HudRenderer::Init(Engine::RenderEngine& engine)
{
    Pincel::Init();
    rasterizer = CreatePincelRasterizer(engine);
    if (!rasterizer || !rasterizer->Create(engine))
    {
        rasterizer.reset();
        return false;
    }

    canvas = std::make_unique<Pincel::Canvas>();
    canvas->SetBackground(Color{ 0, 0, 0, 0.0f });
    canvas->SetForeground(LABEL_TEXT);
    canvas->SetClipboard(
        [] { const char* text = ImGui::GetClipboardText(); return std::string(text != nullptr ? text : ""); },
        [](const std::string& text) { ImGui::SetClipboardText(text.c_str()); });
    canvas->Root().SetFontFamily(ControlRenderer::UiFont());
    commandHelp.Load("resources/commands.json");

    // The chat's fonts borrow what they lack (the death icon, symbols) from the pixel font and its system fallbacks.
    Pincel::FontFamily uiFont = ControlRenderer::UiFont();
    if (!(uiFont == Pincel::FontFamily::Sans))
    {
        Pincel::SetFontFallback(Pincel::FontFamily::Sans, uiFont);
        Pincel::SetFontFallback(Pincel::FontFamily::Mono, uiFont);
    }

    // The HUD's pieces are widgets, so a layout (hud.json) can move, scale or hide each. The chat goes last: its popup
    // is made while it builds, and has to end up over the others.
    widgets.LoadLayouts(WidgetManager::LAYOUT_FILE);
    RegisterBuiltInWidgets(widgets, state);
    // The F3 overlay, a column on each side. It sits under the chat; the chat is hidden while it is up.
    for (int side = 0; side < 2; side++)
    {
        HostedWidget::Description column;
        column.id = side == 0 ? "volcano:debug_left" : "volcano:debug_right";
        column.name = side == 0 ? "Debug Info (Left)" : "Debug Info (Right)";
        column.layout = WidgetLayout::At(side == 0 ? Anchor::TopLeft : Anchor::TopRight, side == 0 ? 2.0f : -2.0f, 2.0f);
        column.build = [this, side](Element box, const HudMetrics&)
        {
            debugHost[side] = box;
            debugBuiltRevision[side] = ~0ull;
        };
        column.update = [this, side](const HudMetrics& metrics) { return UpdateDebugColumn(side, metrics); };
        column.enabled = [this] { return state->debugHudVisible.load(); };
        widgets.Register(std::make_unique<HostedWidget>(std::move(column)));
    }

    HostedWidget::Description chat;
    chat.id = "volcano:chat";
    chat.name = "Chat";
    chat.layout = WidgetLayout::At(Anchor::TopLeft, CHAT_MARGIN, CHAT_MARGIN);
    chat.build = [this](Element box, const HudMetrics& metrics) { BuildChat(box, metrics); };
    // The chat steps aside while F3 is up, unless it is being typed in.
    chat.update = [this](const HudMetrics&)
    {
        if (state->config->GetVersion() != chatStyleVersion)
        {
            ReadChatStyle();
            widgets.RequestRebuild("volcano:chat");
        }
        return chatIsOpen || (chatStyle.visible && !state->debugHudVisible);
    };
    chat.preferredSize = [this](const HudMetrics& metrics)
    {
        return std::pair<int, int>{ metrics.Units(chatStyle.width), metrics.Units(chatStyle.height) };
    };
    chat.enabled = [this] { return chatStyle.visible; };
    ReadChatStyle();
    widgets.Register(std::make_unique<HostedWidget>(std::move(chat)));

    ready = true;
    return true;
}

void HudRenderer::Shutdown()
{
    ready = false;
    widgets.Clear();
    canvas.reset();
    if (rasterizer != nullptr)
    {
        rasterizer->Destroy();
        rasterizer.reset();
    }
}

void HudRenderer::ReloadResources()
{
    Sprite::ClearCache();
    ItemSlotView::ClearCache();
    scale = 0; // Builds again next frame.
}

// ---- Building ----

Element HudRenderer::Place(int left, int top, int boxWidth, int boxHeight)
{
    Pincel::Insets insets;
    insets.left = left;
    insets.top = top;
    Element box = canvas->Root().AddStack(Orientation::Vertical);
    box.SetPosition(Position::Fixed)
        .SetInsets(insets)
        .SetSize(static_cast<uint16_t>(boxWidth), static_cast<uint16_t>(boxHeight))
        .SetPointerEvents(PointerEvents::None);
    return box;
}

Element HudRenderer::Corner(Element element, int left, int top)
{
    Pincel::Insets insets;
    insets.left = left;
    insets.top = top;
    element.SetPosition(Position::Absolute).SetInsets(insets).SetPointerEvents(PointerEvents::None);
    return element;
}

// An art sprite scaled to `art` pixels per texture pixel, placed at (left, top) inside `parent`.
// A cropWidth above 0 keeps only that many columns from the left.
Element HudRenderer::AddSprite(Element parent, const std::string& path, int logicalWidth, int logicalHeight,
    int left, int top, int art, int cropWidth)
{
    const Sprite& sprite = Sprite::Cached(HUD_ART + path);
    auto image = sprite.Region(logicalWidth, logicalHeight, 0, 0, cropWidth > 0 ? cropWidth : logicalWidth, logicalHeight, art).AddTo(parent);
    return image ? Corner(*image, left, top) : Element();
}

void HudRenderer::Build()
{
    int art = scale + 1;
    Element root = canvas->Root();
    root.RemoveChildren();
    root.SetFontSize(static_cast<uint16_t>(FontPixels(SMALL_FONT_SIZE)));
    canvas->SetTextShadow(SHADOW, FontPixels(1.0f), FontPixels(1.0f));

    int hotbarLeft = (static_cast<int>(width) - Art(HOTBAR_WIDTH)) / 2;
    int hotbarTop = static_cast<int>(height) - Art(HOTBAR_HEIGHT) - Art(HUD_BOTTOM_MARGIN);
    int fontPixels = FontPixels(SMALL_FONT_SIZE);

    // Hotbar: the art, the nine slots, and the frame on the held one.
    Element hotbar = Place(hotbarLeft, hotbarTop, Art(HOTBAR_WIDTH), Art(HOTBAR_HEIGHT));
    AddSprite(hotbar, "hotbar.png", 182, 22, 0, 0, art);
    for (int i = 0; i < HOTBAR_SLOTS; i++)
    {
        hotbarSlots[static_cast<size_t>(i)] = ItemSlotView::Add(hotbar,
            Art(3.0f + static_cast<float>(i) * HOTBAR_SLOT_STRIDE), Art(3.0f), Art(ITEM_SIZE), fontPixels);
    }
    selection = AddSprite(hotbar, "hotbar_selection.png", 24, 23, Art(-1.0f), Art(-1.0f), art);

    // Hearts, hunger and armor above the hotbar.
    Element status = Place(hotbarLeft, hotbarTop, Art(HOTBAR_WIDTH), Art(HOTBAR_HEIGHT));
    BuildStatus(status, art);

    // Experience bar between the hotbar and the icons, and the level above it.
    Element experience = Place(hotbarLeft, hotbarTop - Art(EXPERIENCE_OFFSET), Art(HOTBAR_WIDTH), Art(EXPERIENCE_HEIGHT));
    AddSprite(experience, "experience_bar_background.png", 182, 5, 0, 0, art);
    experienceFill = AddSprite(experience, "experience_bar_progress.png", 182, 5, 0, 0, art);
    shownExperienceWidth = -1;
    Pincel::Insets above;
    above.bottom = Art(EXPERIENCE_HEIGHT + 1.0f);
    above.centerX = true;
    levelText = experience.AddText("");
    levelText.SetPosition(Position::Absolute)
        .SetInsets(above)
        .SetForeground(Color{ 128, 255, 32 })
        .SetPointerEvents(PointerEvents::None)
        .SetVisible(false);
    shownLevel = -1;


    // The armor, movement state, scoreboard, effects, titles and chat are widgets, placed by their layouts.
    widgets.Build(*canvas, scale, static_cast<int>(width), static_cast<int>(height));
}

// One column of the F3 overlay: each category's name over its lines, on a dim panel. Rebuilt when the entries are
// evaluated again (twice a second). Returns whether there is anything to show.
bool HudRenderer::UpdateDebugColumn(int side, const HudMetrics& metrics)
{
    if (!state->debugHudVisible) return false;
    if (side == 0 && chatIsOpen) return false; // The chat box takes this corner while it is open.

    Element host = debugHost[side];
    uint64_t revision = GUIController::DebugRevision();
    if (revision == debugBuiltRevision[side] && metrics.scale == debugBuiltScale[side] && metrics.factor == debugBuiltFactor[side])
    {
        return true;
    }
    debugBuiltRevision[side] = revision;
    debugBuiltScale[side] = metrics.scale;
    debugBuiltFactor[side] = metrics.factor;

    GUIController::DebugOverlayContent content = GUIController::GetDebugOverlay();
    const std::vector<GUIController::DebugBlock>& blocks = side == 0 ? content.left : content.right;
    host.RemoveChildren();
    if (blocks.empty())
    {
        host.SetSize(0, 0);
        return false;
    }

    // Monospace, so the widest line's width is known and the panel fits its text instead of wrapping it.
    constexpr float FONT_UNITS = 12.0f;
    constexpr float ADVANCE = 0.61f; // Of the font size; a little over the glyphs', so no line wraps.
    size_t widest = 0;
    for (const GUIController::DebugBlock& block : blocks)
    {
        for (const std::string& line : block.lines)
        {
            size_t characters = 0;
            for (unsigned char c : line) if ((c & 0xC0) != 0x80) characters++; // UTF-8 lead bytes.
            widest = std::max(widest, characters);
        }
    }
    const int padding = metrics.Units(3.0f);
    const int panelWidth = static_cast<int>(std::ceil(static_cast<float>(widest) * ADVANCE * static_cast<float>(metrics.Units(FONT_UNITS)))) + padding * 2;

    const Color header{ 255, 213, 79 };
    host.SetBackground(Color{ 0, 0, 0, 0.45f })
        .SetPadding(static_cast<uint16_t>(padding))
        .SetFontFamily(Pincel::FontFamily::Mono)
        .SetFontSize(static_cast<uint16_t>(metrics.Units(FONT_UNITS)))
        .SetSize(static_cast<uint16_t>(panelWidth), 0)
        .SetAlign(side == 0 ? Pincel::Align::Start : Pincel::Align::End, Pincel::Align::Start);
    for (size_t i = 0; i < blocks.size(); i++)
    {
        if (i > 0) host.AddStack(Orientation::Vertical).SetSize(1, static_cast<uint16_t>(metrics.Units(4.0f)));
        for (size_t line = 0; line < blocks[i].lines.size(); line++)
        {
            Element text = host.AddText(blocks[i].lines[line]);
            text.SetForeground(line == 0 ? header : LABEL_TEXT);
        }
    }
    return true;
}

void HudRenderer::ReadChatStyle()
{
    Config* config = state->config;
    chatStyleVersion = config->GetVersion();
    auto number = [config](const char* key, uint32_t fallback, uint32_t low, uint32_t high)
    {
        return std::clamp(std::get<uint32_t>(config->Get(key, fallback)), low, high);
    };
    chatStyle.visible = std::get<bool>(config->Get("Chat.Visible", true));
    chatStyle.suggestions = std::get<bool>(config->Get("Chat.Suggestions", true));
    chatStyle.textScale = static_cast<float>(number("Chat.TextSize", 100, 50, 200)) / 100.0f;
    chatStyle.width = static_cast<float>(number("Chat.Width", 480, 240, 800));
    chatStyle.height = static_cast<float>(number("Chat.Height", 220, 100, 500));
    chatStyle.fillAlpha = static_cast<float>(number("Chat.Opacity", 90, 0, 100)) / 100.0f;
    chatStyle.timestamps = std::get<bool>(config->Get("Chat.Timestamps", false));
    chatStyle.compact = std::get<bool>(config->Get("Chat.Compact", false));
    chatStyle.copyOnClick = std::get<bool>(config->Get("Chat.CopyOnClick", false));
    chatStyle.search = std::get<bool>(config->Get("Chat.Search", false));
}

// The chat widget: the log, and under it the box while typing and the lines set aside, in `host`. The popup is its own
// piece of the canvas, so it can sit anywhere under the word being typed.
void HudRenderer::BuildChat(Element host, const HudMetrics& metrics)
{
    chatFactor = metrics.factor;
    uint16_t border = static_cast<uint16_t>(Units(FRAME_BORDER_SIZE));
    uint16_t padding = static_cast<uint16_t>(Units(FIELD_PADDING));
    uint16_t radius = static_cast<uint16_t>(Units(FRAME_RADIUS));
    uint16_t chatText = static_cast<uint16_t>(Units(CHAT_TEXT_SIZE * chatStyle.textScale));
    Color noShadow{ 0, 0, 0, 0.0f };

    chatBox = host.AddStack(Orientation::Vertical);
    chatBox.SetSize(static_cast<uint16_t>(Units(chatStyle.width)), static_cast<uint16_t>(Units(chatStyle.height)))
        .SetPointerEvents(PointerEvents::None)
        .SetFontFamily(Pincel::FontFamily::Sans)
        .SetFontSize(chatText)
        .SetTextShadow(noShadow, 0, 0)
        .SetBackground(Color{ CHAT_LOG_FILL.r, CHAT_LOG_FILL.g, CHAT_LOG_FILL.b, chatStyle.fillAlpha })
        .SetCornerRadius(radius)
        .SetPadding(padding)
        .SetOverflow(Pincel::Overflow::Scroll)
        .SetStickToEnd(true);
    chatLog = chatBox;
    chatRevision = ~0ull;

    // The box grows with the command, so it and the queued lines under it are stacked in a column.
    host.SetGap(static_cast<uint16_t>(Units(CHAT_GAP)));
    chatColumn = host.AddStack(Orientation::Vertical);
    chatColumn.SetSize(static_cast<uint16_t>(Units(chatStyle.width)), 0)
        .SetPointerEvents(PointerEvents::None)
        .SetGap(static_cast<uint16_t>(Units(CHAT_GAP)));
    Element typing = chatColumn.AddStack(Orientation::Vertical);
    typing.SetSize(static_cast<uint16_t>(Units(chatStyle.width)), 0)
        .SetFontFamily(Pincel::FontFamily::Mono)
        .SetFontSize(chatText)
        .SetTextShadow(noShadow, 0, 0)
        .SetPointerEvents(PointerEvents::Auto)
        .SetAlign(Pincel::Align::Start, Pincel::Align::Start)
        .SetBackground(PANEL_MID)
        .SetBorder(border, PANEL_DARK)
        .SetCornerRadius(radius)
        .SetVisible(false);
    chatSearchLabel = typing.AddText("Search chat:");
    chatSearchLabel.SetForeground(Color{ 0xFF, 0xFF, 0x55 }).SetVisible(chatSearching);
    chatInput = typing.AddInput(Pincel::InputKind::Text);
    chatInput.SetInputWrap(true, CHAT_WRAP_MARKER);
    chatInput.SetMaxLength(CHAT_MAX_LENGTH); // A longer line makes the server drop the connection.
    chatTyping = typing;

    // The "/" badge sits in the padding left of the text, on the first row, and shows in command mode.
    Pincel::Insets badgeAt;
    badgeAt.left = 0;
    badgeAt.top = Units(CHAT_PAD_Y);
    chatBadge = typing.AddStack(Orientation::Vertical);
    chatBadge.SetPosition(Position::Absolute)
        .SetInsets(badgeAt)
        .SetSize(static_cast<uint16_t>(Units(CHAT_BADGE_WIDTH)), 0)
        .SetAlign(Pincel::Align::Center, Pincel::Align::Start)
        .SetPointerEvents(PointerEvents::None);
    chatBadge.AddText("/").SetForeground(ORANGE);
    SetCommandMode(commandMode);

    // Lines set aside with Shift+Enter, under the box.
    chatQueueBox = chatColumn.AddStack(Orientation::Vertical);
    chatQueueBox.SetFontFamily(Pincel::FontFamily::Sans)
        .SetFontSize(chatText)
        .SetTextShadow(noShadow, 0, 0)
        .SetVisible(false);

    // The popup is its own piece of the canvas, so it can sit anywhere under the box.
    chatPopup = Place(0, 0, 0, 0);
    chatPopup.SetGap(static_cast<uint16_t>(Units(CHAT_GAP)))
        .SetFontFamily(Pincel::FontFamily::Sans)
        .SetFontSize(chatText)
        .SetTextShadow(noShadow, 0, 0)
        .SetVisible(false);

    // The tooltip of a hover_event, put next to the mouse while the text is hovered.
    chatHover = Place(0, 0, 0, 0);
    chatHover.SetPadding(padding)
        .SetFontFamily(Pincel::FontFamily::Sans)
        .SetFontSize(chatText)
        .SetTextShadow(noShadow, 0, 0)
        .SetBackground(PANEL_MID)
        .SetBorder(border, PANEL_DARK)
        .SetCornerRadius(radius)
        .SetVisible(false);
    shownHover.reset();
    chatRows.clear();
    chatRowContents.clear();
    chatRevision = ~0ull; // The rows are gone with the rest of the canvas.
    queueDirty = true;
}

// Shows or hides the badge, and makes room for it in the box.
void HudRenderer::SetCommandMode(bool on)
{
    commandMode = on;
    uint16_t border = static_cast<uint16_t>(Units(FRAME_BORDER_SIZE));
    uint16_t padding = static_cast<uint16_t>(Units(FIELD_PADDING));
    uint16_t paddingY = static_cast<uint16_t>(Units(CHAT_PAD_Y));
    int badge = on ? Units(CHAT_BADGE_WIDTH) : 0;
    chatTyping.SetPadding(paddingY, padding, paddingY, static_cast<uint16_t>(padding + badge));
    chatInput.SetSize(static_cast<uint16_t>(std::max(1, Units(chatStyle.width) - 2 * (border + padding) - badge)), 0);
    chatBadge.SetVisible(on);
}

// What the box holds as it would be sent, with the command's "/" put back.
std::string HudRenderer::ComposeChat() const
{
    return (commandMode ? "/" : "") + chatInput.GetText();
}

// Puts a line in the box, entering command mode for a "/" one.
void HudRenderer::LoadChat(const std::string& text)
{
    bool command = !text.empty() && text[0] == '/';
    SetCommandMode(command);
    chatInput.SetText(command ? text.substr(1) : text);
}

void HudRenderer::StartChatSearch()
{
    if (chatSearching) return;
    chatSearchDraft = ComposeChat();
    chatSearching = true;
    chatSearchLabel.SetVisible(true);
    LoadChat("");
}

bool HudRenderer::StopChatSearch()
{
    if (!chatSearching) return false;
    chatSearching = false;
    chatSearchLabel.SetVisible(false);
    LoadChat(std::exchange(chatSearchDraft, {}));
    return true;
}

// Reads `text` (a command, without its "/") against the server's tree.
void HudRenderer::AnalyzeChat(const std::string& text)
{
    {
        std::lock_guard<std::mutex> lock(state->commandsMutex);
        analyzedTree = state->commands;
    }
    std::vector<std::string> players;
    {
        std::lock_guard<std::mutex> lock(state->playerListMutex);
        for (const auto& entry : state->playerList) players.push_back(entry.second);
    }
    std::sort(players.begin(), players.end());

    analysis = analyzedTree ? CommandWalker(analyzedTree).Analyze(text, players) : CommandAnalysis{};
    analyzedText = text;
    analyzed = true;
}

// Tab writes the next suggestion over the word being typed, and Tab again the one after it.
void HudRenderer::CompleteChat(bool backwards)
{
    std::string text = chatInput.GetText();
    if (cycleIndex < 0 || text != cycleApplied)
    {
        if (!analyzed || text != analyzedText) AnalyzeChat(text);
        cycleList.clear();
        for (const CommandSuggestion& suggestion : analysis.suggestions)
        {
            if (!suggestion.hint) cycleList.push_back(suggestion);
        }
        if (cycleList.empty()) return;
        cycleBase = text.substr(0, analysis.partialStart);
        cycleIndex = -1;
    }

    int count = static_cast<int>(cycleList.size());
    cycleIndex = backwards ? (cycleIndex <= 0 ? count - 1 : cycleIndex - 1) : (cycleIndex + 1) % count;
    const CommandSuggestion& pick = cycleList[static_cast<size_t>(cycleIndex)];
    cycleApplied = cycleBase + pick.text + (pick.more ? " " : "");
    chatInput.SetText(cycleApplied);
}

void HudRenderer::RefreshChatPopup(bool open)
{
    // The command's reading goes stale when the text, the tree or the cycling moves.
    bool command = open && commandMode;
    if (command)
    {
        std::string text = chatInput.GetText();
        std::shared_ptr<const CommandTree> tree;
        {
            std::lock_guard<std::mutex> lock(state->commandsMutex);
            tree = state->commands;
        }
        int cycle = cycleIndex >= 0 && text == cycleApplied ? cycleIndex : -1;
        if (!analyzed || text != analyzedText || tree != analyzedTree || cycle != shownCycle)
        {
            AnalyzeChat(text);
            shownCycle = cycle;
            chatInput.SetInputHighlights(commandStyle.Highlight(analyzedText, analysis));
            commandDescription = commandHelp.Describe(commandStyle.Words(analyzedText, analysis));
            queueDirty = true;
        }
    }
    else if (analyzed)
    {
        analysis = CommandAnalysis{};
        analyzedTree.reset();
        analyzed = false;
        commandDescription.clear();
        chatInput.SetInputHighlights({});
        queueDirty = true;
    }

    if (queueDirty)
    {
        queueDirty = false;
        RebuildChatPopup();
    }
    chatQueueBox.SetVisible(open && !chatQueue.empty());
    PlaceChatPopup(open);
}

// The lines set aside, and the popup: a tooltip with what the command does and its usage, and the suggestions.
void HudRenderer::RebuildChatPopup()
{
    uint16_t border = static_cast<uint16_t>(Units(FRAME_BORDER_SIZE));
    uint16_t padding = static_cast<uint16_t>(Units(FIELD_PADDING));
    uint16_t radius = static_cast<uint16_t>(Units(FRAME_RADIUS));
    uint16_t small = static_cast<uint16_t>(Units(CHAT_TEXT_SIZE * 0.75f * chatStyle.textScale));
    Color shade{ PANEL_DARK.r, PANEL_DARK.g, PANEL_DARK.b, 0.7f };

    chatQueueBox.RemoveChildren();
    size_t queued = chatQueue.size() > CHAT_QUEUE_SHOWN ? chatQueue.size() - CHAT_QUEUE_SHOWN : 0;
    if (queued > 0) chatQueueBox.AddText("+" + std::to_string(queued) + " queued").SetForeground(Syntax::DIM);
    for (size_t i = queued; i < chatQueue.size(); i++)
    {
        Element line = chatQueueBox.AddText(chatQueue[i]);
        line.SetForeground(chatQueue[i][0] == '/' ? Syntax::COMMAND : Syntax::PLAIN).SetBackground(shade);
    }

    chatPopup.RemoveChildren();
    popupHasContent = false;
    if (!analyzed || !analyzedTree) return;

    bool hasUsage = !analysis.usage.empty();
    if (!commandDescription.empty() || hasUsage)
    {
        Element tip = chatPopup.AddStack(Orientation::Vertical);
        tip.SetSize(static_cast<uint16_t>(Units(CHAT_TOOLTIP_WIDTH)), 0)
            .SetPadding(padding)
            .SetGap(static_cast<uint16_t>(Units(CHAT_GAP)))
            .SetBackground(PANEL_MID)
            .SetBorder(border, PANEL_DARK)
            .SetCornerRadius(radius);
        if (!commandDescription.empty()) tip.AddText(commandDescription).SetForeground(Syntax::PLAIN);
        if (hasUsage)
        {
            Element usage = tip.AddRichText(commandStyle.UsageSpans(analysis));
            usage.SetFontFamily(Pincel::FontFamily::Mono);
        }
        popupHasContent = true;
    }

    // What Tab offers, with the one it takes next marked.
    std::vector<const CommandSuggestion*> values;
    const std::vector<CommandSuggestion>& source = shownCycle >= 0 ? cycleList : analysis.suggestions;
    for (const CommandSuggestion& suggestion : source)
    {
        if (!suggestion.hint) values.push_back(&suggestion);
    }
    if (values.empty()) return;

    Element list = chatPopup.AddStack(Orientation::Vertical);
    list.SetSize(static_cast<uint16_t>(Units(CHAT_LIST_WIDTH)), 0)
        .SetPadding(static_cast<uint16_t>(Units(CHAT_GAP)))
        .SetBackground(PANEL_MID)
        .SetBorder(border, PANEL_DARK)
        .SetCornerRadius(radius);
    size_t selected = shownCycle >= 0 ? static_cast<size_t>(shownCycle) : 0;
    size_t first = selected >= CHAT_SUGGESTIONS_SHOWN ? selected + 1 - CHAT_SUGGESTIONS_SHOWN : 0;
    for (size_t i = first; i < values.size() && i < first + CHAT_SUGGESTIONS_SHOWN; i++)
    {
        bool picked = i == selected;
        Element row = list.AddStack(Orientation::Horizontal);
        row.SetAlign(Pincel::Align::Start, Pincel::Align::Center)
            .SetGap(static_cast<uint16_t>(Units(6.0f)))
            .SetPadding(static_cast<uint16_t>(Units(3.0f)), static_cast<uint16_t>(Units(6.0f)), static_cast<uint16_t>(Units(3.0f)), static_cast<uint16_t>(Units(6.0f)));
        if (picked) row.SetBackground(Color{ 0x85, 0x57, 0x0D }).SetCornerRadius(static_cast<uint16_t>(Units(4.0f)));
        bool literal = values[i]->literal;
        row.AddText(literal ? ">" : "{}").SetForeground(literal ? Syntax::CONST_PARAMETER : Syntax::OPERATOR);
        row.AddText(values[i]->label).SetForeground(picked ? Color{ 255, 255, 255 } : Syntax::PLAIN);
        if (picked)
        {
            Element chip = row.AddStack(Orientation::Vertical);
            chip.SetPadding(static_cast<uint16_t>(Units(1.0f)), static_cast<uint16_t>(Units(4.0f)), static_cast<uint16_t>(Units(1.0f)), static_cast<uint16_t>(Units(4.0f)))
                .SetBackground(Color{ 0x2A, 0x1D, 0x08 })
                .SetBorder(static_cast<uint16_t>(Units(1.0f)), Syntax::NUMBER)
                .SetCornerRadius(static_cast<uint16_t>(Units(3.0f)));
            chip.AddText("TAB").SetFontSize(small).SetForeground(Syntax::NUMBER);
        }
    }
    if (values.size() > first + CHAT_SUGGESTIONS_SHOWN)
    {
        list.AddText("+" + std::to_string(values.size() - first - CHAT_SUGGESTIONS_SHOWN) + " more").SetForeground(Syntax::DIM);
    }
    popupHasContent = true;
}

// Puts the popup under the box, at the word being typed, and keeps it on the canvas.
void HudRenderer::PlaceChatPopup(bool open)
{
    bool show = open && commandMode && popupHasContent && chatStyle.suggestions;
    chatPopup.SetVisible(show);
    if (!show) return;

    Element::Rect typingRect = chatTyping.GetRect();
    int bottom = typingRect.y + typingRect.h;
    if (!chatQueue.empty())
    {
        Element::Rect queueRect = chatQueueBox.GetRect();
        bottom = std::max(bottom, queueRect.y + queueRect.h);
    }

    // The word starts at this character, so the popup lines up with it, wherever the text wrapped to.
    size_t chars = 0;
    for (size_t i = 0; i < analysis.partialStart && i < analyzedText.size(); i++)
    {
        if ((static_cast<unsigned char>(analyzedText[i]) & 0xC0) != 0x80) chars++;
    }
    int x = typingRect.x;
    if (std::optional<Element::Rect> at = chatInput.GetInputPosition(chars)) x = at->x;

    int mostX = static_cast<int>(width) - chatPopup.GetRect().w - Units(CHAT_MARGIN);
    Pincel::Insets place;
    place.left = std::max(Units(CHAT_MARGIN), std::min(x, mostX));
    place.top = bottom + Units(CHAT_GAP);
    chatPopup.SetInsets(place);
}

// How many heart slots there are: the maximum health's, then one per two points of absorption.
int HudRenderer::HeartSlots(int& healthHearts) const
{
    float maxHealth = static_cast<float>(state->attributes->GetDouble("generic.max_health", 20.0));
    float absorption;
    {
        std::lock_guard<std::mutex> lock(state->healthMutex);
        absorption = state->absorption;
    }
    healthHearts = std::max(1, static_cast<int>(std::ceil(maxHealth * 0.5f)));
    return healthHearts + static_cast<int>(std::ceil(absorption * 0.5f));
}

void HudRenderer::BuildStatus(Element parent, int art)
{
    builtHearts = HeartSlots(builtHealthHearts);

    hearts.clear();
    for (int i = 0; i < builtHearts; i++)
    {
        int x = Art(static_cast<float>(i % ICONS_PER_ROW) * ICON_STRIDE);
        int y = -Art(ROW_OFFSET + static_cast<float>(i / ICONS_PER_ROW) * ROW_HEIGHT);
        AddSprite(parent, "heart/container.png", 9, 9, x, y, art);
        HeartIcon heart;
        if (i < builtHealthHearts)
        {
            heart.full = AddSprite(parent, "heart/full.png", 9, 9, x, y, art);
            heart.half = AddSprite(parent, "heart/half.png", 9, 9, x, y, art);
        }
        else
        {
            // The slots past the maximum health hold the absorption.
            heart.absorbFull = AddSprite(parent, "heart/absorbing_full.png", 9, 9, x, y, art);
            heart.absorbHalf = AddSprite(parent, "heart/absorbing_half.png", 9, 9, x, y, art);
        }
        hearts.push_back(heart);
    }

    Sprite outline = OutlineOf(Sprite::Cached(std::string(HUD_ART) + "food_empty.png"));
    for (int i = 0; i < ICONS_PER_ROW; i++)
    {
        int x = Art(HOTBAR_WIDTH - ICON_SIZE - static_cast<float>(i) * ICON_STRIDE);
        int y = -Art(ROW_OFFSET);
        FoodIcon& icon = food[static_cast<size_t>(i)];
        AddSprite(parent, "food_empty.png", 9, 9, x, y, art);
        icon.full = AddSprite(parent, "food_full.png", 9, 9, x, y, art);
        icon.half = AddSprite(parent, "food_half.png", 9, 9, x, y, art);
        if (auto whole = outline.Region(9, 9, 0, 0, 9, 9, art).AddTo(parent)) icon.saturation = Corner(*whole, x, y);
        if (auto half = outline.Region(9, 9, 0, 0, 5, 9, art).AddTo(parent))
        {
            icon.halfSaturation = Corner(*half, x, y);
        }
    }

    // The armor row sits above the topmost row of hearts.
    int heartRows = (builtHearts + ICONS_PER_ROW - 1) / ICONS_PER_ROW;
    int armorTop = -Art(ROW_OFFSET + static_cast<float>(heartRows) * ROW_HEIGHT);
    armorRow = parent.AddStack(Orientation::Vertical);
    Corner(armorRow, 0, armorTop).SetSize(static_cast<uint16_t>(Art(ICON_STRIDE * ICONS_PER_ROW)), static_cast<uint16_t>(Art(ICON_SIZE)));
    for (int i = 0; i < ICONS_PER_ROW; i++)
    {
        int x = Art(static_cast<float>(i) * ICON_STRIDE);
        ArmorIcon& icon = armorIcons[static_cast<size_t>(i)];
        AddSprite(armorRow, "armor_empty.png", 9, 9, x, 0, art);
        icon.full = AddSprite(armorRow, "armor_full.png", 9, 9, x, 0, art);
        icon.half = AddSprite(armorRow, "armor_half.png", 9, 9, x, 0, art);
    }
}

// ---- Per frame ----

void HudRenderer::RefreshStatus()
{
    float health, saturation, absorption;
    int32_t hunger;
    {
        std::lock_guard<std::mutex> lock(state->healthMutex);
        health = state->health;
        absorption = state->absorption;
        hunger = state->food;
        saturation = state->saturation;
    }
    for (size_t i = 0; i < hearts.size(); i++)
    {
        if (static_cast<int>(i) < builtHealthHearts)
        {
            float point = static_cast<float>(i * 2);
            hearts[i].full.SetVisible(health >= point + 2.0f);
            hearts[i].half.SetVisible(health >= point + 1.0f && health < point + 2.0f);
        }
        else
        {
            float point = static_cast<float>((static_cast<int>(i) - builtHealthHearts) * 2);
            hearts[i].absorbFull.SetVisible(absorption >= point + 2.0f);
            hearts[i].absorbHalf.SetVisible(absorption >= point + 1.0f && absorption < point + 2.0f);
        }
    }
    for (int i = 0; i < ICONS_PER_ROW; i++)
    {
        FoodIcon& icon = food[static_cast<size_t>(i)];
        icon.full.SetVisible(hunger >= i * 2 + 2);
        icon.half.SetVisible(hunger == i * 2 + 1);
        float points = saturation - static_cast<float>(i * 2);
        icon.saturation.SetVisible(points >= 2.0f);
        icon.halfSaturation.SetVisible(points >= 1.0f && points < 2.0f);
    }

    int armor = static_cast<int>(state->attributes->GetDouble("generic.armor", 0.0));
    armorRow.SetVisible(armor > 0);
    for (int i = 0; i < ICONS_PER_ROW; i++)
    {
        ArmorIcon& icon = armorIcons[static_cast<size_t>(i)];
        icon.full.SetVisible(armor >= i * 2 + 2);
        icon.half.SetVisible(armor == i * 2 + 1);
    }

    float progress;
    int32_t level;
    {
        std::lock_guard<std::mutex> lock(state->experienceMutex);
        progress = std::clamp(state->experienceProgress, 0.0f, 1.0f);
        level = state->experienceLevel;
    }
    // Whole texels only, as in vanilla.
    int filled = static_cast<int>(std::floor(progress * HOTBAR_WIDTH));
    if (filled != shownExperienceWidth)
    {
        shownExperienceWidth = filled;
        Sprite fill = Sprite::Cached(std::string(HUD_ART) + "experience_bar_progress.png");
        if (filled > 0) fill.Region(182, 5, 0, 0, filled, 5, scale + 1).SetOn(experienceFill);
        experienceFill.SetVisible(filled > 0);
    }
    if (level != shownLevel)
    {
        shownLevel = level;
        levelText.SetText(std::to_string(level));
        levelText.SetVisible(level > 0);
    }
}

namespace {

// One span per segment, so a span's index is its segment's.
std::vector<Pincel::TextSpan> SpansOfSegments(const std::vector<ChatSegment>& segments)
{
    std::vector<Pincel::TextSpan> spans;
    spans.reserve(segments.size());
    for (const ChatSegment& segment : segments)
    {
        Pincel::TextSpan span;
        span.text = segment.text;
        span.color = Color{ static_cast<uint8_t>((segment.colorRGB >> 16) & 0xFF),
            static_cast<uint8_t>((segment.colorRGB >> 8) & 0xFF), static_cast<uint8_t>(segment.colorRGB & 0xFF) };
        if (segment.bold) span.weight = 700;
        if (segment.italic) span.style = Pincel::FontStyle::Italic;
        span.underline = segment.underline;
        span.strikethrough = segment.strikethrough;
        spans.push_back(std::move(span));
    }
    return spans;
}

} // namespace

// The chat log stays fully shown for CHAT_IDLE_SECONDS after its last activity, then fades out over CHAT_FADE_SECONDS.
static float ChatOpacity(double idleSeconds)
{
    constexpr double CHAT_IDLE_SECONDS = 10.0;
    constexpr double CHAT_FADE_SECONDS = 0.3;
    if (idleSeconds <= CHAT_IDLE_SECONDS) return 1.0f;
    return static_cast<float>(std::clamp(1.0 - (idleSeconds - CHAT_IDLE_SECONDS) / CHAT_FADE_SECONDS, 0.0, 1.0));
}

// Priority Flying > Swimming > Sneaking > Sprinting > Walking, showing the highest that applies.
void HudRenderer::RefreshChat(const ChatBox& chat)
{
    const double now = ImGui::GetTime();
    if (chatSearching && (!chat.open || chat.justOpened)) StopChatSearch();
    uint64_t revision = Chat::GetRevision();
    ChatViewOptions view{ chatStyle.timestamps, chatStyle.compact, chatSearching ? chatInput.GetText() : std::string() };
    if (revision != chatRevision || view != chatView)
    {
        if (revision != chatRevision) chatActivityTime = now; // A new message.
        if (view.query != chatView.query) chatLog.SetScroll(0, chatLog.GetScroll().maxY); // Back to the newest.
        chatRevision = revision;
        chatView = std::move(view);
        chatLog.RemoveChildren();
        chatRows.clear();
        chatRowContents = ChatView::Build(Chat::GetLines(), chatView);
        for (const ChatRow& row : chatRowContents) chatRows.push_back(chatLog.AddRichText(SpansOfSegments(row.segments)));
    }

    chatIsOpen = chat.open;
    chatTyping.SetVisible(chat.open);
    if (chat.justOpened)
    {
        // The key that opened the box is still queued as typed text, and would land in it.
        ImGui::GetIO().InputQueueCharacters.resize(0);
        chatQueue.clear();
        queueDirty = true;
        cycleIndex = -1;
        LoadChat(chat.initialText);
        chatInput.Focus();
        historyPosition = chatHistory.size();
    }
    else if (!chat.open && chatInput.IsFocused())
    {
        chatInput.Blur();
    }
    else if (chat.open)
    {
        RefreshChatNavigation();
    }

    if (!chat.open && !chatQueue.empty())
    {
        chatQueue.clear();
        queueDirty = true;
    }
    RefreshChatPopup(chat.open);
    RefreshChatHover(chat);

    if (chat.open || chatInput.IsFocused()) chatActivityTime = now;
    chatBox.SetOpacity(ChatOpacity(now - chatActivityTime));
}

// While the box is open: the tooltip of the text under the mouse, and a click on it. A click puts the typing focus back
// in the box, since Pincel takes it away from a click anywhere else.
void HudRenderer::RefreshChatHover(const ChatBox& chat)
{
    const Pincel::MouseInput& mouse = input.Mouse();
    const ChatSegment* hit = nullptr;
    const ChatRow* hitRow = nullptr;
    bool overLog = false;
    if (chat.open && !std::isnan(mouse.x))
    {
        Element::Rect log = chatLog.GetRect();
        overLog = mouse.x >= static_cast<float>(log.x) && mouse.x < static_cast<float>(log.x + log.w)
            && mouse.y >= static_cast<float>(log.y) && mouse.y < static_cast<float>(log.y + log.h);
        if (overLog) chatActivityTime = ImGui::GetTime();
        for (size_t i = 0; overLog && i < chatRows.size(); i++)
        {
            Element::Rect row = chatRows[i].GetRect();
            if (mouse.y < static_cast<float>(row.y) || mouse.y >= static_cast<float>(row.y + row.h)) continue;
            std::optional<size_t> span = chatRows[i].GetSpanAt(static_cast<int>(mouse.x), static_cast<int>(mouse.y));
            hitRow = &chatRowContents[i];
            if (span && *span < hitRow->segments.size()) hit = &hitRow->segments[*span];
            break;
        }
    }

    if (overLog && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    {
        if (hit != nullptr && hit->click != nullptr) pendingClick = *hit->click;
        else if (hitRow != nullptr && chatStyle.copyOnClick)
        {
            pendingClick = ChatClick{ ChatClick::Kind::CopyToClipboard, hitRow->plain };
        }
        chatInput.Focus();
    }

    std::shared_ptr<const ChatHover> wanted = hit != nullptr ? hit->hover : nullptr;
    if (wanted != shownHover)
    {
        shownHover = wanted;
        chatHover.RemoveChildren();
        if (wanted != nullptr)
        {
            size_t longest = 0, current = 0;
            for (const ChatSegment& segment : wanted->text)
            {
                for (char c : segment.text)
                {
                    if (c == '\n') current = 0;
                    else if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) longest = std::max(longest, ++current);
                }
            }
            // Short text gets a snug box; a long line wraps in a fixed one.
            int tipWidth = longest > 48 ? Units(CHAT_TOOLTIP_WIDTH) : 0;
            chatHover.SetSize(static_cast<uint16_t>(tipWidth), 0);
            chatHover.AddRichText(SpansOfSegments(wanted->text));
        }
    }
    chatHover.SetVisible(wanted != nullptr);
    if (wanted == nullptr) return;

    Element::Rect size = chatHover.GetRect();
    Pincel::Insets at;
    at.left = std::clamp(static_cast<int>(mouse.x) + Units(12.0f), 0, std::max(0, static_cast<int>(width) - size.w));
    at.top = std::clamp(static_cast<int>(mouse.y) - Units(12.0f), 0, std::max(0, static_cast<int>(height) - size.h));
    chatHover.SetInsets(at);
}

std::optional<ChatClick> HudRenderer::TakeChatClick()
{
    std::optional<ChatClick> taken = std::move(pendingClick);
    pendingClick.reset();
    return taken;
}

// Up and Down walk the messages sent before (the half-typed one comes back at the bottom),
// Page Up and Page Down scroll the log. Pincel's single-line input ignores all four.
void HudRenderer::RefreshChatNavigation()
{
    if (chatStyle.search && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F, false))
    {
        if (!StopChatSearch()) StartChatSearch();
    }

    // The query isn't a message, so it has no history.
    const bool history = !chatSearching;
    if (history && ImGui::IsKeyPressed(ImGuiKey_UpArrow, true) && historyPosition > 0)
    {
        if (historyPosition == chatHistory.size()) historyDraft = ComposeChat();
        LoadChat(chatHistory[--historyPosition]);
    }
    else if (history && ImGui::IsKeyPressed(ImGuiKey_DownArrow, true) && historyPosition < chatHistory.size())
    {
        historyPosition++;
        LoadChat(historyPosition == chatHistory.size() ? historyDraft : chatHistory[historyPosition]);
    }

    if (commandMode && ImGui::IsKeyPressed(ImGuiKey_Tab, false)) CompleteChat(ImGui::GetIO().KeyShift);

    // Backspace that changes nothing was at the start of the text: it takes the badge away.
    backspaceWatch = commandMode && ImGui::IsKeyPressed(ImGuiKey_Backspace, false) && !chatInput.GetSelection();
    if (backspaceWatch) backspaceText = chatInput.GetText();

    int page = static_cast<int>(static_cast<float>(Units(chatStyle.height)) * CHAT_PAGE_FRACTION);
    int direction = 0;
    if (ImGui::IsKeyPressed(ImGuiKey_PageUp, true)) direction = -1;
    else if (ImGui::IsKeyPressed(ImGuiKey_PageDown, true)) direction = 1;
    if (direction != 0)
    {
        Pincel::ScrollState scroll = chatLog.GetScroll();
        chatLog.SetScroll(0, std::clamp(scroll.y + direction * page, 0, scroll.maxY));
    }
}

void HudRenderer::RememberChat(const std::string& text)
{
    if (!text.empty() && (chatHistory.empty() || chatHistory.back() != text)) chatHistory.push_back(text);
    if (chatHistory.size() > CHAT_HISTORY_MAX) chatHistory.erase(chatHistory.begin());
    historyPosition = chatHistory.size();
    historyDraft.clear();
}

void HudRenderer::Refresh()
{
    int32_t selected;
    std::array<ItemStack, HOTBAR_SLOTS> hotbarItems;
    {
        std::lock_guard<std::mutex> lock(state->inventory.mutex);
        selected = state->inventory.selectedHotbarSlot;
        for (size_t i = 0; i < hotbarItems.size(); i++) hotbarItems[i] = state->inventory.hotbar.Get(i);
    }
    for (size_t i = 0; i < hotbarItems.size(); i++) hotbarSlots[i].Set(hotbarItems[i]);

    // The frame slides to the held slot.
    float slot = animations.Track("hotbar.selection", static_cast<float>(selected), static_cast<float>(ImGui::GetTime()),
        0.2f, Easing::CssEaseOut);
    Pincel::Insets at;
    at.left = Art(-1.0f + slot * HOTBAR_SLOT_STRIDE);
    at.top = Art(-1.0f);
    selection.SetInsets(at);

    RefreshStatus();
    widgets.Update(scale, static_cast<int>(width), static_cast<int>(height));
}

std::optional<std::string> HudRenderer::Update(float guiScale, const ChatBox& chat,
    const Engine::RenderExtent& extent)
{
    if (!ready || extent.width == 0 || extent.height == 0) return std::nullopt;

    int newScale = std::max(1, static_cast<int>(std::lround(guiScale)));
    bool resized = extent.width != width || extent.height != height;
    width = extent.width;
    height = extent.height;
    canvas->SetSize(width, height);

    int healthHearts = 0;
    int heartCount = HeartSlots(healthHearts);
    if (newScale != scale || resized || heartCount != builtHearts || healthHearts != builtHealthHearts)
    {
        scale = newScale;
        Build();
    }

    Refresh();
    RefreshChat(chat);
    input.Feed(*canvas, static_cast<float>(scale));
    Pincel::DrawData drawData = canvas->BuildDrawData();

    if (chat.open)
    {
        if (backspaceWatch && chatInput.GetText() == backspaceText) SetCommandMode(false);
        backspaceWatch = false;

        // A "/" typed or pasted at the start becomes the badge.
        std::string typed = chatInput.GetText();
        if (!commandMode && !chatSearching && !typed.empty() && typed[0] == '/')
        {
            SetCommandMode(true);
            chatInput.SetText(typed.substr(1));
        }
    }

    // Enter sends the set-aside lines and this one; Shift+Enter sets this one aside.
    std::optional<std::string> submitted;
    bool sending = false;
    if (chat.open && chatInput.InputSubmitted() && !StopChatSearch())
    {
        if (ImGui::GetIO().KeyShift)
        {
            if (!chatInput.GetText().empty())
            {
                chatQueue.push_back(ComposeChat());
                chatInput.SetText("");
                queueDirty = true;
            }
        }
        else
        {
            sending = true;
            for (const std::string& line : chatQueue) outgoing.push_back(line);
            if (!chatInput.GetText().empty()) outgoing.push_back(ComposeChat());
            for (const std::string& line : outgoing) RememberChat(line);
            chatQueue.clear();
            queueDirty = true;
            if (outgoing.empty()) submitted = std::string(); // Nothing typed: just close the box.
        }
    }

    // Lines go out one per interval, the first at once.
    double now = ImGui::GetTime();
    if (!submitted && !outgoing.empty() && (sending || !chat.open) && now >= nextSendTime)
    {
        submitted = std::move(outgoing.front());
        outgoing.pop_front();
        nextSendTime = now + SEND_INTERVAL;
    }
    if (rasterizer != nullptr) rasterizer->Upload(drawData);
    return submitted;
}

void HudRenderer::Record(Engine::FrameContext& frame)
{
    if (ready && rasterizer != nullptr) rasterizer->Record(frame);
}

} // namespace Volcano::GUI
