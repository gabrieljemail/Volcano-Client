# Writing a Volcano mod

A mod is a DLL (`.so` on Linux) in `mods/`. The client loads each one at start-up, in file-name order, and calls its `VC_InitMod`. There are two ways to talk to the client, and a mod can use either or both:

1. **C++ against the client's own classes.** Every `Volcano::` function is exported from the exe, so a mod can call `Application`, `Config`, `World`, `GUIController`, `RenderEngine`... directly, and can detour any of them with MinHook.
2. **Plain C events.** `VC_EventHandler` / `VC_EventHandlerEx` need nothing from C++. Integrations in other languages can use only these.

The API lives next to the code it belongs to, not in a separate layer. The sections below say where.

## Entry points (`src/mods/VolcanoModAPI.h`)

```cpp
VC_MOD_EXPORT const VC_ModInfo* VC_GetModInfo();            // optional: id, name, version, API version
VC_MOD_EXPORT void VC_InitMod(Volcano::Application* game);   // required: register handlers here
VC_MOD_EXPORT void VC_ShutdownMod(Volcano::Application*);    // optional: undo everything before unload
```

`VC_GetModInfo` lets the client refuse a mod built for another API generation (`VC_API_VERSION_MAJOR` differs, or the mod wants a newer minor). Changing `Application`'s layout is a breaking change, so the major is bumped when it happens.

Anything a mod hands to the client (event handlers, HUD elements, listeners, render passes) points into the DLL, so remove it in `VC_ShutdownMod`.

## Events

| Event | Thread | Payload |
|---|---|---|
| `PRE_START`, `SPLASH_SCREEN`, `TEXTURES_LOADED`, `AUDIO_LOADED`, `RENDER_START`, `CHUNKS_READY`, `LEAVE_PLAY_STATE`, `PRE_QUIT` | main | none |
| `ENTER_CONFIG_STATE`, `ENTER_PLAY_STATE` | network | none |
| `FRAME_BEGIN` | render | none |
| `TICK` | tick | none |
| `CHAT_RECEIVED` | network | `text`: the message as plain text, sender in `<>` |
| `KEY_PRESSED` | render | `a`: GLFW key code |
| `BLOCK_CHANGED` | meshing | `a`,`b`,`c`: block position, `d`: new visual id |
| `HUD_RENDER` | render, inside the ImGui frame | none |
| `DIALOG_SHOWN` | render | `text`: the dialog's title, `a`: 0 for a server's dialog, 1 for a mod's (API 3.1) |
| `DIALOG_ACTION` | render | `text`: the custom action's id, or the command, URL or text of other actions; `a`: the action kind (`Volcano::Dialogs::ActionKind`), `b`: source as above (API 3.1) |

Things exist only after their event: `renderEngine` after `SPLASH_SCREEN`, `input` after `TEXTURES_LOADED`, `audioManager` after `AUDIO_LOADED`. Register in `VC_InitMod`; do the work in the handler.

Handlers run on the thread in the table. Do not call ImGui or Vulkan from a non-render thread, and keep network/tick handlers short.

## Display (`GUIController`, `src/renderer/gui/`)

- `AddHudElement(name, fn)` / `RemoveHudElement(name)`: `fn` runs every frame inside the ImGui frame, after the vanilla HUD, while no screen is open. Use any ImGui call.
- `DrawItem(drawList, pos, stack)`, `GetItemIconTexture(stack)`: the same item icons and counts the hotbar uses.
- `GetArtScale()`, `GetHotbarOrigin()`: so widgets line up with the vanilla layout.
- `CreateWindow(...)` and `GUIWindow::customContent`: a window of components plus free-form ImGui.
- Standard controls, all the main menu's height and look, with no layout math at the call site: `DrawButton(label, width)`, `DrawMenuButton(label)` (centered, menu width), `DrawInput(id, text, width, hint)` (returns true on Enter) and `DrawDropdown(id, options, selected, width)`. `GetControlHeight()`, `CenterNextControl()` and `AlignTextToControl()` (for a caption beside a control) cover the rest. Use these instead of raw `ImGui::Button`/`InputText`, which are shorter and look different.
- `SetDebugDisplay(...)`: lines in the F3 overlay.
- `InventoryManager::TakeSnapshot()` (`Application::inventory`): a lock-free copy of the hotbar, main inventory, armor, offhand and carried item. Read this instead of locking `inventory.mutex` yourself.

## Dialogs (`src/dialog/`, API 3.1)

The client shows vanilla's server dialogs (Show Dialog, the `minecraft:dialog` registry, notice, confirmation, multi action and dialog list types, with text, boolean, number range and single option inputs) and runs their actions: run and suggest command, open URL (after a prompt), copy to clipboard, show another dialog, and custom actions, which go to the server as Custom Click Action.

A mod opens its own dialog with the same JSON that vanilla's data packs use:

```cpp
const char* json = R"({"type":"minecraft:notice","title":"Hello","body":[{"type":"minecraft:plain_message","contents":"Pick one"}],
  "inputs":[{"type":"minecraft:text","key":"name","label":"Name"}],
  "action":{"label":"Send","action":{"type":"minecraft:dynamic/custom","id":"mymod:send"}}})";
VC_ShowDialog(json, [](const char* id, const char* payload, void*) { /* payload: {"name":"..."} */ }, nullptr);
```

- `VC_ShowDialog(json, callback, userData)`: thread safe; the screen opens next frame. `custom` and `dynamic/custom` actions of this dialog (and of dialogs it opens) call `callback` on the render thread instead of going to the server. `dynamic/custom` payloads hold its `additions` plus one field per input, named by its `key`. False when the JSON is not a dialog.
- `VC_ClearDialog()`: closes the dialog and forgets the callback. Call it in `VC_ShutdownMod` if you showed one.
- `DIALOG_SHOWN` / `DIALOG_ACTION` fire for server dialogs as well, so a mod can watch or react to them.

Not drawn yet: item bodies show their text only, `server_links` dialogs have no links to list (the Server Links packet is not read), buttons are one per row whatever `columns` says, and `pause` is ignored.

## Packets (`src/network/models/PacketEvent.hpp`)

`PacketEvents::AddListener(fn)` sees every play-state packet before the client handles it (clientbound, network thread) or sends it (serverbound, the thread that queued it). Set `event.cancelled` to drop it, or edit `event.payload`. Packet ids are in `src/network/PacketIds.hpp`. Login and configuration packets are never tapped.

## Rendering (`src/renderer/engine/`)

Derive from `Engine::RenderPass`, then `renderEngine->AddPass / InsertPassBefore / InsertPassAfter` (see `docs/RenderingEngineRework.md`). The Vulkan handles a pass needs are public methods on `renderEngine->GetVulkan()`. A pass's `GetStage()` picks `PRE_MAIN`, `MAIN` or `OVERLAY`.

## Sound (`src/audio/`)

- `AudioManager::AddSoundListener(fn)`: every sound goes through `PlaySound`, so a listener sees them all and can change the volume, pitch or name, or cancel it.
- `SoundRegistry::Register(name, path)`: add your own `.ogg` under a name like `mymod:ui/click`.

## Key bindings (`src/KeyBindings.hpp`)

Controls are rebindable by the player (Settings -> Controls -> Key Binds, or `Controls.Keys.<id>` in settings.json). `KeyBindings::Register({ id, label, category, defaultKey, actions })` adds your own: the key then shows up in that screen, and `input->IsActive("YourAction")` / `WasActivated` follow whatever the player chose. Register before `KeyBindings::Apply`, or call `Apply(*game->config, *game->input)` again after (render thread). Key names are readable (`"Q"`, `"Left Alt"`, `"Mouse1"`, `"None"`); `KeyBindings::KeyName` / `KeyCode` convert.

## Hooking internals with MinHook

Every non-inline `Volcano::` function is exported, so MinHook can detour it by address (`GetProcAddress` on the exe with the mangled name, or a declaration plus the import library). The API above is the stable route; a detour is for anything it does not cover and may break when that function changes. Keep hot paths in the client non-inline so they stay hookable.

## Data a mod reads

`Application` is the access point; its fields are public. Cross-thread fields come with a mutex named `<field>Mutex` (see `CODESTYLE.md`). Prefer the snapshot-style helpers where they exist. `World` locks itself. `Config` is not thread-safe: read it from the render thread or at init.

If a polymorphic class (one with virtual functions) is meant to be derived from in a mod, mark it `VC_API` in its header (as `RenderPass` is): the exe's exports cannot carry its vtable otherwise.
