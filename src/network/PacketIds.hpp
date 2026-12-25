#pragma once
#ifndef VOLCANO_PACKET_IDS_H
#define VOLCANO_PACKET_IDS_H

#include <cstdint>

namespace Volcano {

// Packet IDs for protocol 775 (Minecraft 26.1)

namespace ConfigC2S { // Configuration state, serverbound (client -> server)
    constexpr int32_t ClientInformation = 0x00;
    constexpr int32_t CookieResponse = 0x01;
    constexpr int32_t PluginMessage = 0x02;
    constexpr int32_t AcknowledgeFinishConfiguration = 0x03;
    constexpr int32_t KeepAlive = 0x04;
    constexpr int32_t Pong = 0x05;
    constexpr int32_t ResourcePackResponse = 0x06;
    constexpr int32_t KnownPacks = 0x07;
    constexpr int32_t CustomClickAction = 0x08; // A dialog button with a custom action.
}

namespace ConfigS2C { // Configuration state, clientbound (server -> client)
    constexpr int32_t CookieRequest = 0x00;
    constexpr int32_t PluginMessage = 0x01;
    constexpr int32_t Disconnect = 0x02;
    constexpr int32_t FinishConfiguration = 0x03;
    constexpr int32_t KeepAlive = 0x04;
    constexpr int32_t Ping = 0x05;
    constexpr int32_t ResetChat = 0x06;
    constexpr int32_t RegistryData = 0x07;
    constexpr int32_t RemoveResourcePack = 0x08;
    constexpr int32_t AddResourcePack = 0x09;
    constexpr int32_t StoreCookie = 0x0A;
    constexpr int32_t Transfer = 0x0B;
    constexpr int32_t FeatureFlags = 0x0C;
    constexpr int32_t UpdateTags = 0x0D;
    constexpr int32_t KnownPacks = 0x0E;
    constexpr int32_t ClearDialog = 0x11;
    constexpr int32_t ShowDialog = 0x12;
}

namespace PlayC2S { // Play state, serverbound (client -> server)
    constexpr int32_t CookieResponse = 0x15;    // string key, bool present, [varint length, bytes].
    constexpr int32_t ConfigurationAcknowledged = 0x10; // Empty: answers Start Configuration.
    constexpr int32_t ConfirmTeleportation = 0x00;
    constexpr int32_t CustomClickAction = 0x44; // A dialog button with a custom action.
    constexpr int32_t ResourcePackResponse = 0x31; // UUID, varint result (ServerPacks::Result).
    constexpr int32_t KeepAlive = 0x1C;
    constexpr int32_t SetPlayerPosition = 0x1E;

    // The four movement-packet variants, matching the real client's own
    // ServerboundMovePlayerPacket.Pos/PosRot/Rot/StatusOnly split (see
    // LocalPlayer::sendPosition in resources/minecraft-code) - it picks
    // exactly one per tick based on what actually changed, rather than
    // always sending the widest one. Fields per protocol.json:
    //   0x1E position:      x/y/z (f64) + MovementFlags
    //   0x1F position_look: x/y/z (f64) + yaw/pitch (f32, degrees) + MovementFlags
    //   0x20 look:          yaw/pitch (f32, degrees) + MovementFlags
    //   0x21 flying:        MovementFlags alone (vanilla's StatusOnly)
    constexpr int32_t SetPlayerPositionAndRotation = 0x1F;
    constexpr int32_t SetPlayerRotation = 0x20;
    constexpr int32_t SetPlayerMovementFlags = 0x21;

    // Empty-bodied end-of-client-tick marker, sent at the very end of every
    // single client tick
    constexpr int32_t ClientTickEnd = 0x0D;

    // Chat message - 0x09 per this client's own bundled
    // resources/minecraft-data/data/pc/26.1/protocol.json
    // (play.toServer.types.packet_chat_message), the same source that
    // supplied the entity-packet IDs above. Its field layout there is:
    // string message; i64 timestamp; i64 salt; option<u8[256]> signature;
    // varint offset; u8[3] acknowledged; u8 checksum. See SecureChat.
    constexpr int32_t ChatMessage = 0x09;

    // Unsigned command execution - 0x07 (play.toServer.types.packet_chat_command),
    // just a single string field holding the command text WITHOUT a leading
    // "/". For a command without message arguments.
    constexpr int32_t ChatCommand = 0x07;

    // A command with message arguments: string command; i64 timestamp; i64 salt; array of (string argument, u8[256]
    // signature); then offset, acknowledged and checksum as in ChatMessage.
    constexpr int32_t ChatCommandSigned = 0x08;

    constexpr int32_t MessageAcknowledgement = 0x06; // varint count of signed messages received since the last one.
    constexpr int32_t ChatSessionUpdate = 0x0A;      // UUID session, i64 key expiry, byte arrays: key, key signature.

    // action 0 of play.toServer.types.packet_client_command's varint mapper
    // ("perform_respawn") - the other two (request_stats/request_gamerule_
    // values) aren't used by this client.
    constexpr int32_t ClientCommand = 0x0C;

    // 0x35 per resources/maps/protocol.json (play.toServer.types.packet,
    // mapping "held_item_slot") - reports which hotbar slot is now selected.
    // Single field: i16 slotId (0-8). Named SetHeldItem to mirror
    // PlayS2C::SetHeldItem (0x69), the clientbound counterpart the server
    // sends when it forces a slot change
    constexpr int32_t SetHeldItem = 0x35;

    // Inventory management: window_click carries the player inventory slot,
    // button/mode, changed-slot hashes, and cursor item; close_window closes
    // the local player inventory window (window 0).
    constexpr int32_t WindowClick = 0x12;
    constexpr int32_t CloseWindow = 0x13;

    // Empty-bodied ack a real client sends once it's finished loading the
    // world around the player (see NetworkClient::RunPlayLoop's worldReady
    // edge trigger) - 0x2C per this client's own bundled protocol.json
    // (play.toServer.types.packet mapper: "player_loaded"). Nothing in the
    // base protocol spec requires it, but a client that receives chunks,
    // starts moving, and never sends it looks exactly like a bot to
    // anti-cheat/anti-bot plugins
    constexpr int32_t PlayerLoaded = 0x2C;

    // Interaction packets

    // packet_attack: entityId (varint) only
    constexpr int32_t Attack = 0x01;

    // packet_use_entity: target (varint), hand (varint mapper: 0 main_hand,
    // 1 off_hand), location (lpVec3 - variable width, 1 byte for zero; the interact point relative to
    // the entity's own position), sneaking (bool). Covers vanilla's
    // "interact at" case (right-clicking an entity)
    constexpr int32_t UseEntity = 0x1A;

    // packet_block_dig: status (varint, see DigStatus in
    // InteractionTypes.hpp), location (position, packed block pos
    constexpr int32_t BlockDig = 0x29;

    // packet_arm_animation: hand (varint) - the visual swing, sent
    // alongside (not instead of) the actual attack/dig/use/place packet.
    // Vanilla sends this right after every Attack too, and on its own for a
    // swing at air/a block.
    constexpr int32_t ArmAnimation = 0x3F;
    constexpr int32_t SwingArm = ArmAnimation; // alias - same packet, see SendArmAnimation.

    // packet_block_place (this client's "use item on a block" path): hand
    // (varint), location (position - the block being clicked, NOT the one
    // being placed into), direction (varint, vanilla Direction ordinal -
    // which face of `location` was clicked), cursorX/Y/Z (f32, 0..1 within
    // that face), insideBlock (bool), worldBorderHit (bool), sequence
    // (varint).
    constexpr int32_t BlockPlace = 0x42;

    // packet_use_item: hand (varint), sequence (varint), rotation (vec2f -
    // yaw/pitch, degrees). Right-click with no block/entity targeted (eat,
    // drink, throw, draw a bow, ...).
    constexpr int32_t UseItem = 0x43;

    // packet_pick_item_from_block: Asks the server to "pick block" in Creative Mode.
    constexpr int32_t PickItemFromBlock = 0x24;

    // packet_set_creative_slot (0x38): slot (i16, player-inventory menu
    // numbering - same as window 0: craft result 0, craft grid 1-4, armor
    // 5-8, main 9-35, hotbar 36-44, offhand 45; -1 drops the stack into the
    // world) then an UntrustedSlot. Creative-mode inventory edits bypass
    // WindowClick entirely; the server applies the stack as given.
    constexpr int32_t SetCreativeSlot = 0x38;

    // chunk_batch_received: chunksPerTick (f32) - the ack vanilla's
    // ChunkBatchSender waits on before sending the next batch.
    constexpr int32_t ChunkBatchReceived = 0x0B;

    // packet_abilities (0x28): flags (i8) - the client's current ability
    // flags; bit 0x02 flying, 0x04 mayFly. Sent when flight toggles.
    constexpr int32_t PlayerAbilities = 0x28;

    // varint entityId (always our own); varint action (1 = start_sprinting,
    // 2 = stop_sprinting, ...); varint jumpBoost (horse jumps only, 0 here).
    // The server's sprint flag
    constexpr int32_t PlayerCommand = 0x2A;
    // u8 bitflags: forward, backward, left, right, jump, shift, sprint (bit
    // 0 upward). Shift is how the server learns we're sneaking now; sent
    // whenever the set of held movement keys changes.
    constexpr int32_t PlayerInput = 0x2B;
    // packet_vehicle_move (0x22): x/y/z (f64), yaw/pitch (f32, degrees),
    // onGround (bool). The vehicle we steer, reported every client tick.
    constexpr int32_t VehicleMove = 0x22;
    // packet_steer_boat (0x23): leftPaddle, rightPaddle (bool each).
    constexpr int32_t SteerBoat = 0x23;
    // i32 id echoing PlayS2C::Ping.
    constexpr int32_t Pong = 0x2D;
}

namespace PlayS2C { // Play state, clientbound (server -> client)
    constexpr int32_t CookieRequest = 0x15;     // string key.
    constexpr int32_t StartConfiguration = 0x76; // Empty: a proxy switching servers sends the client back to Configuration.
    constexpr int32_t StoreCookie = 0x78;       // string key, varint length, bytes.
    constexpr int32_t Transfer = 0x81;          // string host, varint port: reconnect there.
    constexpr int32_t EntityEffect = 0x84;         // Mob effect applied to an entity.
    constexpr int32_t RemoveEntityEffect = 0x4E;
    constexpr int32_t ClearTitles = 0x0E;          // bool reset.
    constexpr int32_t ResetScore = 0x4F;           // string owner, optional string objective.
    constexpr int32_t SetActionBarText = 0x57;     // Text component.
    constexpr int32_t DisplayObjective = 0x62;     // varint slot, string objective ("" clears it).
    constexpr int32_t UpdateObjective = 0x6A;      // string name, i8 action (0 add, 1 remove, 2 change), then for 0 and 2 the title, render type and number format.
    constexpr int32_t UpdateScore = 0x6E;          // string owner, string objective, varint score, optional name, optional number format.
    constexpr int32_t SetSubtitleText = 0x70;
    constexpr int32_t SetTitleText = 0x72;
    constexpr int32_t SetTitlesAnimation = 0x73;   // i32 fade in, stay, fade out (ticks).
    constexpr int32_t ClearDialog = 0x8B;
    constexpr int32_t ShowDialog = 0x8C;           // Inline dialog NBT, or a minecraft:dialog registry id + 1.
    constexpr int32_t RemoveResourcePack = 0x50;   // Optional UUID (none = every pack).
    constexpr int32_t AddResourcePack = 0x51;      // UUID, url, hash, forced, optional prompt.
    constexpr int32_t LoginPlay = 0x31;                // LOGIN
    constexpr int32_t KeepAlive = 0x2C;                // KEEP_ALIVE
    constexpr int32_t ChunkDataAndUpdateLight = 0x2D;  // LEVEL_CHUNK_WITH_LIGHT
    // FORGET_LEVEL_CHUNK (protocol.json "unload_chunk"): chunkZ (i32), then
    // chunkX (i32) - Z first on the wire.
    constexpr int32_t UnloadChunk = 0x25;
    constexpr int32_t SynchronizePlayerPosition = 0x48;// PLAYER_POSITION (also every later teleport)
    constexpr int32_t SetCenterChunk = 0x5E;           // SET_CHUNK_CACHE_CENTER
    constexpr int32_t Disconnect = 0x20;               // DISCONNECT

    // BLOCK_UPDATE
    constexpr int32_t BlockUpdate = 0x08;

    // BLOCK_ENTITY_DATA: position, varint block entity type, network NBT (sign text and the like).
    constexpr int32_t BlockEntityData = 0x06;

    // MAP (map_item_data): varint map id, i8 scale, bool locked, optional icons, then a colour patch.
    constexpr int32_t Map = 0x33;

    // BLOCK_ACTION: position, u8 action, u8 parameter, varint block id.
    constexpr int32_t BlockAction = 0x07;

    // MULTI_BLOCK_CHANGE (0x54 per protocol.json)
    constexpr int32_t MultiBlockChange = 0x54;

    // GAME_EVENT
    constexpr int32_t GameStateChange = 0x26;

    // PLAYER_ABILITIES
    constexpr int32_t PlayerAbilities = 0x40;

    // UPDATE_LIGHT - 0x30 per bundled protocol.json ("update_light"). Same
    // light layout as the tail of map_chunk, but chunk X/Z are varints here
    // (i32 in map_chunk).
    constexpr int32_t UpdateLight = 0x30;

    // chunk_batch_start (empty) / chunk_batch_finished (batchSize varint).
    // Finished must be answered with PlayC2S::ChunkBatchReceived, or a
    // vanilla/Fabric server stops streaming chunks after the first batch.
    constexpr int32_t ChunkBatchFinished = 0x0B;
    constexpr int32_t ChunkBatchStart = 0x0C;

    // Content (Text Component) + overlay (Boolean: true = action bar,
    // false = chat) - see NetworkClient::RunPlayLoop.
    constexpr int32_t DisguisedChatMessage = 0x21;     // DISGUISED_CHAT
    constexpr int32_t SystemChatMessage = 0x79;        // SYSTEM_CHAT
    constexpr int32_t PlayerChatMessage = 0x41;        // PLAYER_CHAT
    constexpr int32_t DeleteChat = 0x1F;               // "hide_message": varint id (0 = whole signature follows, else cache index + 1).

    // Entity lifecycle/movement - IDs read directly from this client's own
    // bundled resources/minecraft-data/data/pc/26.1/protocol.json (the same
    // per-version packet-id mapper prismarine-based tooling generates),
    // rather than cross-referenced against ViaVersion like the block above:
    // its play.toClient.types.packet mapper lists 0x01 spawn_entity, 0x35
    // rel_entity_move, 0x36 entity_move_look, 0x38 entity_look, 0x4d
    // entity_destroy, and 0x7d entity_teleport
    constexpr int32_t SpawnEntity = 0x01;              // SPAWN_ENTITY (also used for other players - the dedicated Spawn Player packet was removed).
    constexpr int32_t RelEntityMove = 0x35;            // MOVE_ENTITY_POS: fixed-point position delta only.
    constexpr int32_t EntityMoveLook = 0x36;           // MOVE_ENTITY_POS_ROT: fixed-point position delta + yaw/pitch.
    constexpr int32_t EntityHeadRotation = 0x53;       // ROTATE_HEAD: varint entityId, i8 headYaw.
    constexpr int32_t EntityLook = 0x38;               // MOVE_ENTITY_ROT: yaw/pitch only, no position change.
    constexpr int32_t EntityTeleport = 0x7D;           // ENTITY_POSITION_SYNC: absolute position + yaw/pitch.
    constexpr int32_t EntityDestroy = 0x4D;            // REMOVE_ENTITIES.
    constexpr int32_t TakeItemEntity = 0x7C;           // "collect": varint taken entity, varint collector, varint amount.

    // DEATH_COMBAT_EVENT
    constexpr int32_t PlayerCombatKill = 0x44;

    // f32 health; varint food; f32 saturation (9 bytes matches this file's
    // own header note: "0x68 SET_HEALTH = 9"). Sent whenever any of the
    // three changes, including right after login if the player was already
    // dead before this session connected (PlayerCombatKill above only fires
    // at the moment of death, not on a later rejoin) - health <= 0 here is
    // what actually needs to trigger the death screen in that case. All
    // three values are also stored on Application (health/food/saturation)
    // for GUIController::RenderPlayerStatusBars' HUD display.
    constexpr int32_t SetHealth = 0x68;                // SET_HEALTH

    // A sound for the client to play, at a position or on an entity: named by registry id (the id + 1, 0 meaning a
    // name follows) with a volume and pitch.
    constexpr int32_t EntitySoundEffect = 0x74;
    constexpr int32_t SoundEffect = 0x75;

    // BUNDLE_DELIMITER: brackets the packets a server tick sent as one unit.
    constexpr int32_t BundleDelimiter = 0x00;

    // f32 progress (0-1 through the level); varint level; varint total xp.
    constexpr int32_t SetExperience = 0x67;            // SET_EXPERIENCE

    // RESPAWN - sent on every dimension change, not just death/respawn
    // (e.g. a portal). Its SpawnInfo payload (dimension id + name, hashed
    // seed, gamemode, previousGamemode, isDebug, isFlat, an optional death
    // GlobalPos, portalCooldown, seaLevel) plus a trailing u8 copyMetadata
    // bitmask - this client only reads the dimension name off the front of
    // it (for the log line) before resetting world state; see its handler.
    constexpr int32_t Respawn = 0x52;                  // RESPAWN

    // Ping: i32 id, answered with PlayC2S::Pong. Anticheats such as Grim use
    // these as transactions to sync world state with the client, so a client
    // that never answers gets its placements and attacks cancelled.
    constexpr int32_t Ping = 0x3D;                     // PING

    // SET_PLAYER_INVENTORY: varint slot in the player Inventory's own
    // numbering (0-8 hotbar, 9-35 main, 36-39 boots..helmet, 40 offhand),
    // then a Slot. How the server changes one slot without a container window
    // (a bucket filling or emptying, a pickup).
    constexpr int32_t SetPlayerInventory = 0x6C;

    // SYNC_ENTITY_POSITION: varint id, then x/y/z and dx/dy/dz (f64), yaw and
    // pitch (f32, degrees), onGround. The server's absolute position for an
    // entity, sent periodically and after big moves.
    constexpr int32_t SyncEntityPosition = 0x23;
    constexpr int32_t Commands = 0x10;                 // COMMANDS
    constexpr int32_t WorldParticles = 0x2f;           // LEVEL_PARTICLES

    // Tab-list (Player Info) packets
    constexpr int32_t PlayerInfoRemove = 0x45;         // PLAYER_INFO_REMOVE
    constexpr int32_t BlockBreakAnimation = 0x05;      // BLOCK_DESTRUCTION: varint entityId, position, i8 stage.
    // string team; i8 mode (0 add, 1 remove, 2 change, 3 join, 4 leave); add/change: name, u8 flags, varint
    // nameTagVisibility, varint collisionRule, varint formatting, prefix, suffix; add/join/leave: string[] members.
    constexpr int32_t UpdateTeams = 0x6D;              // SET_PLAYER_TEAM
    constexpr int32_t PlayerInfoUpdate = 0x46;         // PLAYER_INFO_UPDATE

    // Inventory sync
    constexpr int32_t SetContainerContent = 0x12; // WINDOW_ITEMS
    constexpr int32_t SetContainerSlot = 0x14;    // SET_SLOT
    constexpr int32_t SetHeldItem = 0x69;         // HELD_ITEM_SLOT (clientbound) - server forces the selected hotbar slot.
    constexpr int32_t OpenWindow = 0x3B;           // OPEN_WINDOW
    constexpr int32_t CloseWindow = 0x11;          // CLOSE_WINDOW

    // UPDATE_TIME
    constexpr int32_t UpdateTime = 0x71;
    constexpr int32_t SetTickingState = 0x7f; // f32 tick_rate, bool is_frozen

    // Combat/entity-state packets
    constexpr int32_t SetEntityMotion = 0x65;     // SET_ENTITY_MOTION
    // varint entityId; topBitSetTerminatedArray of (i8 slot, Slot item) -
    // another entity's held items and worn armor (slots 0-7 are
    // EquipmentSlot's ordinals: mainhand, offhand, feet, legs, chest, head,
    // body, saddle).
    constexpr int32_t SetEquipment = 0x66;        // SET_EQUIPMENT
    // varint entityId; u8 action (0 swing main hand, 2 wake up, 3 swing
    // offhand, 4 critical hit, 5 magic critical hit).
    constexpr int32_t Animate = 0x02;             // ANIMATE
    // varint entityId; varint sourceTypeId/causeId/directId; option<vec3f64>
    // sourcePosition. Sent for every entity that takes damage
    constexpr int32_t DamageEvent = 0x19;         // DAMAGE_EVENT
    // varint entityId; f32 yaw
    constexpr int32_t HurtAnimation = 0x2A;       // HURT_ANIMATION
    // i32 entityId (NOT a varint); i8 status - 2 hurt (legacy), 3 death, 29
    // shield block, 30 shield break, 35 totem of undying, ...
    constexpr int32_t EntityEvent = 0x22;         // ENTITY_EVENT
    // varint entityId; entityMetadata (key/type/value entries, 0xFF-terminated).
    constexpr int32_t SetEntityData = 0x63;       // SET_ENTITY_DATA
    // varint entityId; array of (varint attribute, f64 base, modifiers) -
    // only applied for our own entity (see its handler).
    constexpr int32_t UpdateAdvancements = 0x82;  // See AdvancementTracker.
    constexpr int32_t RecipeBookAdd = 0x4A;       // See RecipeUnlocks.
    constexpr int32_t UpdateAttributes = 0x83;    // UPDATE_ATTRIBUTES
    // vec3f64 center; f32 radius; i32 blockCount; option<vec3f64>
    // playerKnockback; ...
    constexpr int32_t Explosion = 0x24;           // EXPLODE

    // packet_set_passengers (0x6b): varint vehicleId; varint-counted array of
    // varint passenger ids. The full rider list
    constexpr int32_t SetPassengers = 0x6B;       // SET_PASSENGERS
    // packet_vehicle_move (0x39): x/y/z (f64), yaw/pitch (f32, degrees). The
    // server snapping the vehicle we steer; no onGround, unlike serverbound.
    constexpr int32_t VehicleMove = 0x39;         // MOVE_VEHICLE
}

} // namespace Volcano

#endif
