#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <thread>
#include <nlohmann/json.hpp>
#include "ServerList.hpp"
#include "../ControlRenderer.hpp"
#include "../GUIController.hpp"
#include "../models/Button.hpp"
#include "../../../Logger.hpp"
#include "../../../network/ServerPing.hpp"

namespace Volcano::GUI {

namespace {

using nlohmann::json;

std::filesystem::path ServerListPath()
{
    return std::filesystem::current_path() / SERVER_LIST_FILE;
}

std::string Trim(const std::string& text)
{
    size_t first = text.find_first_not_of(" \t");
    if (first == std::string::npos) return {};
    return text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

// The screen's data, shared by its callbacks, and the elements of the current build that update reacts to.
struct ListState {
    static constexpr size_t TIP_LINES = 5;

    struct Row {
        Pincel::Element card;
        Pincel::Element icon;
        Pincel::Element check;    // The checkbox overlaid on the icon.
        Pincel::Element checkBox;
        Pincel::Element info;     // The name and text column; sized to the room beside the buttons each frame.
        Pincel::Element right;    // The signal icon and buttons.
        int infoWidthShown = -1;
        Pincel::Element name;
        Pincel::Element motd;     // Rich text: the server's MOTD.
        Pincel::Element detail;   // Rich text: its address and version.
        Pincel::Element pingIcon; // Signal bars, colored by latency.
        Pincel::Element join;
        Pincel::Element edit;
        Pincel::Element remove;
        bool hasIcon = false;     // Whether `icon` was created.
        bool iconShown = false;   // Whether it shows the server's own icon rather than the placeholder.
        int pingTierShown = -1;   // Which signal icon is showing.
    };

    // Pings run on worker threads and land here, keyed by address. The update callback reads them each frame.
    struct Pings {
        std::mutex mutex;
        std::map<std::string, ServerStatus> results;
        std::set<std::string> started;
    };
    std::shared_ptr<Pings> pings = std::make_shared<Pings>();

    std::vector<ServerEntry> servers;
    std::string error;

    std::vector<Row> rows;       // In display order: grouped by category.
    std::vector<size_t> order;   // rows[i] is servers[order[i]].
    std::vector<char> selected;  // One per server: whether its checkbox is ticked.
    Pincel::Element container;   // The layout's "serverList" column, where the cards go.
    Pincel::Element addButton;
    Pincel::Element directButton;
    Pincel::Element backButton;
    Pincel::Element errorText;

    Pincel::Element bar;         // The command bar, shown with two or more selected.
    Pincel::Element barText;
    Pincel::Element moveUpButton;
    Pincel::Element moveDownButton;
    Pincel::Element barRemoveButton;

    Pincel::Element tip;         // The ping tooltip, over everything.
    Pincel::Element tipLines[TIP_LINES];
    std::string tipShown;

    // The add/edit form, shown in place of the list while `editing` is not NOT_EDITING.
    static constexpr int NOT_EDITING = -1;
    static constexpr int ADDING = -2;
    int editing = NOT_EDITING; // Or the index of the server being edited.
    std::string editName;
    std::string editAddress;
    std::string editCategory;
    Pincel::Element editNameInput;
    Pincel::Element editAddressInput;
    Pincel::Element editCategoryInput;
    Pincel::Element saveButton;
    Pincel::Element cancelButton;
};

constexpr float FORM_WIDTH = 480.0f;
constexpr float ROW_GAP = 4.0f;
constexpr float FIELD_GAP = 6.0f;
constexpr float MENU_BUTTON_WIDTH = 240.0f;
constexpr float CHECK_SIZE = 18.0f;
constexpr int ICON_BOX = 64;   // The server icon's width in a card.
constexpr int CARD_INSET = 9;  // A card's padding (8) and border (1), and the same again for the gaps between its columns, in units.
constexpr float BAR_HEIGHT = 56.0f;
constexpr float BAR_BUTTON = 110.0f;

// Pings the address in the background unless it already has been this session.
void StartPing(ListState& list, const std::string& address)
{
    auto pings = list.pings;
    {
        std::lock_guard<std::mutex> lock(pings->mutex);
        if (!pings->started.insert(address).second) return;
    }
    std::thread([pings, address]()
    {
        ServerStatus status = PingServer(address);
        std::lock_guard<std::mutex> lock(pings->mutex);
        pings->results[address] = status;
    }).detach();
}

// The pinged status for an address, or nothing while it is still in flight.
std::optional<ServerStatus> GetPing(ListState& list, const std::string& address)
{
    std::lock_guard<std::mutex> lock(list.pings->mutex);
    auto found = list.pings->results.find(address);
    if (found == list.pings->results.end()) return std::nullopt;
    return found->second;
}

// Drops legacy formatting codes (a section sign and the character after it) that servers leave in text.
std::string StripFormatting(const std::string& text)
{
    std::string out;
    for (size_t i = 0; i < text.size(); i++)
    {
        if (static_cast<unsigned char>(text[i]) == 0xC2 && i + 2 < text.size() && static_cast<unsigned char>(text[i + 1]) == 0xA7)
        {
            i += 2; // The code letter.
            continue;
        }
        out += text[i];
    }
    return out;
}

std::string MotdText(const std::optional<ServerStatus>& status)
{
    if (!status) return "Pinging...";
    if (!status->online) return "Can't connect to server";
    return StripFormatting(status->motd.empty() ? status->version : status->motd);
}

// 0 for no answer (yet), then 1 (slow) to 3 (fast).
int PingTier(const std::optional<ServerStatus>& status)
{
    if (!status || !status->online) return 0;
    if (status->latencyMs < 150) return 3;
    if (status->latencyMs < 300) return 2;
    return 1;
}

// A 16x16 signal icon: four bars, as many lit (green, yellow or red) as the tier says.
std::vector<uint8_t> PingIconPixels(int tier)
{
    constexpr int SIZE = 16;
    std::vector<uint8_t> pixels(SIZE * SIZE * 4, 0);
    const int lit = tier == 3 ? 4 : tier;
    const uint8_t color[3] = { tier == 3 ? uint8_t(80) : uint8_t(240), tier == 1 ? uint8_t(70) : uint8_t(tier == 2 ? 200 : 220), tier == 3 ? uint8_t(80) : uint8_t(60) };
    for (int bar = 0; bar < 4; bar++)
    {
        const int height = 4 * (bar + 1);
        for (int y = SIZE - height; y < SIZE; y++)
        {
            for (int x = bar * 4; x < bar * 4 + 3; x++)
            {
                uint8_t* pixel = &pixels[static_cast<size_t>(y * SIZE + x) * 4];
                if (bar < lit)
                {
                    pixel[0] = color[0]; pixel[1] = color[1]; pixel[2] = color[2];
                }
                else
                {
                    pixel[0] = pixel[1] = pixel[2] = 90;
                }
                pixel[3] = 255;
            }
        }
    }
    return pixels;
}

std::string CategoryKey(const std::string& category)
{
    std::string key = category;
    std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return key;
}

// Server indices in display order: uncategorized first, then categories alphabetically, each in saved order.
std::vector<size_t> DisplayOrder(const std::vector<ServerEntry>& servers)
{
    std::vector<size_t> order(servers.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&servers](size_t a, size_t b)
    {
        return CategoryKey(servers[a].category) < CategoryKey(servers[b].category);
    });
    return order;
}

using Attributes = std::initializer_list<std::pair<const char*, const char*>>;

// Sets layout attributes by name, as the same attributes of the XML would.
void Apply(Pincel::Element element, Attributes attributes)
{
    for (const auto& [name, value] : attributes)
    {
        if (!element.Set(name, value))
            Log::Warn(std::string("ServerList: ") + name + "=\"" + value + "\": " + std::string(Pincel::LastError()));
    }
}

// A button the way ServerList.xml and ServerListItem.model.xml write them: orange when primary, dark otherwise.
// `icon` is a file name in resources/volcano/icons/ (e.g. "play"), or empty for none.
Pincel::Element AddStyledButton(Pincel::Element parent, const char* label, bool primary, const char* icon = "")
{
    Pincel::Element button = parent.AddButton(label);
    if (icon[0] != '\0')
    {
        if (std::optional<Pincel::Element> image = button.AddImageFile(std::string("resources/volcano/icons/") + icon + ".png"))
        {
            image->MoveTo(button, 0);
            Apply(*image, { { "height", "15" }, { "imageFilter", "smooth" } });
            Apply(button, { { "gap", "6" }, { "alignItems", "center" } });
        }
    }
    if (primary)
    {
        Apply(button, { { "background", "#F97636" }, { "padding", "8 10 8 10" }, { "cornerRadius", "0" }, { "shadow", "0 3 0 #8A3610" },
            { "borderWidth", "1" }, { "borderColor", "#F97636" }, { "background:hover", "#D75414" }, { "background:pressed", "#D75414" } });
    }
    else
    {
        Apply(button, { { "background", "#1e1e1e" }, { "padding", "8 10 8 10" }, { "cornerRadius", "0" }, { "shadow", "0 3 0 #000000" },
            { "borderWidth", "1" }, { "borderColor", "#464646" }, { "background:hover", "#262626" }, { "background:pressed", "#141414" } });
    }
    if (std::optional<Pincel::Element> text = button.Child(icon[0] != '\0' ? 1 : 0))
        Apply(*text, { { "foreground", primary ? "#000000" : "#B9B9B9" }, { "fontWeight", "semibold" } });
    return button;
}

// The second line of a card: the address, then the server's version once it answers.
std::vector<Pincel::TextSpan> DetailSpans(const std::string& address, const std::optional<ServerStatus>& status)
{
    using Pincel::Color;
    std::vector<Pincel::TextSpan> spans;
    Pincel::TextSpan addressSpan;
    addressSpan.text = address;
    addressSpan.color = Color{ 172, 172, 172 };
    spans.push_back(addressSpan);
    if (status && status->online && !status->version.empty())
    {
        Pincel::TextSpan divider;
        divider.text = " | ";
        divider.color = Color{ 172, 172, 172 };
        spans.push_back(divider);
        Pincel::TextSpan version;
        version.text = StripFormatting(status->version);
        version.color = Color{ 205, 205, 205 };
        spans.push_back(version);
    }
    return spans;
}

std::vector<Pincel::TextSpan> MotdSpans(const std::optional<ServerStatus>& status)
{
    Pincel::TextSpan span;
    span.text = MotdText(status);
    span.color = Pincel::Color{ 247, 247, 247 };
    return { span };
}

// Shows the add/edit form over the list.
void BuildEdit(ControlRenderer& ui, ListState& list)
{
    using Pincel::Align;
    using Pincel::Color;
    using Pincel::Orientation;

    auto units = [&ui](float value) { return static_cast<uint16_t>(ui.Units(value)); };
    Pincel::Element column = ui.Overlay().AddStack(Orientation::Vertical);
    column.SetPosition(Pincel::Position::Fixed)
        .SetInsets(Pincel::Insets{ .left = 0, .top = 0, .right = 0, .bottom = 0 })
        .SetAlign(Align::Center, Align::Center)
        .SetBackground(Color{ 0, 0, 0, 0.85f });

    column.AddText(list.editing == ListState::ADDING ? "Add Server" : "Edit Server");
    auto addLabeled = [&](const char* label, const std::string& value, const char* hint)
    {
        column.AddText(label).SetForeground(Color{ 160, 160, 160 });
        Pincel::Element input = ui.AddField(column, FORM_WIDTH, hint);
        input.SetText(value);
        return input;
    };
    list.editNameInput = addLabeled("Server name", list.editName, "Minecraft server");
    list.editAddressInput = addLabeled("Address", list.editAddress, "host:port");
    list.editCategoryInput = addLabeled("Category", list.editCategory, "None");

    column.AddStack(Orientation::Vertical).SetSize(1, units(8.0f));
    Pincel::Element buttons = column.AddStack(Orientation::Horizontal);
    buttons.SetGap(units(FIELD_GAP));
    list.saveButton = ui.AddButton(buttons, list.editing == ListState::ADDING ? "Add" : "Save", MENU_BUTTON_WIDTH / 2.0f);
    list.cancelButton = ui.AddButton(buttons, "Cancel", MENU_BUTTON_WIDTH / 2.0f);

    list.errorText = column.AddText(list.error);
    list.errorText.SetForeground(Color{ 255, 102, 102 }).SetVisible(!list.error.empty());
}

// The saved servers grouped by category, one card each as ServerListItem.model.xml lays it out, inside the
// layout's "serverList" column; and a command bar at the bottom for acting on several selected servers at once.
void BuildList(ControlRenderer& ui, ListState& list)
{
    using Pincel::Align;
    using Pincel::Color;
    using Pincel::Orientation;

    list.rows.clear();
    std::optional<Pincel::Element> container = ui.Find("serverList");
    std::optional<Pincel::Element> addServer = ui.Find("addServer");
    std::optional<Pincel::Element> directConnect = ui.Find("directConnect");
    if (!container || !addServer || !directConnect)
    {
        Log::Error("ServerList: layouts/ServerList.xml is missing its serverList, addServer or directConnect element");
        return;
    }
    list.addButton = *addServer;
    list.directButton = *directConnect;
    list.container = *container;

    auto units = [&ui](float value) { return static_cast<uint16_t>(ui.Units(value)); };
    list.selected.resize(list.servers.size(), 0);
    list.order = DisplayOrder(list.servers);

    // Back sits beside the layout's buttons, in the same style as Direct Connect.
    if (std::optional<Pincel::Element> buttonRow = addServer->Parent())
        list.backButton = AddStyledButton(*buttonRow, "Back", false);

    if (list.servers.empty())
    {
        Apply(container->AddText("No servers saved. Add one below."), { { "foreground", "#999999" } });
    }
    for (size_t k = 0; k < list.order.size(); k++)
    {
        const ServerEntry& server = list.servers[list.order[k]];

        // A label whenever the category changes.
        if (!server.category.empty() && (k == 0 || CategoryKey(server.category) != CategoryKey(list.servers[list.order[k - 1]].category)))
            Apply(container->AddText(server.category), { { "foreground", "#ffaa00" } });

        StartPing(list, server.address);
        std::optional<ServerStatus> status = GetPing(list, server.address);

        ListState::Row entry;
        entry.card = container->AddStack(Orientation::Horizontal);
        Apply(entry.card, { { "background", "#ffffff1A" }, { "cornerRadius", "0" }, { "padding", "8" }, { "gap", "8" },
            { "width", "fill" }, { "borderColor", "#ffffff33" }, { "borderWidth", "1" }, { "alignItems:y", "center" } });

        // The server's icon, or a grey square until it arrives, with a checkbox laid over it.
        Pincel::Element iconBox = entry.card.AddStack(Orientation::Vertical);
        iconBox.SetSize(units(64.0f), units(64.0f));
        const bool hasIcon = status && !status->icon.empty();
        std::vector<uint8_t> blank(64 * 64 * 4, 60);
        std::optional<Pincel::Element> icon = hasIcon
            ? iconBox.AddImage(status->icon.data(), status->iconWidth, status->iconHeight)
            : iconBox.AddImage(blank.data(), 64, 64);
        if (icon)
        {
            entry.icon = *icon;
            entry.icon.SetSize(units(64.0f), units(64.0f)).SetImageFilter(Pincel::ImageFilter::Nearest).SetCornerRadius(0);
            entry.iconShown = hasIcon;
            entry.hasIcon = true;
        }
        entry.check = iconBox.AddStack(Orientation::Vertical);
        entry.check.SetPosition(Pincel::Position::Absolute)
            .SetInsets(Pincel::Insets{ .left = 0, .top = 0, .right = 0, .bottom = 0 })
            .SetAlign(Align::Center, Align::Center)
            .SetBackground(Color{ 0, 0, 0, 0.55f })
            .SetCornerRadius(0)
            .SetVisible(false);
        entry.checkBox = entry.check.AddStack(Orientation::Vertical);
        entry.checkBox.SetSize(units(CHECK_SIZE), units(CHECK_SIZE))
            .SetBackground(Color{ 0, 0, 0, 0.6f })
            .SetBorder(units(2.0f), Color{ 255, 255, 255 })
            .SetCornerRadius(0);

        // Name and the two lines of text.
        Pincel::Element info = entry.card.AddStack(Orientation::Vertical);
        Apply(info, { { "cornerRadius", "0" }, { "width", "fill" }, { "alignItems:y", "center" } });
        entry.info = info;
        entry.name = info.AddText(server.name);
        Apply(entry.name, { { "foreground", "#f7f7f7" }, { "fontSize", "22" }, { "fontWeight", "semibold" }, { "margin", "0 0 4 0" } });
        entry.motd = info.AddRichText(MotdSpans(status));
        entry.detail = info.AddRichText(DetailSpans(server.address, status));

        // The signal icon over the buttons.
        Pincel::Element right = entry.card.AddStack(Orientation::Vertical);
        entry.right = right;
        Apply(right, { { "cornerRadius", "0" }, { "gap", "4" }, { "alignItems:x", "right" }, { "alignItems:y", "center" } });
        entry.pingTierShown = PingTier(status);
        std::vector<uint8_t> signal = PingIconPixels(entry.pingTierShown);
        if (std::optional<Pincel::Element> pingIcon = right.AddImage(signal.data(), 16, 16))
        {
            entry.pingIcon = *pingIcon;
            entry.pingIcon.SetSize(units(24.0f), units(24.0f)).SetImageFilter(Pincel::ImageFilter::Smooth);
        }
        Pincel::Element buttons = right.AddStack(Orientation::Horizontal);
        buttons.SetGap(units(8.0f)).SetAlign(Align::Start, Align::Center);
        entry.join = AddStyledButton(buttons, "Join Server", true);
        entry.edit = AddStyledButton(buttons, "Edit", false, "pencil");
        entry.remove = AddStyledButton(buttons, "Delete", false, "trash-can");

        list.rows.push_back(entry);
    }

    // Under the layout's own content: what went wrong, if anything.
    Pincel::Element errorParent = container->Parent().value_or(*container);
    list.errorText = errorParent.AddText(list.error);
    list.errorText.SetForeground(Color{ 255, 102, 102 }).SetVisible(!list.error.empty());

    // The command bar, over the bottom edge. Only shown with two or more servers selected.
    list.bar = ui.Overlay().AddStack(Orientation::Horizontal);
    list.bar.SetPosition(Pincel::Position::Fixed)
        .SetInsets(Pincel::Insets{ .left = 0, .top = std::nullopt, .right = 0, .bottom = 0 })
        .SetSize(0, units(BAR_HEIGHT))
        .SetAlign(Align::Center, Align::Center)
        .SetGap(units(FIELD_GAP))
        .SetBackground(Color{ 16, 16, 16, 0.85f })
        .SetVisible(false);
    list.barText = list.bar.AddText("");
    list.moveUpButton = ui.AddButton(list.bar, "Move Up", BAR_BUTTON, "resources/volcano/icons/chevron-up.png");
    list.moveDownButton = ui.AddButton(list.bar, "Move Down", BAR_BUTTON, "resources/volcano/icons/chevron-down.png");
    list.barRemoveButton = ui.AddButton(list.bar, "Remove", BAR_BUTTON, "resources/volcano/icons/trash-can.png");

    // The ping tooltip follows the mouse over a signal icon.
    list.tip = ui.Overlay().AddStack(Orientation::Vertical);
    list.tip.SetPosition(Pincel::Position::Fixed)
        .SetPointerEvents(Pincel::PointerEvents::None)
        .SetPadding(units(ROW_GAP + 2.0f))
        .SetBackground(Color{ 16, 16, 16, 0.95f })
        .SetBorder(units(1.0f), Color{ 90, 90, 90 })
        .SetCornerRadius(units(4.0f))
        .SetVisible(false);
    for (Pincel::Element& line : list.tipLines) line = list.tip.AddText("");
    list.tipShown.clear();

    if (list.editing != ListState::NOT_EDITING) BuildEdit(ui, list);
}

int SelectedCount(const ListState& list)
{
    return static_cast<int>(std::count(list.selected.begin(), list.selected.end(), 1));
}

// Moves the selected servers one place up or down within their category, keeping a block of neighbours together.
// The list is saved in display order afterwards.
void MoveSelected(ListState& list, bool up)
{
    std::vector<size_t> order = DisplayOrder(list.servers);
    const size_t count = order.size();
    for (size_t step = 0; step < count; step++)
    {
        const size_t i = up ? step : count - 1 - step;
        if (up ? i == 0 : i + 1 == count) continue;
        const size_t other = up ? i - 1 : i + 1;
        if (!list.selected[order[i]] || list.selected[order[other]]) continue;
        if (CategoryKey(list.servers[order[i]].category) != CategoryKey(list.servers[order[other]].category)) continue;
        std::swap(order[i], order[other]);
    }

    std::vector<ServerEntry> servers;
    std::vector<char> selected;
    for (size_t index : order)
    {
        servers.push_back(list.servers[index]);
        selected.push_back(list.selected[index]);
    }
    list.servers = std::move(servers);
    list.selected = std::move(selected);
}

void RemoveSelected(ListState& list)
{
    for (size_t i = list.servers.size(); i-- > 0;)
    {
        if (!list.selected[i]) continue;
        list.servers.erase(list.servers.begin() + static_cast<std::ptrdiff_t>(i));
        list.selected.erase(list.selected.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void UpdateEdit(ControlRenderer& ui, ListState& list)
{
    if (list.editNameInput.InputChanged()) list.editName = list.editNameInput.GetText();
    if (list.editAddressInput.InputChanged()) list.editAddress = list.editAddressInput.GetText();
    if (list.editCategoryInput.InputChanged()) list.editCategory = list.editCategoryInput.GetText();

    if (list.saveButton.WasClicked() || list.editAddressInput.InputSubmitted())
    {
        ui.PlayClick();
        std::string address = Trim(list.editAddress);
        if (address.empty())
        {
            list.error = "The address can't be empty";
        }
        else
        {
            if (list.editing == ListState::ADDING)
            {
                list.servers.emplace_back();
                list.selected.push_back(0);
            }
            ServerEntry& server = list.servers[list.editing == ListState::ADDING ? list.servers.size() - 1 : static_cast<size_t>(list.editing)];
            std::string name = Trim(list.editName);
            server.name = name.empty() ? "Minecraft server" : name;
            server.address = address;
            server.category = Trim(list.editCategory);
            list.error = SaveServers(list.servers) ? "" : "Could not save servers.json";
            list.editing = ListState::NOT_EDITING;
        }
        ui.Rebuild();
    }
    else if (list.cancelButton.WasClicked())
    {
        ui.PlayClick();
        list.editing = ListState::NOT_EDITING;
        list.error.clear();
        ui.Rebuild();
    }
}

// What the ping tooltip says for a server's status; unused lines are empty.
// The status reply has no brand field: servers put it ahead of the version, as
// in "Paper 26.1.2".
std::array<std::string, ListState::TIP_LINES> PingTipLines(
        const std::optional<ServerStatus>& status)
{
    if (!status) return { "Pinging..." };
    if (!status->online) return { "No response", status->error };

    const std::string name = StripFormatting(status->version);
    size_t split = 0; // Where the first word starting with a digit begins.
    while (split < name.size()
            && !(std::isdigit(static_cast<unsigned char>(name[split]))
                    && (split == 0 || name[split - 1] == ' ')))
    {
        split++;
    }
    std::string brand = Trim(name.substr(0, split));
    std::string version = name.substr(split);
    if (version.empty()) std::swap(brand, version); // No number at all.

    return {
        "Latency: " + std::to_string(status->latencyMs) + " ms",
        "Players: " + std::to_string(status->playersOnline) + "/"
                + std::to_string(status->playersMax),
        brand.empty() ? "" : "Brand: " + brand,
        "Version: " + version,
        "Protocol: " + std::to_string(status->protocol),
    };
}

void UpdateList(ControlRenderer& ui, ListState& list, const ServerListActions& actions)
{
    using Pincel::Color;

    if (list.editing != ListState::NOT_EDITING)
    {
        UpdateEdit(ui, list);
        return;
    }

    list.selected.resize(list.servers.size(), 0);
    const int selectedCount = SelectedCount(list);
    const size_t rowCount = std::min(list.rows.size(), list.order.size());
    int hoveredPing = -1;

    for (size_t i = 0; i < rowCount; i++)
    {
        ListState::Row& row = list.rows[i];
        const size_t server = list.order[i];
        std::optional<ServerStatus> status = GetPing(list, list.servers[server].address);
        if (row.hasIcon && !row.iconShown && status && !status->icon.empty())
            row.iconShown = row.icon.SetImage(status->icon.data(), status->iconWidth, status->iconHeight);
        // The text column takes the card's width less the icon and buttons, so its text wraps there and the
        // card grows with it, rather than squeezing the buttons.
        Pincel::Element::Rect cardRect = row.card.GetRect();
        Pincel::Element::Rect rightRect = row.right.GetRect();
        if (cardRect.w > 0 && rightRect.w > 0)
        {
            int infoWidth = std::max(64, cardRect.w - rightRect.w - ICON_BOX - 4 * CARD_INSET);
            if (infoWidth != row.infoWidthShown && row.info.Set("width", std::to_string(infoWidth))) row.infoWidthShown = infoWidth;
        }
        row.motd.SetSpans(MotdSpans(status)); // The same spans cost nothing.
        row.detail.SetSpans(DetailSpans(list.servers[server].address, status));
        const int tier = PingTier(status);
        if (tier != row.pingTierShown)
        {
            std::vector<uint8_t> signal = PingIconPixels(tier);
            if (row.pingIcon.SetImage(signal.data(), 16, 16)) row.pingTierShown = tier;
        }

        const bool selected = list.selected[server] != 0;
        row.card.SetBorder(static_cast<uint16_t>(ui.Units(1.0f)), selected ? Color{ 255, 170, 0 } : Color{ 255, 255, 255, 0.2f });
        row.check.SetVisible(selected || selectedCount > 0 || row.card.IsHovered());
        row.checkBox.SetBackground(selected ? Color{ 255, 170, 0 } : Color{ 0, 0, 0, 0.6f });
        if (row.pingIcon.IsHovered()) hoveredPing = static_cast<int>(i);
    }

    // The ping tooltip, beside the mouse.
    if (hoveredPing >= 0 && !std::isnan(ui.Mouse().x))
    {
        const size_t server = list.order[static_cast<size_t>(hoveredPing)];
        const auto lines = PingTipLines(GetPing(list, list.servers[server].address));
        std::string joined;
        for (const std::string& line : lines) joined += line + "\n";
        if (joined != list.tipShown)
        {
            for (size_t n = 0; n < ListState::TIP_LINES; n++)
            {
                list.tipLines[n].SetText(lines[n]);
                list.tipLines[n].SetVisible(!lines[n].empty());
            }
            list.tipShown = joined;
        }
        // The icon is at the right edge, so the tip opens to the left of the mouse.
        const int tipLeft = std::max(0, static_cast<int>(ui.Mouse().x) - ui.Units(14.0f) - list.tip.GetRect().w);
        list.tip.SetInsets(Pincel::Insets{ .left = tipLeft, .top = static_cast<int>(ui.Mouse().y) + ui.Units(14.0f), .right = std::nullopt });
        list.tip.SetVisible(true);
    }
    else
    {
        list.tip.SetVisible(false);
    }

    list.bar.SetVisible(selectedCount >= 2);
    if (selectedCount >= 2) list.barText.SetText(std::to_string(selectedCount) + " selected");

    for (size_t i = 0; i < rowCount; i++)
    {
        const size_t server = list.order[i];
        if (list.rows[i].check.WasClicked())
        {
            ui.PlayClick();
            list.selected[server] = list.selected[server] ? 0 : 1;
            return;
        }
        if (list.rows[i].join.WasClicked())
        {
            ui.PlayClick();
            ServerEntry entry = list.servers[server];
            if (actions.join) actions.join(entry);
            return;
        }
        if (list.rows[i].edit.WasClicked())
        {
            ui.PlayClick();
            list.editing = static_cast<int>(server);
            list.editName = list.servers[server].name;
            list.editAddress = list.servers[server].address;
            list.editCategory = list.servers[server].category;
            list.error.clear();
            ui.Rebuild();
            return;
        }
        if (list.rows[i].remove.WasClicked())
        {
            ui.PlayClick();
            list.servers.erase(list.servers.begin() + static_cast<std::ptrdiff_t>(server));
            list.selected.erase(list.selected.begin() + static_cast<std::ptrdiff_t>(server));
            list.error = SaveServers(list.servers) ? "" : "Could not save servers.json";
            ui.Rebuild();
            return;
        }
    }

    if (selectedCount >= 2)
    {
        const bool up = list.moveUpButton.WasClicked();
        if (up || list.moveDownButton.WasClicked())
        {
            ui.PlayClick();
            MoveSelected(list, up);
            list.error = SaveServers(list.servers) ? "" : "Could not save servers.json";
            ui.Rebuild();
            return;
        }
        if (list.barRemoveButton.WasClicked())
        {
            ui.PlayClick();
            RemoveSelected(list);
            list.error = SaveServers(list.servers) ? "" : "Could not save servers.json";
            ui.Rebuild();
            return;
        }
    }

    if (list.addButton.WasClicked())
    {
        ui.PlayClick();
        list.editing = ListState::ADDING;
        list.editName.clear();
        list.editAddress.clear();
        list.editCategory.clear();
        list.error.clear();
        ui.Rebuild();
    }
    else if (list.directButton.WasClicked())
    {
        ui.PlayClick();
        if (actions.directConnect) actions.directConnect();
    }
    else if (list.backButton.WasClicked())
    {
        ui.PlayClick();
        if (actions.back) actions.back();
    }
}

} // namespace

std::vector<ServerEntry> GetServers()
{
    namespace fs = std::filesystem;
    const fs::path path = ServerListPath();

    std::error_code error;
    if (!fs::exists(path, error))
    {
        std::vector<ServerEntry> empty;
        SaveServers(empty); // Leaves a file to edit by hand.
        return empty;
    }

    std::ifstream stream(path);
    if (!stream.is_open())
    {
        Log::Error("Failed to open the server list file.");
        return {};
    }

    try
    {
        json parsed = json::parse(stream);
        if (!parsed.is_array()) throw std::runtime_error("the server list must be an array");

        std::vector<ServerEntry> list;
        for (const json& entry : parsed)
        {
            ServerEntry server;
            server.name = entry.value("name", server.name);
            server.address = entry.value("address", std::string());
            server.category = entry.value("category", std::string());
            if (!server.address.empty()) list.push_back(server);
        }
        return list;
    }
    catch (const std::exception& e)
    {
        Log::Error(std::string("Server list file is invalid (") + e.what() + "); moved to servers.json.bad.");
        stream.close();
        fs::rename(path, path.string() + ".bad", error);
        return {};
    }
}

bool SaveServers(const std::vector<ServerEntry>& servers)
{
    json out = json::array();
    for (const ServerEntry& server : servers) out.push_back({ { "name", server.name }, { "address", server.address }, { "category", server.category } });

    std::ofstream stream(ServerListPath());
    if (!stream.is_open())
    {
        Log::Error("Failed to write the server list file.");
        return false;
    }
    stream << out.dump(4) << "\n";
    return stream.good();
}

Screen* CreateServerList(ServerListActions actions)
{
    Screen* screen = GUIController::CreateScreen("ServerList.xml");
    screen->title = "Multiplayer";
    screen->pixelFont = true;

    // Used instead of the layout if layouts/ServerList.xml can't be loaded, so the screen can still be left.
    auto* back = new Button("Back");
    back->AddClickHandler(new std::function<void()>([actions] { if (actions.back) actions.back(); }));
    screen->components.push_back(back);

    auto list = std::make_shared<ListState>();
    list->servers = GetServers();

    screen->build = [list](ControlRenderer& ui) { BuildList(ui, *list); };
    screen->update = [list, actions](ControlRenderer& ui) { UpdateList(ui, *list, actions); };
    return screen;
}

} // namespace Volcano::GUI
