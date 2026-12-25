#pragma once
#ifndef VOLCANO_GUI_TOAST_QUEUE_H
#define VOLCANO_GUI_TOAST_QUEUE_H

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>
#include "inventory/ItemStack.hpp"
#include "network/TextComponent.hpp"

namespace Volcano::GUI {

// An advancement's frame, in protocol order.
enum class ToastFrame { Task, Challenge, Goal };

// Something for ToastOverlay to do.
struct ToastEvent {
    enum class Kind { Advancement, Recipe, System, HideSystem, Clear };

    Kind kind = Kind::System;
    ItemStack icon;                   // Advancement: its icon. Recipe: what it makes.
    ItemStack station;                // Recipe: where it is made.
    ToastFrame frame = ToastFrame::Task;
    std::vector<ChatSegment> title;   // Advancement and System.
    std::vector<ChatSegment> message; // System.
    std::string id;                   // System: a toast with the same id is updated instead of adding another.
    int64_t displayMs = 5000;         // System.
};

// Raises toasts from any thread; ToastOverlay shows them in the order they came. Reached as Application::toasts.
class ToastQueue {
public:
    void PushAdvancement(ItemStack icon, ToastFrame frame, std::vector<ChatSegment> title);
    // Recipes unlocked while a recipe toast is up join it.
    void PushRecipe(ItemStack station, ItemStack result);
    // A yellow title over a white message, or the title alone.
    void PushSystem(const std::string& title, const std::string& message = "", const std::string& id = "",
        int64_t displayMs = 5000);
    // The same with styled text, colours included.
    void PushSystem(std::vector<ChatSegment> title, std::vector<ChatSegment> message, const std::string& id = "",
        int64_t displayMs = 5000);
    void HideSystem(const std::string& id);
    // Drops every toast, shown or waiting (the session ended).
    void Clear();

    // Everything raised since the last call. Render thread.
    std::vector<ToastEvent> Take();

private:
    std::mutex eventsMutex;
    std::vector<ToastEvent> events;

    void Push(ToastEvent event);
};

} // namespace Volcano::GUI

#endif
