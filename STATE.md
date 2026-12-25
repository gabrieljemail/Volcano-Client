# Volcano Client State
This document describes the current project state of Volcano Client. Bugs and feature descriptions are listed here, as well as testing sessions.

## Milestones
1. **Hello Triangle** — done.
2. **Basic survival experience** — done.
3. **Working PvP experience.** — partially done. Requires: shields, wind charge particles, spears/
4. **A client people can use daily.**

## Roadmap
Remaining work, roughly in milestone order. **(M2)** marks what milestone 2 needs.
* [~] Falling block entity models **(M2)** (item entity models exist)
* [ ] More humanoid and quadruped entity models **(M2)**: bats, fish, phantoms, the Nether and End mobs, bosses
* [~] Status effect HUD: icons and absorption hearts are in; the effect-driven FOV and screen changes (speed FOV, nausea, blindness, night vision, darkness) are not
* [ ] Elytra (rendering and flight)
* [ ] Chunk fade-in
* [ ] Biome tints and the Nether/End dimension visuals. (Weather is in; the lightning bolt itself isn't drawn, only its flash and thunder.)
* [ ] Dyed leather and armor trims. Enchant glint is done on held items and worn armor ; GUI icons get a static baked glint; still missing on dropped items (the entity data only carries the item id).
* [ ] Automatic singleplayer server generator
* [ ] `server.properties` editor in the world's Edit screen: a short curated list (gamemode, difficulty, seed, view/simulation distance, `online-mode` read-only along with `server-port`), "Open file" for the rest. Edit only the touched keys so comments and plugin keys survive; seed the file at creation; changes apply on the next server start.
* [ ] **Installer readiness (M4)** so anyone can install, click Start Menu > Volcano Client, and play:
  * Install per user (`%LOCALAPPDATA%\Programs`, done in `tools/NSIS/VolcanoInstaller.nsi`), or move settings, logs, saves, `java/` and `resources/minecraft*` to `%APPDATA%`; the client writes next to the exe today, which fails under Program Files. The shortcut's "Start in" folder must be the install dir (relative paths).
  * Ship the dependent DLLs (OpenSSL, `pincel.dll`, OpenAL, GLFW if dynamic) and the VC++ runtime: the build uses the dynamic CRT, so bundle the redistributable or switch `CMAKE_MSVC_RUNTIME_LIBRARY` to static.
  * Handle a missing Vulkan driver (`vulkan-1.dll` / no suitable GPU) with a dialog instead of a crash.
  * Sign the installer, the exe and the DLLs, with a timestamp (SmartScreen reputation).
  * Update check (done, inactive): `src/UpdateChecker.*` reads `UPDATE_INFO_URL` once at startup (background thread; setting `Updates.CheckForUpdates`) and the main menu shows an "Update available" banner that opens `UPDATE_DOWNLOAD_URL`. Both constants are empty until real addresses exist, which disables the check. The version comes from CMake `VOLCANO_VERSION` (CI passes the tag); CI uploads `latest.json` beside the installer on tag builds. Not tested live. Next: one-click installer update with a hash, then a pinned Ed25519 signature on `latest.json`.
  * Test the whole first run on a clean VM: consent dialog, Mojang and minecraft-data download, Java download, create world, play, uninstall (user data is kept).
  * Offline play and slow or blocked networks: downloads should resume and report errors in a dialog.

## Current State
Completion: **about 60% Complete.** (Estimate; milestone 2 is mostly entity coverage, weather and polish away.)

#### Implemented
* GUI framework (ImGui-based, themed)
* Basic renderer (Vulkan; terrain + entity + misc passes; texture atlas from minecraft-data)
* Render engine abstraction layer (`Engine::RenderEngine`, ordered `RenderPass` list, optional runtime shader packs with F9 reload) — see `docs/RenderingEngineRework.md`. **Not yet built/run on Windows.**
* Movement (fixed-tick simulation, AABB collision with auto step-up, sprint/sneak as client-side speed multipliers)
* Network client (login/configuration/play, compression, chunk streaming, chat/commands, death/respawn)
* Entity spawning/tracking (placeholder box + a real humanoid model; no other players' skins yet)
* Other players as full `PlayerEntity`s (uuid, name, game mode, equipment from Set Equipment, health/sneak/sprint/invisible from Set Entity Data), rendered like other humanoids with a red hurt/death flash
* PvP / melee combat: click-to-attack (Attack + Swing packets), vanilla's four hit types (normal, sprint-knockback, critical, sweep) predicted client-side, sprint-hit self-slowdown, and incoming knockback (Set Entity Motion / Explosion) applied to the local player
* Movement-state reporting: real sprint state (Player Command), held keys incl. sneak (Player Input), rotation in every position report, local attributes from Update Attributes
* Player-status HUD (health/hunger/saturation bars, hotbar + armor slot placeholders, selected-slot indicator, chat)
* Config system (settings.json, dot-path keys, self-defaulting)
* Interaction manager skeleton (mainhand/offhand tracking, attack cooldown bookkeeping, primary/secondary mouse actions wired — no ray tracer yet, so nothing actually dispatches an attack/block-break/use/place)
* Dimension heights: the chunk and light packets are read with the section count of the player's dimension type (`DimensionTypes`, from the `minecraft:dimension_type` registry and the type id in Login Play / Respawn), not a fixed 24. Sections go into the chunk's fixed -64..319 window by min_y; sections of a taller dimension are read and dropped (meshing a taller world is not done). Check: `tests/ChunkParserDimensionTests.cpp` (standalone, parser level). Untested against a live non-overworld server.
* Unloading chunks
* Per-block lighting data from the server
* Inventory UI and packet handling
* Block selection
* Tab list
* Block breaking/placing with vanilla hold-to-repeat pacing
* Settings screens (Video, Window, Controls), writing straight to settings.json and applied live
* Window modes: windowed, borderless, exclusive fullscreen (VK_EXT_full_screen_exclusive when the driver has it)
* Hi-Z occlusion culling of chunk sections (GPU depth pyramid, CPU test a couple of frames behind)
* Buffered raw mouse input (Windows `GetRawInputBuffer`; GLFW raw motion on Linux)
* Crash reporter: dialog + `crash-report.txt` with a symbolized stack trace
* Platform layer (`src/platform/OS*`) for Windows and Linux
* Container screens (crafting, furnace, chests and the rest), inventory and tooltips (colors, food, durability, attack stats)
* Fluids: water and lava surfaces with corner-averaged heights, flow direction (the top turns with the current, the sides use the flow texture) and animated frames on both backends: `TextureManager` appends each fluid strip's frames as consecutive layers and the misc vertex shaders pick the frame from the camera clock (`MiscVertex::PackAnimation`). **Untested live.**
* Weather on Vulkan and Direct3D 11: rain and snow columns by biome temperature (`WeatherScene`, `WeatherPass`/`D3D11WeatherPass`, `weather.vert/.frag`), driven by Game Event rain/thunder levels (`WeatherState`); the sky, light and sun/moon dim with rain and thunder, lightning flashes the sky, rain patter (quieter under cover) and splash particles, delayed thunder (`WeatherEffects`). Setting: `Graphics.WeatherRadius` (3-10). **Untested live; the .hlsl twins were written by hand (no spirv-cross here), so regenerate them on Windows.**
* The formerly excluded multipart blocks (fences, walls, panes, doors, trapdoors, beds, redstone, vines)
* Block entities (chests, signs, banners, skulls, beds, shulker boxes and more)
* Player physics: water, lava, ladders, vines, cobwebs, honey, slime, swimming and crawling, riding (everything but elytra)
* HUD: real heart, hunger and armor icons, XP bar, air bubbles, damage flashing, boss bars, title and action bar, tab list, chat formatting
* Server-sent sounds (positional, with mob, hurt, death and ambient sounds) and block/step sounds; disconnect and kick reasons shown in a screen
* Nametags (capped and LOD'd), and horse and bee models next to the ~20 data-driven mobs in `mobs.json`
* Paper servers: movement and packet checks pass (position reporting, attacks and placements all accepted)
* Shadow mapping (cascaded, received by terrain and by textured entities)
* Hand model: sway, swing, attack-charge height (held for 85% of the swing), eating, swimming, left-handed mode, view bobbing, and the server's light on the arm and held item
* Third-person camera with the local player model; armor and held items on other players, zombies, husks and skeletons
* Entity lighting: textured mobs take the server's sky and block light at their position through the terrain's curve
* Particles: `ParticleSystem` and `ParticlePass` (Level Particles packet, crits, 28 profiled types), sized independent of pack resolution
* Chat: restyled to the design, command syntax highlighting, Tab completion and a tooltip from the server's command tree (`Commands` packet) and `resources/commands.json`, history on Up/Down, Shift+Enter queueing
* First-launch onboarding (graphics, audio, keybinds) in `src/Onboarding.hpp`

#### Not implemented:
* Jukebox records and note blocks (music itself is in)
* Server resource pack prompt (the pack is accepted and loaded without asking), a per-server accept memory, and the pack's prompt message
* Mod loading (LATE): loader, versioned C API, events, packet/sound listeners, HUD elements and example mod (sdk/) exist; client commands, persisted keybindings, mod settings entries and item-behavior registry do not
* Blocking with shields, bows/tridents
* Dynamic motion sampled animations
* Ctrl+Enter to send a command as plain chat; server-side command suggestions (ask_server parsers)
* Ambient particles
* Elytra
* Fire rendering

## Bugs
### [friend-server-2026-12-04]
Issues experienced during a live multiplayer session, in order of occurrence:
1. [ ] Swing animation missing swing.
2. [ ] XP entities not being modeled.
3. [ ] XP and item entities not playing the collect animation (moving toward the player) when they disappear.
4. [x] Port workarounds that work for Minecraft (e.g., Aternos, Pebble) getting connection refused errors (SRV record / port resolution).
5. [ ] Some translucent blocks don't have a face between them and the next opaque block, so blocks like spawners show the world and caves instead of the block behind them.
6. [ ] Trial chamber entities not being modeled yet.
7. [x] Particles are slightly too big.
8. [x] Crit particles not being re-colored to brown (their textures are white).
9. [ ] Creative inventory left and right click controls not matching survival inventory, and missing self player view.
10. [ ] Player view in inventory missing armor.
11. [ ] Secure chat not implemented, preventing talking on stock `online-mode` Paper servers.
12. [ ] Chat/translation placeholders (like `%s`) are not resolved.
13. [ ] Command autocomplete does not autocomplete block or entity types.
14. [x] Server sound packet mappings wrong on different backend server versions using ViaVersion.
15. [ ] Water and movement physics not exactly matching vanilla.
16. [ ] Fire rendering missing (e.g., burning pigs or forest fires do not show fire).

## Fixed since last update (2026-09-15)
* **Spawn Entity packets failed to parse 100% of the time** (49/49 in a 20s session — no entity ever spawned client-side). `lpVec3` (the velocity field) turned out to be variable-width, not the fixed 3×i16 the code assumed: 1 byte for a stationary entity, 6 for a moving one. The parser now resolves the width per packet against where the tail actually ends, rather than guessing. Verified live: 0 failures across a full session afterward. -- *`NetworkClient.cpp`*
* Cross-thread chat/command/respawn sends could race the network thread's own socket cancel (`WaitForReadable`) and corrupt the packet stream with a partial write. `Connection` now takes an outbound queue; only the network thread ever touches the socket. -- *`Connection.hpp`, `Connection.cpp`, `NetworkClient.cpp`*
* `Application::activeConnection` held a raw pointer into a stack-local `NetworkClient`; another thread could load it, get descheduled, and use it after it was destroyed during shutdown. Now an aliasing `shared_ptr` that keeps the client alive for as long as any thread holds a copy. -- *`Application.hpp`, `NetworkThread.cpp`*
* Horizontal wall collisions froze the player short of the actual contact surface instead of snapping flush to it (same class of bug as the vertical landing-height fix, just with a smaller, walk-speed-bounded gap). Added the horizontal analogue of `FindGroundContactHeight`. **Not yet verified in the real client** — needs a live "moved wrongly" check walking into terrain. -- *`TickLoop.cpp`, `TickLoop.hpp`*
* Vulkan device selection can now honor a `Graphics.PreferredDevice` name from settings.json (falls back to the default pick with a logged warning if nothing matches). -- *`VulkanInit.cpp`*
* Humanoid model's "down" face UV now matches vanilla's vertical flip (visible on the underside of the head/feet). -- *`HumanoidModel.hpp`*
* Crosshair renderer added — draws `resources/crosshair.png` centered on screen every HUD frame, as a standalone Vulkan texture outside TextureManager's block/item atlas (own image/view, no mip chain, loaded once in `GUIController::Init`). Added `Application::lookingAtEntity` as the tracking field this task asked for, so a future raycast can swap in `resources/crosshair-entity.png` — nothing sets it yet, so only the plain crosshair shows for now. Verified live: renders crisp and exactly centered against the dev server. -- *`GUIController.hpp/.cpp`, `Application.hpp`*
* Hotbar slot switching — number keys "1".."9" now select hotbar slots 0-8 (`Hotbar.0`..`Hotbar.8` actions, gated the same as other HUD-affecting keys so typing in chat doesn't also switch slots), updating `InventoryManager::selectedHotbarSlot` locally and reporting it to the server via a new serverbound `PlayC2S::SetHeldItem` (0x35) packet. Verified live: pressing a number key moves the held-slot highlight to the correct slot and only that slot. -- *`VolcanoClient.cpp`, `RenderThread.cpp`, `NetworkClient.hpp/.cpp`, `PacketIds.hpp`, `VarInt.hpp`*

## Fixed since last update (2026-09-16)
* **Side textures were upside-down** in both mesh passes. Texture V runs down the image (V=0 is the top row), but both meshers fed it a coordinate that runs *up* the world on vertical faces, so the bottom of every wall sampled the top of its texture. Flipped V for side faces in `ChunkMesher` (terrain) and for side faces plus cross billboards in `NonCubicMesher` (slabs, stairs, plants — flowers were upside-down too). Up/Down faces are unchanged. **Not yet checked in-game** against a grass block side. -- *`ChunkMesher.cpp`, `NonCubicMesher.cpp`*
* **Stairs and slabs rendered inside-out, with flicker and apparent duplicate faces.** The non-cubic pass had depth *writes* off, on the idea that it's the transparent pass. But stairs, slabs, carpets and snow layers are opaque, and `misc.frag` already discards transparent texels, so it's really a cutout pass. With writes off and backface culling off (the cross billboards need that), a shape's own back and underside faces painted over its front faces whenever they were emitted later. Depth writes are now on, so the depth test sorts this out per fragment. The face-culling logic itself (`IsFaceFlush` against opaque neighbours) and the stair rotation code checked out as correct. Trade-off: truly translucent texels (stained glass) now write depth too, which will need its own pass once those render. **Not yet checked in-game** against actual stairs/slabs. -- *`VulkanInit.cpp`, `RenderThread.cpp` (comment only)*
* **Rubber-banding when standing on certain blocks.** Collision was built from each block's render model, so any block with no drawable geometry (shulker boxes, chests, beds, signs, skulls; also fences/walls, whose multipart blockstates aren't resolved) had no collision client-side. The player sank into them and the server teleported them back every tick — 722 corrections in one session standing on the red shulker box at spawn (0, 82, 0). Collision now comes from minecraft-data's `blockCollisionShapes.json` (real per-state shapes, up to 15 boxes, up to 1.5 tall), and the collision scans look one cell lower for the tall ones. Verified live: the next session had 7 corrections, spread across different spots rather than all at spawn (the first two were lag). Block-entity blocks are still invisible — rendering them is separate work. -- *`BlockRegistry.hpp/.cpp`, `Block.hpp`, `ChunkParser.cpp`, `TickLoop.cpp`*
* **Terrain lit flat at light level 15 everywhere, even under tree canopy.** The client already parsed real per-block sky/block light from the server, but shaded with a straight `rawLevel/15` multiply — under vanilla's real (non-linear) response curve, light levels 11-15 all read as nearly full brightness, which is exactly what made shaded ground look the same as open sky. Both fragment shaders now apply vanilla's own curve (`level/(4-3*level)`, from `Lightmap.getBrightness`), remapped to a floor of 0.05 (half of the Nether's 0.1 ambientLight constant, per this task's own spec — the overworld's *own* floor is 0 either way, so this only matters as a stylistic "never quite crushed black" floor) and the normal ceiling of 1.0. Sky-only light is additionally capped at 0.85 so a real block-light source (torch, lava, glowstone) can still reach the full ceiling and read as visibly glowing against its sky-lit surroundings — a flat stand-in for real bloom. This needed sky and block light kept as two separate channels all the way to the shader instead of pre-merged (`Chunk` now stores two arrays; `MaskCell`/`MiscVertex::Pack` carry both). **Verified only that it builds and runs without visual regression in a lit courtyard** — not yet checked against actual under-canopy shade or a real light source, since that spawn didn't have either. -- *`Chunk.hpp`, `World.hpp`, `ChunkMesher.cpp`, `NonCubicMesher.cpp`, `MiscVertex.hpp`, `terrain.vert/.frag`, `misc.vert/.frag`*
* **Humanoid faces (head, body, arms, legs) were UV-rotated on 3 of 6 box faces (down/north/east)**, most visibly on the head — Steve's front-face texture (eyes/nose/mouth) rendered transposed instead of upright. Root cause: `HumanoidModel::BuildMesh` paired each face's 4 UV corners with its 4 geometric corners the same way for every face (`(u0,v0),(u1,v0),(u1,v1),(u0,v1)`), but that pairing is only correct when a face's local tangent axes (`FaceDef::u`/`v`) happen to align with the same world axes the texture-rect math (`FaceUVRect`) assumes — true for up/west/south, false for down/north/east (verified directly against vanilla's real `ModelPart.Cube`/`Polygon` vertex-to-UV remap in the bundled `resources/minecraft-code`, not guessed). Swapping `FaceDef::u`/`v` themselves to fix it was not an option — it flips the sign of `u×v`, handing those faces backface-culling-breaking winding on any box where width≠depth. Added `HumanoidModel::detail::FaceUVCorners`, which gives each face its own correct corner pairing (a mirror for up/west/south, a transpose for down/north/east) instead of the one-size-fits-all pattern. Also separately: the humanoid mesh's local "front" turned out to sit on local -Z (matches vanilla's own vertex order), but this engine's own yaw convention (`TickLoop`'s `forward{ sin(yaw), 0, cos(yaw) }`, proven correct for the local player's own movement) treats +Z as forward — so a remote player/zombie's whole body was yaw-rotated 90°-ish off from where it should face for a given position, which is almost certainly the "Steve is to the right of the podium instead of in front of it, like it was rotated around a pivot" report. Fixed by turning the mesh 180° around the vertical axis inside `BuildMesh` itself, rather than touching the yaw-rotation matrix both `entity.vert` and `entity_textured.vert` share (that matrix already matches `TickLoop`'s proven-correct convention for a +Z-forward mesh; touching it would've meant also flagging the placeholder-cube shader, where a sign error is currently invisible only because untextured cubes have no facing to look wrong). **UV-corner fix is verified against vanilla's own source, high confidence. The 180° facing fix is the best analysis available without a live entity to rotate in front of the camera — please check Steve/a zombie's face lines up with their walking direction.** -- *`HumanoidModel.hpp`*
* **`Helpers.hpp` didn't compile** (missing semicolons after `Quat3`/`Quat4`, non-static `constexpr` members on the `Matrix3i`/`3f`/`4i`/`4f` structs) — only surfaced now because nothing had included the file since these structs were added to it until `InteractionManager.hpp` did. -- *`Helpers.hpp`*
* **Step-up applied while airborne, not just on the ground.** `MoveAxis` tried `TryStepUp` on any blocked horizontal move regardless of `grounded`, so jumping/falling into a solid face let the player climb it a `STEP_HEIGHT` (0.6-block) hop at a time instead of colliding with it like a wall. Now gated on `grounded`. -- *`TickLoop.cpp`*
* **Ghost chunk geometry after a dimension change** (e.g. dying and respawning back at the world spawn) — the old dimension's chunks, entities, and both render lists just kept rendering forever, since nothing ever cleared them. The server's `Respawn` packet (sent on every dimension change, not only death) was previously unhandled entirely. The disconnect-screen reset (world/render-list/entity clear, already existed, only ever ran when returning to the connect screen) is now a shared `Application::ResetWorldState()`, called on `Respawn` too — same reset, but without reopening the connect screen, so the session stays connected while the new dimension's chunks stream in. **Not yet verified against a live respawn/dimension change** — only that it builds and the reset is a safe no-op mid-connect-screen-return (its original call site). -- *`Application.hpp`, `VolcanoClient.cpp`, `NetworkClient.cpp`, `PacketIds.hpp`*

## Fixed since last update (2026-12-04)
* **Particles now follow vanilla's per-type recipes** (ported from the decompiled 26.3 client particle classes in `resources/minecraft-code`). `ParticleProfile` was a handful of hand-tuned approximations; it's now a table keyed by vanilla mechanics: lifetime formulas (`8/(r*0.8+0.2)` style divisors, linear/uniform spans), vanilla `quadSize` rolls per class (`0.1*(1+r)` standard, portal/poof/bubble/town variants, aux-driven explosion/sweep sizes), the `getQuadSize` age curves (Grow32 ramp-in, flame shrink, portal in-out, reverse portal), velocity recipes (generic noisy burst, `burst*scale + aux*scale` mixes, spell sideways burst, water-drop falls), motions (integrate-with-collision, static, portal/reverse/enchanted parametric paths), sprite pick (age-animated vs one-at-spawn), tint modes (crit gray with per-tick `g*=0.96, b*=0.9` brown drift — fixes #8, portal/enchant/note-hue/dust/totem/witch palettes, packet colors), and alpha modes (campfire hold+fade, mid-life fade, lifetime ramp, constant). ~35 types profiled; everything else gets vanilla's base `Particle` defaults. `explosion_emitter` now schedules its 8 ticks of explosions like `HugeExplosionSeedParticle`. `ParticleSpawn` gained `alpha` (entity_effect's ARGB alpha), `power` (effect/instant_effect burst scaling), `aux`/`hasAux`, `delayTicks`. Sizes are now vanilla's `quadSize*curve*2*spriteScale` edge, fixing the "slightly too big" report (#7) — most animated types also ramp in over the first 1/32 of life instead of appearing full-size. **Not yet checked in-game.** -- *`ParticleSystem.hpp/.cpp`, `NetworkClient.cpp`*
* **Particle data fields added**: `effect`/`instant_effect` now read the trailing power `f32`; `entity_effect`/`tinted_leaves` are ARGB so the alpha byte is kept (was silently dropped, and RGB extraction was coincidentally right).
* **Server sound ids now resolve through the server's own `minecraft:sound_event` registry** instead of only the bundled 26.1 `sounds.json`. The registry is synced during Configuration (and ViaVersion translates it for older backends, which is what #14 was), so `NameOf` looks the id up there first and falls back to minecraft-data when the server sent none. Each entry's optional `range` (fixed audible range) is parsed from its NBT and honored by `PlayAt` as vanilla's `SoundEvent.getRange` (fixed range in blocks, else `16*max(volume,1)`); inline sound events in the packet carry their own `fixedRange` too. Registry cleared on each new connection. **Not yet checked against a ViaVersion backend.** -- *`NetworkClient.cpp`, `ServerSounds.hpp/.cpp`*
* **Server addresses now resolve `_minecraft._tcp` SRV records like vanilla** (#4). `OS::ResolveMinecraftSrv` does the DNS SRV query (`DnsQuery_W` on Windows, `res_search`+`dn_expand` on POSIX); `ResolveServerAddress` applies vanilla's rules — explicit `host:port` always wins, IP literals skip SRV, a bare hostname tries SRV then falls back to the default port. Used by both the connect screen (`connectToServer`, keeping `Network.DevServerPort` as the fallback) and the server-list ping. **Not yet tested against Aternos/Pebble.** -- *`OS.hpp`, `OSWindows.cpp`, `OSPosix.cpp`, `ServerPing.hpp/.cpp`, `VolcanoClient.cpp`, `CMakeLists.txt` (dnsapi)*
* **Chat `%s` investigation (#12)**: the whole text pipeline (`Flatten`/`FormatTranslation`/`ChatTypes::Decorate`) was audited against the decompiled 26.3 `TranslatableContents`/`ComponentSerialization`/`ChatTypeDecoration` — translate, fallback-as-format, `with` args (incl. `{"": value}` wrappers, numbers, score/selector), chat_type parameters all match vanilla. The reporter's server is 26.3 while the client speaks 775, so **ViaVersion is transcoding every chat packet** — the leading suspect is a component/chat_type shape ViaVersion emits that we misparse. Added `VOLCANO_DEBUG_CHAT=1` diagnostics: every incoming text component is logged as JSON (`[CHATDBG] component: ...` in `ReadTextComponent`) and each chat_type registry entry logs its parsed key+parameters. Reproduce the bad chat with the env var set and read `logs/latest.log`. -- *`TextComponent.cpp`, `ChatTypes.cpp`*

## Low-RAM work (2026-10-31)
* **Chunk storage is sectioned and palettized.** A column was a flat 98,304-cell `Block` array (20 bytes each) plus two light arrays, about 2.1 MB per column (~620 MB at render distance 8). Each 16-tall section now holds a palette plus 16-bit cell indices, allocated only once it has a non-air block, and light as nibbles, allocated only when it differs from the default. A typical terrain column measures 56 KB in a standalone randomized test against the flat layout (0 mismatches). Public `Chunk` accessors are unchanged. **Not checked in the real client yet**: compare `VolcanoClient.exe` memory at the same spot and render distance. -- *`Chunk.hpp`, `Block.hpp` (defaulted `operator==`)*
* Ideas not done yet: free songs after they play (OpenAL buffers are never deleted), a low-RAM onboarding preset that caps render distance, a smaller singleplayer `-Xmx` on 4 GB machines, a texture layer size cap.

## Fixed since last update (2026-10-27)
* **Mobs vanished after being hit or landing.** Position sync, teleport, vehicle move and explosion packets built a vector from three `ReadDouble()` calls in one argument list. C++ leaves that evaluation order unspecified and clang in MSVC mode runs it right to left, so x and z were swapped and the mob landed about 4,200 blocks away. A `ReadVec3` helper reads them as separate statements at all six sites. Probably also the cause of the old "entities inside walls" note. -- *`NetworkClient.cpp`*
* Teleport (0x7d) now parses the 26.x layout (position, velocity, yaw/pitch, relative-flags int, onGround). -- *`NetworkClient.cpp`*
* Particle quads are scaled by the pack's resolution (8px vanilla art is 1.0) and the atlas layers are 64px, so a 2x pack no longer draws double-size or drops its 64px explosion frames. -- *`ParticleSprites`, `ParticleSystem`*
* Hi-Z entity culling is off by default (`EntityOcclusionCulling`), and item meshes are no longer back-face culled so extruded sprites keep every face under mirrored display transforms (root cause of the hand-model face bug not confirmed). -- *`EntityRenderer.cpp`, `ItemRenderer.cpp`*
* Debug builds are optimized like Release and still carry debug symbols (`VOLCANO_DEBUG_CHECKS` turns the checks back on). -- *`CMakeLists.txt`*

## Fixed since last update (2026-09-28)
* **Remote entities faced mirrored east/west.** Minecraft's yaw turns the opposite way from this engine's (vanilla faces `(-sin, cos)`, the entity shaders/camera face `(sin, cos)`); `AngleByteToRadians` passed it through unnegated, so an entity facing east rendered facing west. North/south looked right, which is likely why the earlier live check passed. Now negated. **Needs a live check** with a player/zombie walking east or west. -- *`NetworkClient.cpp`*
* **Spawn Entity velocity decoding** replaced the "try 1 or 6 bytes" width heuristic with an exact port of vanilla's `LpVec3.read` (round-trip tested against a port of `LpVec3.write`). The heuristic couldn't handle velocities above ~1 block/tick (7+ bytes, continuation varint) and skipped those entities. -- *`NetworkClient.cpp`*
* **Holding left mouse reset the attack cooldown every frame**, so it could never charge. Attacks now happen on click only (`PrimaryActionPress`), like vanilla. -- *`InteractionManager.cpp`, `VolcanoClient.cpp`*
* `PlayerAttributes` is now mutex-guarded, since the network thread writes server attribute values into it while the render thread reads it. -- *`PlayerAttributes.hpp/.cpp`*

## Fixed since last update (2026-09-30)
* **Slabs filled up and non-opaque blocks vanished.** `SlabBuffer` was bump-allocate-only, so every remesh leaked its old region. It now has a free list; replaced/removed meshes hand their space back after a 3-frame delay. -- *`SlabBuffer.hpp/.cpp`, `MeshingThread.cpp`*
* **Chunks never unloaded.** The Unload Chunk packet (0x25) is now handled: the chunk leaves `World` and every render list. -- *`NetworkClient.cpp`, `MeshingThread.cpp`*
* **Crash on close:** `Cleanup` double-destroyed staging and slab buffers through a global buffer list. Callers of `CreateBuffer` now own their buffers. -- *`VulkanInit.cpp`*
* **ImGui assert when a frame was skipped** mid swapchain rebuild. -- *`RenderThread.cpp`, `GUIController.cpp`*
* **FPS stuck at ~63:** `sleep_for` rounds to Windows' 15.6 ms tick; frame pacing now uses a high-resolution waitable timer, and Max FPS applies live. -- *`RenderThread.cpp`, `OSWindows.cpp`*
* **Holding break/place cleared everything in reach:** repeat delay was 1 tick; now vanilla's 5 ticks (break) / 4 ticks (place), and a click no longer places twice. -- *`InteractionManager.cpp`*
* Terrain backface culling re-enabled (X-axis faces had flipped winding). -- *`ChunkMesher.cpp`, `VulkanInit.cpp`*
* Menu screens are vertically centered. -- *`GUIController.cpp`*

## PvP notes (2026-09-28)
Built against vanilla 26.2's own code in `resources/26.2.zip` (`Player.attack`, `MultiPlayerGameMode.attack`, `ClientPacketListener`, `LpVec3`). **None of it has been tested against a live server yet.** Things to check first:
* Sprint-hitting another player knocks them back further than a standing hit, and slows you down (you have to re-press sprint/W-tap for the next sprint hit to count).
* Being hit knocks you back. The first tick of knockback now moves at full strength: `TickLoop::FixedStep` applies friction after the move instead of before, as vanilla does. Walking speed is mathematically unchanged, but check that walk/sprint/jump still feel the same.
* Jump-and-fall hits land as crits (the server decides from our reported position/onGround, so this also exercises position reporting).
* Sword hits while standing still sweep.
* The server's own sprint modifier is filtered out of `generic.movement_speed` in Update Attributes because TickLoop applies the sprint multiplier itself. If sprinting feels too fast or slow, check this first.

## Tasks
[x] Contemplate my life choices.
[x] Add key actions for switching hotbar slots.
[x] Fix stair and slab rendering.
[x] Fix side textures being upside-down.
[x] Add the crosshair to the GUI and add relevant tracking fields, such as the attack indicator. Use resources/crosshair.png for the source image.
[x] Take a nap.
[x] Add the block overlay, using settings.json fields for styling and the collision model for the shape.
[ ] Fix the greedy meshing system.
[ ] Replace the implicit Vulkan backface culling with basic compute shader backface culling.
[x] Eat lunch.
[x] Take a shower.
[ ] Re-create the splash screen and fix the scaling.
[x] Create an `src/gui/screens` directory and move screen classes there.
[x] Create an SettingsScreen class in `gui/screens` that displays links to other (future for now) options screens.
[x] Create a GraphicsSettingsScreen class in `gui/screens` that allows you to control graphics settings found in settings.json.
[ ] Pick an icon font (FontAwesome or Material) and drop it in `resources/fonts/` so `GUIController::Init` can merge its glyphs into the atlas — blocks a real heart/hunger icon HUD instead of the current labeled bars.
[ ] Verify the new horizontal wall-collision snap (`TickLoop::FindWallContactCoordinate`) feels right in the real client — walk into a wall and watch for a "moved wrongly" kick, same test the old TODO asked for.
[x] Commit `STATE.md` to git — it's currently untracked, so there's no history of it and it's one `git clean` away from gone.
[x] Create `InteractionManager` (`src/interaction/`) — mainhand/offhand tracking (snapshotted from `Application::inventory` each frame, not held as raw pointers into it — see its own comment on why), attack-cooldown bookkeeping, `PrimaryAction`/`SecondaryAction` mouse-button input actions (added mouse-button support to `InputHandler` itself, which had none before — see `MOUSE_BUTTON_LEFT`/`RIGHT`). `RayTraceSelection()` is a deliberate stub — that's the next task below — so `PrimaryTrigger`/`SecondaryTrigger` currently only manage the cooldown gate, nothing dispatches an attack/break/use/place yet.
[x] Build the ray tracer: a block/entity raycast that resolves the camera's look ray against `state->world`/`state->entities` out to `InteractionManager::blockReachDistance`/`reachDistance`. Wire it into `InteractionManager::RayTraceSelection()` (for `PrimaryTrigger`/`SecondaryTrigger` to dispatch against, and the selection-outline renderer to draw) and into `Application::lookingAtEntity` so the crosshair's attack-indicator variant actually swaps in on target.
[x] Once the ray tracer exists: wire `InteractionManager::PrimaryTrigger`/`SecondaryTrigger` to actually attack the targeted entity / start breaking the targeted block, and use the held item / place a block against the targeted face, respectively.
[ ] Verify PvP live against the dev server — see "PvP notes" above.
[ ] Verify the east/west entity-facing fix live (see Fixed, 2026-09-28).
[ ] Fix chunk-boundary faces for real: give `renderList`/`nonCubicRenderList` a find-and-replace path (not just append) and `SlabBuffer` a way to free/reuse a chunk's old allocation, then have `MeshingThread` remesh a chunk's already-loaded neighbors whenever a new chunk lands next to them.
[x] Fix the humanoid face-texture rotation (was a UV-corner-pairing bug, not a corrupted skin file — see Fixed).
[x] Verify live that a remote player/zombie's face now points the same way they're walking (the 180°-facing fix in the same change above couldn't be checked without a live entity).
[x] Verify the dimension-change reset (`Application::ResetWorldState` on `PlayS2C::Respawn`) against a real respawn/dimension change — confirm the old world's geometry is actually gone and the new one streams in cleanly.
## Survival playtest roadmap (2026-10-15)
Ordered by how much each hurts play. Do one or two at a time.
[x] 1. Bucket water/lava (and boats, thrown items): send UseItem after the block click, as vanilla does when useOn passes. Untested live.
[x] 2. Mining: another face of the same block no longer restarts the break timer. Untested live.
[x] 3. Block break, place and in-progress (hit) sounds: BlockSounds (src/audio/). Untested live.
[x] 4. Step sounds: every 8 ticks walking (was 10), 6 sprinting. Untested live.
[x] 5. (linked; verified by the user: linked, text untested) GUI text: 18px like vanilla (currently 2px too small); no white-on-white shadow problem on light GUIs - draw black text on white panels, white on dark or transparent ones.
[x] 6. (untested live) Heart and hunger icons from the resource pack; saturation shown as an outline recolor, like AppleSkin.
[x] 7. (untested live; custom item names and enchantments not shown yet, the slot skipper discards them) Inventory tooltips: color support, food hunger/saturation, equipment durability, weapon/tool attack cooldown and charged damage.
[x] 8. (linked; untested) Animation helper library: src/renderer/gui/Animation.hpp (Animated, AnimationSet, Transform2D, AddImageTransformed); the hotbar selection box uses it. Animation helper library (transform of images: hotbar selection, item hover and swap, GUI open/close). Build before 9 so the hand can use it.
[x] 9. (linked; untested live) Hand model: look-angle sway (lag halves per tick, tilt 0.1x) and sub-tick attack charge. Hand model interpolation by attack speed, plus a global lerp from look-angle deltas.
## Playtest fixes (2026-10-16, all untested live)
[x] Slot parsing: SlotSkipper (src/network) skips every data component using protocol.json, so a damaged tool no longer drops the rest of a container (the vanished hotbar). ItemStack now has damage/maxDamage.
[x] Set Player Inventory (0x6C) handled: bucket fill/empty and pickups now update the inventory.
[x] Sync Entity Position (0x23) handled; dropped items fall client-side between server updates (TickLoop::StepDroppedItems).

## Still needed for a standard survival experience (updated 2026-10-27)
What was listed here on 2026-10-16 has mostly landed (see Current State). What is left:

### Entities
[ ] Models and textures for mobs that still draw as boxes: bats, fish, phantoms, wandering traders, the Nether and End mobs, bosses.
[ ] Baby variants, sheep dye colors, spider and enderman eyes, villager professions, the slime outer cube.
[ ] Entity animation beyond walk, head look and swing: bow draw, creeper swell, death and damage tilt.
[ ] Object entities: falling blocks, arrow and other projectile models, item frames, armor stands, paintings, minecarts, end crystals, leashes, fishing bobbers.
[ ] Dropped items: the vanilla bob and spin, the pickup fly-to-player animation (Collect packet).
[ ] Entity metadata beyond a few fields: on fire, glowing, sleeping.
[ ] Armor: dyed leather (dye is a data component the client doesn't read), trims, elytra, baby/horse armor. Enchant glint is in for held items, worn armor and GUI icons (see 2026-11-02); dropped items still lack it.

### World rendering
[ ] Flowing fluid textures and submerged fog/tint.
[~] Block-break crack overlay is in (verified live); cracks follow the collision boxes, not the model. Selection outline polish for non-cubes is still open.
[~] Particles: hit, damage and server-sent ones are in. Check smoke, explosions, rain splashes, portals and ambient.
[ ] Weather (rain, snow, thunder), stars, sky color per biome.
[ ] Biome tints for grass, foliage and water (tints.json is bundled; check it is applied everywhere).
[~] Item tints (untested live): grass-tinted textures get a baked "<name>_item" layer (grass colormap at temperature 0.5, downfall 1.0, as in items/grass_block.json), so the grass block overlay and top are green in inventory icons, the hand and dropped items on both backends. -- *`TextureManager::AddItemTintLayers`, `ItemModel.cpp` `LayerFor`*. Foliage items (leaves, vines) are not tinted yet.
[~] Server biome tints (untested live): everything tinted as plains because the client answers Known Packs with the server's own list, so the server omits the data of every vanilla biome in the biome registry. `FillVanillaBiome` (`BiomeRegistry.cpp`) now supplies vanilla temperature, downfall, water/grass/foliage overrides and grass modifiers by name; modded biomes still use the data the server sends. Dry foliage (leaf litter) uses the colormap with those values. Check: forest, desert, swamp, badlands, cherry grove and ocean water colors.
[~] Inventory player model (untested live): `PlayerPreview` (`renderer/gui/`) rasterizes the local player on the CPU (player JSON models, skin and outer layer, 2x supersampled) into a Pincel image in the frame at 26,8 of the player's own window, so both backends share it. Head, body and lean follow the mouse as in vanilla's `InventoryScreen.extractEntityInInventoryFollowsMouse` (body 20 deg and head a further 20 per atan(dx/40), pitch from atan(dy/40)). It redraws only when the look (quarter GUI units), skin or scale changes. The skin comes from `SkinFetcher::TryGetSkin("local")`, Steve until it has downloaded. Checked headless against Steve in three poses; not yet seen in the client. Not drawn: armor, held items, enchant glint.
[ ] Nether and End: dimension change visuals, portal overlay, world border.
[~] Light: client-side light for block edits is in (LightEngine); verify live, plus emissive blocks and server corrections.

### Player and physics
[ ] Elytra flight.
[ ] Status effects on screen: effect-driven FOV and overlays (blindness, nausea, night vision).
[ ] Check the death screen with respawn end to end.

### HUD and screens
[ ] Absorption hearts, heart variants (poison, wither, frozen, hardcore), hunger-effect icons, mount health and jump bar.
[ ] Scoreboard sidebar, advancement toasts.
[ ] Recipe book and recipe click-to-fill.
[x] Chat hover and click events (2026-11-29): `ChatSegment` now carries bold, italic, underline, strikethrough, a `click` and a `hover` (`TextComponent.cpp` parses `click_event` and `hover_event`, plus the legacy l/o/n/m codes). While the chat box is open, hovering a run shows its tooltip next to the mouse (`HudRenderer::RefreshChatHover`): `show_text`, `show_item` (name, count, lore) and `show_entity` (name, type). Clicking runs `run_command` (closes the box), `suggest_command` (fills it), `copy_to_clipboard`, and `open_url` (http/https only, after a yes/no dialog); `change_page` is ignored. Needs Pincel ABI 11: `Element::GetSpanAt(x, y)` (Pincel stores each rich-text piece's rectangle at layout time). Checked live against Paper with tellraw: styling, `show_text`, `show_item`, `suggest_command` and `run_command`; `open_url` and `copy_to_clipboard` not clicked. Not done: signed chat for secure-profile servers, a hover underline on clickable text, `show_dialog` and `custom` click events, item components in `show_item` beyond name and lore.
[x] The chat box now stops at 256 characters (vanilla's limit). A longer paste made Paper drop the connection with a `chat_command` decode error.
[x] Chat types (2026-11-29, `ChatTypes`): the `minecraft:chat_type` registry is read (vanilla entries from the bundled data pack) and Player Chat and the new Disguised Chat Message (0x21) are laid out by their type, so `/say` shows `[name] text`, `/me` `* name text`, whispers and team messages their own forms, and a server's `paper:raw` type shows exactly what it sent instead of `<name> text`. The wire id is the registry index plus one. `ChatEvent::display` holds the line; with an unknown type the old `<name> text` form remains. Checked live with chat, `/say` and `/me`; whispers, team messages and `paper:raw` not seen.
[x] The server list's ping tooltip opens to the left of the mouse. Settings > Video > Performance has a Mesh Workers option (Auto, 1-8; read when a world is joined). Both built; the tooltip was checked live, the setting was not opened.
[ ] Main menu extras: server list with ping and MOTD, world select, language and resource pack screens.

### Audio
[ ] Note blocks, jukebox records, music discs.

### Networking and platform
[~] Online-mode login is in and joins work; secure chat keys are not.
[x] Server resource packs (2026-11-29, `ServerPacks`): Add / Remove Resource Pack in Configuration and Play. The pack downloads on a worker thread (http or https, SHA-1 checked, cached in `serverpacks/<sha1>.zip`) while the splash screen shows "Downloading server resource pack (x MB of y MB)..." (Vulkan only; the window title on D3D11). Then a normal resource reload applies it as the top layer, and the server gets Accepted, Downloaded and Loaded (or Declined, Failed download, Invalid URL). The pack is dropped, with a reload, when the connection ends or the server removes it. `Network.ServerResourcePacks: false` declines every offer. Verified live against a local Paper server with a throttled `resource-pack` URL (download, cached rejoin, disconnect); not run against a public server, a forced pack, a pack pushed in Play state, or on D3D11. The reload after a disconnect now waits for `ResetWorldState` (`ServerPacks::RequestPendingReload`); that ordering is built but not re-run live. Packs of an older `pack_format` are handed to the loader as they are.
[ ] Linux build and test pass (an Alpine/Weston test is planned; `execinfo.h` needs a musl guard); controller support.

## Rendering additions (2026-10-16, untested live)
[x] Light: LightEngine (src/renderer/terrain) re-spreads sky and block light on break/place and on server block updates; the server's Update Light corrects it.
[x] Fluids: vanilla corner-averaged heights, side faces, bottom faces; lava now renders (opaque, fullbright). Flow direction textures and fluid fog are not done.
[x] Chests (chest, trapped, ender, double halves): closed lid only, drawn by ModeledBEPass; the lid is merged into the chest mesh, so animation needs a mesh split. Not tested: facing and texture orientation.
[x] Mobs (untested live): data-driven textured models. A mob is a JSON model in resources/volcano/models/entity/ plus one line in mobs.json (model, skin, optional scale and layers); both are read at startup. Done: creeper, spider, cave_spider, chicken, pig, cow, mooshroom, sheep (white wool layer), enderman, villager, zombie_villager, husk, drowned, wolf, slime, magma_cube, cat, ocelot. Missing: bat, horses, slime outer cube, villager professions, enderman eyes, spider eyes, sheep dye colors, baby variants, all animation.

## First run
[x] A missing settings.json (first run) is seeded with low-end-friendly graphics: render distance 6, fast clouds, decreased particles, biome blend 1, shadows off (`Application::LoadSettings`, `Config::IsFresh`). An existing settings.json keeps its values. The default offline username is now Player (was VoidDev). Built, not run on a clean folder yet.

[x] Status effects HUD: icons top right (beneficial row above the rest) with a draining time bar under each, or with `Graphics.ExpandesStatusEffects` (Settings -> Video -> Display) a list down the bottom left with name, level and time left (`HudWidgets.cpp`). Effect ids and names are a built-in table in vanilla registry order (minecraft-data has no effects.json); an id past the table draws no icon. Verified live on Paper with speed, poison, glowing, regeneration and night vision. Not done: the low-time flicker is still a hide/show, absorption and other effect-driven HUD changes.

[x] `Performance.GPUPriority` (2 normal, 3 above normal, 4 high; Windows): asks the GPU scheduler to favour this process (`OS::SetGpuPriority`, D3DKMTSetProcessSchedulingPriorityClass). Accepted without admin on the dev machine; no measurable FPS change when Volcano was the only GPU user (about 169 FPS before, 165 to 172 after). Not in the settings screen.

[x] Texture array budget: the pack has about 2065 block and item textures against the 2048-layer limit, which left no room for the layers added after it (grass side tint, item tints, fluid animation frames), so the fluid animation never loaded. `TextureManager` now leaves out 141 frames of the clock, compass, recovery compass and light item families that nothing draws (only clock_00, compass_16 and recovery_compass_16 are used) and reserves layers for the added ones first; 7 block copies of shared names still drop. Fluid animation therefore runs for the first time, **untested live**.
[x] Slab size: `Graphics.SlabSize.MaxScalePercent` defaulted to 100, so the render-distance scaling never raised a slab above its base and the 32 MB non-cubic slab ran out at large render distances, leaving most sections unmeshed. The default is now 6400 (a ceiling; slabs only commit what they use). An existing settings.json keeps its stored 100 until edited.

[x] Leaves are cut out: the opaque terrain pass now discards texels under 50% alpha (it used to draw them black), and transparent texels take the average color of the solid ones so mip maps don't bleed black (`TextureManager::BleedTransparentColor`).
[x] Flat, still water and lava tops merge into rectangles per section layer (`FlushFlatFluidTops`, texture repeating across them); sloped and flowing cells stay per-cell.
[x] Plant distance: grass, flowers and ferns are drawn out to `Graphics.PlantDistance` percent of the render distance (default 75, rounded up to whole chunks; Settings -> Video -> Quality). Plants are the last indices of each section's cutout mesh and far sections draw a shorter range (`Mesh::plantIndexCount`, `PlantCulling`). Shadow casting still includes them.

[x] The F3 overlay is drawn by Pincel (two widgets, `volcano:debug_left` and `volcano:debug_right`, in `HudRenderer`) instead of the ImGui foreground list; the left column steps aside while the chat box is open, and the chat log is hidden while F3 is up. Entries are merged into fewer, longer lines (FPS with frame time, GPU with its wait, the per-pass CPU times on one line, triangles by category on one line, memory, slabs, packets sent and received). Mods still register with `SetDebugDisplay`. Verified live; the wording of the Sent and Received lines was shortened after that run.

[x] Per-pass GPU timers (Vulkan): a timestamp after each pass, shown on the F3 GPU line (`RenderEngine::AfterPassRecorded`, `GetPassGpuTimes`). In the test forest at render distance 8 the 5 ms GPU frame is Terrain 2.4 to 2.9, NonCubic 0.6, Hi-Z and the rest 0.8, Skybox 0.4, GUI 0.2.
[x] Directional face culling: terrain sections keep their indices grouped by face direction and skip the directions facing away from the camera (`Mesh::DrawRanges`, `Graphics.DirectionalCulling`, default on). Submitted terrain triangles fell 42% (587k to 341k) but terrain GPU time only 6%, so the terrain pass is not vertex-bound. Turning specular off changed nothing, a quarter of the pixels did not make it cheaper, and the alpha-test discard costs about 0.3 ms; what the rest is remains unknown. D3D11 path written, untested.

[x] Max FPS at its maximum (360) is unlimited: the render thread neither sleeps nor spins between frames (`Application::FPS_UNLIMITED`); the slider reads "Unlimited" there. No measurable FPS change on the dev machine (194 vs 196), which is GPU-bound. An unfocused or unhovered window still drops to 5 FPS.

[x] Absorption hearts: extra gold hearts above the health row, from the local player's entity metadata (index 17 in 26.1, found from the join packet; the usual index 15 was wrong). The metadata walker now skips particle options (an effect's swirl comes before the absorption entry in the same packet), so entries after it are read. Verified against Paper with `/effect give ... absorption`.

[x] Server sounds: Sound Effect and Entity Sound Effect play the named event through `assets/minecraft/sounds.json` (weighted variants with their own volume and pitch, events that name events), quieter with distance (16 blocks, more above volume 1, not panned) and scaled by Audio.Volume (`audio/ServerSounds`). A server may name a sound inline (Paper does) or by registry id; ids need minecraft-data's `sounds.json`, now fetched as an optional data file (install failure does not stop setup). **Existing installs don't have that file until the game data is downloaded again**, and I couldn't check that minecraft-data publishes it for 26.1: for testing I made it from the vanilla server jar's data report. Verified against Paper's `/playsound` (events resolve to files and play without errors; not heard). Stop Sound is not handled.

[~] First-person swing no longer cut short: `HandScene` had a hand-made Playing/Cut/Plain mode that ended a swing when the attack indicator reached 50% and showed the indicator's height instead. It now follows vanilla's `ItemInHandRenderer`: the swing (`getAttackAnim`) always plays in full and the hand height follows the indicator on its own at up to 0.4 per tick, so the hand drops while the swing plays. Built, not seen in the client (my test click didn't register as an attack). Checked against 26.3 (Vineflower on `minecraft-26.3-client.jar`, `FirstPersonHandsAndItems.tick` and `Player`): same behavior. 26.3 keeps a separate `itemSwapTicker` for the hand height (`getItemSwapScale`, cubed, 0.4 per tick), reset together with the attack ticker on a normal attack and on stopping a block break, so the hand dips after an attack; a spear stab resets only the attack ticker, so it doesn't. Not modeled: per-item `swapAnimationScale`, the STAB swing type, and that separate ticker.

## Controls
[x] Rebindable keys: Controls.Keys.* in settings.json and Settings -> Controls -> Key Binds (`KeyBindings.hpp`). Defaults are vanilla; Esc, F2, F3 and F11 stay fixed.
[x] Drop key: tap drops one item, hold (0.35 s) or Ctrl drops the stack (`DropKey.hpp`). Not tested against a server yet.
[x] Inventory clicks: all click modes now predict locally like vanilla's client and send the changed slots plus the cursor (`ClickPredictor.hpp`, `InventoryManager::PredictClick`, `SendContainerClick`): pickup, shift-click (player window, chests, hoppers, dispensers, crafting table), number-key swap, drop, double-click gather (mode 6). Server updates replace the prediction, which is the rollback. Locked/unknown slots (crafting results, armor, furnace and other menus' container slots, armor-like items on shift-click) are left to the server. Checks: `tests/ClickPredictorTests.cpp` (standalone). Untested against a live server.
[ ] Inventory drag-split (mode 5, hold and drag across slots) and creative inventory clicks. Double-click gather is in.

## Accounts and skins (2026-10-30, built; not tested live)
[x] Microsoft sign-in: device code -> Xbox -> XSTS -> Minecraft (src/network/microsoft/MSAccountManager). Accounts persist in accounts.json (refresh tokens, plain text). Needs Auth.ClientId in settings.json (your own Entra app registration, public client, XboxLive.signin scope).
[x] Account switcher in the top right of the menus (src/renderer/gui/AccountSwitcher): Offline, each account, remove, Add account.
[x] Online-mode login: Encryption Request, session server join, AES/CFB8 on Connection.
[x] Skins: the textures property from Player Info Update / Login Success (online servers and offline-mode skin plugins alike), and the signed-in account's own skin for the local player. SkinFetcher downloads on a worker thread (https; Mojang hosts plus Skins.AllowedHosts). Slim and wide player models, outer skin layer.
[ ] First-person hand always uses the wide arm mesh, so slim skins look slightly stretched there.
[x] Verified live: online server join, skins on a skin-plugin (SkinsRestorer) server and on an online server.
[ ] Verify live: device-code sign-in from scratch.

## Session 2026-11-02
Everything below was checked in the running client by the user and works.

### Verified
* **Skins were all rejected**: Mojang and SkinsRestorer texture URLs are `http://`, and `SkinFetcher` only accepted `https://`. It now accepts both and upgrades Mojang's hosts to https. -- *`SkinFetcher.cpp`*
* **Block-break crack overlay** drawn inside the selection pass (no new pass): `destroy_stage_0..9` over each collision box, vanilla's `dst * src * 2` blend, driven by the mining timer. It vanished after stage 4 because the shared skin descriptor pool ran out (56 sets); the pool is now 152. Other players' cracks come from Block Break Animation (0x05). -- *`SelectionRenderer.cpp`, `EntityRenderer.cpp`, `crack.vert/.frag`, `NetworkClient.cpp`*
* **Chunk draw batching:** a RenderDoc capture showed 252 indirect calls for 387 draws because the mesh list wasn't grouped by slab buffer. Opaque lists (terrain, non-cubic cutout) are now sorted by buffer pair first: 27 calls for 348 draws. The translucent list keeps its order. -- *`ChunkDrawBatch.cpp`*
* **Account button shows the signed-in account's face**; the dropdown is wider. Heads come from `SkinFetcher::TryGetHead` (8x8 face plus hat layer, requested under `head:` keys). -- *`AccountPanel.cpp`, `SkinFetcher.cpp`*

### Also verified
* **Enchantment glint** on held items, worn armor and GUI icons. Slots now read `enchantments`, `stored_enchantments` and the glint override into `ItemStack::glint`. Smooth tiled sheets, Minecraft's glint blend, armor masked by the armor texture's alpha. GUI icons bake one static frame. Dropped items don't have it (entity data carries only the item id). -- *`SlotSkipper.cpp`, `ItemRenderer.cpp`, `EntityRenderer.cpp`, `item_glint.frag`, `entity_glint.frag`, `GUIController.cpp`*
* **Server nametags:** Update Teams (0x6D) is parsed; a player's tag is team prefix + name in the team color + suffix, and a team set to hide names hides the tag. Tags sit 4 px higher. -- *`NetworkClient.cpp`, `GUIController.cpp`, `Application.hpp`*
* **Head and body turn apart for every remote entity**, like the local player: Set Head Rotation (0x53) is read, `BodyRotation` runs per entity, head pitch follows the entity's pitch, and the shadow pass uses the same pose. -- *`EntityRenderer.cpp`, `Entity.hpp`, `NetworkClient.cpp`*
* **Login:** Login Plugin Request (0x04) is answered "not understood" and Cookie Request (0x05) with an empty cookie, which were the likely cause of the "not supported yet" error on online servers. The unknown-packet error now names the packet id, and the signed-out message tells you to sign in. -- *`NetworkClient.cpp`*
* **Slab memory:** the block size is 4 MB (was 16), since six slabs each pinned one block (96 MB at 16). A failed growth now says whether it was the size limit, the RAM headroom or the GPU allocation. Raising render distance grows the block count and the draw calls again. -- *`SlabBuffer.cpp`*
* **Window icon** from `resources/logo.png` (title bar and taskbar; the exe's own file icon needs an `.rc`). `OS::ShowYesNoDialog`, `Performance.MemoryPriority` (1-5, default 5, Windows). -- *`VulkanInit.cpp`, `OS*.cpp`, `VolcanoClient.cpp`*

### Open from this session
[ ] Share one quad index buffer across meshes and defragment the slabs, like Sodium (the real memory saving). Index data is about a third of per-quad bytes.
[ ] Dropped-item glint (needs enchantments in the entity metadata).
[ ] Dyed leather and armor trims.
[ ] Pass-level profiling: the debug menu's per-pass timings plus a frame profiler (Tracy) to find the real hot spots; the frame pacing spin loop is the first suspect for CPU use at a capped FPS.
[x] Exe icon: `src/platform/VolcanoClient.rc` plus `resources/logo.ico` (made from `logo.png`), also used by the NSIS installer.
[ ] Clear `blockBreaks` on a world reset.

### Pincel dirty rectangles and async UI upload (2026-11-02, built, not run in the client)
* Pincel repaints only what differs: it compares the new draw commands with the ones on the texture, clears and replays just the changed region (clipped), and reports it as `Texture::dirty` (ABI version 3). A change over half the canvas, a resize, a scroll or a background or font change redraws everything. A property test makes 300 random edits and checks the partial result is pixel-identical to a full redraw. `PincelBench` (Pincel `src/bench`) times it headless: a one-slot change 6.1 -> 0.5 ms at 1366x768.
* `PincelSurface::Upload` no longer waits for the GPU: a ring of 3 staging buffers, command buffers and fences, barriers for ordering, and a sub-rectangle copy when the previous version was uploaded too. It used to submit and `vkQueueWaitIdle` on every UI change. **Check live**: inventory FPS, hover fades, resizing the window, and the `[UI]` log lines; if anything flickers or shows stale pixels, run with the validation layers.

### Direct3D 11 renderer: entities, shared entity layer, latency, robustness (2026-11-16, built and started on both backends, not played)
* **The D3D11 backend now draws everything Vulkan does except chests and entity shadows (items and the hand are in the next section).** Passes: skybox, terrain, entities, non-cubic (stairs, slabs, plants, fences, water). The renderer exists for GPUs without Vulkan (e.g. Haswell).
* **Shared entity layer** (`renderer/entity/EntityScene.*`): culling, the 256-entity cap, walk/swing/body-turn animation, riding, death roll, hurt tint, the local player's body, armor layout and per-part expansion, used by both backends. `EntityRenderer::RecordDraw` (Vulkan) now builds a `Frame` and draws it; the Vulkan mesh/skin types derive from `EntityScene::MeshBase/SkinBase`. **Check live on Vulkan**: mobs, players, armor, held items, first-person body view; if anything is off, start at `RecordDraw`.
* **D3D11 entities** (`engine/d3d11/passes/D3D11Entity*.{hpp,cpp}`): flat shapes (one raw-buffer instance SRV per shape, because `SV_InstanceID` excludes the start instance), textured mobs and players with their downloaded skins, armor, the enchantment glint (additive, second pass), falling blocks with block textures. If the mob models fail to load, everything falls back to flat shapes instead of failing.
* **HLSL register collisions**: spirv-cross gives each Vulkan descriptor set its own binding space, D3D11 doesn't. `CompileShader` moves a repeated `t#`/`s#` register to the first free one (entity_glint.frag: armor mask t0, glint sheet t1).
* **Frame latency**: `Graphics.BufferCount` is now the render-ahead depth on both backends (DXGI waitable swapchain with `SetMaximumFrameLatency(BufferCount)`; Vulkan `maxFramesInFlight`, 2-3). Menu input lag came from DXGI's default of 3 queued frames.
* **Robustness for old hardware/OS**: swapchain falls back FLIP_DISCARD -> FLIP_SEQUENTIAL -> legacy DISCARD (Windows 8 / 7 and some drivers); tearing and the waitable object only with a flip model; a block texture array over D3D11's 2048-slice cap is clamped with a warning instead of failing; the frame-latency wait times out in 100 ms so an occluded window can't stall. The exe links `d3dcompiler.lib`, so `d3dcompiler_47.dll` must exist (Windows 10 has it; older systems need it beside the exe).
* **Base assets download**: the client jar is skipped when already unpacked (`.jar-sha1` marker, or an existing `version.json` for the right version), `sounds.json` is fetched from the asset index (it is not in the jar), and `version.json` is staged as `version.json.part` and renamed last.
* **Entity meshing bug**: `NonCubicMesher` took slab pointers before they were created (a crash on the first stair/plant chunk, on any backend); fixed. `MeshingThread` now starts on every backend.

### Direct3D 11 items, hand and time (2026-11-16, built, started on both backends, not played)
* **Item renderer on D3D11** (`engine/d3d11/D3D11ItemRenderer.*`, `passes/D3D11ItemPass.*`, `passes/D3D11HandPass.*`): dropped and thrown items, held items on other players, the first-person arm and held item, and inventory icons. Item draw constants and the gui projection are `misc/ItemDraw.hpp`, shared with the Vulkan `ItemRenderer`; the hand's animation (swing, eat, swim, sway, light) is `misc/HandScene.*`, shared with `HandModel`; third-person held-item placement and dropped-item placement are `EntityScene::CollectHeldItems` / `CollectWorldItems`, shared with the Vulkan entity and item passes. **Check live on Vulkan**: the hand (arm, held item, swing, eating) and dropped items; they were rewired onto the shared code.
* **Inventory on D3D11**: Pincel wants CPU pixels, so a model icon is rendered into a 64x64 texture and read back (`GuiIconPixels`), flat items come straight from `TextureManager::GetLayerPixels`. ImGui item icons (`IconForItem`) use the same textures as shader resource views. Flat sprites in ImGui are filtered linearly there (Vulkan has a point sampler for them); Pincel's are exact.
* **HLSL register resolver is back in `D3D11Shader.cpp`** (`ResolveRegisterCollisions`). The version described in the section above was missing from the source, so both glint shaders (armor and item) failed to compile with X4500 until now; armor glint on D3D11 was silently off.
* **Time**: the client now predicts the day clock like vanilla (`ClientLevel.tickTime` + `ClientClockManager.tick`): `Application::TickDayClock` runs once per client tick, `UpdateTime` corrects it and carries the clock rate, and `SetTickingState` (0x7f) freezes it. Paper sends no time corrections, so the sky never moved before. Clock id 0 is still assumed to be the day clock.
* **Installer**: `installer/VolcanoClient.nsi` now writes `Volcano-Client-Install-Win64.exe`; built for 0.7.4.

### C++20 modules, step one: Application (2026-11-16, NOT built yet)
* `src/modules/Volcano.cppm` is the primary module `Volcano` (re-exports the partition `:Application`); `Volcano.Application.cppm` includes `Application.hpp` in its global module fragment and exports its names. A partition can't be imported from outside the module, so files write `import Volcano;`.
* `Application.hpp` stays a plain header (mods in `sdk/` include it and read its fields; 12 headers forward-declare `struct Application;`), so mangling, the mod ABI and those forward declarations are unchanged. Its includes moved to `ApplicationDeps.hpp`; every file that included `Application.hpp` now includes `ApplicationDeps.hpp` and does `import Volcano;` (an import doesn't bring the std/GLFW/glm includes along). `GUIController.hpp` and `VulkanInit.hpp`, which mods include, import only under `VOLCANO_MODULES` (defined for the client target) and include the header otherwise.
* CMake: a `CXX_MODULES` file set plus `CMP0155 NEW` (the minimum version is 3.20). Needs a fresh configure. **First build may show**: scan/ordering errors, a file that used to get a header through `Application.hpp` and now needs it, or redefinition noise where a file sees both the module and a textual include.
* Next steps are one subsystem at a time, each with its own `export` list; trimming `ApplicationDeps.hpp` per file comes after the build is green.

### Direct3D 11 crosshair, selection, cracks, clouds and particles (2026-11-16, NOT built yet)
* **Crosshair**: the GUI only loaded its standalone icons on Vulkan. On D3D11 `LoadStandaloneIcon` now makes an immutable texture (`StandaloneIcon::d3dView`, drawn by ImGui's DX11 backend) and `LoadStandaloneIcons` loads just the crosshair, the entity crosshair and the attack-indicator pair there (the rest of the HUD is Pincel).
* **Selection and cracks** (`passes/D3D11SelectionPass.*`): the translucent fill, wireframe outline and the multiplied destroy_stage overlay. What to draw (targeted block, its shape boxes, colors, crack stage for our mining and other players') is `misc/SelectionScene.*`, shared; the Vulkan `SelectionRenderer::RecordDraw` was rewired onto it. Depth bias -4/-4 as on Vulkan. **Check live on Vulkan**: outline on stairs/slabs and cracks while mining.
* **Clouds** (`passes/D3D11CloudPass.*`): the grid mesh, cloud cells, drift, height, day/night color and transform are `misc/CloudScene.*`, shared; the Vulkan `CloudPass` was rewired onto it. The D3D11 pass owns one dynamic vertex buffer, rebuilt when the camera crosses a cell. **Check live on Vulkan**: clouds (fast and fancy), drift, night color.
* **Particles** (`passes/D3D11ParticlePass.*`): `ParticleSystem` already ticked and built the instances for either backend; the D3D11 pass uploads the atlas as a 2D array, copies the instances into a dynamic per-instance buffer and draws 6 vertices per instance. Same blend/depth as Vulkan. Order matches Vulkan: items, particles, clouds, selection, hand.

### Signs and sugar cane as block entities (2026-11-28, built, NOT tested live on either backend)
* **Registry**: `BlockRegistry` gives every sign (12 woods x standing, wall, hanging, wall hanging) a `blockEntityKind` 4-15 (one per wood, oak first) and sugar cane kind 16. Sign data: rotation (bits 0-3; wall signs map facing south/west/north/east to 0/4/8/12), variant (bits 4-5) and `attached` (bit 6). Cane data is its age. Constants are in `Block.hpp`.
* **Boards are still chunk geometry** (the pack's `*_sign_rot_N` / wall / hanging block models). The block-entity pass only draws the **text** quads on the board faces (front and back), so nothing is drawn twice. Sugar cane is recognized but `ModeledBERenderer` skips it (the chunk mesh already draws it); say so if it should be drawn as an entity instead.
* **Sign text from the server**: Block Entity Data (0x06, `PlayS2C::BlockEntityData`) and the block entities inside chunk packets are parsed into `SignTextStore` (`blockentity/SignText.*`): front/back `messages`, `color`, `has_glowing_text`. Cleared per chunk on unload. A sign with no text yet draws nothing.
* **Text as a texture** (`blockentity/SignTextAtlas.*`, shared by both backends): each sign face is a small Pincel canvas (4 rows of runs, the UI pixel font) rasterized on the CPU by Pincel into a slot of one 1024x1008 atlas (144 faces, evicted by last use, 4 renders per frame). Deviation from the brief: this uses Pincel's own CPU rasterizer (`Canvas::Draw`) rather than rendering its GPU vertex buffers into a render target, which would have needed a render-to-texture path on both backends. One quad mesh holds every slot; a face is an index range.
* **Vulkan**: `EntityRenderer::RecordBlockEntities` adds the sign quads to the block-entity textured batch. The atlas has one GPU image per frame slot, rewritten when the atlas version changes (`UpdateTexturePixels`).
* **D3D11**: new `D3D11ModeledBEPass` (shared `ModeledBERenderer` scan, entity_textured shaders, dynamic atlas texture). Chests are still not ported there.
* **Untested / known gaps**: text orientation and offsets on all four variants and 16 rotations; glow is only fullbright (no outline); a run with no explicit color is detected as "white" and uses the dye color; hanging-sign text size is estimated; long lines are clipped, not shrunk; font coverage for odd characters. Sign quads use chunk light at the sign (chests still draw with light 0 there, probably too dark: not changed).

### Blocky button theme (2026-12-01, NOT built or run yet)
* **Theme**: `layouts/THEME.txt` sets `Button` to `CornerRadius = 0` and a hard, unblurred bottom shade `Shadow = 0 3 0 <color>` (darker orange `#8A3610` for Primary buttons, `#6B2A0C` on its hover).
* **Code**: `ControlRenderer.cpp` `BUTTON_RADIUS = 0` and `BUTTON_SHADOW`, the shade sinks to `0 0 0` while pressed; `ServerList.cpp` `AddStyledButton` and `CreativeInventoryScreen.cpp` tab and destroy buttons match.
* **XML**: every `<Button>` in `layouts/*.xml` (MainMenu, ServerList, ServerListItem.model, WorldList, Settings, SplashScreen theme) has `cornerRadius="0"` and a `shadow`.
* **Panels and fields**: all layout panels/cards and the Pincel radius constants (`FRAME_RADIUS` for fields and dropdowns, `PANEL_RADIUS`, `CARD_RADIUS`) are 0. Server list items (`ServerList.cpp` entry card, icon, check box, info and right columns) are 0 too, with no shadow. `THEME.txt` `[.Panel]` says `CornerRadius = 0`.
* **Button colors match THEME.txt**: `Theme.hpp` `BUTTON_FILL` #1E1E1E, `BUTTON_HOVER` #262626, `BUTTON_BORDER` #464646, `BUTTON_TEXT` #B9B9B9 (used by every Pincel button, and the border no longer turns orange on hover). `ServerList.cpp` styled buttons use #D75414 for primary hover/press and #262626 for secondary hover. MainMenu buttons are #1E1E1E with a #464646 border and #262626 hover.
* **Singleplayer JVM defaults**: `WorldManager.hpp` `DEFAULT_JAVA_ARGS` (fallback for new worlds, and `settings.json` `Singleplayer.JavaArgs`): fixed 1024M heap, `CICompilerCount=2`, `ReservedCodeCacheSize=256M`, no `TieredStopAtLevel`. Old values triggered full GCs on `CodeCache GC Threshold` (1.3 s and 3.4 s pauses) on the test machine. The Survival server in `worlds.json` also writes `logs/gc.log`. Not yet confirmed in a long run.

### Sounds, sneak edges, shield pose (2026-12-01, built? NO, not run)
* **Server sound IDs**: `ServerSounds.cpp` stored the minecraft-data `sounds.json` ids (1-based) at their own index, so every server id resolved one entry too far. Protocol Holder ids are registry id + 1; the table now stores `fileId - 1`. Verified against `reports/registries.json` from the server jar (`--reports`): all 1902 entries match `protocol_id = file id - 1`.
* **Sneak edges**: `TickLoop::BackOffFromEdge` (vanilla `maybeBackOffFromEdge`): sneaking on the ground cuts each horizontal velocity component back in 0.05 steps until the box, one block lower, has support.
* **Shield pose**: `HandScene.cpp` `BlockTransform` (vanilla `applyItemBlockTransform` values, from memory) raises a shield held while `UseAction::Block` is active. Shield use (right-click, offhand) was already wired through `InteractionManager`. Not done: third-person shield pose for other players.

### Chat fade (2026-12-01, NOT built or run)
* `HudRenderer::RefreshChat`: the chat log is fully shown for 10 s after its last activity (a new message, the box open or focused, or the mouse over the log), then fades out over 300 ms via `ChatOpacity` and `chatBox.SetOpacity`. Assumes Pincel's opacity applies to the rows inside the box; check that the text fades too.

### Non-cube UV turn (2026-12-01, NOT built or run)
* Blockstate x/y turned the geometry of non-cube elements (bed halves) but not their textures, so the bed's top pillow/blanket sat on world axes. `NonCubeElement` now keeps `rotX`/`rotY`, and `NonCubicMesher.cpp` `ElementCornerUVs` gives each corner the texture of the unturned corner it now occupies (vanilla uvlock off). Both `MeshElementFaces` and `MeshTransparentCube` use it. Untested in game.
* Shield in hand (both backends, NOT built or run): `HandScene::BuildShieldGeometry` (plate and handle on the 64x64 `entity/shield/base.png`), `HandScene::ShieldModelMatrix` (the firstperson display from `models/item/shield.json`), and `Frame::shields`. A held shield is no longer pushed as an item (that drew a blank icon). Vulkan: `HandModel::shieldMesh`, drawn with the arm pipeline and `EntityRenderer::GetShieldSkinSet()`. D3D11: `D3D11HandPass::shieldMesh`, skin from `D3D11EntityAssets::ShieldSkin()`. Guessed geometry: the handle's position and size aren't checked against vanilla.
* Not done: the inventory icon and dropped/third-person shields still use the item path (blank). Needs the entity geometry in `ItemModel` or an icon pass.

### Open (Direct3D 11)
[ ] Chests on D3D11 (`D3D11ModeledBEPass` draws signs only), shadows, Hi-Z occlusion.
[ ] Splash screen on D3D11 (the Vulkan one is skipped).
[ ] Device-removed recovery (currently an exception).
[ ] Entity-renderer follow-up: move the Vulkan shadow-caster and block-entity code onto `EntityScene` where it overlaps.

## volcano_core for VC Editor (2026-11-18, configured and compared, not built)
VC Editor (`..\VC Creator Tools`) needs Magma (the render engine) and Conduit (the network client, `src/network`) as a library. `-DVOLCANO_BUILD_CORE=ON` adds a `volcano_core` static library: every source except `main()`, compiled a second time with the client's flags into a target that is not part of `all`. It is opt-in, and the client's own build graph is byte-for-byte the same with it on or off (`ninja -t commands VolcanoClient`). Build it in its own directory, since the client builds in-source:
* `cmake -S . -B build-core -G Ninja -DCMAKE_CXX_COMPILER=clang++ -DVOLCANO_BUILD_CORE=ON`, then `cmake --build build-core --target volcano_core` (a second full compile of the sources).
* It also writes `build-core/volcano_core.cmake` (and `volcano_core-targets.cmake`) with `volcano::volcano_magma` and `volcano::volcano_conduit`, both `volcano_core` for now; they exist so the editor's links do not change when the library is split for real.
* The client and the library each provide the `Volcano` module; that is fine while no target links both. A program that links the library includes `Application.hpp` and must not define `VOLCANO_MODULES`. `VOLCANO_CLIENT_BUILD` is PUBLIC so `VC_API` means export rather than import for it.
* Not done: the client does not link `volcano_core` (that would compile everything once, but changes the mod export step in `gen_exports.py`, which lists the client's own objects); Magma still creates its own window.

[~] Dialogs (untested live): vanilla server dialogs and a mod API. Network: Show Dialog / Clear Dialog in configuration (0x12/0x11) and play (0x8C/0x8B, inline NBT or registry id + 1), the `minecraft:dialog` registry (vanilla entries come without data and are read from `resources/minecraft/data/minecraft/dialog/`), Custom Click Action out in both states (config 0x08, play 0x44; a click made during configuration is flushed when the next packet arrives). The outbound queue is now tagged by state (`QueuePacket` = Play, `QueueConfigurationPacket` = Configuration) and `FlushOutbound` only sends the matching ones; the tick thread also waits for Play. Before this, the config-loop flush sent the tick thread's queued Client Tick End (0x0D) as an invalid Configuration packet, and Paper disconnected the client (untested live). Model and parser: `src/dialog/Dialog.*` (JSON, NBT converts to it), hand-over between threads: `DialogManager`. Screen: `renderer/gui/screens/DialogScreen.*` built from the standard components (text, text input, option button for boolean and single option, slider for number range); actions: run/suggest command, open URL (asks first, new `OS::OpenUrl`), copy to clipboard, show dialog, custom, dynamic templates; after_action close / none / wait for response. Mods: `VC_ShowDialog`, `VC_ClearDialog`, events `DIALOG_SHOWN` and `DIALOG_ACTION`, API 3.1 (see `sdk/docs/MODDING.md`). The parser was checked against the bundled dialogs; nothing was run against a server. Missing: item icons in bodies, server links list, columns, `pause`, Escape running the exit action, text styling.

## Swing animation (checked against vanilla's source, untested live)
[~] The local arm swing now runs on client ticks like vanilla's `LivingEntity` (`interaction/SwingTracker.hpp`: `swing`, `updateSwingTime`, `getAttackAnim`): it starts on the first tick after the click, lasts `getCurrentSwingDuration` ticks (6; less with Haste or Conduit Power, more with Mining Fatigue, read from Entity Effect / Remove Entity Effect for the local player) and is interpolated by the partial tick; a held mining button swings again every half swing, as `continueDestroyBlock` does. Off hand swings move the off hand (first person) and the left arm (`EntityAnimation::Inputs::attackLeft`: the body twist reverses, as `HumanoidModel.setupAttackAnimation` does). Other players and mobs use `RemoteSwingProgress` (one idle tick, then one step per tick). Compared and found already matching vanilla: `ItemInHandRenderer.renderPlayerArm` / `swingArm` / `applyItemArmAttackTransform` and the WHACK arm chop. **Not changed and worth a look**: the hand height logic in `HandScene` (`Playing`/`Cut` modes) is a hand-made approximation; 26.2's `ItemInHandRenderer.tick` takes the height target from `player.getItemSwapScale(1.0F)`, whose code isn't in the bundled client sources, so I couldn't port it. Attack speed does not change the swing length in vanilla (only the hand height and the attack indicator). Swing durations from item components (spears) are not read.

[~] OpenAL Soft 1.25.2 now ships beside the exe as `OpenAL32.dll` plus `OpenAL-Soft-LICENSE.txt` (LGPL), kept in `C:\Apps\Libraries\OpenALin\Win64` like the OpenSSL DLLs, listed in `VOLCANO_RUNTIME_DLLS` in `cmake/Dependencies.cmake` and installed by `installer/VolcanoClient.nsi`; not tracked in git. `AudioManager` loads `OpenAL32.dll` by name, so it now wins over the 2009 Creative/NVIDIA OpenAL in System32, whose `wrap_oal.dll` called `abort()` and killed the client on one PC (untested live; the installer wasn't rebuilt).
[~] Fixed a crash on the first enchanted item: `ItemRenderer` kept a pointer to a `ShaderLibrary` that was a local in `VolcanoClient.cpp`, then built the glint icon pipeline from it after the block ended (garbage `activePack`, so `PackFilePath` threw from `std::filesystem` on an invalid byte string). It now keeps a copy (untested live, not built yet).

## HUD widgets (built, not run in the client)

[~] **Chat arguments.** Chat lines like "The nearest  is at [, , ] ( blocks away)" lost their translate arguments: when an NBT list mixes plain values with styled components, vanilla wraps each plain one as `{"": value}`, and `Flatten` didn't unwrap it (probably; vanilla's `NbtOps` isn't in the bundled sources, so check with `/locate` or `/tp`). Also `translate` with `fallback`, and `score` and `selector` content. -- *`network/TextComponent.cpp`*

[~] **Widget API** (`renderer/gui/hud/`). A widget (`Widget.hpp`) is a piece of the HUD with an id, a default layout, `Build(box, metrics)` and `Update(metrics)` (returns whether to show). `WidgetManager` owns them, puts each widget's box on the HUD canvas by its layout (anchor point on the screen, pivot point on the widget, offset in vanilla GUI units, scale, visible) and keeps the layouts in `hud.json` (`LoadLayouts`, `SaveLayouts`, `GetLayout`, `SetLayout`, `ResetLayout`, `List` for an editor). The size used for placement is what the box measured the last time it was drawn, so anchors work for any size and widgets are clamped on the screen. `HostedWidget` wraps callbacks, for code that builds its own elements. `HudRenderer::Widgets()` is the way in for a future editor or mod.
Built in: Armor (`volcano:armor`), Movement State, Status Effects, Scoreboard, Action Bar, Title, Subtitle (`HudWidgets.cpp`) and Chat (hosted by `HudRenderer`, which keeps its internals). New server data lives in `GUI::HudState` (`models/HudState.hpp`), filled by the network thread: Set Action Bar Text and system chat's overlay flag, Set Title/Subtitle Text and Titles Animation, Clear Titles, Update Objectives, Display Objective, Update Score, Reset Score, and Entity Effect / Remove Entity Effect for the local player (duration and flags now read). Reset on Login.
Approximations: the scoreboard is one panel at 0.3 black (vanilla has a darker title row) and sits at the middle right rather than at vanilla's exact height; a team sidebar is chosen by the local player's team color; the number format "styled" is read but its style is ignored; effects with under ten seconds left flicker by hiding the icon (Pincel has no opacity per element); effect icons show no duration text. Hearts, hunger, experience and the hotbar are still built into `HudRenderer`.
Next: a HUD editor screen over `List()`/`SetLayout()`; a mod API (`VC_RegisterWidget`) and an adapter that turns the ImGui `AddHudElement` callbacks into widgets (`mod:<name>`); the remaining HUD pieces as widgets; text styling (bold, italic) in `ChatSegment`, which Pincel's `TextSpan` already supports.

## Transfers and cookies (2026-11-29, built, not tested against a server)
[~] The client follows server transfers (Velocity, Minehut's ad lobby): Transfer (play 0x81, configuration 0x0B) ends the session and `NetworkThread` reconnects to the new host with the handshake intent set to Transfer (3), resetting the world first. Cookie Request, Store Cookie and Cookie Response work in login, configuration and play (`NetworkClient::AnswerCookieRequest`, `StoreCookie`); cookies are kept across a transfer and dropped on a normal connect. Still missing: Map Item Data (play 0x33) and map rendering (the Minehut ad is drawn on maps), and the adventure-mode check that stops local block-place prediction.
[~] Start Configuration (play 0x76, what Velocity sends when it moves you to another server; Minehut's ad lobby does it after the barrier click): the client acknowledges (0x10), clears the world and runs Configuration again on the same connection (`NetworkClient::RunSession` loops). Built, untested against a server.
[x] Crash on disconnect or server switch: `World::Clear` freed chunks that the meshing thread was still reading (crashes in `ChunkMesher` and `NonCubicMesher`, seen twice on the way out of Minehut). `Application::ResetWorldState` now parks the meshing thread around the clear (`pauseMeshingHook`, set by `MeshingThread`). Not re-tested.

## Startup animation (2026-11-29, checked in the client by frame capture)
[x] Splash fade-in/out and a main-menu fade-in use Pincel `<Animation>`s (`SplashScreen.xml`, `MainMenu.xml`, `SplashScreen::FadeOut`). Images ignored the animation's opacity until `pincel_draw.frag` (and its HLSL twin) multiplied the image by the vertex alpha. The slow CPU-only loading runs on a temporary thread (`VolcanoClient.cpp`), its progress weighted by step time, and the splash bar eases toward it (`SplashScreen::SetProgress`, `Settle`). `Shaders` is now part of `all`: before, `ninja` left stale `.spv` files and a shader edit did nothing.

## Maps (2026-11-29, built; the passes start on both backends, no map seen on screen yet)
[~] Map Item Data (play 0x33) is parsed into `MapManager` (128x128 RGBA per map id, vanilla's 62-colour palette typed from memory). Filled maps carry `ItemStack::mapId` (the `map_id` component); item frames record `Entity::mapId` and `frameFacing`. `MapPass` (Vulkan) and `D3D11MapPass` draw a 1x1 picture per frame, and the first-person hand draws the held map (`HandScene` places it as vanilla's one- and two-handed maps do; `hands.maps`). Missing: the frame model itself, map markers (decorations are read past), frame rotation, the arms around a two-handed map, third-person and GUI maps, and texture updates avoid stalls (each update waits for the GPU on Vulkan).


## Meshing pool, network and item fixes (2026-11-29, built, not tested live)
[~] Chunk meshing runs on a worker pool (`MeshWorkerPool` in `MeshingThread.cpp`): the meshing thread stays the master (inbox, edits, light, unloads, `worldReady`) and submits sections; `Graphics.MeshWorkers` sets the count (0 = cores - 2, max 6). A section is never meshed twice at once, edits go before chunk loads, and the master gates the workers around anything that writes chunks. `SlabBufferD3D11` now locks its context around Map/Unmap. Fallback if it misbehaves: `Graphics.MeshWorkers: 1`.
[~] Network: packet log is capped and flushed on a timer; `Connection` reads through a 64 KB decrypted buffer; chunk, light and unload packets are parsed on their own worker (`bulkWorker` in `RunPlayLoop`), in order. Entities blend from the drawn pose, with separate position, rotation and head clocks (`Entity::SetRotationTarget`).
[~] `item_model` component: `ItemStack::modelItemId` / `DisplayItemId()`, set from the component when it names a vanilla item. Sign text atlas slots are 2x vanilla pixels. A texture name used by both a block and an item keeps the block's under `<name>@block` (`TextureManager::GetBlockLayerIndex`), which fixed sign boards drawing with the item icon.

## Settings as one screen (2026-11-30, edited, not built or seen live)
[~] The Video/Window/Audio/Controls sub-screens are one screen, `layouts/Settings.xml`: a card per section (Video, Window, Audio, Controls, Resource Packs), each sub-section (Display, Quality, Shadows, Performance...) under a heading. `SettingsScreen.cpp` adds controls into the layout's containers by id through `Screen::slots`, which `ControlRenderer::Build` fills (new `BuildList`); the slider now converts the mouse to UI units while a layout is drawn. Key Binds and Resource Packs remain ImGui screens, opened from buttons in their columns. If the layout fails to load, the controls fall back to one plain column.
[ ] Tabs to move across the sections. The five cards are wider than a 1080p screen at GUI scale 1 until then; the row doesn't scroll sideways.
[~] Settings tabs (2026-11-30, edited, not built or seen live): a tab bar fixed under the title in `Settings.xml` (Video, Window, Audio, Controls, Resource Packs) shows one section card at a time; Video is first, and the last pick is kept while the client runs. A top bar rather than a sidebar, since five short labels fit a row and the card keeps the full width. This closes the width problem above.
[~] Settings tab content is full width (2026-11-30, edited, not built or seen live): section cards fill the screen, and labeled rows (`BuildRun` with `stretch`) put labels left and controls at the right edge, leaving room for an info sidebar later.
[~] Settings info sidebar (2026-11-30, edited, not built or seen live): the floating tooltip is replaced on the Settings screen by a panel at the right (`infoPanel` in `Settings.xml`) showing the hovered setting's name and tooltip, kept until another is hovered. Names and tooltips now live in `resources/volcano/settings.json`, keyed by config key (`Window.FullscreenMode` for the three-key resolution picker, `Controls.Keys` and `Graphics.ResourcePacks` for the two buttons); `SettingsScreen.cpp` only has the control types, ranges and defaults. `Screen::floatingTooltips` / `Screen::hover` let any screen do the same.

## Sound categories (2026-11-30, edited, not built)
[~] `audio/SoundCategory.hpp`: vanilla's SoundSource (Master, Music, Records, Weather, Blocks, Hostile, Neutral, Players, Ambient, Voice) with one volume key each (`Audio.<Category>.Volume`; master is `Audio.Volume`). `SoundCategories::Volume(config, category)` = category x master, read when a sound starts. Server Sound Effect / Entity Sound Effect packets now pass their category to `ServerSounds::PlayAt`. Client sounds: footsteps, splash, swim, combat and player hurt are Players; block break/place/hit are Blocks; underwater sounds are Ambient; rain and thunder are Weather; mob hurt is Hostile (entity kind "hostile") or Neutral; music is Music. Menu clicks now follow Master. Settings > Audio has sliders for all but Voice (no voice chat yet).
[ ] Looping sounds (underwater ambience) only read their volume when they start. No sound plays as Records or Voice from the client itself; Records only comes from servers.

## Eating, placement, settings and chat (2026-11-30, edited, not built)
[~] Eating: a finished eat or drink now waits for the server (`InteractionManager::PendingConsume`): no further eat/drink starts until the stack in its slot changed and, for food that restores hunger, the food level moved, or 1.5 s passed. Creative skips the wait. Before, the next bite started the moment the local timer ran out, judged on stale hunger and stack.
[~] Placement: `BlockRegistry::PlacementStateIdForName` picks the predicted state from the click (log/pillar `axis` from the clicked face; slab `type`, stair and trapdoor `half`/`facing`; facing of furnaces, chests, pistons, dispensers, barrels, repeaters, glazed terracotta, anvils, fence gates, end rods, ladders, hoppers). Other blocks keep their default state. The Block Place packet now carries the real hit point (`InteractionManager::PlacementFor`, from the look ray and hit distance) instead of the face center, so the server can pick top/bottom slabs and stairs. Not done: slab merging into double slabs, stair `shape`, doors, beds, buttons/levers (`face` + `facing`), observers, signs/banners rotation.
[~] Settings screen gained: Biome Blend, Cloud Height, Rain Distance, Nametags, Block Outline/Fill colors (applied live now, `RefreshSelectionStyle`), Renderer (Windows), Invert Hotbar Scroll, and a Chat tab (Show Chat, Text Size, Width, Height, Background, Command Suggestions: `Chat.*`, read by `HudRenderer::ReadChatStyle`, the chat widget rebuilds when the config changes via `WidgetManager::RequestRebuild`). Not exposed: Graphics.PreferredDevice and Graphics.ShaderPack (need pickers), Controls.ScrollSpeed (only its sign is used).
[ ] Chat line spacing and message fade/delay: the log is a persistent scroll box, so vanilla's delay and fade don't apply, and Pincel has no line height setting.

## Linux package (2026-11-30, written, not run)
[~] `tools/linux-package.sh [-n] [dir]` builds Pincel and the client into build-linux/ (clang 23 by default, like CI) and writes dist/VolcanoClient.tgz: `VolcanoClient/VolcanoClient.elf` (debug info stripped, exports kept for mods), `layouts/`, the loose files, fonts, shaders, shaderpacks and `volcano/` from `resources/`, minecraft-data if present, an empty `mods/` and a README. `-n` packs the last build. OpenSSL, OpenAL and Vulkan are the system's, not bundled. Not run on a Linux machine.

## Inventory drag gestures and drop test (2026-11-30, edited, not built)
[~] Drag to spread (click mode 5) in the inventory screen: hold left (even share), right (one each) or, in creative, middle (full stacks) with something on the cursor and cross two or more slots. The slots show what the spread would leave (vanilla's `getQuickcraftPlaceCount`) with a white shade, and on release the client sends start, one add per slot and the end with the changed slots (`ClickPredictor::QuickCraft`, `InventoryManager::PredictQuickCraft` / `PreviewQuickCraft` / `CanDragInto`). A drag over fewer than two slots is a normal click, so double-click gather still works. Slots are found by rectangle, not Pincel hover. Not in the creative screen (it sets creative slots directly).
[~] Dropping the cursor stack: only a click outside the window drops it (panel rectangle in `InventoryScreen`, `CreativeView::window` in the creative screen). Clicks on the gaps between slots, and the creative screen's widget bookkeeping (`widgetClick`), are gone.

## Water through non-cube blocks (2026-11-30, edited, not built)
[~] `Block::holdsWater` (set per state id in `BlockRegistry`): waterlogged=true states plus seagrass, tall_seagrass, kelp and kelp_plant. `NonCubicMesher` draws a still 8/9 water cell through such a block's own model (translucent mesh), and `FluidAt` counts the cell as water, so the water around seagrass or a waterlogged fence no longer draws walls toward it and the surface stays continuous. `FluidQuery` treats the cell as water too, so swimming, buoyancy and the underwater view agree with what is drawn. Bubble columns were already fluids (`IsWaterName`); lava has no block that holds it.

## GrimAC findings and leaf faces (2026-11-30, edited, not built)
Capture: logs/latest.log of a run against saves/Survival with Grim (alerts, `/grim debug`); incoming chat is now logged as `[CHAT]` (`Chat::AddMessage`). Counts: Simulation 1190, TimerLimit 134, Post 36, GroundSpoof 13, AimModulo360 10, AntiKB 8, PositionBreakB 4, NoSlow 4, BadPacketsL 4, BadPacketsN 1.
[~] Simulation: every walk started with an offset of about 0.097 that then shrank by about 0.55 a tick (the ground friction), the signature of one tick of unknown input. `TickThread` sent the movement packet before PlayerInput and the sprint command. Both now go first, as in vanilla. This should also clear Post ("entity action").
[~] AimModulo360: the sent yaw was wrapped to +-180 (`remainder`), so crossing 180 looked like a 358 degree flick. It is now unwrapped (`continuousYaw`, following the camera by shortest turns), like vanilla's.
[~] TimerLimit: the tick thread caught up after a stall by sending every missed tick back to back; more than two ticks behind are now dropped.
[~] BadPacketsL and NoSlow: Release Use Item went out with face UP; vanilla sends DOWN. Grim ignored the release and kept applying the item-use slowdown. Fixed in `StopUsingItem`.
[ ] Not yet looked at: GroundSpoof (our onGround claim differs from Grim's), AntiKB (knockback velocity not applied as the server sends it), PositionBreakB (face or position of a dig packet), BadPacketsN at join.
[~] Leaves (cube meshed with cutout holes) no longer hide the faces of solid neighbors: `Block::cutout`, and `GreedyMeshAxis` lets the non-leaf side own the face between a leaf and a solid block. Before, the ground under a tree had no top face and its holes showed the inside of the ground.

## Update check against a local server (2026-11-30)
[x] `UPDATE_INFO_URL` / `UPDATE_DOWNLOAD_URL` point at `http://127.0.0.1:8080/dl/version.json` and `http://127.0.0.1:8080/` for local testing (`npx http-server website -p 8080`); `UpdateChecker` accepts plain http only for 127.0.0.1 and localhost. Verified: the 0.7.14 build logs "[UPDATE] Version 0.7.15 is available" and shows the banner. The banner click and the installer run were not tried.
[x] `website/dl/Volcano-Client-Install-Win64.exe` (0.7.15, built with NSIS from a Release build) and `website/dl/version.json` (`version`, `notes`, plus `file`, `sha256`, `size`, which the client ignores). The Release build needs `../Pincel/build-release` rebuilt first (`cmake --build ../Pincel/build-release --target pincel`), or it fails to link. `build-release` needs OpenAL32.dll, the OpenAL licence and the VC runtime DLLs copied in beside the exe. The MainMenu update banner had no width, so its text wrapped one letter per line.
[ ] Put the real https addresses in `UpdateChecker.hpp` when the web server is up; the installer is not signed.
[x] Update check addresses are now https://gabriel.jemail.us/dl/version.json and https://gabriel.jemail.us/dl/ (checked: a 0.7.14 build logs "Version 0.7.15 is available"). The server serves `dl/version.json` and `dl/Volcano-Client-Install-Win64.exe` (a local test build; replace it with the CI installer for the release and update `sha256` and `size`). `scp` needs `-i` before the file arguments. `https://gabriel.jemail.us/dl/` has no page yet (403).
[x] The website is uploaded to https://gabriel.jemail.us/vc/ (index.html, css, js, img; its links go to ../dl/, where `version.json` and the installer are). `UPDATE_DOWNLOAD_URL` is that page. Upload with `scp -r -i <key> index.html css js img user@host:/home/<user>/htdocs/public/vc/` (not the `dl/` folder).

## Durability strip in item slots (2026-12-02, edited, not built)
[~] `ItemSlotView` (src/renderer/gui/ItemSlotView.*) now draws a durability bar: a Pincel stack docked to the slot's bottom edge, its width the fraction of durability left and its color green/yellow/red at the tooltip's thresholds (>0.5, >0.2, else). It shows once the item has damage > 0, like vanilla. `Set`'s early-out now also compares damage/maxDamage, so a pure durability change redraws. Max durability comes from the stack's `max_damage` component, else `ItemRegistry`'s `maxDurability` cached per item id (`MaxDurabilityFor`/`DurabilityCache` in the .cpp). Applies everywhere `ItemSlotView` is used: hotbar, armor widget, inventory/container screens, creative screen, cursor stack.

## Loading screen output fix (2026-12-01)
[x] **Server log output no longer thrashes the scroll position.** The old `UpdateLoading` cleared all Pincel children and re-added them on every change, causing the scrollbar to jump each frame and elements to appear squished. The fix tracks `displayedStart`/`displayedEnd` (the index window into `serverLogLines`) and only appends new lines in the common case; a full rebuild only happens when the display window shifts (the 500-line deque cap evicts old lines). -- *`LoadingScreen.cpp`*

## LOD and far-chunk storage plan (2026-12-09, planned, nothing built)
Goal: render distances past the near ring at lower VRAM, mesh, and RAM cost, without changing what the server sends. Estimates below are from the code (`models/Chunk.hpp`) and geometry; none is measured yet.

**Why, and what it does not help.** A 2x per-axis LOD1 should cut terrain faces and VRAM roughly 3-4x. It does not reduce chunk count, draw calls, network, or server load, and it does not extend past the server's view distance (vanilla caps at 32). A later lever is merging LOD regions (e.g. 4x4 chunks) into one mesh to cut draw calls. Profile before choosing.

**Current layout.** A section stores 4096 16-bit palette indices (8 KB), sky and block light nibbles (4 KB), and biomes (about 128 B). That is about 12 KB per section and about 290 KB per chunk. At render distance 32 (65x65 = 4225 chunks) that is about 1.2 GB of chunk data.

**Design.**
1. **Near ring (inside LOD distance):** full-detail chunks in RAM, as now.
2. **Far ring:** an LOD copy in RAM only. An 8x8x8-per-section layout is about 1.5 KB per section, about 36 KB per chunk, about 150 MB at render distance 32.
3. **Disk tier, per session:** every received chunk is written as a lossless full-detail copy by a background writer (zstd, or the vanilla bit-packed palette first, then zstd). Estimated 10-30 KB per chunk. It lives in a temp directory and is deleted at exit and discarded at startup after a crash. It is not persistent storage, so the Bobby-style staleness risk does not apply.
4. **Promotion to LOD0:** read the chunk from disk, decompress into a per-worker scratch buffer, mesh at full detail. The disk read is the cost to measure.
5. **Edits and light updates to far chunks:** apply to the disk copy first, then recompute the affected LOD cell by reading that chunk back. If the disk write is still pending at promotion, the writer finishes first.

**Constraints.**
- Vanilla has no chunk request. A chunk is sent once on entering the server's view distance and only again after leaving and re-entering. Since the LOD ring sits inside that distance, the local disk copy is the only full-detail source. Explicit re-requests need a server plugin.
- A 2x2x2 LOD cell depends on eight blocks, so one block update cannot be applied to the LOD copy alone. That is why edits go through the disk copy.
- The LOD copy is lossy, so it cannot be decompressed back to full detail.

**LOD rules (from the earlier design, still open).**
- Flatness: per 2x2 column, take the top solid block of each column. Spread 0 or 1 means flat: one surface at the max height. Otherwise, or with two or more solid blocks above the surface plane, the cell becomes solid to the surface. This keeps walls, fences and bumps, and thickens them. Test forests and villages first.
- Seams between LOD and full detail, and between LOD chunks, use skirts (short vertical walls) first. Heightfield corners are needed for diagonal faces (LOD2 only).
- Light per cell: max of sky and block light across the cell, or surface value. Average gives dark seams.
- Colour per face: average texture colour plus the biome tint already in the chunk.
- Hysteresis: switch at D+margin going out and D-margin coming in.
- Bake on `MeshingThread` from a snapshot, with a per-frame bake budget.

**Open decisions.**
1. LOD cell size: 8x8x8 per section (2x per axis, current plan) or 4x4 (earlier proposal). The flatness rule and seams depend on it.
2. Disk format: zstd on raw data, or palette then zstd.
3. Whether to add a server plugin for explicit re-requests and render distance past 32. Its LZMA vs zstd choice and per-player server cost are open. Suitable for servers the user runs, not public ones.

**Steps.**
[ ] Measure the current client at render distances 8, 16 and 32: chunk count, mesh vertices, VRAM, chunk RAM, mesher time per chunk.
[ ] Prototype LOD1 (2x) in `src/renderer/terrain/`, keeping full chunks resident. Measure again at the same distances.
[ ] Add the disk tier with a background writer and a bounded queue. Measure write throughput on a teleport that loads thousands of chunks, and promotion latency.
[ ] Add LOD2 diagonal faces and skirts only if LOD1's numbers justify them.
[ ] Server plugin for render distance past 32 and explicit re-requests: separate project, not started.

## LOD1 step 1 and OSPosix build fix (2026-12-09, tested standalone, CI not yet run)
[x] **`src/platform/OSPosix.cpp` builds on Linux and macOS again.** `ResolveMinecraftSrv` used `NS_HFIXEDSIZE`, which the resolver headers don't declare on either platform. It now uses a local `kDnsHeaderBytes = 12` (RFC 1035 header size). Syntax-checked with a stub GLFW header only; a real build is still needed.
[x] **LOD1 cell reduction, pure logic, not wired into the mesher** (`src/renderer/terrain/LodReduce.*`). A 2x2x2 group is solid when at least `SOLID_THRESHOLD = 2` of its eight blocks are solid; one solid block is dropped as a bump. `ReduceSection` maps a 16x16x16 solid grid to 8x8x8 cells. Test: `tests/LodReduceTests.cpp` (passes standalone with clang++).
[ ] Decide the flatness rule for columns (plan's per-column spread rule). The threshold above is a simpler stand-in.
[ ] Measure at render distances 8, 16, 32 (plan step 1) on the target OptiPlex hardware (i5-6600, HD 530). Include bytes uploaded per frame and bytes per bake.

## Sunray (2026-12-22, work outside this repo)
No Volcano Client code changed. Sunray is Horizon (branch `sunray`, uncommitted) with Pincel UI in Volcano's style.
[x] Horizon main menu drawn by Pincel (`Horizon/crates/horizon-client/src/title/sunray.rs`); layout test passes.
[x] Pincel's managed renderer ported to Rust (`Pincel/src/pincel/window`, untracked). No clipboard, IME or subpixel text.
[x] Pincel launcher front-end, main layout only (`Horizon/launcher/ui/sunray.xml`, `launcher/src/bin/sunray-launcher.rs`). Backend unchanged; the GPUI front-end is still there.
[ ] Port the other game screens and launcher pages. Running the game needs prepared Minecraft 26.4.1 resources.
[x] Pincel XML skin (`Horizon/crates/horizon-client/assets/sunray/ui/*.xml`) paints buttons, sliders, text fields, scrollbars, menu backgrounds and hotbar at atlas pack time (hook: `horizon-client-render/src/skin.rs`). A `ui/` folder beside `Sunray.exe` overrides the built-ins. Overrides resource packs' versions of those sprites. Not yet seen in a running game.
[ ] Still Horizon-drawn: screen layouts and input (except the main menu's look), containers, tooltips, HUD beyond the hotbar.
[x] View layouts from XML (`assets/sunray/ui/view_{main,select,pause}.xml`, `title::sunray::place`): title, world list and pause menu button positions. Horizon keeps input. A button with no element keeps Horizon's layout.
[ ] Other views: multiplayer, create world, confirm dialogs, options pages (`options_ui.rs` widget list), inventories.

- Pincel-Horizon (../Horizon, branch sunray): launcher main panel scrolls and its title fits (debug build, 2 tests pass). Inter font added to Horizon GUI and Pincel font faces now shared between canvases; neither is verified yet. Release package build failed (exit 4) on memory-heavy settings; no new packages.

- Pincel-Horizon launcher layout now lives in ../Horizon/pincel-ui/launcher/main.xml (Figma sidebar/tabs/colours plus version pill, playtime and content tabs from the old launcher). Debug build, 3 tests pass. Mods, Servers, Settings, content tabs, Create New and Edit are placeholders. Cadence, button shine and glass not ported.

- Pincel-Horizon launcher: smooth scrolling on, instance hover colours fixed, tabs use a 1px bottom border. Animated sky not ported: it is drawn on a GPUI canvas (launcher/scenery sky.rs, scene.rs), which the user ruled out.

- Pincel-Horizon launcher background: static pincel-ui/launcher/sunset.png (re-bake with BAKE_SUNSET=1 cargo test --bin sunray-launcher bake_sunset), panels semi-transparent, no blur. Chosen over a custom animated window for iGPU cost; measured 0 ms CPU over 10 s idle.

- Pincel-Horizon launcher: account face from https://api.mcheads.org/head/<name>/72 (backend::get_bytes on a thread, cached in the launcher data folder under heads/).

- Pincel-Horizon launcher: Mods page ported (launcher/src/bin/sunray/mods.rs): search, paging, install/remove, installed list, on/off for Java instances. Horizon mod on/off, native build, filters, icons and project details not ported. Playtime shows "8h".

- Pincel-Horizon launcher: Play now starts the game on its own thread (start_game + hand_over), not the window thread.

- Pincel-Horizon launcher: Play now uses the selected instance (launcher/src/bin/sunray/play.rs): sign-in, instance folder, extra args, pre-launch, Java instances. Versions page pick applies to the next start only. Jar-mod downloads are refused (no consent dialog). Not tried live.

- Pincel-Horizon launcher: Mods page has Build mods/Stop, progress bar and status (bin/sunray/build.rs). rust_toolchain.rs also accepts an existing Rust of the pinned version, game target and (Windows) MinGW gcc+windres. Consent dialog not ported. No real build tried.

## Sunray launcher animations (2026-12-23, in ../Horizon)
- `pincel-ui/launcher/main.xml`: page, list and panel entrance animations, press and hover feedback, build bar easing.
- `launcher/src/bin/sunray-launcher.rs` (`replay`, `animate`): Play pulse while starting, red Stop, status shake on failure, instance name slide; `sunray/build.rs` shakes on a failed build.
- Debug tests passed (6/6). Release build failed once while Pincel was being edited; the Pincel GPU Canvas session later reported it passes (cause of the failure unconfirmed).

- Pincel-Horizon launcher: the animated sunset is drawn live into `<Canvas id="sunset">` (launcher/src/bin/sunray/sunset.rs, data from launcher/scenery scene.rs `Model`, shared with the GPUI launcher); sunset.png removed. Panels use `backdropBlur="16"`. Idle load on the HD 530, debug build: about 10% of one core animating without blur, 12-42% with it (higher while the mouse moves over the window). Not done: light/accent tints, saturate().

- Pincel-Horizon launcher: hover shine on the Play, Install and Build mods buttons (a gradient band in main.xml, slid by `shine()` in sunray-launcher.rs; off with reduced motion). 7 launcher tests pass; not yet watched in the live window.

- Pincel-Horizon launcher: page sections cascade in (main.xml `page` animation, 260ms, 40ms apart; still under reduced motion). 8 launcher tests pass; not watched in the live window.

- Pincel-Horizon launcher: the tab underline slides and stretches between tabs (two 72px bars, lineLeft/lineRight, moved by underline() in sunray-launcher.rs; tabs must stay 72-144px wide). 9 launcher tests pass; checked on CPU-rendered frames, not in the live window.

## Horizon ports (2026-12-24, syntax-checked in part, not run)
Ported files carry an LGPL-3.0-or-later notice (see THIRD_PARTY_NOTICES.md).
Parity first; extras are off by default.

- **XML HUD overlay:** `LayoutOverlay` + `layouts/Overlay.xml`; parts in
  `layouts/overlay/`, added in `GUIController::InitOverlay()`.
- **Parity:** FOV effects, fog, vision effects and screen overlays; elytra
  flight and wings; signed chat (bug #11, needs an online-mode server);
  dropped items, pickups, XP orbs, burning entities (#2, #3; #16 entities
  only, block fire open); advancement, recipe and system toasts.
- **Extras:** PvP HUD widgets and editor, zoom, auto-reconnect, chat
  timestamps/compact/copy/search, dynamic lights.
- **Not done:** inventory sorting and mouse tweaks (stopped, nothing written);
  Horizon's distant terrain.
- **Behaviour changes:** `Graphics.FOVEffects` 10 now means 100%; mod API
  major version 4 to 5 (rebuild C++ mods); dialog `run_command` sends a command.
- **Watch for:** rubber-banding while gliding (float position); GPU hangs from
  the dynamic-light loop in `terrain.frag`; Player Info Update hat and
  list-order bits may be swapped (unconfirmed); the chat certificates URL in
  `ProfileKeys.cpp` is unverified.
- **Module builds:** a file that does `import Volcano;` must include every
  header whose types it names, even if `Application.hpp` includes it.
