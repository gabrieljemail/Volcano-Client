#pragma once
#ifndef VOLCANO_PARTICLE_SYSTEM_H
#define VOLCANO_PARTICLE_SYSTEM_H

#include <cstdint>
#include <mutex>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>
#include <glm/glm.hpp>
#include "../engine/SceneView.hpp"
#include "ParticleSprites.hpp"

namespace Volcano {

struct Application;

// What a Spawn() asks for, the way a Level Particles packet does: `count` particles scattered around `position`.
struct ParticleSpawn {
    int32_t type = -1;              // The protocol's particle type id.
    glm::dvec3 position{0.0};
    glm::vec3 spread{0.0f};         // How far from `position` they appear (a gaussian per axis).
    float speed = 0.0f;             // Scales their starting velocity.
    int32_t count = 1;              // 0 spawns one, moving at spread * speed.
    bool alwaysShow = false;        // Shown even with the particle setting turned down.
    uint32_t color = 0xFFFFFFu;     // RGB, for the types that carry one (dust, effects).
    float alpha = 1.0f;             // entity_effect's ARGB alpha.
    float scale = 1.0f;             // Dust's size.
    float power = 1.0f;             // effect/instant_effect's power, which scales the burst.
    glm::vec3 aux{0.0f};            // Overrides the computed aux when hasAux (internal emitters).
    bool hasAux = false;
    int32_t delayTicks = 0;         // Internal emitters: ticks to wait before spawning.
};

// One particle as ParticlePass draws it. Plain floats, so the layout is exactly this.
struct ParticleInstance {
    float positionSize[4];          // Camera-relative x, y, z, then the edge length in blocks.
    float color[4];
    float uv[4];                    // u0, v0, u1, v1 within the layer.
    float layer;
    float roll;
};

// How one type of particle behaves, ported from vanilla's client particle classes
// (resources/minecraft-code/net/minecraft/client/particle). The enums pick the recipe each
// vanilla class implements; the scalar fields carry its constants.
struct ParticleProfile {
    enum class SpriteChoice : uint8_t { Age, Random, First };
    enum class SizeRoll : uint8_t {
        Standard,       // SingleQuadParticle: 0.1 * (0.5 + 0.5r) * 2
        Portal,         // PortalParticle/FlyTowardsPositionParticle: 0.1 * (0.5 + 0.2r)
        Poof,           // ExplodeParticle: 0.1 * (1 + 6r^2)
        Bubble,         // BubbleParticle: Standard * (0.2 + 0.6r)
        Town,           // SuspendedTownParticle: Standard * (0.5 + 0.6r)
        AuxExplosion,   // HugeExplosionParticle: 2 * (1 - aux * 0.5)
        AuxSweep,       // AttackSweepParticle: 1 - aux * 0.5
    };
    enum class SizeCurve : uint8_t {
        Constant,
        Grow32,         // clamp(ageFrac * 32, 0, 1): most animated types pop in over the first frames.
        FlameShrink,    // 1 - s^2 * 0.5 (FlameParticle)
        PortalInOut,    // PortalParticle: 1 - (1 - s)^2
        ReversePortal,  // ReversePortalParticle: 1 - s / 1.5
    };
    enum class LifeMode : uint8_t {
        Uniform,        // minLife..maxLife inclusive.
        Divide,         // int(lifeNum / (r * lifeDenomA + lifeDenomB)) + lifeAdd, times lifeMul.
        Linear,         // int(r * lifeSpan) + lifeAdd.
    };
    enum class Motion : uint8_t {
        Integrate,      // Velocity + collision, like Particle.tick.
        Static,         // Never moves (huge explosions, sweep attacks).
        PortalPath,     // PortalParticle's parametric path.
        ReversePath,    // ReversePortalParticle's accelerating path.
        FlyPath,        // FlyTowardsPositionParticle's arc toward a point.
    };
    enum class VelocityMode : uint8_t {
        Generic,        // Particle's 7-arg ctor: aux mixed into the noise burst.
        Mixed,          // Particle ctor burst * genericScale, then aux * auxScale.
        Direct,         // aux * auxScale plus noise and a flat y add.
        Spell,          // SpellParticle's sideways burst with the scoping rule.
        WaterDrop,      // WaterDropParticle/SplashParticle's near-vertical fall.
    };
    enum class TintMode : uint8_t {
        Fixed,
        RandomGray,     // grayBase + r * grayRange on every channel.
        Portal,         // br = .4 + .6r -> (.9br, .3br, br)
        Enchant,        // br -> (.9br, .9br, br)
        NoteHue,        // sine palette from the note's pitch (aux.x).
        Crit,           // .6 + .3r gray, decaying per tick (see tintDecay).
        Packet,         // The color the packet carries (entity_effect, effect).
        PacketDust,     // Packet color randomized per DustParticleBase.
        Totem,          // TotemParticle's two green palettes.
        Witch,          // SpellParticle.WitchProvider's purple.
    };
    enum class AlphaMode : uint8_t {
        Opaque,
        Campfire,       // CampfireSmokeParticle: holds alphaStart, fades over the last 60 ticks.
        HalfLife,       // SimpleAnimatedParticle: fades from mid-life on.
        LifetimeRamp,   // Particle.LifetimeAlpha(startAlpha, endAlpha, startFrac, endFrac).
        Constant,       // alphaStart for the whole life (sneeze).
    };

    // Lifetime.
    LifeMode lifeMode = LifeMode::Uniform;
    int minLife = 4, maxLife = 40;
    float lifeNum = 8.0f;
    int lifeAdd = 0;
    float lifeDenomA = 0.8f, lifeDenomB = 0.2f;
    float lifeMul = 1.0f;
    bool lifeMulFromPacket = false; // lifeMul is the packet's scale instead of a constant.
    int lifeSpan = 0;               // Linear: int(r * lifeSpan) + lifeAdd.

    // Size: quadSize is the half edge; the pass draws an edge of quadSize * curve * 2 * spriteScale.
    SizeRoll sizeRoll = SizeRoll::Standard;
    float sizeMul = 1.0f;
    bool sizeMulFromPacket = false; // sizeMul also takes the packet's scale (dust).
    SizeCurve sizeCurve = SizeCurve::Constant;

    // Motion.
    Motion motion = Motion::Integrate;
    VelocityMode velocity = VelocityMode::Generic;
    float genericScale = 1.0f;      // Mixed: scale on the noise burst.
    bool genericUsesAux = true;     // Mixed: aux feeds the burst (false for the *0.1 + aux types).
    float auxScale = 0.0f;          // Mixed/Direct: scale on aux added afterwards.
    float velNoise = 0.0f;          // Direct: uniform +-velNoise per axis.
    float velYAdd = 0.0f;           // Flat addition to y velocity.
    float auxYBias = 0.0f;          // Added to aux.y before auxScale (damage_indicator).
    bool waterSplash = false;       // WaterDrop mode: splash keeps horizontal aux.
    float posYAdd = 0.0f;           // Spawn-time y offset (angry_villager's +0.5).
    bool posJitter = false;         // RisingParticle's +-0.05 spawn offset.
    bool speedUpOnBlock = false;    // speedUpWhenYMotionIsBlocked.
    bool diesOnGround = false;      // Splash/rain's coin-flip removal on landing.
    bool collides = true;           // hasPhysics.
    bool bright = false;            // Fullbright (vanilla's fixed/added emission).
    float gravity = 0.0f;
    float friction = 0.98f;

    // Look.
    SpriteChoice sprite = SpriteChoice::Random;
    TintMode tintMode = TintMode::Fixed;
    glm::vec3 tint{1.0f};
    glm::vec3 tintMul{1.0f};        // Spawn-time multiplier (enchanted_hit).
    glm::vec3 tintDecay{1.0f};      // Per-tick multiplier (crit's brown shift).
    float grayBase = 0.0f, grayRange = 0.0f;
    int fadeColor = -1;             // SimpleAnimatedParticle's fade target (0xRRGGBB), -1 none.

    // Alpha.
    AlphaMode alphaMode = AlphaMode::Opaque;
    float alphaStart = 1.0f;
    float alphaEnd = 1.0f;
    float alphaStartFrac = 0.0f, alphaEndFrac = 1.0f;

    bool powerScalesVelocity = false; // effect/instant_effect's SpellParticleOption power.
};

// The client's particles: spawned by packets and by effects the client makes itself, moved 20 times a second, and
// handed to ParticlePass as instances to draw. Spawn() may be called from any thread; everything else is the
// render thread's.
class ParticleSystem {
public:
    static constexpr size_t MAX_PARTICLES = 16384;

    // Loads the sprites and the type names. Returns false if there are no textures, and then nothing spawns.
    bool Init();

    int32_t TypeId(const std::string& name) const;
    const std::string& TypeName(int32_t id) const;

    // Queued until the next Update().
    void Spawn(const ParticleSpawn& request);

    // Takes the queued spawns and runs the ticks that `deltaSeconds` adds up to.
    void Update(Application* state, float deltaSeconds);

    // Fills `out` with what to draw, positioned relative to the scene's camera and faded into its fog. Returns how many.
    size_t BuildInstances(const Engine::SceneView& scene, ParticleInstance* out, size_t capacity) const;

    const ParticleSprites& Sprites() const { return sprites; }
    size_t Count() const { return particles.size(); }

private:
    struct Type {
        std::string name;
        ParticleProfile profile;
        std::vector<ParticleSprite> spriteList;
    };

    struct Particle {
        int32_t type = 0;
        glm::dvec3 position{0.0};
        glm::dvec3 previous{0.0};
        glm::dvec3 pathStart{0.0};   // Path motions: where the parametric path began.
        glm::dvec3 pathDir{0.0};     // Path motions: the aux velocity it travels along.
        glm::vec3 velocity{0.0f};
        glm::vec3 tint{1.0f};
        int age = 0;
        int lifetime = 20;
        float quadSize = 0.15f;      // Half the edge before the age curve and sprite resolution.
        float auxX = 0.0f;           // The packet's x aux (note pitch, etc.).
        float packetAlpha = 1.0f;    // entity_effect's alpha; multiplies the alpha mode's result.
        uint32_t spriteIndex = 0;    // For types that pick one sprite and keep it.
        float skyLight = 1.0f;       // 0 to 1, as of the last tick.
        float blockLight = 0.0f;
        bool onGround = false;
    };

    struct Delayed {
        ParticleSpawn request;
        float keep = 1.0f;
        int32_t ticksLeft = 0;
    };

    static constexpr float TICK_SECONDS = 0.05f;

    void Emit(const ParticleSpawn& request, float keep);
    void SpawnOne(const ParticleSpawn& request, const glm::dvec3& at, const glm::vec3& aux);
    int RollLifetime(const ParticleProfile& profile, float packetScale);
    float RollQuadSize(const ParticleProfile& profile, float auxX, float packetScale);
    glm::vec3 RollTint(const ParticleProfile& profile, const ParticleSpawn& request, float auxX);
    glm::vec3 SpawnVelocity(const ParticleProfile& profile, const glm::vec3& aux);
    void Tick(Application* state);
    float Random() { return unit(rng); }
    float RandomSigned() { return unit(rng) * 2.0f - 1.0f; }

    ParticleSprites sprites;
    std::vector<Type> types;
    std::unordered_map<std::string, int32_t> typeIds;
    std::vector<Particle> particles;
    std::vector<Delayed> delayed;

    std::mutex pendingMutex;        // Guards pending: spawns come from the network thread.
    std::vector<ParticleSpawn> pending;

    float accumulator = 0.0f;
    float partialTick = 0.0f;
    std::mt19937 rng{ std::random_device{}() };
    std::uniform_real_distribution<float> unit{ 0.0f, 1.0f };
    std::normal_distribution<float> gaussian{ 0.0f, 1.0f };
};

} // namespace Volcano

#endif
