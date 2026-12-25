#pragma once
#ifndef VOLCANO_APPLICATION_H
#define VOLCANO_APPLICATION_H

#include "ApplicationDeps.hpp"
#include "renderer/misc/WeatherState.hpp"
#include "renderer/entity/models/TakenEntity.hpp"

namespace Volcano {

// Window mode cycled by F11 (VulkanInit.hpp's ToggleWindowMode). Exclusive
// fullscreen is a real mode here so the enum/cycle shape doesn't need to
// change when it's enabled, but ToggleWindowMode skips it for now.
enum class WindowMode : uint8_t {
    Windowed,
    BorderlessFullscreen,
    ExclusiveFullscreen,
};

// Defined in TickLoop.hpp, which includes this header (not the other way
// around) since it needs the full Application - a forward declaration is
// enough here for a pointer member.
class TickLoop;

// Defined in network/Connection.hpp. Forward-declared here (rather than
// including that header, which would pull asio into every Application.hpp
// includer) purely so Application::activeConnection below can hold a
// pointer to it.
class Connection;

// Apple's C++ library has no std::atomic<std::shared_ptr>; a mutex gives the same load()/store() there.
#ifdef __cpp_lib_atomic_shared_ptr
template<typename T>
using AtomicSharedPtr = std::atomic<std::shared_ptr<T>>;
#else
template<typename T>
class AtomicSharedPtr {
public:
    std::shared_ptr<T> load() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return pointer;
    }

    void store(std::shared_ptr<T> value)
    {
        std::lock_guard<std::mutex> lock(mutex);
        pointer = std::move(value);
    }

private:
    mutable std::mutex mutex;
    std::shared_ptr<T> pointer;
};
#endif

// Defined in interaction/InteractionManager.hpp, which includes this header
// (not the other way around) since it needs the full Application
class InteractionManager;

class AudioManager;
class MusicController;
class ModLoader;
class SoundRegistry;
class BlockSounds;
class EntitySounds;
class CombatSounds;
class RideController;
class PistonSimulator;
class ServerSwitchTransition;
class MapManager;
class ItemPickups;
class LightEngine;
class ItemRenderer;
namespace Engine::D3D11 { class D3D11ItemRenderer; }
class ParticleSystem;
class ResourceManager;
class MSAccountManager;
class SkinFetcher;
class ProfileKeys;
class SecureChat;
namespace GUI { class PvpTracker; }
namespace GUI { class ToastQueue; }
class AdvancementTracker;

// Defined in renderer/engine/RenderEngine.hpp - the abstraction layer every
// non-renderer system talks to instead of Vulkan. Forward-declared for the
// same reason as TickLoop above.
namespace Engine {
class RenderEngine;
}

struct Resolution {
    uint16_t x;
    uint16_t y;
};

// One clientbound Block Update (PlayS2C::BlockUpdate) waiting to be applied
// - a world position plus the already-resolved Block (visualId/
// nonCubeVisualId/collisionShapeId), since the network thread never touches
// World directly (see NetworkInbox's own comment) but resolving a protocol
// state id via BlockRegistry is cheap/thread-safe to do up front anyway.
struct PendingBlockEdit {
    glm::ivec3 position; // World-block coordinates.
    Block block;
};

// Handoff point from the network thread to the main thread. The network
// thread parses packets into plain-data Chunks and never touches World or
// renderList directly
struct NetworkInbox {
    std::mutex mutex;
    std::queue<std::unique_ptr<Chunk>> chunks;
    // Carries the initial spawn AND every later teleport the server sends
    // (Player Position, 0x48). Latest wins if two land before MeshingThread
    // drains it
    std::optional<glm::vec3> spawnPosition;

    // Sections needing a remesh after a local block edit (see World::
    // SetBlock/BreakBlockEvent) - checked by MeshingThread ahead of `chunks`
    // above, so an edit near the player doesn't sit behind a backlog of
    // ordinary chunk-load traffic. Guarded by the same `mutex`.
    std::deque<SectionKey> dirtySections;

    // Block Update packets waiting to be applied to World (see
    // PendingBlockEdit above) - drained by MeshingThread before it even
    // looks at dirtySections, converting each into World::SetBlock calls
    // whose own returned SectionKeys then feed dirtySections the usual way.
    // This is what corrects a locally-mispredicted BreakBlockEvent edit
    // back to the server's real state (see its own comment)
    std::deque<PendingBlockEdit> pendingBlockEdits;

    // Update Light packets waiting to be applied
    std::deque<PendingLightUpdate> pendingLightUpdates;

    // Unload Chunk packets (chunkX, chunkZ)
    std::deque<std::pair<int, int>> pendingUnloads;
};

// Where the client is in getting into a world
enum class ConnectionPhase : uint8_t {
    Idle,           // On a menu; no connection attempt in progress.
    StartingServer, // Singleplayer: server.jar launching, not accepting connections yet.
    Connecting,     // TCP connect + Handshake + Login.
    Configuring,    // Configuration state (registries, tags, known packs, ...).
    LoadingTerrain, // Play state entered; waiting for the spawn chunk (worldReady).
    Playing,        // worldReady has been reached at least once this session.
    Disconnecting,  // Player-requested leave; waiting for the network thread (and local server) to wind down.
};

// Handoff point for changes to the local player's own velocity that don't
// originate in TickLoop itself: server knockback (PlayS2C::SetEntityMotion
// for our own entity id), explosion pushes (PlayS2C::Explosion), and the
// sprint-hit slowdown InteractionManager applies to us when we land a
// knockback hit on another player. TickLoop owns velocity/sprinting on
// NetworkThread, while these arrive on NetworkThread (packets) and the
// render thread (attacks) - so they're queued here instead, and TickLoop::
// Tick drains them in arrival order before its next fixed step. Order
// matters: vanilla applies each one immediately as it happens, so a
// knockback packet landing right after our own attack must overwrite the
// attack's 0.6x slowdown, not be scaled by it.
struct LocalMotionEvent {
    enum class Kind : uint8_t {
        SetVelocity,     // Replace velocity outright (vanilla's lerpMotion/setDeltaMovement).
        AddVelocity,     // Add onto current velocity (vanilla's addDeltaMovement).
        AttackSlowdown,  // Scale horizontal velocity by `vector.x` and stop sprinting.
    };
    Kind kind;
    glm::vec3 vector{0.0f};
};

struct LocalMotionInbox {
    std::mutex mutex;
    std::vector<LocalMotionEvent> events;

    void Push(LocalMotionEvent event)
    {
        std::lock_guard<std::mutex> lock(mutex);
        events.push_back(event);
    }
};

// Set by MeshingThread to ReleaseMeshSlabs, so ResetWorldState can hand
// cleared meshes' slab regions back without Application depending on the
// meshers (NetDiag builds this header without them - null there).
inline void (*releaseMeshSlabsHook)(const Mesh&) = nullptr;

// Set by MeshingThread: true parks the meshing thread between sections, false lets it run again. ResetWorldState
// pauses it around clearing the world, since a section being meshed holds references into the chunks.
inline void (*pauseMeshingHook)(bool pause) = nullptr;

struct Application {
    // Owns the client's settings
    Config configStorage;
    Config* config{nullptr};

    InputHandler* input;
    Player* player;
    GLFWwindow* window;
    World* world;
    PlayerAttributes* attributes;
    TickLoop* tickLoop;
    InteractionManager* interaction;
    AudioManager* audioManager{nullptr};
    MusicController* musicController{nullptr};
    ModLoader* modLoader{nullptr}; // Owned by main(); fires events to loaded mods.
    SoundRegistry* soundRegistry{nullptr};
    LightEngine* lightEngine{nullptr}; // Local light for block edits; the server's Update Light corrects it.
    EntitySounds* entitySounds{nullptr}; // Hurt sounds; called from the network thread.
    CombatSounds* combatSounds{nullptr}; // Hit, spear, mace and arrow sounds; called from the main and network threads.
    BlockSounds* blockSounds{nullptr}; // Step, break, place and mining-hit sounds; called from the tick and main threads.
    ResourceManager* resourceManager{nullptr}; // Layered resource packs; created in main() after LoadSettings().
    ItemRenderer* itemRenderer{nullptr}; // 3D item models on Vulkan: GUI icons, the hand, dropped and held items.
    Engine::D3D11::D3D11ItemRenderer* d3dItemRenderer{nullptr}; // The same on Direct3D 11 (exactly one of the two is set).

    // The client's particles. Spawn() may be called from any thread (the network thread does, for the Level Particles
    // packet); everything else is the render thread's. See ParticlePass.
    ParticleSystem* particles{nullptr};

    // The rendering engine (VulkanRenderEngine today). Owned by main();
    // set before its Init() runs. Use it to add/remove render passes, switch
    // shader packs (SetShaderPack) or reload shaders
    Engine::RenderEngine* renderEngine{nullptr};

    // CPU/GPU/driver/API info for the debug overlay
    SystemInfo systemInfo;

    // Vanilla's "attack strength" ticker: counts UP once per fixed tick
    // (TickLoop::FixedStep) since the last swing, instead of a cooldown that
    // counts down. InteractionManager::GetAttackStrengthScale divides this
    // by a ticks-to-full-charge figure it recomputes from the live
    // generic.attack_speed attribute every call rather than caching it at
    // swing time
    std::atomic<uint32_t> attackStrengthTicker{0};

    // The local player's arm swing, run on client ticks as vanilla's LivingEntity does. Started by SendArmAnimation
    // (render thread), stepped by TickLoop, read for the hand and the body model.
    SwingTracker localSwing;

    // Amplifier (0 for level I) of the effects that change how long a swing takes, or -1 without them. Set from Entity
    // Effect / Remove Entity Effect packets for the local player.
    std::atomic<int32_t> hasteAmplifier{-1};
    std::atomic<int32_t> conduitPowerAmplifier{-1};
    std::atomic<int32_t> miningFatigueAmplifier{-1};

    // The same for the effects TickLoop's physics read: Levitation keeps an elytra shut, Slow Falling softens a fall.
    std::atomic<int32_t> levitationAmplifier{-1};
    std::atomic<int32_t> slowFallingAmplifier{-1};

    // LivingEntity.getCurrentSwingDuration: 6 ticks, shorter with Haste or Conduit Power (the stronger of the two),
    // longer with Mining Fatigue.
    int GetSwingDuration() const
    {
        int32_t haste = std::max(hasteAmplifier.load(std::memory_order_relaxed), conduitPowerAmplifier.load(std::memory_order_relaxed));
        int32_t fatigue = miningFatigueAmplifier.load(std::memory_order_relaxed);
        int duration = 6;
        if (haste >= 0) duration = 6 - (1 + haste);
        else if (fatigue >= 0) duration = 6 + (1 + fatigue) * 2;
        return std::max(duration, 1);
    }

    // When the local player was last hurt (steady_clock ns; 0 = never) and the direction the hit came from, in
    // degrees relative to where they face. Written by the network thread; read by RenderThread for the camera tilt.
    std::atomic<int64_t> localHurtNs{0};
    std::atomic<float> localHurtDirection{0.0f};

    // When the local player's health last reached 0 (steady_clock ns), or 0 while alive. Set by RenderThread from
    // `health`, so the camera and the player model tip over from the same moment.
    std::atomic<int64_t> localDeathNs{0};

    // Tick counters for things that update "per tick" (shadow recompute): the
    // client's fixed 20 Hz TickLoop step, and the server's
    std::atomic<uint64_t> clientTicks{0};
    std::atomic<uint64_t> serverTicks{0};

    // 0..1 through the local player's current arm swing, or 0 when idle (LivingEntity.getAttackAnim).
    // `partialTick` is TickLoop::GetPartialTick().
    float GetLocalSwingProgress(float partialTick) const { return localSwing.Progress(partialTick); }

    // True while a continuous item use (eating, blocking, a drawn bow) is in
    // progress. Written by the render thread (InteractionManager); read by
    // the tick thread, which slows movement and stops sprinting. usingItemAction
    // is the UseAction ordinal (inventory/ItemBehavior.hpp); useStartNs is
    // steady_clock ns.
    std::atomic<bool> usingItem{false};
    std::atomic<uint8_t> usingItemAction{0};
    std::atomic<int64_t> useStartNs{0};

    // Active block-break, published for the tick thread's crosshair
    // indicator update. Written by the render thread (InteractionManager
    // arms/clears mining); read by the tick thread (TickLoop::FixedStep).
    // miningTicksRequired 0 = not mining; miningStartNs is steady_clock ns.
    std::atomic<int32_t> miningTicksRequired{0};

    // Other players' block-break progress from Block Break Animation, keyed by the breaker's entity id. Stage 0-9; a
    // stage outside that clears the entry. Written by NetworkThread, read by the render thread.
    struct BlockBreakProgress
    {
        glm::ivec3 position{0};
        int stage = 0;
    };
    std::unordered_map<uint32_t, BlockBreakProgress> blockBreaks = {};
    std::mutex blockBreaksMutex;
    std::atomic<int64_t> miningStartNs{0};

    // Crosshair indicator fill (0..1, or < 0 = hidden): block-break progress
    // while mining, else attack strength while recharging. Written by the
    // tick thread once per tick (previous <- current, current <- new); read
    // by the render thread, which lerps them by TickLoop::GetPartialTick().
    std::atomic<float> crosshairProgressPrevious{-1.0f};
    std::atomic<float> crosshairProgressCurrent{-1.0f};

    // Client-generated sequence number for the dig/place/use-item packets
    // (PlayerAction, BlockPlace, UseItem)
    std::atomic<int32_t> interactionSequence{0};

    // Local player's current gamemode, protocol's own mapper values (0 =
    // survival, 1 = creative, 2 = adventure, 3 = spectator - see PlayS2C::
    // LoginPlay's SpawnInfo.gamemode and PlayS2C::GameStateChange). Informational
    // only right now
    std::atomic<uint8_t> localGameMode{0};

    // Name of the dimension the local player is in (e.g. "minecraft:the_nether").
    // Written by the network thread on LoginPlay/Respawn, read by MusicController.
    std::string currentDimension;
    std::mutex currentDimensionMutex;

    // Whether the local player can insta-mine
    std::atomic<bool> canInstabuild{false};

    // Whether the server allows the local player to fly (Player Abilities
    // flag 0x04) - gates the double-tap Fly toggle.
    std::atomic<bool> mayFly{false};

    // Player Abilities' walking speed, which the FOV modifier measures the player's speed against.
    // Written by the network thread, read by the render thread (CameraEffects), as are the three below.
    std::atomic<float> abilityWalkingSpeed{0.1f};

    // The local player's own entity data: burning, and ticks spent freezing in powder snow (140 = fully frozen).
    std::atomic<bool> localOnFire{false};
    std::atomic<int32_t> localTicksFrozen{0};

    // Whether this dimension is a superflat world (its fog darkens later toward the void).
    std::atomic<bool> flatWorld{false};

    // Player inventory (hotbar/main inventory/armor/offhand slot groups) -
    // held directly rather than behind a pointer, same as networkInbox below,
    // since there's exactly one per session. Not yet populated by anything:
    // no packet handling for Window Items/Set Container Slot exists yet, so
    // this is currently just the storage those will write into and the
    // future inventory/hotbar/armor GUI will read from
    InventoryManager inventory;

    // Current state:
    bool shouldClose{false};
    Resolution resolution;
    uint16_t targetFPS{60};
    // A target at this value is no limit at all: the render thread neither sleeps nor spins between frames.
    static constexpr uint16_t FPS_UNLIMITED = 360;
    uint16_t currentFPS{0};

    // The swapchain's actual active VkPresentModeKHR, cast down to a byte -
    // fits every mode this client can request (FIFO=2/IMMEDIATE=0, per
    // Graphics.VSync
    uint8_t presentMode{0};
    // Keyed by SectionKey (chunk column + 16-tall Y section - see
    // ChunkSection.hpp) rather than an append-only list, since a section
    // can now be remeshed in place after a block edit (World::SetBlock):
    // MeshingThread upserts by key instead of appending a duplicate, and
    // erases the key entirely if a remesh comes back empty (e.g. the last
    // block in a section was broken). Same entities/entitiesMutex-style
    // map+mutex convention as elsewhere in this file.
    //
    // Guards renderList itself (not the Meshes' Vulkan handles, which are
    // never mutated after being placed in the slab buffers) - MeshingThread
    // writes to it as chunks stream in or a section gets remeshed, while
    // RenderThread iterates it every frame on its own thread. Without this,
    // an insert that rehashes while the render thread is mid-iteration is a
    // use-after-free with no exception and no log line, just a sudden
    // crash.
    std::unordered_map<SectionKey, Mesh, SectionKeyHash> renderList = {};
    std::mutex renderListMutex;

    // Bumped whenever a section is added, replaced or removed in ANY of the
    // three render lists (renderList, nonCubicRenderList, translucentRenderList),
    // so the passes' cached visible sets (see ChunkMeshPass::GetVisible) know
    // to recompute. Coarse on purpose: one counter for all three lists.
    std::atomic<uint64_t> meshListGeneration{0};

    // Debug HUD (F3). Off by default; every piece of debug data below (and
    // the GPU timestamp queries, occlusion stats, ...) is only collected
    // while this is true, so it costs nothing when hidden.
    std::atomic<bool> debugHudVisible{false};

    // Triangles actually drawn this frame, for the debug HUD (GUIController),
    // split by what drew them
    enum TriangleCategory { TRIANGLES_TERRAIN, TRIANGLES_CUTOUT, TRIANGLES_TRANSLUCENT, TRIANGLES_ENTITY, TRIANGLE_CATEGORY_COUNT };
    uint64_t trianglesDrawn[TRIANGLE_CATEGORY_COUNT] = {};

    // Last frame's in-frustum section draws and how many Hi-Z occluded
    // (terrain + non-cubic lists). Same ownership and gating as trianglesDrawn.
    uint32_t sectionsTested = 0, sectionsOccluded = 0;

    // CPU time the chunk passes (terrain + cutout + water) spend per frame on
    // culling, back-to-front sorting and recording draws, for the debug HUD.
    // chunkPhaseFrameMs is summed during RecordPasses and folded into the
    // smoothed chunkPhaseMs after it. Same ownership and gating as above.
    enum ChunkPhase { CHUNK_PHASE_CULL, CHUNK_PHASE_SORT, CHUNK_PHASE_DRAW, CHUNK_PHASE_COUNT };
    float chunkPhaseFrameMs[CHUNK_PHASE_COUNT] = {};
    float chunkPhaseMs[CHUNK_PHASE_COUNT] = {};

    // Smoothed per-stage timings in milliseconds, for the debug HUD. Each
    // field has exactly one writer thread, so plain atomic stores suffice.
    struct Timings
    {
        std::atomic<float> renderCpuMs{0.0f};  // RenderThread: frame work, excluding pacing and GPU waits
        std::atomic<float> gpuWaitMs{0.0f};    // RenderThread: blocked on the fence / swapchain acquire
        std::atomic<float> gpuMs{0.0f};        // GPU: command buffer start to end (timestamp queries); < 0 = unsupported
        std::atomic<float> meshMs{0.0f};       // MeshingThread: per section (cube + non-cube)
        std::atomic<uint32_t> meshQueue{0};    // MeshingThread: chunks still waiting to be meshed
        std::atomic<float> waitRawMs{0.0f};    // Engine -> RenderThread: this frame's wait, unsmoothed
    } timings;

    // Non-cubic meshes (transparent full cubes, partial-volume shapes, and
    // cross-shaped plants
    std::unordered_map<SectionKey, Mesh, SectionKeyHash> nonCubicRenderList = {};
    std::mutex nonCubicRenderListMutex;

    // Genuinely translucent meshes (currently water only - see
    // NonCubicMesher::ChunkMeshes::translucent) for RenderThread's separate
    // translucent pass: alpha blended like nonCubicRenderList's cutout pass,
    // but with depth WRITE off (VulkanInit's translucentPipeline) so two
    // overlapping translucent surfaces actually blend instead of whichever
    // one happened to draw first winning the depth test outright. Same
    // population/locking/keying story as nonCubicRenderList
    std::unordered_map<SectionKey, Mesh, SectionKeyHash> translucentRenderList = {};
    std::mutex translucentRenderListMutex;

    // Entities tracked for EntityRenderer's batched draw pass, keyed by
    // network entity ID for O(1) update/remove on every Move/Teleport/
    // Remove Entities packet. Populated directly by NetworkClient's Play
    // packet loop (Entity has no Vulkan handles, unlike Mesh/renderList, so
    // there's no need to hand it off through a main-thread-only inbox first)
    // - guarded by entitiesMutex the same way renderList is guarded against
    // RenderThread, since NetworkClient runs on its own thread too.
    std::unordered_map<uint32_t, Entity> entities = {};
    std::mutex entitiesMutex;

    // Other players, keyed by network entity ID like `entities` above but
    // kept in their own map so their player-only fields (uuid, username,
    // equipment, health, pose flags
    std::unordered_map<uint32_t, PlayerEntity> playerEntities = {};

    // Looks an entity id up in both entities and playerEntities. Caller must
    // hold entitiesMutex. The returned pointer is only valid while it does.
    Entity* FindEntity(uint32_t id)
    {
        if (auto it = entities.find(id); it != entities.end()) return &it->second;
        if (auto it = playerEntities.find(id); it != playerEntities.end()) return &it->second;
        return nullptr;
    }

    PlayerEntity* FindPlayerEntity(uint32_t id)
    {
        auto it = playerEntities.find(id);
        return it != playerEntities.end() ? &it->second : nullptr;
    }

    // Calls fn(id, const Entity&) for every tracked entity, players
    // included, for code that only needs the common Entity fields. Caller
    // must hold entitiesMutex.
    template <typename Fn>
    void ForEachEntity(Fn&& fn) const
    {
        for (const auto& [id, entity] : entities) fn(id, entity);
        for (const auto& [id, player] : playerEntities) fn(id, static_cast<const Entity&>(player));
    }

    // Our own network entity id, from PlayS2C::LoginPlay
    std::atomic<int32_t> localEntityId{-1};

    // Network id of the vehicle or mount we are riding, -1 when on foot.
    // Written by NetworkThread (Set Passengers, Remove Entities, world reset),
    // read by RenderThread (TickLoop, RideController) and TickThread.
    std::atomic<int32_t> ridingEntityId{-1};

    // Steers the ridden vehicle; owned by main, see RideController.hpp.
    RideController* rideController = nullptr;

    // Pushes the player with moving pistons; owned by main, see PistonSimulator.hpp.
    PistonSimulator* pistons = nullptr;

    // The blurred hand-over between two servers; owned by main, see ServerSwitchTransition.hpp.
    ServerSwitchTransition* serverSwitch = nullptr;

    // The maps the server has sent; owned by main, see MapManager.hpp.
    MapManager* maps = nullptr;

    // Picked-up items, orbs and arrows on their way into their collector, under entitiesMutex.
    std::vector<TakenEntity> takenEntities;

    // Starts and ticks those flights (network and render thread); owned by main, see ItemPickups.hpp.
    ItemPickups* itemPickups = nullptr;

    // Toasts to show, raised from any thread and shown by the render thread's ToastOverlay; owned by main, see ToastQueue.hpp.
    GUI::ToastQueue* toasts = nullptr;

    // The server's advancements and our progress; network thread writes, locks itself. Owned by main, see AdvancementTracker.hpp.
    AdvancementTracker* advancements = nullptr;

    // What the PvP HUD shows (combo, reach, ping); network and render thread, locks itself. Owned by main, see PvpTracker.hpp.
    GUI::PvpTracker* pvpTracker = nullptr;

    // Our own username, as confirmed by Login Success. Written by
    // NetworkThread, read by the render thread for the third-person nametag.
    std::string localUsername;
    std::mutex localUsernameMutex;

    // See LocalMotionInbox's own comment.
    LocalMotionInbox localMotion;

    // Whether the crosshair is currently over an attackable entity
    std::atomic<bool> lookingAtEntity{false};

    // Tab-list names, keyed by hex-formatted UUID (see NetworkClient's
    // FormatUuid) rather than the raw 16-byte array - same
    // write-from-network/read-from-render split and map+mutex convention as
    // entities/entitiesMutex above. Populated by the Player Info Update/
    // Remove packets in NetworkClient::RunPlayLoop.
    std::unordered_map<std::string, std::string> playerList = {};
    std::mutex playerListMutex;

    // Scoreboard teams from the Update Teams packet: a member's nametag is prefix + name + suffix, the name in the
    // team color. Servers use these for rank tags like "[Owner] Name". Written by NetworkThread, read by the render
    // thread; teamsVersion changes on every edit so cached tag text knows to rebuild.
    struct TeamInfo
    {
        std::vector<ChatSegment> prefix;
        std::vector<ChatSegment> suffix;
        int color = -1;            // 0-15 legacy color index, -1 for none.
        bool hideNameTag = false;  // nameTagVisibility "never".
        std::vector<std::string> members; // Entity names (player names).
    };
    std::unordered_map<std::string, TeamInfo> teams = {};
    std::mutex teamsMutex;
    std::atomic<uint32_t> teamsVersion{0};

    // Each tab-list player's game mode (Player Info Update's
    // UPDATE_GAME_MODE), keyed the same way as playerList and guarded by the
    // same mutex. Kept apart from the PlayerEntity itself because the info
    // update usually arrives before that player's Spawn Entity does -
    // NetworkClient copies it onto the PlayerEntity at spawn, and onto an
    // already-spawned one when it changes.
    std::unordered_map<std::string, GameMode> playerGameModes = {};

    // The server's command tree from the Commands packet. The network thread
    // replaces it whole whenever one arrives; readers copy the pointer under
    // the lock and walk their copy, which never changes. Null until the first.
    std::shared_ptr<const CommandTree> commands;
    std::mutex commandsMutex;

    // Last values reported by the server's Set Health packet (see
    // NetworkClient's PlayS2C::SetHealth handler) - read every frame by
    // GUIController::RenderPlayerStatusBars on the render thread, written
    // by the network thread the same way entities/entitiesMutex above is.
    // Vanilla's own ranges (health 0-20, food 0-20, saturation 0-5, though
    // saturation can technically exceed 5) aren't enforced here; this just
    // stores whatever the server actually sends.
    float health{20.0f};
    float absorption{0.0f}; // Extra hearts on top of the maximum, from Set Entity Data (Player's "additional hearts").
    int32_t food{20};
    float saturation{5.0f};
    std::mutex healthMutex;

    // Last Set Experience values: progress through the current level (0-1)
    // and the level itself. Written by the network thread, read by
    // GUIController::RenderExperienceBar.
    float experienceProgress{0.0f};
    int32_t experienceLevel{0};
    std::mutex experienceMutex;

    NetworkInbox networkInbox;

    // Recent lines from a starting/running singleplayer server's stdout and
    // stderr (see LocalServer::onOutputLine, wired up by NetworkThread) -
    // capped so a chatty server can't grow this unboundedly. Read every
    // frame by the starting-server screen's customContent (render thread),
    // written by NetworkThread's background thread; cleared at the start of
    // each singleplayer connection attempt.
    std::mutex serverLogMutex;
    std::deque<std::string> serverLogLines;

    // The live Play-session connection, published by NetworkThread right
    // before it starts pumping the Play packet loop and cleared again once
    // that loop returns
    AtomicSharedPtr<Connection> activeConnection{};

    // Set once by MeshingThread, after it has synced TickLoop's cached
    // position and inserted the specific chunk the player is spawning into
    // (not just any chunk - the server has no obligation to send that one
    // first); read every call by TickLoop::Tick (RenderThread) to hold
    // off gravity/collision until there's an actual floor to land on -
    // otherwise the player free-falls through the still-empty world from the
    // moment the app starts, before any chunk has loaded. Must be set only
    // after all of MeshingThread's other writes for this transition, since
    // RenderThread treats seeing it become true as permission to start
    // reading/writing TickLoop's position state, and TickThread treats it as
    // permission to send PlayC2S::PlayerLoaded and start queueing position
    // reports (see TickThread's own comment).
    std::atomic<bool> worldReady{false};

    // See ConnectionPhase. connectionDetail is the human-readable specifics
    // for the current phase (the host being connected to, the Configuration
    // packet currently being processed) - guarded by connectionDetailMutex
    // since std::string isn't safe to share via the atomic alone.
    std::atomic<ConnectionPhase> connectionPhase{ConnectionPhase::Idle};
    std::mutex connectionDetailMutex;
    std::string connectionDetail;

    void SetConnectionPhase(ConnectionPhase phase, const std::string& detail = "")
    {
        {
            std::lock_guard<std::mutex> lock(connectionDetailMutex);
            connectionDetail = detail;
        }
        connectionPhase.store(phase);
    }

    // Updates just the detail line, leaving the phase alone
    void SetConnectionDetail(const std::string& detail)
    {
        std::lock_guard<std::mutex> lock(connectionDetailMutex);
        connectionDetail = detail;
    }

    std::string GetConnectionDetail()
    {
        std::lock_guard<std::mutex> lock(connectionDetailMutex);
        return connectionDetail;
    }

    // GLFW only guarantees glfwSetInputMode/glfwGetWindowAttrib are safe to
    // call from the thread that created the window
    std::atomic<int> pendingCursorMode{-1};
    std::atomic<bool> windowFocused{false};

    // Set by NetworkThread when a session ends unexpectedly (kicked,
    // connection dropped, login failure) rather than via a deliberate
    // app-level stop
    std::atomic<bool> disconnected{false};
    std::mutex disconnectMutex;
    DisconnectReason disconnectReason;

    void ReportDisconnect(DisconnectReason reason)
    {
        {
            std::lock_guard<std::mutex> lock(disconnectMutex);
            disconnectReason = std::move(reason);
        }
        disconnected.store(true);
    }
    void ReportDisconnect(const std::string& reason) { ReportDisconnect(DisconnectReason{ .text = reason }); }

    // Set by NetworkClient on PlayS2C::PlayerCombatKill
    std::atomic<bool> playerDied{false};
    std::mutex deathMutex;
    std::string deathMessage;

    void ReportDeath(const std::string& message)
    {
        {
            std::lock_guard<std::mutex> lock(deathMutex);
            deathMessage = message;
        }
        playerDied.store(true);
    }

    // World day-time, 0..23999 ticks (0/24000 = dawn, 6000 = noon, 12000 =
    // dusk, 18000 = midnight - vanilla's own convention). Set by NetworkClient
    // on PlayS2C::UpdateTime, read every frame by RenderThread to pick the
    // sky clear color between its night/day extremes. Defaults to 6000
    // (noon) so a server/dimension that never sends a clock update (this
    // client's own dev server never has so far) still renders full-bright
    // like before this existed, rather than snapping to some arbitrary time.
    std::atomic<int64_t> dayTimeTicks{6000};

    // Vanilla predicts time on the client (ClientLevel.tickTime +
    // ClientClockManager.tick): every client tick advances each clock by its
    // rate, and the server's UpdateTime packet only corrects it - Paper sends
    // none unless an admin changes the time. The day clock is tracked here;
    // dayTimeTicks above is derived from it.
    void SetDayClock(int64_t totalTicks, float partialTick, float rate)
    {
        std::lock_guard<std::mutex> lock(dayClockMutex);
        dayClockTotal = totalTicks;
        dayClockPartial = partialTick;
        dayClockRate = rate;
        PublishDayTime();
    }

    // Once per client tick (TickLoop::FixedStep). Does nothing while the
    // server has frozen ticking (/tick freeze), as vanilla's runsNormally().
    void TickDayClock()
    {
        if (tickingFrozen.load(std::memory_order_relaxed)) return;
        std::lock_guard<std::mutex> lock(dayClockMutex);
        double partial = dayClockPartial + static_cast<double>(dayClockRate);
        double whole = std::floor(partial);
        dayClockPartial = partial - whole;
        dayClockTotal += static_cast<int64_t>(whole);
        PublishDayTime();
    }

    std::atomic<bool> tickingFrozen{false}; // SetTickingState is_frozen

private:
    void PublishDayTime() // Caller holds dayClockMutex.
    {
        int64_t dayTime = dayClockTotal % 24000;
        if (dayTime < 0) dayTime += 24000;
        dayTimeTicks.store(dayTime);
    }

    std::mutex dayClockMutex;
    int64_t dayClockTotal = 6000;
    double dayClockPartial = 0.0;
    float dayClockRate = 1.0f;

public:

    glm::vec3 cameraPosition{0.0f, 0.0f, 5.0f};

    // Set by VulkanInit's GLFW framebuffer-size callback (main thread) and
    // consumed by RenderThread (its own thread) to recreate the swapchain -
    // atomics so no lock is needed across that handoff.
    std::atomic<bool> framebufferResized{false};
    std::atomic<int> pendingFramebufferWidth{0};
    std::atomic<int> pendingFramebufferHeight{0};

    // Loads settings.json (next to the executable) and wires config up to
    // point at it. Must run before anything below reads a setting through
    // state->config - in particular before VulkanInit's Init(), which needs
    // Window.Width/Height.
    // `settingsFile` and `overrides` come from the command line (see LaunchOptions).
    void LoadSettings(const std::string& settingsFile = {},
        const std::vector<std::pair<std::string, std::string>>& overrides = {})
    {
        configStorage.Load(settingsFile);
        for (const auto& [key, value] : overrides) configStorage.AddOverride(key, value);
        config = &configStorage;

        // A first run starts from settings a modest GPU and CPU can keep up with; the player raises them in Settings.
        // Only a missing settings.json gets this, so an existing install keeps what it has.
        if (configStorage.IsFresh())
        {
            config->Set("Graphics.RenderDistance", uint32_t{6});
            config->Set("Graphics.Clouds", uint32_t{1});        // Fast
            config->Set("Graphics.Particles", uint32_t{1});     // Decreased
            config->Set("Graphics.BiomeBlend", uint32_t{1});
            config->Set("Graphics.Shadows.Enabled", false);
        }

        targetFPS = static_cast<uint16_t>(std::get<uint32_t>(config->Get("Graphics.TargetFPS", uint32_t{60})));
    }

    // Drops every trace of the current world
    void ResetWorldState()
    {
        if (pauseMeshingHook) pauseMeshingHook(true);
        worldReady.store(false);
        ridingEntityId.store(-1);
        localOnFire.store(false);
        localTicksFrozen.store(0);
        world->Clear();
        if (weather != nullptr) weather->Reset();
        auto clearList = [](std::mutex& mutex, std::unordered_map<SectionKey, Mesh, SectionKeyHash>& list)
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (releaseMeshSlabsHook)
            {
                for (const auto& [key, mesh] : list) releaseMeshSlabsHook(mesh);
            }
            list.clear();
        };
        clearList(renderListMutex, renderList);
        clearList(nonCubicRenderListMutex, nonCubicRenderList);
        clearList(translucentRenderListMutex, translucentRenderList);
        meshListGeneration++;
        {
            std::lock_guard<std::mutex> lock(entitiesMutex);
            entities.clear();
            playerEntities.clear();
            takenEntities.clear();
        }
        {
            std::lock_guard<std::mutex> lock(localMotion.mutex);
            localMotion.events.clear();
        }
        {
            std::lock_guard<std::mutex> lock(networkInbox.mutex);
            while (!networkInbox.chunks.empty()) networkInbox.chunks.pop();
            networkInbox.spawnPosition.reset();
            networkInbox.dirtySections.clear();
            networkInbox.pendingBlockEdits.clear();
            networkInbox.pendingLightUpdates.clear();
            networkInbox.pendingUnloads.clear();
        }
        if (pauseMeshingHook) pauseMeshingHook(false);
    }

    // The signed-in Microsoft accounts and which one connections use. Owned by main(); every method is thread safe.
    MSAccountManager* accountManager{nullptr};

    // Downloads skins in the background; the render thread uploads what it finishes. Owned by main().
    SkinFetcher* skinFetcher{nullptr};

    // The accounts' chat signing keys, in memory only. Owned by main(); every method is thread safe.
    ProfileKeys* profileKeys{nullptr};

    // Signs outgoing chat for the current connection. Any thread may queue text; the rest is the network thread's. Owned by main().
    SecureChat* secureChat{nullptr};

    // Where each player's skin lives, keyed by hex UUID (the textures property of Player Info Update, or of Login Success for
    // the local player). Written by the network thread, read by the render thread.
    struct SkinSource
    {
        std::string url;
        bool slim = false;
    };
    std::unordered_map<std::string, SkinSource> skinSources = {};
    std::mutex skinSourcesMutex;

    // Rain, thunder and lightning. OnGameEvent and TriggerLightning are the network thread's, everything else the
    // render thread's. See WeatherPass.
    WeatherState* weather{nullptr};
};

}

#endif
