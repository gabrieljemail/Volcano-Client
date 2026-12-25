#pragma once
#ifndef VOLCANO_GUI_HUD_WIDGET_MANAGER_H
#define VOLCANO_GUI_HUD_WIDGET_MANAGER_H

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <Pincel/Canvas.hpp>
#include <Pincel/Element.hpp>
#include "Widget.hpp"

namespace Volcano::GUI {

// A widget made of callbacks, for code that builds its elements itself (the chat, which HudRenderer owns) or for a
// quick one-off.
class HostedWidget : public Widget {
public:
    struct Description {
        std::string id;
        std::string name;
        WidgetLayout layout;
        std::function<void(Pincel::Element, const HudMetrics&)> build;
        std::function<bool(const HudMetrics&)> update; // Optional.
        std::function<std::pair<int, int>(const HudMetrics&)> preferredSize; // Optional.
        std::function<bool()> enabled; // Optional.
        std::function<Bounds()> hostedBounds; // Set for an element on another canvas; see Widget::HostedBounds().
    };

    explicit HostedWidget(Description description) : described(std::move(description)) {}

    const char* Id() const override { return described.id.c_str(); }
    const char* Name() const override { return described.name.c_str(); }
    WidgetLayout DefaultLayout() const override { return described.layout; }
    void Build(Pincel::Element box, const HudMetrics& metrics) override
    {
        if (described.build) described.build(box, metrics);
    }
    bool Update(const HudMetrics& metrics) override { return described.update ? described.update(metrics) : true; }
    std::pair<int, int> PreferredSize(const HudMetrics& metrics) const override
    {
        return described.preferredSize ? described.preferredSize(metrics) : std::pair<int, int>{ 0, 0 };
    }
    bool Enabled() const override { return described.enabled ? described.enabled() : true; }
    std::optional<Bounds> HostedBounds() const override
    {
        return described.hostedBounds ? std::optional<Bounds>(described.hostedBounds()) : std::nullopt;
    }

private:
    Description described;
};

// Owns every widget, puts each one's box on the HUD canvas where its layout says, and keeps the layouts: the widget's
// default, replaced by what hud.json says. A HUD editor is a view over List(), GetLayout() and SetLayout().
// Render thread only.
class WidgetManager {
public:
    // Adds a widget (replacing one with the same id). Its layout is the saved one for its id, or its default.
    void Register(std::unique_ptr<Widget> widget);
    bool Unregister(const std::string& id);
    Widget* Find(const std::string& id) const;
    void Clear();

    // What a HUD editor shows: each widget, in drawing order, and where it is on screen now.
    struct Placement {
        std::string id;
        std::string name;
        WidgetLayout layout;
        WidgetLayout defaultLayout;
        bool enabled = true; // Turned on, and not hidden by its layout.
        bool shown = false;
        int x = 0, y = 0, width = 0, height = 0; // Screen pixels, as of the last frame.
    };
    std::vector<Placement> List() const;

    WidgetLayout GetLayout(const std::string& id) const;
    // Moves, resizes, hides or shows a widget. Takes effect on the next frame.
    void SetLayout(const std::string& id, const WidgetLayout& layout);
    void ResetLayout(const std::string& id);
    // Builds the widget's box again on the next Update, for when what it
    // draws from changed (a setting).
    void RequestRebuild(const std::string& id);

    // hud.json: { "widgets": { "<id>": { "anchor", "pivot", "x", "y", "scale", "visible" } } }. Loading keeps what is
    // there for widgets registered later, so call it before or after registering. Saving writes every widget.
    static constexpr const char* LAYOUT_FILE = "hud.json";
    bool LoadLayouts(const std::string& path);
    bool SaveLayouts(const std::string& path) const;

    // Rebuilds every widget's box on the canvas. After the canvas root was cleared.
    void Build(Pincel::Canvas& canvas, int scale, int width, int height);
    // Once a frame before the canvas is drawn: updates the widgets and places their boxes.
    void Update(int scale, int width, int height);

    static const char* AnchorName(Anchor anchor);
    static std::optional<Anchor> AnchorFromName(const std::string& name);

private:
    struct Entry {
        std::unique_ptr<Widget> widget;
        WidgetLayout layout;
        Pincel::Element box;
        bool built = false;
        bool rebuild = false;     // The layout's scale changed: build again at the new size.
        bool shown = true;
        std::optional<int> left;  // What the box was last given.
        std::optional<int> top;
    };

    Entry* FindEntry(const std::string& id);
    const Entry* FindEntry(const std::string& id) const;
    void BuildEntry(Entry& entry, int scale, int width, int height);

    std::vector<Entry> entries;
    std::map<std::string, WidgetLayout> saved; // Layouts read from hud.json, kept for widgets that register later.
    Pincel::Canvas* canvas = nullptr;
    int lastScale = 1;   // The size of the last build or update, for widgets registered later.
    int lastWidth = 0;
    int lastHeight = 0;
};

// A sprite of `logicalWidth` x `logicalHeight` texture pixels (whatever its real resolution) at `art` screen pixels
// per texture pixel, placed against `parent`'s corner at (left, top). Nothing when the texture isn't found. `path` is a
// full resource path; HudSpritePath() makes one for vanilla's HUD sprites.
Pincel::Element AddHudSprite(Pincel::Element parent, const std::string& path, int logicalWidth, int logicalHeight,
    int left, int top, int art, int cropWidth = 0);
std::string HudSpritePath(const std::string& name);
// Places `element` against its parent's corner at (left, top), and lets the mouse through.
Pincel::Element PlaceAt(Pincel::Element element, int left, int top);

} // namespace Volcano::GUI

#endif
