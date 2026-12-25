#include "ParticleSystem.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <variant>
#include <nlohmann/json.hpp>
#include "../../Config.hpp"
#include "../../ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif
#include "../../Logger.hpp"
#include "../terrain/models/World.hpp"

namespace Volcano {

namespace {

constexpr const char* PARTICLES_JSON = "resources/minecraft-data/data/pc/26.1/particles.json";
constexpr float GRAVITY_PER_TICK = 0.04f;   // What a gravity of 1 pulls by, in blocks per tick squared.
constexpr size_t MAX_QUEUED = 4096;
constexpr int32_t MAX_PER_REQUEST = 512;
constexpr int MAX_EMITTER_TICKS = 8;

using P = ParticleProfile;
using Sprite = P::SpriteChoice;
using Roll = P::SizeRoll;
using Curve = P::SizeCurve;
using Life = P::LifeMode;
using Motion = P::Motion;
using Vel = P::VelocityMode;
using Tint = P::TintMode;
using Alpha = P::AlphaMode;

// The vanilla Particle ctor's noisy burst: aux mixed with +-0.4 noise, normalized to a random speed, slight lift.
glm::vec3 GenericBurst(const glm::vec3& aux, std::mt19937& rng, std::uniform_real_distribution<float>& unit)
{
    glm::vec3 v = aux + glm::vec3(unit(rng) * 2.0f - 1.0f, unit(rng) * 2.0f - 1.0f, unit(rng) * 2.0f - 1.0f) * 0.4f;
    float speed = (unit(rng) + unit(rng) + 1.0f) * 0.15f;
    v = v / std::max(glm::length(v), 1e-5f) * speed * 0.4f;
    v.y += 0.1f;
    return v;
}

// How each type behaves, ported from vanilla's client particle classes. Anything not here is a plain drifting sprite.
P ProfileFor(const std::string& name)
{
    // RisingParticle subclasses (flame, soul, sculk_soul): noisy burst * 0.01 + aux, +-0.05 spawn offset.
    auto rising = [](float sizeMul) {
        P p;
        p.lifeMode = Life::Divide; p.lifeNum = 8.0f; p.lifeAdd = 4;
        p.sizeMul = sizeMul;
        p.velocity = Vel::Mixed; p.genericScale = 0.01f; p.auxScale = 1.0f; p.genericUsesAux = true;
        p.posJitter = true;
        p.friction = 0.96f;
        p.collides = false;
        p.sprite = Sprite::Age;
        return p;
    };
    // BaseAshSmokeParticle subclasses (smoke, large_smoke, white_smoke): burst(0) * 0.1 + aux.
    auto ashSmoke = [](float sizeMul, float lifeMul, Tint tintMode, glm::vec3 tint) {
        P p;
        p.lifeMode = Life::Divide; p.lifeNum = 8.0f; p.lifeMul = lifeMul;
        p.sizeMul = sizeMul; p.sizeCurve = Curve::Grow32;
        p.velocity = Vel::Mixed; p.genericScale = 0.1f; p.auxScale = 1.0f; p.genericUsesAux = false;
        p.speedUpOnBlock = true;
        p.gravity = -0.1f; p.friction = 0.96f;
        p.sprite = Sprite::Age;
        p.tintMode = tintMode; p.tint = tint;
        return p;
    };
    // CritParticle and its providers: burst(0) * 0.1 + aux * 0.4, brown shift per tick.
    auto crit = [] {
        P p;
        p.lifeMode = Life::Divide; p.lifeNum = 6.0f; p.lifeDenomB = 0.6f;
        p.sizeMul = 0.75f; p.sizeCurve = Curve::Grow32;
        p.velocity = Vel::Mixed; p.genericScale = 0.1f; p.auxScale = 0.4f; p.genericUsesAux = false;
        p.gravity = 0.5f; p.friction = 0.7f;
        p.sprite = Sprite::Random;
        p.tintMode = Tint::Crit; p.tintDecay = { 1.0f, 0.96f, 0.9f };
        p.collides = false;
        return p;
    };

    if (name == "flame" || name == "soul_fire_flame" || name == "copper_fire_flame")
    {
        P p = rising(1.0f);
        p.sizeCurve = Curve::FlameShrink;
        p.sprite = Sprite::Random; // FlameParticle.Provider picks one sprite.
        p.bright = true;
        return p;
    }
    if (name == "small_flame")
    {
        P p = rising(0.5f); // SmallFlameProvider scales by 0.5.
        p.sizeCurve = Curve::FlameShrink;
        p.sprite = Sprite::Random;
        p.bright = true;
        return p;
    }
    if (name == "soul" || name == "sculk_soul")
    {
        P p = rising(1.5f); // EmissiveRisingParticle scales by 1.5.
        p.bright = name == "sculk_soul"; // isGlowing only for the sculk variant.
        return p;
    }
    if (name == "smoke") return ashSmoke(0.75f, 1.0f, Tint::RandomGray, {});
    if (name == "large_smoke")
    {
        P p = ashSmoke(0.75f * 2.5f, 2.5f, Tint::RandomGray, {});
        return p;
    }
    if (name == "white_smoke")
    {
        P p = ashSmoke(0.75f, 1.0f, Tint::Fixed, { 0.7294118f, 0.69411767f, 0.7607843f });
        return p;
    }
    if (name == "campfire_cosy_smoke" || name == "campfire_signal_smoke")
    {
        bool signal = name == "campfire_signal_smoke";
        P p;
        p.lifeMode = Life::Linear; p.lifeSpan = 50; p.lifeAdd = signal ? 280 : 80;
        p.sizeMul = 3.0f; // scale(3.0)
        p.velocity = Vel::Direct; p.auxScale = 1.0f; p.velNoise = 0.001f;
        p.friction = 1.0f; // Its tick never applies friction.
        p.sprite = Sprite::Random;
        p.alphaMode = Alpha::Campfire; p.alphaStart = signal ? 0.95f : 0.9f;
        return p;
    }
    if (name == "poof")
    {
        // ExplodeParticle.
        P p;
        p.lifeMode = Life::Divide; p.lifeNum = 16.0f; p.lifeAdd = 2;
        p.sizeRoll = Roll::Poof;
        p.velocity = Vel::Direct; p.auxScale = 1.0f; p.velNoise = 0.05f;
        p.gravity = -0.1f; p.friction = 0.9f;
        p.sprite = Sprite::Age;
        p.tintMode = Tint::RandomGray; p.grayBase = 0.7f; p.grayRange = 0.3f;
        return p;
    }
    if (name == "cloud" || name == "sneeze")
    {
        // PlayerCloudParticle (+SneezeProvider).
        P p;
        p.lifeMode = Life::Divide; p.lifeNum = 8.0f; p.lifeDenomB = 0.3f; p.lifeMul = 2.5f;
        p.sizeMul = 1.875f; p.sizeCurve = Curve::Grow32;
        p.velocity = Vel::Mixed; p.genericScale = 0.1f; p.auxScale = 1.0f; p.genericUsesAux = false;
        p.friction = 0.96f; p.collides = false;
        p.sprite = Sprite::Age;
        p.tintMode = Tint::RandomGray; p.grayBase = 1.0f; p.grayRange = -0.3f;
        if (name == "sneeze")
        {
            p.tintMode = Tint::Fixed; p.tint = { 0.22f, 1.0f, 0.53f };
            p.alphaMode = Alpha::Constant; p.alphaStart = 0.4f;
        }
        return p;
    }
    if (name == "crit") return crit();
    if (name == "enchanted_hit")
    {
        // CritParticle.MagicProvider.
        P p = crit();
        p.tintMul = { 0.3f, 0.8f, 1.0f };
        return p;
    }
    if (name == "damage_indicator")
    {
        // CritParticle.DamageIndicatorProvider: lifetime forced to 20, y aux bumped by 1.
        P p = crit();
        p.lifeMode = Life::Uniform; p.minLife = p.maxLife = 20;
        p.auxYBias = 1.0f;
        return p;
    }
    if (name == "heart" || name == "angry_villager")
    {
        // HeartParticle (+AngryVillagerProvider's +0.5 y spawn offset).
        P p;
        p.lifeMode = Life::Uniform; p.minLife = p.maxLife = 16;
        p.sizeMul = 1.5f; p.sizeCurve = Curve::Grow32;
        p.velocity = Vel::Mixed; p.genericScale = 0.01f; p.genericUsesAux = false; p.velYAdd = 0.1f;
        p.friction = 0.86f; p.speedUpOnBlock = true;
        p.sprite = Sprite::Random;
        p.collides = false;
        if (name == "angry_villager") p.posYAdd = 0.5f;
        return p;
    }
    if (name == "happy_villager" || name == "composter" || name == "mycelium" || name == "egg_crack")
    {
        // SuspendedTownParticle and its providers.
        P p;
        p.lifeMode = Life::Divide; p.lifeNum = 20.0f;
        p.sizeRoll = Roll::Town;
        p.velocity = Vel::Mixed; p.genericScale = 0.02f; p.genericUsesAux = true;
        p.friction = 0.99f; p.collides = false;
        p.sprite = Sprite::Random;
        p.tintMode = Tint::RandomGray; p.grayBase = 0.2f; p.grayRange = 0.1f;
        if (name == "happy_villager" || name == "composter" || name == "egg_crack")
        {
            p.tintMode = Tint::Fixed; // Providers set pure white.
            if (name == "composter") { p.lifeMode = Life::Linear; p.lifeSpan = 5; p.lifeAdd = 3; }
        }
        return p;
    }
    if (name == "note")
    {
        P p;
        p.lifeMode = Life::Uniform; p.minLife = p.maxLife = 6;
        p.sizeMul = 1.5f; p.sizeCurve = Curve::Grow32;
        p.velocity = Vel::Mixed; p.genericScale = 0.01f; p.genericUsesAux = false; p.velYAdd = 0.2f;
        p.friction = 0.66f; p.speedUpOnBlock = true;
        p.sprite = Sprite::Random;
        p.tintMode = Tint::NoteHue;
        return p;
    }
    if (name == "portal" || name == "reverse_portal")
    {
        bool reverse = name == "reverse_portal";
        P p;
        p.motion = reverse ? Motion::ReversePath : Motion::PortalPath;
        p.lifeMode = Life::Linear; p.lifeSpan = reverse ? 2 : 10; p.lifeAdd = reverse ? 60 : 40;
        p.sizeRoll = Roll::Portal; p.sizeMul = reverse ? 1.5f : 1.0f;
        p.sizeCurve = reverse ? Curve::ReversePortal : Curve::PortalInOut;
        p.velocity = Vel::Direct; p.auxScale = 1.0f; // The aux is the path's direction.
        p.friction = 1.0f; p.collides = false;
        p.sprite = Sprite::Random;
        p.tintMode = Tint::Portal;
        p.bright = true; // addSmoothBlockEmission ramps it up over life.
        return p;
    }
    if (name == "bubble")
    {
        P p;
        p.lifeMode = Life::Divide; p.lifeNum = 8.0f;
        p.sizeRoll = Roll::Bubble;
        p.velocity = Vel::Direct; p.auxScale = 0.2f; p.velNoise = 0.02f;
        p.gravity = -0.05f; // Its tick adds +0.002 to yd.
        p.friction = 0.85f;
        p.sprite = Sprite::Random;
        return p;
    }
    if (name == "splash" || name == "rain")
    {
        // WaterDropParticle / SplashParticle.
        P p;
        p.lifeMode = Life::Divide; p.lifeNum = 8.0f;
        p.velocity = Vel::WaterDrop; p.waterSplash = name == "splash";
        p.gravity = name == "splash" ? 0.04f : 0.06f;
        p.friction = 0.98f;
        p.sprite = Sprite::Random;
        p.diesOnGround = true;
        return p;
    }
    if (name == "end_rod")
    {
        // EndRodParticle (SimpleAnimatedParticle, fadeColor 15916745).
        P p;
        p.lifeMode = Life::Linear; p.lifeSpan = 12; p.lifeAdd = 60;
        p.sizeMul = 0.75f;
        p.velocity = Vel::Direct; p.auxScale = 1.0f;
        p.gravity = 0.0125f; p.friction = 0.91f; p.collides = false;
        p.sprite = Sprite::Age;
        p.alphaMode = Alpha::HalfLife;
        p.fadeColor = 15916745;
        p.bright = true;
        return p;
    }
    if (name == "dust")
    {
        // DustParticleBase + DustParticle.
        P p;
        p.lifeMode = Life::Divide; p.lifeNum = 8.0f; p.lifeMulFromPacket = true;
        p.sizeMul = 0.75f; p.sizeMulFromPacket = true; p.sizeCurve = Curve::Grow32;
        p.velocity = Vel::Mixed; p.genericScale = 0.1f; p.genericUsesAux = true;
        p.speedUpOnBlock = true;
        p.friction = 0.96f; p.collides = false;
        p.sprite = Sprite::Age;
        p.tintMode = Tint::PacketDust;
        return p;
    }
    if (name == "entity_effect" || name == "effect" || name == "instant_effect"
        || name == "ambient_entity_effect" || name == "infested" || name == "raid_omen" || name == "trial_omen"
        || name == "witch")
    {
        // SpellParticle and its providers.
        P p;
        p.lifeMode = Life::Divide; p.lifeNum = 8.0f;
        p.sizeMul = 0.75f;
        p.velocity = Vel::Spell;
        p.gravity = -0.1f; p.friction = 0.96f; p.speedUpOnBlock = true; p.collides = false;
        p.sprite = Sprite::Age;
        p.tintMode = name == "witch" ? Tint::Witch : Tint::Packet;
        if (name == "infested" || name == "raid_omen" || name == "trial_omen") p.tintMode = Tint::Fixed;
        p.powerScalesVelocity = name == "effect" || name == "instant_effect";
        return p;
    }
    if (name == "totem_of_undying")
    {
        // TotemParticle (SimpleAnimatedParticle, no fade color).
        P p;
        p.lifeMode = Life::Linear; p.lifeSpan = 12; p.lifeAdd = 60;
        p.sizeMul = 0.75f;
        p.velocity = Vel::Direct; p.auxScale = 1.0f;
        p.gravity = 1.25f; p.friction = 0.6f;
        p.sprite = Sprite::Age;
        p.tintMode = Tint::Totem;
        p.alphaMode = Alpha::HalfLife;
        p.bright = true;
        return p;
    }
    if (name == "explosion")
    {
        // HugeExplosionParticle: quadSize from the aux size, static billboard.
        P p;
        p.motion = Motion::Static;
        p.lifeMode = Life::Linear; p.lifeSpan = 4; p.lifeAdd = 6;
        p.sizeRoll = Roll::AuxExplosion;
        p.velocity = Vel::Direct; // aux feeds the size, not the motion.
        p.friction = 1.0f; p.collides = false;
        p.sprite = Sprite::Age;
        p.tintMode = Tint::RandomGray; p.grayBase = 0.4f; p.grayRange = 0.6f;
        p.bright = true;
        return p;
    }
    if (name == "sweep_attack")
    {
        // AttackSweepParticle: quadSize from the aux size, static billboard.
        P p;
        p.motion = Motion::Static;
        p.lifeMode = Life::Uniform; p.minLife = p.maxLife = 4;
        p.sizeRoll = Roll::AuxSweep;
        p.velocity = Vel::Direct;
        p.friction = 1.0f; p.collides = false;
        p.sprite = Sprite::Age;
        p.tintMode = Tint::RandomGray; p.grayBase = 0.4f; p.grayRange = 0.6f;
        p.bright = true;
        return p;
    }
    if (name == "enchant" || name == "nautilus" || name == "vault_connection")
    {
        // FlyTowardsPositionParticle (+VaultConnectionProvider's scale and alpha ramp).
        P p;
        p.motion = Motion::FlyPath;
        p.lifeMode = Life::Linear; p.lifeSpan = 10; p.lifeAdd = 30;
        p.sizeRoll = Roll::Portal;
        p.velocity = Vel::Direct; p.auxScale = 1.0f;
        p.friction = 1.0f; p.collides = false;
        p.sprite = Sprite::Random;
        p.tintMode = Tint::Enchant;
        if (name == "vault_connection")
        {
            p.sizeMul = 1.5f;
            p.alphaMode = Alpha::LifetimeRamp;
            p.alphaStart = 0.0f; p.alphaEnd = 0.6f;
            p.alphaStartFrac = 0.25f; p.alphaEndFrac = 1.0f;
            p.bright = true; // isGlowing
        }
        return p;
    }
    // Vanilla's base Particle: life 4/(r*0.9+0.1), the standard noisy burst, a random sprite.
    P fallback;
    fallback.lifeMode = Life::Divide; fallback.lifeNum = 4.0f;
    fallback.lifeDenomA = 0.9f; fallback.lifeDenomB = 0.1f;
    return fallback;
}

} // namespace

bool ParticleSystem::Init()
{
    bool loaded = sprites.Load();

    std::ifstream file(PARTICLES_JSON);
    nlohmann::json list = nlohmann::json::parse(file, nullptr, false);
    if (!list.is_array())
    {
        Log::Error(std::string("Particles: couldn't read ") + PARTICLES_JSON);
        return false;
    }
    for (const nlohmann::json& entry : list)
    {
        if (!entry.is_object() || !entry.contains("id") || !entry.contains("name")) continue;
        int32_t id = entry["id"].get<int32_t>();
        if (id < 0 || id > 4096) continue;
        if (static_cast<size_t>(id) >= types.size()) types.resize(static_cast<size_t>(id) + 1);

        Type& type = types[static_cast<size_t>(id)];
        type.name = entry["name"].get<std::string>();
        type.profile = ProfileFor(type.name);
        type.spriteList = sprites.Of(type.name);
        typeIds[type.name] = id;
    }
    return loaded && !types.empty();
}

int32_t ParticleSystem::TypeId(const std::string& name) const
{
    auto found = typeIds.find(name);
    return found != typeIds.end() ? found->second : -1;
}

const std::string& ParticleSystem::TypeName(int32_t id) const
{
    static const std::string none;
    return id >= 0 && static_cast<size_t>(id) < types.size() ? types[static_cast<size_t>(id)].name : none;
}

void ParticleSystem::Spawn(const ParticleSpawn& request)
{
    std::lock_guard<std::mutex> lock(pendingMutex);
    if (pending.size() < MAX_QUEUED) pending.push_back(request);
}

void ParticleSystem::Update(Application* state, float deltaSeconds)
{
    // The particle setting: All, Decreased or Minimal keeps this share of what is asked for.
    float keep = 1.0f;
    if (state != nullptr && state->config != nullptr)
    {
        uint32_t level = std::get<uint32_t>(state->config->Get("Graphics.Particles", uint32_t{0}));
        keep = level == 0 ? 1.0f : level == 1 ? 0.33f : 0.1f;
    }

    std::vector<ParticleSpawn> requests;
    {
        std::lock_guard<std::mutex> lock(pendingMutex);
        requests.swap(pending);
    }
    for (const ParticleSpawn& request : requests) Emit(request, keep);

    // A stall doesn't make it catch up all at once.
    accumulator = std::min(accumulator + deltaSeconds, 0.25f);
    while (accumulator >= TICK_SECONDS)
    {
        Tick(state);
        accumulator -= TICK_SECONDS;
    }
    partialTick = accumulator / TICK_SECONDS;
}

// The same spread as vanilla's Level Particles handler: with a count of 0 one particle sits at the position and
// moves at spread * speed, otherwise each of them lands a gaussian away and moves a gaussian times the speed.
void ParticleSystem::Emit(const ParticleSpawn& request, float keep)
{
    if (request.type < 0 || static_cast<size_t>(request.type) >= types.size()) return;
    const Type& type = types[static_cast<size_t>(request.type)];

    if (request.delayTicks > 0)
    {
        if (delayed.size() < MAX_QUEUED) delayed.push_back({ request, keep, request.delayTicks });
        return;
    }

    if (type.name == "explosion_emitter")
    {
        // HugeExplosionSeedParticle: for 8 ticks, 6 explosions at +-4 around it, the aux size ramping 0 -> ~0.9.
        for (int t = 0; t < MAX_EMITTER_TICKS; t++)
        {
            for (int i = 0; i < 6; i++)
            {
                ParticleSpawn child = request;
                child.type = TypeId("explosion");
                child.count = 0;
                child.hasAux = true;
                child.aux = glm::vec3(static_cast<float>(t) / MAX_EMITTER_TICKS, 0.0f, 0.0f);
                child.delayTicks = t;
                child.position += glm::dvec3((Random() - Random()) * 4.0, (Random() - Random()) * 4.0,
                    (Random() - Random()) * 4.0);
                Emit(child, 1.0f);
            }
        }
        return;
    }
    if (type.spriteList.empty()) return;

    auto kept = [&] { return request.alwaysShow || Random() <= keep; };
    if (request.count == 0)
    {
        if (kept())
        {
            glm::vec3 aux = request.hasAux ? request.aux : request.spread * request.speed;
            SpawnOne(request, request.position, aux);
        }
        return;
    }

    int32_t count = std::min(request.count, MAX_PER_REQUEST);
    if (type.name == "heart") count = (count + 2) / 3; // Servers send a lot of them; a third reads the same.
    for (int32_t i = 0; i < count; i++)
    {
        if (!kept()) continue;
        glm::dvec3 offset(gaussian(rng) * request.spread.x, gaussian(rng) * request.spread.y, gaussian(rng) * request.spread.z);
        glm::vec3 aux = request.hasAux ? request.aux
            : glm::vec3(gaussian(rng) * request.speed, gaussian(rng) * request.speed, gaussian(rng) * request.speed);
        SpawnOne(request, request.position + offset, aux);
    }
}

void ParticleSystem::SpawnOne(const ParticleSpawn& request, const glm::dvec3& at, const glm::vec3& aux)
{
    if (particles.size() >= MAX_PARTICLES) return;
    const Type& type = types[static_cast<size_t>(request.type)];
    const ParticleProfile& profile = type.profile;

    Particle particle;
    particle.type = request.type;
    glm::dvec3 base = at + glm::dvec3(0.0, profile.posYAdd, 0.0);
    particle.pathStart = particle.position = particle.previous = base;
    particle.pathDir = aux;
    particle.auxX = aux.x;
    particle.packetAlpha = request.alpha;
    if (profile.posJitter)
    {
        particle.position += glm::dvec3(RandomSigned() * 0.05, RandomSigned() * 0.05, RandomSigned() * 0.05);
        particle.pathStart = particle.position;
        particle.previous = particle.position;
    }

    particle.lifetime = std::max(1, RollLifetime(profile, request.scale));
    particle.quadSize = RollQuadSize(profile, aux.x, request.scale);
    particle.tint = RollTint(profile, request, aux.x);
    particle.velocity = SpawnVelocity(profile, aux);
    if (profile.powerScalesVelocity)
    {
        // SpellParticleOption's setPower.
        particle.velocity.x *= request.power;
        particle.velocity.y = (particle.velocity.y - 0.1f) * request.power + 0.1f;
        particle.velocity.z *= request.power;
    }
    if (profile.sprite == Sprite::Random)
    {
        particle.spriteIndex = static_cast<uint32_t>(Random() * static_cast<float>(type.spriteList.size()))
            % static_cast<uint32_t>(type.spriteList.size());
    }
    particles.push_back(particle);
}

int ParticleSystem::RollLifetime(const ParticleProfile& profile, float packetScale)
{
    switch (profile.lifeMode)
    {
    case P::LifeMode::Uniform:
        return profile.minLife + static_cast<int>(Random() * static_cast<float>(profile.maxLife - profile.minLife + 1));
    case P::LifeMode::Linear:
        return static_cast<int>(Random() * static_cast<float>(profile.lifeSpan)) + profile.lifeAdd;
    case P::LifeMode::Divide:
    {
        float v = profile.lifeNum / (Random() * profile.lifeDenomA + profile.lifeDenomB);
        int life;
        if (profile.lifeMulFromPacket)
            life = std::max(static_cast<int>(static_cast<int>(v) * packetScale), 1);
        else
            life = static_cast<int>(v * profile.lifeMul);
        return std::max(life, 1) + profile.lifeAdd;
    }
    }
    return profile.minLife;
}

float ParticleSystem::RollQuadSize(const ParticleProfile& profile, float auxX, float packetScale)
{
    float base;
    switch (profile.sizeRoll)
    {
    case P::SizeRoll::Standard: base = 0.1f * (Random() + 1.0f); break;                    // 0.1*(0.5+0.5r)*2
    case P::SizeRoll::Portal: base = 0.1f * (Random() * 0.2f + 0.5f); break;
    case P::SizeRoll::Poof: base = 0.1f * (Random() * Random() * 6.0f + 1.0f); break;
    case P::SizeRoll::Bubble: base = 0.1f * (Random() + 1.0f) * (Random() * 0.6f + 0.2f); break;
    case P::SizeRoll::Town: base = 0.1f * (Random() + 1.0f) * (Random() * 0.6f + 0.5f); break;
    case P::SizeRoll::AuxExplosion: base = 2.0f * (1.0f - auxX * 0.5f); break;
    case P::SizeRoll::AuxSweep: base = 1.0f - auxX * 0.5f; break;
    default: base = 0.1f * (Random() + 1.0f); break;
    }
    return base * profile.sizeMul * (profile.sizeMulFromPacket ? packetScale : 1.0f);
}

glm::vec3 ParticleSystem::RollTint(const ParticleProfile& profile, const ParticleSpawn& request, float auxX)
{
    glm::vec3 tint = profile.tint * profile.tintMul;
    switch (profile.tintMode)
    {
    case P::TintMode::RandomGray:
        tint = glm::vec3(profile.grayBase + Random() * profile.grayRange);
        break;
    case P::TintMode::Portal:
    case P::TintMode::Enchant:
    {
        float br = Random() * 0.6f + 0.4f;
        tint = profile.tintMode == P::TintMode::Portal
            ? glm::vec3(br * 0.9f, br * 0.3f, br)
            : glm::vec3(br * 0.9f, br * 0.9f, br);
        break;
    }
    case P::TintMode::NoteHue:
    {
        // NoteParticle: the note's pitch (aux.x, 0..1) picks a hue.
        float c = auxX;
        auto channel = [&](float offset) {
            return std::max(0.0f, std::sin((c + offset) * 6.283185307179586f) * 0.65f + 0.35f);
        };
        tint = glm::vec3(channel(0.0f), channel(0.33333334f), channel(0.6666667f));
        break;
    }
    case P::TintMode::Crit:
        tint = glm::vec3(Random() * 0.3f + 0.6f) * profile.tintMul;
        break;
    case P::TintMode::Packet:
        // RGB for effect/instant_effect; entity_effect's ARGB reads the same way for RGB.
        tint = glm::vec3(static_cast<float>((request.color >> 16) & 0xFF),
            static_cast<float>((request.color >> 8) & 0xFF), static_cast<float>(request.color & 0xFF)) / 255.0f;
        break;
    case P::TintMode::PacketDust:
    {
        float baseFactor = Random() * 0.4f + 0.6f;
        auto channel = [&](uint32_t shift) {
            float c = static_cast<float>((request.color >> shift) & 0xFF) / 255.0f;
            return (Random() * 0.2f + 0.8f) * c * baseFactor;
        };
        tint = glm::vec3(channel(16), channel(8), channel(0));
        break;
    }
    case P::TintMode::Totem:
    {
        if (Random() < 0.25f)
            tint = glm::vec3(0.6f + Random() * 0.2f, 0.6f + Random() * 0.3f, Random() * 0.2f);
        else
            tint = glm::vec3(0.1f + Random() * 0.2f, 0.4f + Random() * 0.3f, Random() * 0.2f);
        break;
    }
    case P::TintMode::Witch:
    {
        float br = Random() * 0.5f + 0.35f;
        tint = glm::vec3(br, 0.0f, br);
        break;
    }
    default:
        break;
    }
    return tint;
}

glm::vec3 ParticleSystem::SpawnVelocity(const ParticleProfile& profile, const glm::vec3& aux)
{
    switch (profile.velocity)
    {
    case P::VelocityMode::Generic:
        return GenericBurst(aux, rng, unit);
    case P::VelocityMode::Mixed:
    {
        glm::vec3 burst = GenericBurst(profile.genericUsesAux ? aux : glm::vec3(0.0f), rng, unit);
        glm::vec3 effective = aux;
        effective.y += profile.auxYBias;
        glm::vec3 v = burst * profile.genericScale + effective * profile.auxScale;
        v.y += profile.velYAdd;
        if (profile.velNoise > 0.0f)
            v += glm::vec3(RandomSigned() * profile.velNoise, RandomSigned() * profile.velNoise,
                RandomSigned() * profile.velNoise);
        return v;
    }
    case P::VelocityMode::Direct:
    {
        glm::vec3 effective = aux;
        effective.y += profile.auxYBias;
        glm::vec3 v = effective * profile.auxScale;
        v.y += profile.velYAdd;
        if (profile.velNoise > 0.0f)
            v += glm::vec3(RandomSigned() * profile.velNoise, RandomSigned() * profile.velNoise,
                RandomSigned() * profile.velNoise);
        return v;
    }
    case P::VelocityMode::Spell:
    {
        // SpellParticle: the burst is aimed sideways, then yd shrinks and head-on bursts die down.
        glm::vec3 sideways(Random() - 0.5f, aux.y, Random() - 0.5f);
        glm::vec3 v = GenericBurst(sideways, rng, unit);
        v.y *= 0.2f;
        if (aux.x == 0.0f && aux.z == 0.0f)
        {
            v.x *= 0.1f;
            v.z *= 0.1f;
        }
        return v;
    }
    case P::VelocityMode::WaterDrop:
        if (profile.waterSplash && aux.y == 0.0f && (aux.x != 0.0f || aux.z != 0.0f))
            return glm::vec3(aux.x, 0.1f, aux.z);
        return glm::vec3(0.0f, Random() * 0.2f + 0.1f, 0.0f);
    }
    return glm::vec3(0.0f);
}

void ParticleSystem::Tick(Application* state)
{
    const World* world = state != nullptr ? state->world : nullptr;

    for (size_t i = 0; i < delayed.size();)
    {
        Delayed& d = delayed[i];
        if (--d.ticksLeft <= 0)
        {
            ParticleSpawn request = d.request;
            request.delayTicks = 0;
            Emit(request, d.keep);
            d = delayed.back();
            delayed.pop_back();
        }
        else i++;
    }

    for (size_t i = 0; i < particles.size();)
    {
        Particle& particle = particles[i];
        const ParticleProfile& profile = types[static_cast<size_t>(particle.type)].profile;

        particle.previous = particle.position;
        if (particle.age++ >= particle.lifetime)
        {
            particle = particles.back();
            particles.pop_back();
            continue;
        }

        // The color recipes that shift per tick: crit's brown drift and the animated fade color.
        particle.tint *= profile.tintDecay;
        if (profile.fadeColor >= 0 && particle.age > particle.lifetime / 2)
        {
            glm::vec3 target(static_cast<float>((profile.fadeColor >> 16) & 0xFF) / 255.0f,
                static_cast<float>((profile.fadeColor >> 8) & 0xFF) / 255.0f,
                static_cast<float>(profile.fadeColor & 0xFF) / 255.0f);
            particle.tint += (target - particle.tint) * 0.2f;
        }

        switch (profile.motion)
        {
        case P::Motion::Static:
            break;
        case P::Motion::PortalPath:
        {
            float t = static_cast<float>(particle.age) / particle.lifetime;
            float a = t;
            t = -t + t * t * 2.0f;
            t = 1.0f - t;
            particle.position.x = particle.pathStart.x + particle.pathDir.x * t;
            particle.position.y = particle.pathStart.y + particle.pathDir.y * t + (1.0f - a);
            particle.position.z = particle.pathStart.z + particle.pathDir.z * t;
            break;
        }
        case P::Motion::ReversePath:
        {
            float t = static_cast<float>(particle.age) / particle.lifetime;
            particle.position += particle.pathDir * static_cast<double>(t);
            break;
        }
        case P::Motion::FlyPath:
        {
            float t = 1.0f - static_cast<float>(particle.age) / particle.lifetime;
            float pp = t * t;
            pp *= pp;
            particle.position.x = particle.pathStart.x + particle.pathDir.x * t;
            particle.position.y = particle.pathStart.y + particle.pathDir.y * t - pp * 1.2;
            particle.position.z = particle.pathStart.z + particle.pathDir.z * t;
            break;
        }
        case P::Motion::Integrate:
        {
            particle.velocity.y -= GRAVITY_PER_TICK * profile.gravity;

            // One axis at a time, so a particle slides along a wall and lands on the floor.
            particle.onGround = false;
            if (!profile.collides || world == nullptr)
            {
                particle.position += glm::dvec3(particle.velocity);
            }
            else
            {
                auto solid = [&](const glm::dvec3& at)
                {
                    return world->GetBlock(static_cast<int>(std::floor(at.x)), static_cast<int>(std::floor(at.y)),
                        static_cast<int>(std::floor(at.z))).hasCollision();
                };
                glm::dvec3 next = particle.position + glm::dvec3(particle.velocity.x, 0.0, 0.0);
                if (solid(next)) particle.velocity.x = 0.0f; else particle.position.x = next.x;
                next = particle.position + glm::dvec3(0.0, particle.velocity.y, 0.0);
                if (solid(next))
                {
                    if (particle.velocity.y < 0.0f) particle.onGround = true;
                    particle.velocity.y = 0.0f;
                }
                else
                {
                    particle.position.y = next.y;
                }
                next = particle.position + glm::dvec3(0.0, 0.0, particle.velocity.z);
                if (solid(next)) particle.velocity.z = 0.0f; else particle.position.z = next.z;
            }

            if (profile.speedUpOnBlock && particle.position.y == particle.previous.y)
            {
                particle.velocity.x *= 1.1f;
                particle.velocity.z *= 1.1f;
            }
            if (profile.diesOnGround && particle.onGround && Random() < 0.5f)
            {
                particle = particles.back();
                particles.pop_back();
                continue;
            }

            particle.velocity *= profile.friction;
            if (particle.onGround)
            {
                particle.velocity.x *= 0.7f;
                particle.velocity.z *= 0.7f;
            }
            break;
        }
        }

        if (world != nullptr && !profile.bright)
        {
            LightSample light = world->GetLightSample(static_cast<int>(std::floor(particle.position.x)),
                static_cast<int>(std::floor(particle.position.y)), static_cast<int>(std::floor(particle.position.z)));
            particle.skyLight = static_cast<float>(light.sky) / 15.0f;
            particle.blockLight = static_cast<float>(light.block) / 15.0f;
        }
        i++;
    }
}

size_t ParticleSystem::BuildInstances(const Engine::SceneView& scene, ParticleInstance* out, size_t capacity) const
{
    const glm::dvec3 eye(scene.cameraPosition);
    size_t count = 0;

    for (const Particle& particle : particles)
    {
        if (count == capacity) break;
        const Type& type = types[static_cast<size_t>(particle.type)];
        const ParticleProfile& profile = type.profile;
        const std::vector<ParticleSprite>& list = type.spriteList;

        // Animated types step through their sprites as they age.
        size_t index = 0;
        if (profile.sprite == Sprite::Age)
        {
            index = std::min(list.size() - 1, static_cast<size_t>(particle.age) * (list.size() - 1) / static_cast<size_t>(particle.lifetime));
        }
        else if (profile.sprite == Sprite::Random)
        {
            index = particle.spriteIndex;
        }
        const ParticleSprite& sprite = list[index];

        // getQuadSize: most types ramp in over the first 1/32 of life, some shrink or follow a path curve.
        float ageFrac = (static_cast<float>(particle.age) + partialTick) / static_cast<float>(particle.lifetime);
        float sizeFactor = 1.0f;
        switch (profile.sizeCurve)
        {
        case P::SizeCurve::Grow32: sizeFactor = std::clamp(ageFrac * 32.0f, 0.0f, 1.0f); break;
        case P::SizeCurve::FlameShrink: sizeFactor = 1.0f - ageFrac * ageFrac * 0.5f; break;
        case P::SizeCurve::PortalInOut: sizeFactor = ageFrac * (2.0f - ageFrac); break;
        case P::SizeCurve::ReversePortal: sizeFactor = 1.0f - ageFrac / 1.5f; break;
        default: break;
        }

        // The curve vanilla's lightmap uses, with a floor so nothing goes black.
        float brightness = 1.0f;
        if (!profile.bright)
        {
            float level = std::max(particle.skyLight * scene.dayBrightness, particle.blockLight);
            brightness = scene.EffectLight(0.08f + 0.92f * (level / (4.0f - 3.0f * level)));
        }

        float alpha = 1.0f;
        switch (profile.alphaMode)
        {
        case P::AlphaMode::Campfire:
        {
            float fadeStart = static_cast<float>(particle.lifetime - 60);
            alpha = static_cast<float>(particle.age) + partialTick <= fadeStart ? profile.alphaStart
                : std::max(0.0f, profile.alphaStart - 0.015f * (static_cast<float>(particle.age) + partialTick - fadeStart));
            break;
        }
        case P::AlphaMode::HalfLife:
            if (static_cast<float>(particle.age) > particle.lifetime * 0.5f)
                alpha = std::max(0.0f, 1.0f - (static_cast<float>(particle.age) - particle.lifetime * 0.5f) / particle.lifetime);
            break;
        case P::AlphaMode::LifetimeRamp:
        {
            float t = std::clamp((ageFrac - profile.alphaStartFrac) / (profile.alphaEndFrac - profile.alphaStartFrac), 0.0f, 1.0f);
            alpha = profile.alphaStart + (profile.alphaEnd - profile.alphaStart) * t;
            break;
        }
        case P::AlphaMode::Constant:
            alpha = profile.alphaStart;
            break;
        default:
            break;
        }

        glm::vec3 at = glm::vec3(glm::mix(particle.previous, particle.position, static_cast<double>(partialTick)) - eye);
        ParticleInstance& instance = out[count++];
        instance.positionSize[0] = at.x;
        instance.positionSize[1] = at.y;
        instance.positionSize[2] = at.z;
        instance.positionSize[3] = particle.quadSize * sizeFactor * sprite.scale * 2.0f;
        instance.color[0] = particle.tint.r * brightness;
        instance.color[1] = particle.tint.g * brightness;
        instance.color[2] = particle.tint.b * brightness;
        instance.color[3] = alpha * particle.packetAlpha * (1.0f - scene.FogAt(at));
        instance.uv[0] = sprite.u0;
        instance.uv[1] = sprite.v0;
        instance.uv[2] = sprite.u1;
        instance.uv[3] = sprite.v1;
        instance.layer = static_cast<float>(sprite.layer);
        instance.roll = 0.0f;
    }
    return count;
}

} // namespace Volcano
