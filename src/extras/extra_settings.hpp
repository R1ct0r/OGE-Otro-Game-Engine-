#pragma once

// "Extras Animados" (Generadores Procedurales): weapons, adornments and magic that follow a character's animations.
// Saved in the .oge since v31.

#include <cstdint>
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace oge {

struct CharacterAsset;
struct CharacterAnimClip;

/// What an animation is about: decides which extras a preset turns on.
enum class ExtraClipKind : int32_t { Still = 0, Walk, Run, Jump, Attack, Shoot, Block, Swim, Gesture };
inline constexpr int kExtraClipKindCount = 9;

enum class ExtraSymbol : int32_t {
    Dot = 0, Spark, Star, Ring, Quarter, Eighth, Beamed, Clef,
    RuneA, RuneB, RuneC, Feather, Petal, Leaf, Snow, Flame,
    Drop, Skull, Bat, Heart, Coin, Spade, Diamond, Hexagon,
    Pixel, Zero, One, Gear, Moon, Sun, Smoke, Bolt,
    Cross, Target, Triangle, Bubble, Flower, Anchor, Wave, Footprint,
    Eye, Crack, Ghost, Crown, Butterfly, Crescent, Arrow, Splat
};
inline constexpr int kExtraSymbolCount = 48;

enum class ExtraWeapon : int32_t {
    None = 0, Sword, Greatsword, Dagger, Katana, Rapier, Cutlass, Axe, Hammer, Spear, Scythe, Staff, Wand,
    Bow, Shield, EnergySaber, Pistol, Rifle, Claws, Fan, Umbrella, MusicBlade, Orb, Cane
};
inline constexpr int kExtraWeaponCount = 24;

enum class ExtraMaterial : int32_t { Steel = 0, Gold, Wood, Energy, Crystal, Shadow, Bone, Neon };
enum class ExtraAppear : int32_t { Dissolve = 0, Grow, Pieces, Hologram, Flash };
enum class ExtraTrail : int32_t { None = 0, Smooth, Blade, Stave, Flame, Lightning, Ink, Pixels, Smoke, Data };
enum class ExtraMotion : int32_t { Float = 0, Fall, Burst, Orbit, Swirl };
enum class ExtraStep : int32_t { None = 0, Symbol, Ripple, Dust, Bloom };
enum class ExtraCircle : int32_t { None = 0, Runes, Stave, Radar, Ripples, Polygons, Gear, Symbols, Shadow };
enum class ExtraAura : int32_t { None = 0, Rings, Spiral, Orbit, Column, Lightning, Ribbons };
enum class ExtraOrnament : int32_t { None = 0, Wings, Halo, Crown, Horns, Visor, Thrusters };
enum class ExtraShot : int32_t { None = 0, Crescent, Symbol, Bullet, Arrow, Orb };
enum class ExtraHand : int32_t { Right = 0, Left, Both };
enum class ExtraTrailFrom : int32_t { Weapon = 0, Feet, AllLimbs };

struct ExtraSettings {
    int32_t theme = 0, variant = 0, seed = 1;
    int32_t kind = 0;                 // ExtraClipKind
    glm::vec3 colorA{0.6f, 0.4f, 1.0f}, colorB{1.0f, 0.9f, 1.0f};
    float glow = 1.0f, size = 1.0f;
    float startAt = 0.0f, endAt = 1.0f, strikeAt = 0.5f; // Parts of the animation (0..1)
    float linger = 0.35f;             // Seconds everything stays after the animation

    int32_t weapon = 0, hand = 0, material = 0, appear = 0;
    float appearTime = 0.25f, weaponLength = 1.0f, weaponWidth = 1.0f, weaponCurve = 0.0f, weaponDetail = 0.5f;
    float weaponPitch = 0.0f, weaponTwist = 0.0f;

    int32_t ornament = 0;
    float ornamentSize = 1.0f;

    int32_t trail = 0, trailFrom = 0;
    float trailTime = 0.28f, trailWidth = 1.0f;

    int32_t symbolA = 0, symbolB = 0, motion = 0;
    float rate = 0.0f, symbolSize = 1.0f, symbolSpeed = 1.0f, symbolLife = 1.0f;

    int32_t step = 0, stepSymbol = 0;
    float stepSize = 1.0f, stepTime = 1.8f;

    int32_t circle = 0;
    float circleRadius = 1.1f, circleSpin = 1.0f;

    int32_t aura = 0, auraCount = 5;
    float auraRadius = 0.75f, auraHeight = 1.0f, auraSpin = 1.0f;

    int32_t emblem = -1;              // ExtraSymbol that rises with the strike (-1: none)
    float emblemSize = 1.0f;

    float impact = 0.0f;
    int32_t shot = 0;
    float shotSpeed = 1.0f, shotRange = 12.0f;
    float push = 0.0f;                // Moves the dynamic objects it hits

    float light = 0.5f;

    bool operator==(const ExtraSettings&) const = default;
};

/// Every parameter, in file order (new ones go at the end).
template <typename S, typename F>
void VisitExtraSettings(S& s, F&& f) {
    f(s.theme); f(s.variant); f(s.seed); f(s.kind);
    for (int i = 0; i < 3; ++i) { f(s.colorA[i]); f(s.colorB[i]); }
    f(s.glow); f(s.size); f(s.startAt); f(s.endAt); f(s.strikeAt); f(s.linger);
    f(s.weapon); f(s.hand); f(s.material); f(s.appear); f(s.appearTime);
    f(s.weaponLength); f(s.weaponWidth); f(s.weaponCurve); f(s.weaponDetail); f(s.weaponPitch); f(s.weaponTwist);
    f(s.ornament); f(s.ornamentSize);
    f(s.trail); f(s.trailFrom); f(s.trailTime); f(s.trailWidth);
    f(s.symbolA); f(s.symbolB); f(s.motion); f(s.rate); f(s.symbolSize); f(s.symbolSpeed); f(s.symbolLife);
    f(s.step); f(s.stepSymbol); f(s.stepSize); f(s.stepTime);
    f(s.circle); f(s.circleRadius); f(s.circleSpin);
    f(s.aura); f(s.auraCount); f(s.auraRadius); f(s.auraHeight); f(s.auraSpin);
    f(s.emblem); f(s.emblemSize);
    f(s.impact); f(s.shot); f(s.shotSpeed); f(s.shotRange); f(s.push); f(s.light);
}

/// Extras of one animation of one character.
struct AnimExtra {
    uint32_t assetId = 0, clipId = 0;
    std::string clipName;             // Finds the animation again if the character is imported anew
    ExtraSettings s;
    bool operator==(const AnimExtra&) const = default;
};

const AnimExtra* FindAnimExtra(const std::vector<AnimExtra>& all, uint32_t assetId, uint32_t clipId, const std::string& clipName);
AnimExtra* FindAnimExtra(std::vector<AnimExtra>& all, uint32_t assetId, uint32_t clipId, const std::string& clipName);

/// Keeps every value in the range the engine supports.
void ClampExtraSettings(ExtraSettings& s);

// Presets
inline constexpr int kExtraThemeCount = 14, kExtraVariantCount = 6;
const char* ExtraThemeName(int theme);
const char* ExtraVariantName(int theme, int variant);

/// What OGE understands of an animation by measuring its movement.
struct ExtraClipInfo {
    ExtraClipKind kind = ExtraClipKind::Still;
    float strikeAt = 0.5f;            // Fastest moment of the limb that leads
    int leadLimb = 0;                 // 0 right hand, 1 left hand, 2 feet
    float seconds = 1.0f;
};
ExtraClipInfo AnalyzeExtraClip(const CharacterAsset& ch, const CharacterAnimClip& clip);
const char* ExtraClipKindName(ExtraClipKind kind);

/// Preset for one animation. Seed 1 is the variant as designed; any other seed is a new procedural version of it.
ExtraSettings MakeExtraSettings(int theme, int variant, const ExtraClipInfo& clip, const std::string& clipName, int32_t seed);

} // namespace oge
