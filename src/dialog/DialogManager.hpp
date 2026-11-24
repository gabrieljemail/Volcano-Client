#pragma once
#ifndef VOLCANO_DIALOG_MANAGER_H
#define VOLCANO_DIALOG_MANAGER_H

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "Dialog.hpp"
#include "../mods/VolcanoModAPI.h"

namespace Volcano::Dialogs {

// Where a shown dialog came from, which decides where its Custom actions go: to the server, or to the mod's callback.
enum class Source : uint8_t { Server, Mod };

// Holds the server's dialog registry and hands dialogs from the threads that learn of them (network, mods) to the
// render thread, which is the only one that opens screens.
class DialogManager {
public:
    static DialogManager& Instance();

    // One entry of the minecraft:dialog registry, in the server's order. Vanilla entries arrive without data (the client
    // told the server it knows the vanilla pack), so those are read from the bundled data pack.
    void SetRegistry(const std::vector<std::pair<std::string, nlohmann::json>>& entries);
    void ClearRegistry();
    std::shared_ptr<const Dialog> FindById(int32_t id);
    std::shared_ptr<const Dialog> FindByName(const std::string& name);

    // Any thread. The render thread picks them up with TakePending().
    void QueueShow(std::shared_ptr<const Dialog> dialog, Source source);
    void QueueClear(Source source);

    struct Pending {
        enum class Kind : uint8_t { None, Show, Clear } kind = Kind::None;
        std::shared_ptr<const Dialog> dialog;
        Source source = Source::Server;
    };
    // Render thread: the oldest request, if any.
    bool TakePending(Pending& pending);

    // Mods. The callback is called on the render thread for a Custom action of a dialog the mod showed.
    // `json` is the dialog in vanilla's JSON form. False (and `error` set) when it can't be read.
    bool ShowFromMod(const std::string& json, VC_DialogCallback_T callback, void* userData, std::string& error);
    // Render thread. Passes a Custom action of a mod dialog to its callback.
    void DeliverToMod(const std::string& actionId, const std::string& payloadJson);
    void ForgetModCallback();

private:
    struct RegistryEntry {
        std::string name;
        nlohmann::json json;
        std::shared_ptr<const Dialog> parsed;
    };

    std::mutex mutex;
    std::vector<RegistryEntry> registry;
    std::vector<Pending> pending;
    VC_DialogCallback_T modCallback = nullptr;
    void* modUserData = nullptr;
};

} // namespace Volcano::Dialogs

#endif
