#include <algorithm>
#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <vector>
#include <chrono>
#include <fstream>
#include <optional>
#include <nlohmann/json.hpp>
#include "ResourcePacksScreen.hpp"
#include "../../../Config.hpp"
#include "../../../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "../../../resources/ResourceReloader.hpp"
#include "../../../resources/ZipArchive.hpp"

namespace Volcano::GUI {

namespace {

namespace fs = std::filesystem;

using Pincel::Element;
using Pincel::Orientation;

constexpr double RESCAN_SECONDS = 2.0;
constexpr const char* BASE_PACK_PATH = "resources/minecraft";

struct PackInfo {
    std::string name;
    std::string description;
};

// A pack.mcmeta description as plain text, or empty.
std::string ReadDescription(const std::string& path)
{
    std::optional<std::vector<uint8_t>> bytes;
    if (fs::is_directory(path))
    {
        std::ifstream file(path + "/pack.mcmeta", std::ios::binary);
        if (file) bytes = std::vector<uint8_t>(std::istreambuf_iterator<char>(file), {});
    }
    else if (auto zip = ZipArchive::Open(path))
    {
        bytes = zip->Read("pack.mcmeta");
    }
    if (!bytes) return {};

    nlohmann::json meta = nlohmann::json::parse(bytes->begin(), bytes->end(), nullptr, false);
    if (!meta.is_object() || !meta.contains("pack") || !meta["pack"].is_object()) return {};
    const nlohmann::json& description = meta["pack"].value("description", nlohmann::json());
    if (description.is_string()) return description.get<std::string>();
    if (description.is_object() && description.contains("text") && description["text"].is_string())
    {
        return description["text"].get<std::string>();
    }
    return {};
}

void Scan(Config& config, std::vector<PackInfo>& out)
{
    out.clear();
    std::set<std::string> seen;
    for (const std::string& dir : { config.ResolvePath("resourcepacks"), std::string("resources/resourcepacks") })
    {
        std::error_code error;
        if (!fs::is_directory(dir, error)) continue;
        for (const fs::directory_entry& entry : fs::directory_iterator(dir, error))
        {
            std::string name = entry.path().filename().string();
            bool isZip = entry.is_regular_file() && entry.path().extension() == ".zip";
            if (!isZip && !entry.is_directory()) continue;
            if (!seen.insert(name).second) continue;
            out.push_back({ name, ReadDescription(entry.path().string()) });
        }
    }
    std::sort(out.begin(), out.end(), [](const PackInfo& a, const PackInfo& b) { return a.name < b.name; });
}

class ResourcePacksPane : public SettingsPane {
public:
    explicit ResourcePacksPane(Application* application) : state(application) {}

    void Build(ControlRenderer& ui, Element parent) override
    {
        (void)ui;
        buttons.clear();
        Config& config = *state->config;
        Scan(config, found);
        lastScan = Now();
        active = config.GetStringArray("Graphics.ResourcePacks");

        Element hint = parent.AddText("Packs go in the resourcepacks folder next to the game. Changes apply when you leave this tab or press Back.");
        ApplyAttributes(hint, { { "foreground", "#999999" } });

        Element columns = parent.AddStack(Orientation::Horizontal);
        ApplyAttributes(columns, { { "width", "fill" }, { "gap", "12" } });

        // Available: packs on disk that aren't active.
        Element available = AddList(columns, "Available");
        int shown = 0;
        for (const PackInfo& info : found)
        {
            if (std::find(active.begin(), active.end(), info.name) != active.end()) continue;
            shown++;
            Element row = AddRow(available, info.name, info.description, false);
            buttons.push_back({ Action::Add, info.name, 0, AddSettingsButton(row, "Add", "70") });
        }
        if (shown == 0) ApplyAttributes(available.AddText("Nothing else in the resourcepacks folder."), { { "foreground", "#999999" } });

        // Active: in priority order, then the base pack.
        Element activeList = AddList(columns, "Active (top wins)");
        for (size_t i = 0; i < active.size(); i++)
        {
            const PackInfo* info = Describe(active[i]);
            Element row = AddRow(activeList, info == nullptr ? active[i] + " (missing)" : active[i],
                info == nullptr ? "" : info->description, info == nullptr);
            buttons.push_back({ Action::Up, active[i], i, AddSettingsButton(row, "^", "34") });
            buttons.push_back({ Action::Down, active[i], i, AddSettingsButton(row, "v", "34") });
            buttons.push_back({ Action::Remove, active[i], i, AddSettingsButton(row, "Remove", "80") });
        }

        // The base pack can't be removed or moved: it is the floor every lookup falls to.
        bool baseThere = fs::is_directory(BASE_PACK_PATH);
        ApplyAttributes(activeList.AddText(baseThere ? "Default (base) - required" : "Default (base) - missing!"),
            { { "foreground", baseThere ? "#e8eaed" : "#ff5959" }, { "margin", "8 0 0 0" } });
        ApplyAttributes(activeList.AddText(baseThere ? "The game's own assets. Always the lowest layer." : "Nothing can render without it."),
            { { "foreground", "#999999" } });
    }

    void Update(ControlRenderer& ui) override
    {
        helpTitle.clear();
        helpText.clear();

        for (const PackButton& button : buttons)
        {
            if (button.element.IsHovered())
            {
                helpTitle = button.name;
                switch (button.action)
                {
                    case Action::Add: helpText = "Adds this pack on top of the others, so it wins over the ones below."; break;
                    case Action::Up: helpText = "Moves this pack up. Packs higher in the list win over the ones below."; break;
                    case Action::Down: helpText = "Moves this pack down."; break;
                    case Action::Remove: helpText = "Stops using this pack."; break;
                }
            }
        }
        for (const PackButton& button : buttons)
        {
            if (!button.element.WasClicked()) continue;
            ui.PlayClick();
            if (Apply(button)) ui.Rebuild();
            return;
        }

        // Packs dropped into the folder show up without reopening the screen.
        if (Now() - lastScan > RESCAN_SECONDS)
        {
            std::vector<PackInfo> latest;
            Scan(*state->config, latest);
            bool same = latest.size() == found.size();
            for (size_t i = 0; same && i < latest.size(); i++) same = latest[i].name == found[i].name;
            lastScan = Now();
            if (!same) ui.Rebuild();
        }
    }

    // The packs reload once, when the tab is left, however many changes were made.
    void Leave() override
    {
        if (changed) ResourceReloader::Request();
        changed = false;
    }

private:
    enum class Action { Add, Up, Down, Remove };
    struct PackButton {
        Action action;
        std::string name;
        size_t index; // In the active list.
        Element element;
    };

    static double Now()
    {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    const PackInfo* Describe(const std::string& name) const
    {
        for (const PackInfo& info : found)
        {
            if (info.name == name) return &info;
        }
        return nullptr;
    }

    // A titled box for one of the two lists.
    static Element AddList(Element columns, const char* title)
    {
        Element box = columns.AddStack(Orientation::Vertical);
        ApplyAttributes(box, { { "width", "1" }, { "weight", "1" }, { "gap", "6" }, { "padding", "10" },
            { "cornerRadius", "8" }, { "background", "#ffffff1A" } });
        ApplyAttributes(box.AddText(title), { { "foreground", "#ffaa00" } });
        return box;
    }

    // A pack's name and description with room on the right for its buttons, which are added to the returned row.
    static Element AddRow(Element list, const std::string& name, const std::string& description, bool missing)
    {
        Element row = list.AddStack(Orientation::Horizontal);
        ApplyAttributes(row, { { "width", "fill" }, { "gap", "4" }, { "alignItems:y", "center" } });
        Element info = row.AddStack(Orientation::Vertical);
        ApplyAttributes(info, { { "width", "1" }, { "weight", "1" } });
        ApplyAttributes(info.AddText(name), { { "foreground", missing ? "#ff5959" : "#f7f7f7" } });
        if (!description.empty()) ApplyAttributes(info.AddText(description), { { "foreground", "#999999" }, { "fontSize", "16" } });
        return row;
    }

    // Edits the active list for a clicked button and saves it; whether the list changed.
    bool Apply(const PackButton& button)
    {
        std::vector<std::string> list = active;
        switch (button.action)
        {
            case Action::Add:
                list.insert(list.begin(), button.name);
                break;
            case Action::Up:
                if (button.index == 0 || button.index >= list.size()) return false;
                std::swap(list[button.index], list[button.index - 1]);
                break;
            case Action::Down:
                if (button.index + 1 >= list.size()) return false;
                std::swap(list[button.index], list[button.index + 1]);
                break;
            case Action::Remove:
                if (button.index >= list.size()) return false;
                list.erase(list.begin() + static_cast<std::ptrdiff_t>(button.index));
                break;
        }
        state->config->SetStringArray("Graphics.ResourcePacks", list);
        changed = true;
        return true;
    }

    Application* state;
    std::vector<PackInfo> found; // Packs on disk, by name.
    std::vector<std::string> active;
    std::vector<PackButton> buttons;
    double lastScan = 0.0;
    bool changed = false; // Active list edited since the tab was last left.
};

} // namespace

std::shared_ptr<SettingsPane> CreateResourcePacksPane(Application* state)
{
    return std::make_shared<ResourcePacksPane>(state);
}

} // namespace Volcano::GUI
