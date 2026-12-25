#include "ToastQueue.hpp"
#include <utility>

namespace Volcano::GUI {

namespace {

constexpr uint32_t SYSTEM_TITLE_COLOR = 0xFFFF00u;

} // namespace

void ToastQueue::Push(ToastEvent event)
{
    std::lock_guard<std::mutex> lock(eventsMutex);
    events.push_back(std::move(event));
}

void ToastQueue::PushAdvancement(ItemStack icon, ToastFrame frame, std::vector<ChatSegment> title)
{
    ToastEvent event;
    event.kind = ToastEvent::Kind::Advancement;
    event.icon = std::move(icon);
    event.frame = frame;
    event.title = std::move(title);
    Push(std::move(event));
}

void ToastQueue::PushRecipe(ItemStack station, ItemStack result)
{
    ToastEvent event;
    event.kind = ToastEvent::Kind::Recipe;
    event.icon = std::move(result);
    event.station = std::move(station);
    Push(std::move(event));
}

void ToastQueue::PushSystem(const std::string& title, const std::string& message, const std::string& id, int64_t displayMs)
{
    std::vector<ChatSegment> titleText, messageText;
    if (!title.empty()) titleText.push_back(ChatSegment{ title, SYSTEM_TITLE_COLOR });
    if (!message.empty()) messageText.push_back(ChatSegment{ message });
    PushSystem(std::move(titleText), std::move(messageText), id, displayMs);
}

void ToastQueue::PushSystem(std::vector<ChatSegment> title, std::vector<ChatSegment> message, const std::string& id,
    int64_t displayMs)
{
    ToastEvent event;
    event.kind = ToastEvent::Kind::System;
    event.title = std::move(title);
    event.message = std::move(message);
    event.id = id;
    event.displayMs = displayMs;
    Push(std::move(event));
}

void ToastQueue::HideSystem(const std::string& id)
{
    ToastEvent event;
    event.kind = ToastEvent::Kind::HideSystem;
    event.id = id;
    Push(std::move(event));
}

void ToastQueue::Clear()
{
    ToastEvent event;
    event.kind = ToastEvent::Kind::Clear;
    std::lock_guard<std::mutex> lock(eventsMutex);
    events.clear();
    events.push_back(std::move(event));
}

std::vector<ToastEvent> ToastQueue::Take()
{
    std::lock_guard<std::mutex> lock(eventsMutex);
    return std::exchange(events, {});
}

} // namespace Volcano::GUI
