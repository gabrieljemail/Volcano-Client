#include "WidgetManager.hpp"
#include <algorithm>
#include <cmath>
#include <exception>
#include <fstream>
#include <iterator>
#include <nlohmann/json.hpp>
#include "Logger.hpp"
#include "../PincelSprite.hpp"

namespace Volcano::GUI {

namespace {

constexpr const char* ANCHOR_NAMES[] = {
    "TopLeft", "TopCenter", "TopRight",
    "MiddleLeft", "Center", "MiddleRight",
    "BottomLeft", "BottomCenter", "BottomRight",
};

constexpr const char* HUD_SPRITES = "assets/minecraft/textures/gui/sprites/hud/";

// How far along each axis of a rectangle an anchor is: 0, a half or 1.
std::pair<float, float> Fraction(Anchor anchor)
{
    int index = static_cast<int>(anchor);
    return { static_cast<float>(index % 3) * 0.5f, static_cast<float>(index / 3) * 0.5f };
}

} // namespace

// ---- Sprites ----

std::string HudSpritePath(const std::string& name)
{
    return HUD_SPRITES + name;
}

Pincel::Element PlaceAt(Pincel::Element element, int left, int top)
{
    Pincel::Insets insets;
    insets.left = left;
    insets.top = top;
    element.SetPosition(Pincel::Position::Absolute).SetInsets(insets).SetPointerEvents(Pincel::PointerEvents::None);
    return element;
}

Pincel::Element AddHudSprite(Pincel::Element parent, const std::string& path, int logicalWidth, int logicalHeight,
    int left, int top, int art, int cropWidth)
{
    const Sprite& sprite = Sprite::Cached(path);
    auto image = sprite.Region(logicalWidth, logicalHeight, 0, 0, cropWidth > 0 ? cropWidth : logicalWidth, logicalHeight, art).AddTo(parent);
    return image ? PlaceAt(*image, left, top) : Pincel::Element();
}

// ---- Names ----

const char* WidgetManager::AnchorName(Anchor anchor)
{
    return ANCHOR_NAMES[static_cast<size_t>(anchor)];
}

std::optional<Anchor> WidgetManager::AnchorFromName(const std::string& name)
{
    for (size_t i = 0; i < std::size(ANCHOR_NAMES); i++)
    {
        if (name == ANCHOR_NAMES[i]) return static_cast<Anchor>(i);
    }
    return std::nullopt;
}

// ---- Registry ----

WidgetManager::Entry* WidgetManager::FindEntry(const std::string& id)
{
    for (Entry& entry : entries)
    {
        if (id == entry.widget->Id()) return &entry;
    }
    return nullptr;
}

const WidgetManager::Entry* WidgetManager::FindEntry(const std::string& id) const
{
    for (const Entry& entry : entries)
    {
        if (id == entry.widget->Id()) return &entry;
    }
    return nullptr;
}

void WidgetManager::Register(std::unique_ptr<Widget> widget)
{
    if (!widget) return;
    std::string id = widget->Id();
    Unregister(id);

    Entry entry;
    auto savedLayout = saved.find(id);
    entry.layout = savedLayout != saved.end() ? savedLayout->second : widget->DefaultLayout();
    entry.widget = std::move(widget);
    entries.push_back(std::move(entry));

    // Added while the HUD is already up (a mod, later): give it a box now rather than at the next rebuild.
    if (canvas != nullptr && lastWidth > 0) BuildEntry(entries.back(), lastScale, lastWidth, lastHeight);
}

bool WidgetManager::Unregister(const std::string& id)
{
    for (auto it = entries.begin(); it != entries.end(); ++it)
    {
        if (id != it->widget->Id()) continue;
        if (it->built) it->box.SetVisible(false); // The box goes with the next rebuild of the canvas.
        entries.erase(it);
        return true;
    }
    return false;
}

Widget* WidgetManager::Find(const std::string& id) const
{
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->widget.get() : nullptr;
}

void WidgetManager::Clear()
{
    entries.clear();
    canvas = nullptr;
    lastWidth = 0;
}

std::vector<WidgetManager::Placement> WidgetManager::List() const
{
    std::vector<Placement> list;
    list.reserve(entries.size());
    for (const Entry& entry : entries)
    {
        Placement placement;
        placement.id = entry.widget->Id();
        placement.name = entry.widget->Name();
        placement.layout = entry.layout;
        placement.defaultLayout = entry.widget->DefaultLayout();
        placement.enabled = entry.layout.visible && entry.widget->Enabled();
        placement.shown = entry.built && entry.layout.visible && entry.shown;
        if (std::optional<Widget::Bounds> bounds = entry.widget->HostedBounds())
        {
            placement.shown = bounds->width > 0 && bounds->height > 0;
            placement.x = bounds->x;
            placement.y = bounds->y;
            placement.width = bounds->width;
            placement.height = bounds->height;
        }
        else if (placement.shown)
        {
            Pincel::Element::Rect rect = entry.box.GetRect();
            placement.x = rect.x;
            placement.y = rect.y;
            placement.width = rect.w;
            placement.height = rect.h;
        }
        list.push_back(std::move(placement));
    }
    return list;
}

// ---- Layouts ----

WidgetLayout WidgetManager::GetLayout(const std::string& id) const
{
    const Entry* entry = FindEntry(id);
    return entry != nullptr ? entry->layout : WidgetLayout{};
}

void WidgetManager::SetLayout(const std::string& id, const WidgetLayout& layout)
{
    Entry* entry = FindEntry(id);
    if (entry == nullptr) return;
    if (layout.scale != entry->layout.scale) entry->rebuild = true;
    entry->layout = layout;
    entry->layout.scale = std::clamp(entry->layout.scale, 0.25f, 4.0f);
    saved[id] = entry->layout;
    entry->left.reset(); // Place it again.
    entry->top.reset();
}

void WidgetManager::RequestRebuild(const std::string& id)
{
    if (Entry* entry = FindEntry(id)) entry->rebuild = true;
}

void WidgetManager::ResetLayout(const std::string& id)
{
    Entry* entry = FindEntry(id);
    if (entry == nullptr) return;
    saved.erase(id);
    WidgetLayout fresh = entry->widget->DefaultLayout();
    if (fresh.scale != entry->layout.scale) entry->rebuild = true;
    entry->layout = fresh;
    entry->left.reset();
    entry->top.reset();
}

bool WidgetManager::LoadLayouts(const std::string& path)
{
    std::ifstream file(path);
    if (!file) return false; // No saved layout: the defaults stand.

    try
    {
        nlohmann::json root = nlohmann::json::parse(file);
        auto widgets = root.find("widgets");
        if (widgets == root.end() || !widgets->is_object()) return false;

        for (const auto& [id, value] : widgets->items())
        {
            if (!value.is_object()) continue;

            const Entry* known = FindEntry(id);
            WidgetLayout layout = known != nullptr ? known->widget->DefaultLayout() : WidgetLayout{};
            if (auto anchor = AnchorFromName(value.value("anchor", std::string()))) layout.anchor = *anchor;
            if (auto pivot = AnchorFromName(value.value("pivot", std::string()))) layout.pivot = *pivot;
            layout.x = value.value("x", layout.x);
            layout.y = value.value("y", layout.y);
            layout.scale = std::clamp(value.value("scale", layout.scale), 0.25f, 4.0f);
            layout.visible = value.value("visible", layout.visible);
            saved[id] = layout;
            if (known != nullptr) SetLayout(id, layout);
        }
        return true;
    }
    catch (const std::exception& e)
    {
        Log::Warn(std::string("[HUD] Couldn't read ") + path + ": " + e.what());
        return false;
    }
}

bool WidgetManager::SaveLayouts(const std::string& path) const
{
    // Layouts read for widgets that aren't here now (a mod that is off) are kept.
    std::map<std::string, WidgetLayout> layouts = saved;
    for (const Entry& entry : entries) layouts[entry.widget->Id()] = entry.layout;

    nlohmann::json widgets = nlohmann::json::object();
    for (const auto& [id, layout] : layouts)
    {
        widgets[id] = {
            { "anchor", AnchorName(layout.anchor) },
            { "pivot", AnchorName(layout.pivot) },
            { "x", layout.x },
            { "y", layout.y },
            { "scale", layout.scale },
            { "visible", layout.visible },
        };
    }

    std::ofstream file(path);
    if (!file) return false;
    file << nlohmann::json{ { "widgets", widgets } }.dump(2) << "\n";
    return static_cast<bool>(file);
}

// ---- Building and placing ----

void WidgetManager::BuildEntry(Entry& entry, int scale, int width, int height)
{
    if (canvas == nullptr || entry.widget->HostedBounds()) return; // Another canvas has the element.

    if (entry.built)
    {
        entry.box.RemoveChildren();
    }
    else
    {
        entry.box = canvas->Root().AddStack(Pincel::Orientation::Vertical);
        entry.box.SetPosition(Pincel::Position::Fixed).SetPointerEvents(Pincel::PointerEvents::None);
        entry.built = true;
    }
    entry.shown = true;
    entry.box.SetVisible(true);
    entry.left.reset();
    entry.top.reset();

    HudMetrics metrics;
    metrics.scale = scale;
    metrics.factor = entry.layout.scale;
    metrics.screenWidth = width;
    metrics.screenHeight = height;
    try
    {
        entry.widget->Build(entry.box, metrics);
    }
    catch (const std::exception& e)
    {
        Log::Error(std::string("[HUD] Widget ") + entry.widget->Id() + " failed to build: " + e.what());
    }
}

void WidgetManager::Build(Pincel::Canvas& target, int scale, int width, int height)
{
    canvas = &target;
    lastScale = scale;
    lastWidth = width;
    lastHeight = height;
    for (Entry& entry : entries)
    {
        entry.built = false; // The canvas root was cleared, so the old boxes are gone.
        entry.rebuild = false;
        BuildEntry(entry, scale, width, height);
    }
}

void WidgetManager::Update(int scale, int width, int height)
{
    lastScale = scale;
    lastWidth = width;
    lastHeight = height;
    const float unit = static_cast<float>(scale + 1);

    for (Entry& entry : entries)
    {
        if (!entry.built) continue;
        if (entry.rebuild)
        {
            entry.rebuild = false;
            BuildEntry(entry, scale, width, height);
        }

        HudMetrics metrics;
        metrics.scale = scale;
        metrics.factor = entry.layout.scale;
        metrics.screenWidth = width;
        metrics.screenHeight = height;

        bool show = entry.layout.visible;
        if (show)
        {
            try
            {
                show = entry.widget->Update(metrics);
            }
            catch (const std::exception& e)
            {
                Log::Error(std::string("[HUD] Widget ") + entry.widget->Id() + " failed to update: " + e.what());
                show = false;
            }
        }
        if (show != entry.shown)
        {
            entry.box.SetVisible(show);
            entry.shown = show;
        }
        if (!show) continue;

        // The size is what the box measured the last time it was drawn, or the widget's guess before that.
        Pincel::Element::Rect rect = entry.box.GetRect();
        int boxWidth = rect.w;
        int boxHeight = rect.h;
        if (boxWidth <= 0 || boxHeight <= 0)
        {
            std::pair<int, int> guess = entry.widget->PreferredSize(metrics);
            boxWidth = guess.first;
            boxHeight = guess.second;
        }

        auto [anchorX, anchorY] = Fraction(entry.layout.anchor);
        auto [pivotX, pivotY] = Fraction(entry.layout.pivot);
        int left = static_cast<int>(std::lround(anchorX * static_cast<float>(width) + entry.layout.x * unit
            - pivotX * static_cast<float>(boxWidth)));
        int top = static_cast<int>(std::lround(anchorY * static_cast<float>(height) + entry.layout.y * unit
            - pivotY * static_cast<float>(boxHeight)));
        left = std::clamp(left, 0, std::max(0, width - boxWidth)); // Never off the screen.
        top = std::clamp(top, 0, std::max(0, height - boxHeight));

        if (entry.left != left || entry.top != top)
        {
            Pincel::Insets insets;
            insets.left = left;
            insets.top = top;
            entry.box.SetInsets(insets);
            entry.left = left;
            entry.top = top;
        }
    }
}

} // namespace Volcano::GUI
