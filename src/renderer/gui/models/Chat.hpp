#pragma once
#ifndef GUI_CHAT_H
#define GUI_CHAT_H

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <vector>
#include "../../../network/TextComponent.hpp"
#include "../../../network/models/ChatEvent.hpp"

namespace Volcano::GUI {

struct ChatLine {
    std::vector<ChatSegment> segments;
    std::optional<ChatSignature> signature; // Signed player messages only.
    std::chrono::steady_clock::time_point added{};
    std::chrono::system_clock::time_point received{}; // For the time shown before it (ChatView).
};

// Thread-safe, process-wide chat/log scrollback. A single store backs both
// the in-game chat window (GUIController::Render reads a snapshot every
// frame) and Log::Debug's optional chat mirroring - the network thread and
// the main/render thread both append to it, so every access goes through
// `mutex`.
//
// A static singleton, like GUIController itself, rather than something
// reached via Application: Log:: call sites deep in networking code
// (Connection.cpp, MSAuth.cpp, ...) have no Application pointer to thread
// through, and there's only ever one chat log for the whole client anyway.
class Chat {
public:
    static void AddMessage(const ChatEvent& event);
    static void AddLine(const std::string& text, uint32_t colorRGB = 0xFFFFFFu);

    // Replaces a player message the server deleted with a marker, but not within three seconds of it being added. The
    // network thread calls ApplyDeletions regularly to finish the ones that had to wait.
    static void DeleteMessage(const ChatSignature& signature);
    static void ApplyDeletions();

    // Snapshot copy, so callers (GUIController::Render) don't hold `mutex`
    // while calling into ImGui.
    static std::vector<ChatLine> GetLines();

    // Goes up whenever a line is added, so a reader can tell when its snapshot is stale.
    static uint64_t GetRevision() { return revision.load(); }

    static constexpr size_t MAX_LINES = 200;

private:
    static std::mutex mutex;
    static std::deque<ChatLine> lines;
    static std::vector<ChatSignature> deletions; // Waiting; guarded by `mutex`.
    static std::atomic<uint64_t> revision;

    static void Push(ChatLine line);
};

} // namespace Volcano::GUI

#endif
