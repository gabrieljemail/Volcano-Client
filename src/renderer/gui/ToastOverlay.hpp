#pragma once
#ifndef VOLCANO_GUI_TOAST_OVERLAY_H
#define VOLCANO_GUI_TOAST_OVERLAY_H

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "LayoutOverlay.hpp"
#include "ToastQueue.hpp"
#include "ToastSlide.hpp"

namespace Volcano::GUI {

// How wide the UI font draws a character, in layout units. Render thread only.
class CharacterWidths {
public:
    float Of(const std::string& character, bool bold);

private:
    int Measure(const std::string& text, bool bold);

    std::unique_ptr<Pincel::Canvas> canvas; // Never drawn, only laid out.
    std::optional<Pincel::Element> text;
    std::unordered_map<std::string, float> known; // Bold ones are led by a '*'.
};

// Shows what Application::toasts holds in the five slots of layouts/overlay/Toasts.xml, with vanilla's rules and timing.
// Render thread only.
class ToastOverlay : public OverlayPart {
public:
    explicit ToastOverlay(Application* application) : state(application) {}

    void Bind(Pincel::Canvas& canvas) override;
    bool Update(const OverlayFrame& frame) override;

    struct Toast
    {
        ToastEvent content;
        std::vector<std::pair<ItemStack, ItemStack>> recipes; // A recipe toast's stations and results.
        ToastSlide slide;
        ToastTimer timer;
        int slot = -1;       // The first slot it covers, or -1 while it waits for one.
        int slotCount = 1;
        int width = ToastRules::WIDTH;
        int height = ToastRules::SLOT_HEIGHT;
        std::vector<std::vector<ChatSegment>> titleRows;
        std::vector<std::vector<ChatSegment>> messageRows;
        bool dirty = true;   // Its elements don't show it yet.
        size_t shownRecipe = 0;
    };

    // Shown and waiting, oldest first.
    const std::vector<Toast>& GetToasts() const { return toasts; }

private:
    // The elements of one slot.
    struct Slot
    {
        Pincel::Element root, art, label, title, rows, station, icon;
    };

    void Take(ToastEvent event);
    void Measure(Toast& toast);
    void Advance(int64_t now);
    void Admit();
    void Fill(Slot& slot, Toast& toast);
    void SetIcon(Pincel::Element image, const ItemStack& item);
    void PlaySound(const char* event);

    Application* state;
    std::vector<Toast> toasts;
    std::vector<Slot> slots;
    CharacterWidths widths;
    int art = 1; // Pixels per GUI pixel.
};

} // namespace Volcano::GUI

#endif
