// Ported to C++ from Horizon (https://github.com/horizon-rust/horizon), crates/horizon-client/src/game/interface/advancements/mod.rs and crates/horizon-client/src/advancements.rs.
// SPDX-License-Identifier: LGPL-3.0-or-later
#pragma once
#ifndef VOLCANO_ADVANCEMENT_TRACKER_H
#define VOLCANO_ADVANCEMENT_TRACKER_H

#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>
#include "../inventory/ItemStack.hpp"
#include "../renderer/gui/ToastQueue.hpp"
#include "TextComponent.hpp"

namespace Volcano {

// What the advancements screen and the toast show of one.
struct AdvancementDisplay {
    std::vector<ChatSegment> title;
    std::vector<ChatSegment> description;
    ItemStack icon;
    GUI::ToastFrame frame = GUI::ToastFrame::Task;
    std::string background; // A tab's background texture, on root advancements.
    bool showToast = false;
    bool hidden = false;
    float x = 0.0f; // Its place in the tab, in the server's layout.
    float y = 0.0f;
};

struct Advancement {
    std::string id;
    std::string parent; // Empty for a root.
    std::optional<AdvancementDisplay> display;
    std::vector<std::vector<std::string>> requirements; // Every group needs one of its criteria.
};

// The advancements the server has told us about and how far each is, and the toast when one completes.
//
// Threads: the network thread writes (OnPacket), any thread reads the copies the getters return. Every method locks.
class AdvancementTracker {
public:
    // Obtained criteria and when each was, in milliseconds since 1970.
    using Progress = std::map<std::string, int64_t>;

    // An Update Advancements packet. Throws when it is malformed, changing nothing.
    void OnPacket(PacketReader& reader, GUI::ToastQueue* toasts);
    // Forgets everything (the session ended).
    void Clear();

    std::map<std::string, Advancement> GetAdvancements() const;
    std::optional<Advancement> Find(const std::string& id) const;
    Progress GetProgress(const std::string& id) const;
    bool IsDone(const std::string& id) const;

    static bool IsDone(const Advancement& advancement, const Progress& progress);

private:
    mutable std::mutex advancementsMutex;
    std::map<std::string, Advancement> advancements;
    std::map<std::string, Progress> progress;

    void Add(std::vector<Advancement> added);
    void Remove(const std::string& id);
};

} // namespace Volcano

#endif
