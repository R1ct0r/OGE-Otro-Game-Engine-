#include "extras/extra_settings.hpp"

#include "character/als_animator.hpp"
#include "character/character_data.hpp"
#include <algorithm>
#include <cmath>

namespace oge {

namespace {

using S = ExtraSymbol;
using W = ExtraWeapon;
using M = ExtraMaterial;
using A = ExtraAppear;
using T = ExtraTrail;
using V = ExtraMotion;
using P = ExtraStep;
using C = ExtraCircle;
using U = ExtraAura;
using O = ExtraOrnament;
using H = ExtraShot;

struct Style {
    const char* name;
    uint32_t colorA, colorB;
    W weapon;
    M material;
    A appear;
    T trail;
    S symbolA, symbolB;
    V motion;
    P step;
    C circle;
    U aura;
    O ornament;
    H shot;
};

struct Theme {
    const char* name;
    W ranged;
    Style styles[kExtraVariantCount];
};

const Theme kThemes[kExtraThemeCount] = {
    {"Magia Fantasía", W::Staff, {
        {"Clásica", 0x7A5CFF, 0xE9DCFF, W::Sword, M::Energy, A::Dissolve, T::Smooth, S::Spark, S::Star, V::Float, P::Symbol, C::Runes, U::Orbit, O::None, H::Crescent},
        {"Antigua", 0xFFB23E, 0xFFF1C4, W::Staff, M::Gold, A::Dissolve, T::Smooth, S::RuneA, S::RuneB, V::Orbit, P::Symbol, C::Runes, U::Rings, O::None, H::Symbol},
        {"Musical", 0x3DFF8B, 0xD8FFE6, W::MusicBlade, M::Energy, A::Pieces, T::Stave, S::Eighth, S::Beamed, V::Swirl, P::Ripple, C::Stave, U::Rings, O::None, H::Crescent},
        {"Fuego", 0xFF5A1E, 0xFFE08A, W::Sword, M::Shadow, A::Grow, T::Flame, S::Flame, S::Dot, V::Float, P::Symbol, C::Symbols, U::Spiral, O::None, H::Orb},
        {"Hielo", 0x4CC9FF, 0xEAFBFF, W::Spear, M::Crystal, A::Grow, T::Blade, S::Snow, S::Diamond, V::Fall, P::Bloom, C::Polygons, U::Orbit, O::None, H::Crescent},
        {"Sombra", 0x8A3DFF, 0x2A0F45, W::Scythe, M::Shadow, A::Dissolve, T::Smoke, S::Smoke, S::RuneC, V::Swirl, P::Symbol, C::Shadow, U::Ribbons, O::Horns, H::Crescent}}},
    {"Ciencia Ficción", W::Rifle, {
        {"Sable de energía", 0x2E9BFF, 0xF2FAFF, W::EnergySaber, M::Energy, A::Grow, T::Blade, S::Dot, S::Spark, V::Burst, P::Ripple, C::None, U::None, O::None, H::None},
        {"Holograma", 0x35E6E0, 0xD6FFFD, W::Sword, M::Energy, A::Hologram, T::Data, S::Hexagon, S::Triangle, V::Float, P::Ripple, C::Radar, U::Rings, O::Visor, H::Symbol},
        {"Plasma", 0xFF3DCB, 0xFFE3F8, W::Axe, M::Neon, A::Flash, T::Lightning, S::Dot, S::Bolt, V::Burst, P::Ripple, C::Ripples, U::Lightning, O::None, H::Orb},
        {"Alienígena", 0x8CFF2E, 0x1E5A3C, W::Scythe, M::Crystal, A::Grow, T::Smooth, S::Bubble, S::Eye, V::Swirl, P::Symbol, C::Symbols, U::Spiral, O::None, H::Orb},
        {"Nanobots", 0xB9C4D6, 0x4DA6FF, W::Greatsword, M::Neon, A::Pieces, T::Pixels, S::Pixel, S::Hexagon, V::Swirl, P::Dust, C::None, U::None, O::None, H::None},
        {"Propulsión", 0xFF8A2E, 0xBFE9FF, W::Hammer, M::Neon, A::Hologram, T::Flame, S::Dot, S::Cross, V::Fall, P::Dust, C::Radar, U::None, O::Thrusters, H::None}}},
    {"Combate Medieval", W::Bow, {
        {"Caballero", 0xE6C27A, 0xF4F1E8, W::Sword, M::Steel, A::Flash, T::Blade, S::Spark, S::Dot, V::Fall, P::Dust, C::None, U::None, O::None, H::None},
        {"Bárbaro", 0xD9542B, 0xF2C39A, W::Axe, M::Steel, A::Flash, T::Blade, S::Dot, S::Spark, V::Burst, P::Dust, C::None, U::None, O::Horns, H::None},
        {"Paladín", 0xFFD25A, 0xFFF8DD, W::Hammer, M::Gold, A::Flash, T::Smooth, S::Cross, S::Spark, V::Float, P::Ripple, C::Runes, U::Column, O::None, H::None},
        {"Lancero", 0x3F78C9, 0xE8EEF7, W::Spear, M::Steel, A::Grow, T::Blade, S::Dot, S::Feather, V::Fall, P::Dust, C::None, U::None, O::None, H::None},
        {"Rey", 0xC93F5E, 0xFFD97A, W::Greatsword, M::Gold, A::Flash, T::Smooth, S::Crown, S::Spark, V::Float, P::Symbol, C::Symbols, U::None, O::Crown, H::None},
        {"Verdugo", 0x8F2430, 0xC9C2BD, W::Greatsword, M::Shadow, A::Dissolve, T::Smoke, S::Smoke, S::Dot, V::Fall, P::Dust, C::Shadow, U::None, O::None, H::None}}},
    {"Espías", W::Pistol, {
        {"Sigilo", 0x8FA3B8, 0xE5EDF5, W::Dagger, M::Shadow, A::Dissolve, T::Smoke, S::Smoke, S::Dot, V::Float, P::Ripple, C::None, U::None, O::None, H::None},
        {"Tecnología", 0x3DFFB0, 0xE2FFF4, W::Cane, M::Neon, A::Hologram, T::Data, S::Target, S::Triangle, V::Float, P::Ripple, C::Radar, U::Rings, O::Visor, H::Bullet},
        {"Gala", 0xE8C76B, 0xFFFFFF, W::Umbrella, M::Shadow, A::Flash, T::Blade, S::Spark, S::Diamond, V::Fall, P::None, C::None, U::None, O::None, H::None},
        {"Casino", 0xE33B4A, 0xFFFFFF, W::Cane, M::Gold, A::Flash, T::Smooth, S::Spade, S::Heart, V::Burst, P::Symbol, C::Symbols, U::Orbit, O::None, H::Symbol},
        {"Visión nocturna", 0x6BFF5A, 0x1C4A20, W::Dagger, M::Neon, A::Hologram, T::Data, S::Target, S::Pixel, V::Float, P::Symbol, C::Radar, U::None, O::Visor, H::None},
        {"Cortina de humo", 0xC7CCD4, 0x6E7886, W::Claws, M::Steel, A::Dissolve, T::Smoke, S::Smoke, S::Smoke, V::Burst, P::Dust, C::Ripples, U::None, O::None, H::None}}},
    {"Samurái y Ninja", W::Bow, {
        {"Sakura", 0xFF8FB8, 0xFFF0F6, W::Katana, M::Steel, A::Dissolve, T::Blade, S::Petal, S::Flower, V::Swirl, P::Bloom, C::Symbols, U::Orbit, O::None, H::Crescent},
        {"Tinta", 0x17181C, 0x5A5F6B, W::Katana, M::Shadow, A::Dissolve, T::Ink, S::Splat, S::Drop, V::Fall, P::Symbol, C::None, U::Ribbons, O::None, H::Crescent},
        {"Ninja", 0x7F8DA6, 0xD7E0EE, W::Dagger, M::Steel, A::Flash, T::Smoke, S::Smoke, S::Leaf, V::Burst, P::Dust, C::None, U::None, O::None, H::Symbol},
        {"Trueno", 0xFFE23D, 0xFFFFFF, W::Katana, M::Steel, A::Flash, T::Lightning, S::Bolt, S::Spark, V::Burst, P::Ripple, C::Ripples, U::Lightning, O::None, H::Crescent},
        {"Luna", 0x7FA8FF, 0xF4F7FF, W::Spear, M::Crystal, A::Dissolve, T::Smooth, S::Moon, S::Dot, V::Float, P::Ripple, C::Ripples, U::None, O::Halo, H::Crescent},
        {"Abanicos", 0xE04848, 0xFFE7C2, W::Fan, M::Gold, A::Grow, T::Smooth, S::Butterfly, S::Petal, V::Swirl, P::Symbol, C::Symbols, U::Ribbons, O::None, H::Crescent}}},
    {"Terror", W::Wand, {
        {"Maldición", 0xC4122F, 0x3A0810, W::Scythe, M::Bone, A::Dissolve, T::Smoke, S::RuneC, S::Eye, V::Swirl, P::Symbol, C::Runes, U::Ribbons, O::Horns, H::Symbol},
        {"Sangre", 0xA30D1C, 0xFF5A5A, W::Cutlass, M::Crystal, A::Grow, T::Ink, S::Drop, S::Splat, V::Fall, P::Symbol, C::None, U::None, O::None, H::Crescent},
        {"Niebla", 0x9FB0B5, 0x44545A, W::Cane, M::Wood, A::Dissolve, T::Smoke, S::Smoke, S::Smoke, V::Float, P::Dust, C::Shadow, U::None, O::None, H::None},
        {"Almas", 0x5CFFC4, 0xE4FFF6, W::Scythe, M::Energy, A::Dissolve, T::Smooth, S::Ghost, S::Dot, V::Orbit, P::Ripple, C::Shadow, U::Orbit, O::None, H::Symbol},
        {"Huesos", 0xE8DFC8, 0x8C2F2F, W::Axe, M::Bone, A::Pieces, T::Blade, S::Skull, S::Dot, V::Fall, P::Symbol, C::Symbols, U::None, O::Horns, H::Symbol},
        {"Murciélagos", 0x7B4DFF, 0x1A1026, W::Rapier, M::Shadow, A::Dissolve, T::Smoke, S::Bat, S::Bat, V::Burst, P::Symbol, C::Shadow, U::Orbit, O::Wings, H::Symbol}}},
    {"Ciberpunk", W::Pistol, {
        {"Neón", 0xFF2E9A, 0x2EF2FF, W::Katana, M::Neon, A::Flash, T::Smooth, S::Dot, S::Triangle, V::Float, P::Ripple, C::Polygons, U::None, O::Visor, H::Crescent},
        {"Glitch", 0x2EF2FF, 0xFF2E5C, W::Sword, M::Neon, A::Pieces, T::Pixels, S::Pixel, S::Cross, V::Burst, P::Symbol, C::Radar, U::None, O::None, H::Symbol},
        {"Hacker", 0x3DFF5A, 0xD5FFDB, W::Wand, M::Energy, A::Hologram, T::Data, S::Zero, S::One, V::Fall, P::Symbol, C::Radar, U::Spiral, O::Visor, H::Symbol},
        {"Hoja térmica", 0xFF6A1E, 0xFFF0C4, W::Greatsword, M::Neon, A::Grow, T::Blade, S::Dot, S::Spark, V::Fall, P::Dust, C::None, U::None, O::None, H::None},
        {"Tóxico", 0xB6FF1E, 0x2B4A0A, W::Claws, M::Neon, A::Dissolve, T::Smoke, S::Bubble, S::Skull, V::Float, P::Symbol, C::Symbols, U::None, O::None, H::Orb},
        {"Motorista", 0xFFD21E, 0xFF2E6A, W::Hammer, M::Neon, A::Flash, T::Lightning, S::Bolt, S::Dot, V::Burst, P::Ripple, C::None, U::Lightning, O::Visor, H::None}}},
    {"Naturaleza", W::Bow, {
        {"Bosque", 0x4FB33A, 0xDDF5B8, W::Staff, M::Wood, A::Grow, T::Smooth, S::Leaf, S::Dot, V::Swirl, P::Bloom, C::Symbols, U::Spiral, O::None, H::Symbol},
        {"Flores", 0xFF86C8, 0xFFF3A8, W::Wand, M::Wood, A::Grow, T::Smooth, S::Flower, S::Petal, V::Float, P::Bloom, C::Symbols, U::Ribbons, O::Crown, H::Symbol},
        {"Agua", 0x2E9BE6, 0xD9F6FF, W::Spear, M::Crystal, A::Dissolve, T::Smooth, S::Drop, S::Bubble, V::Fall, P::Ripple, C::Ripples, U::Ribbons, O::None, H::Crescent},
        {"Tierra", 0xB07A43, 0xE8D2A8, W::Hammer, M::Wood, A::Pieces, T::Smoke, S::Dot, S::Triangle, V::Burst, P::Symbol, C::None, U::None, O::None, H::None},
        {"Otoño", 0xE07A1E, 0xFFD27A, W::Sword, M::Wood, A::Dissolve, T::Smooth, S::Leaf, S::Leaf, V::Fall, P::Symbol, C::Symbols, U::Orbit, O::None, H::Crescent},
        {"Luciérnagas", 0xD8FF5A, 0xFFFFD6, W::Staff, M::Wood, A::Dissolve, T::Smooth, S::Dot, S::Butterfly, V::Orbit, P::Ripple, C::None, U::Orbit, O::Wings, H::Orb}}},
    {"Piratas", W::Pistol, {
        {"Corsario", 0xC8A25A, 0xF3EBD9, W::Cutlass, M::Steel, A::Flash, T::Blade, S::Spark, S::Dot, V::Fall, P::Dust, C::None, U::None, O::None, H::None},
        {"Marea", 0x1E8FB8, 0xDDFBFF, W::Cutlass, M::Crystal, A::Dissolve, T::Smooth, S::Drop, S::Wave, V::Swirl, P::Ripple, C::Ripples, U::Ribbons, O::None, H::Crescent},
        {"Tesoro", 0xFFC62E, 0xFFF4C4, W::Cutlass, M::Gold, A::Pieces, T::Smooth, S::Coin, S::Diamond, V::Fall, P::Symbol, C::Symbols, U::None, O::Crown, H::Symbol},
        {"Barco fantasma", 0x4DFFAE, 0x0F4A3C, W::Hammer, M::Energy, A::Dissolve, T::Smoke, S::Ghost, S::Anchor, V::Float, P::Symbol, C::Shadow, U::Orbit, O::None, H::Symbol},
        {"Pólvora", 0xFF8A3D, 0x5A5552, W::Dagger, M::Steel, A::Flash, T::Smoke, S::Smoke, S::Spark, V::Burst, P::Dust, C::None, U::None, O::None, H::Bullet},
        {"Tormenta", 0x6C8DFF, 0xF0F4FF, W::Spear, M::Steel, A::Flash, T::Lightning, S::Drop, S::Bolt, V::Fall, P::Ripple, C::Ripples, U::Lightning, O::None, H::Crescent}}},
    {"Viejo Oeste", W::Pistol, {
        {"Pistolero", 0xE0A65A, 0xFFE9C4, W::Pistol, M::Steel, A::Flash, T::Smoke, S::Dot, S::Smoke, V::Burst, P::Dust, C::None, U::None, O::None, H::Bullet},
        {"Sheriff", 0xFFD25A, 0xFFF7DC, W::Rifle, M::Wood, A::Flash, T::Blade, S::Star, S::Dot, V::Fall, P::Dust, C::None, U::None, O::None, H::Bullet},
        {"Tahúr", 0xD9363E, 0xFFFFFF, W::Cane, M::Gold, A::Flash, T::Smooth, S::Spade, S::Diamond, V::Burst, P::Symbol, C::None, U::Orbit, O::None, H::Symbol},
        {"Fogata", 0xFF7A2E, 0xFFDE9A, W::Axe, M::Wood, A::Dissolve, T::Flame, S::Dot, S::Flame, V::Float, P::Dust, C::None, U::None, O::None, H::None},
        {"Minero", 0xB98A4D, 0xFFD86B, W::Hammer, M::Wood, A::Pieces, T::Smoke, S::Diamond, S::Dot, V::Fall, P::Dust, C::None, U::None, O::None, H::None},
        {"Espíritu", 0x4DD9D0, 0xFFE2B0, W::Spear, M::Bone, A::Dissolve, T::Smooth, S::Feather, S::Sun, V::Orbit, P::Symbol, C::Symbols, U::Spiral, O::None, H::Symbol}}},
    {"Superhéroes", W::Orb, {
        {"Cómic", 0xFFD21E, 0xE8323C, W::None, M::Energy, A::Flash, T::Blade, S::Star, S::Bolt, V::Burst, P::Symbol, C::None, U::None, O::None, H::None},
        {"Velocista", 0xFF3B2E, 0xFFE25A, W::None, M::Energy, A::Flash, T::Lightning, S::Bolt, S::Dot, V::Burst, P::Ripple, C::None, U::Lightning, O::None, H::None},
        {"Energía", 0x3DB8FF, 0xFFFFFF, W::Orb, M::Energy, A::Grow, T::Smooth, S::Dot, S::Spark, V::Orbit, P::Ripple, C::Ripples, U::Column, O::None, H::Orb},
        {"Telequinesis", 0xB05CFF, 0xF0DDFF, W::None, M::Energy, A::Flash, T::Smooth, S::Triangle, S::Hexagon, V::Orbit, P::Ripple, C::Polygons, U::Orbit, O::None, H::Symbol},
        {"Justiciero", 0x3A4152, 0xFFD84D, W::Cane, M::Shadow, A::Flash, T::Smoke, S::Bat, S::Smoke, V::Burst, P::Dust, C::None, U::None, O::None, H::Symbol},
        {"Guardián", 0x2E6BE0, 0xFFFFFF, W::Shield, M::Steel, A::Flash, T::Blade, S::Star, S::Spark, V::Burst, P::Dust, C::None, U::None, O::Thrusters, H::None}}},
    {"Arcade Retro", W::Pistol, {
        {"Píxeles", 0x3DC9FF, 0xFFFFFF, W::Sword, M::Energy, A::Pieces, T::Pixels, S::Pixel, S::Pixel, V::Burst, P::Symbol, C::None, U::None, O::None, H::Symbol},
        {"Monedas", 0xFFC61E, 0xFFF6C9, W::Hammer, M::Gold, A::Pieces, T::Pixels, S::Coin, S::Star, V::Fall, P::Symbol, C::None, U::None, O::None, H::Symbol},
        {"Corazones", 0xFF4D7A, 0xFFE0E9, W::Wand, M::Energy, A::Pieces, T::Pixels, S::Heart, S::Pixel, V::Float, P::Symbol, C::Symbols, U::Orbit, O::None, H::Symbol},
        {"Mago 8 bits", 0x9A5CFF, 0x5CFFD9, W::Staff, M::Energy, A::Pieces, T::Pixels, S::Star, S::Diamond, V::Orbit, P::Symbol, C::Polygons, U::Orbit, O::None, H::Orb},
        {"Laberinto", 0xFFE81E, 0x2E5CFF, W::Orb, M::Energy, A::Grow, T::Data, S::Dot, S::Ghost, V::Float, P::Symbol, C::Radar, U::None, O::None, H::Orb},
        {"Nave", 0xFF5A3D, 0x5CE1FF, W::Pistol, M::Neon, A::Pieces, T::Data, S::Triangle, S::Pixel, V::Fall, P::Ripple, C::None, U::None, O::Thrusters, H::Bullet}}},
    {"Steampunk", W::Rifle, {
        {"Vapor", 0xD9D2C4, 0xC77F3A, W::Hammer, M::Gold, A::Pieces, T::Smoke, S::Smoke, S::Gear, V::Float, P::Dust, C::Gear, U::None, O::Thrusters, H::None},
        {"Engranajes", 0xD99A3D, 0xFFE3AE, W::Greatsword, M::Gold, A::Pieces, T::Blade, S::Gear, S::Spark, V::Orbit, P::Symbol, C::Gear, U::Orbit, O::None, H::Symbol},
        {"Tesla", 0x5CB8FF, 0xFFFFFF, W::Cane, M::Gold, A::Flash, T::Lightning, S::Bolt, S::Dot, V::Burst, P::Ripple, C::Ripples, U::Lightning, O::None, H::Orb},
        {"Relojero", 0xE6C680, 0x3F7A6B, W::Rapier, M::Gold, A::Pieces, T::Data, S::Gear, S::Ring, V::Swirl, P::Symbol, C::Gear, U::Rings, O::None, H::None},
        {"Aviador", 0xB56A3A, 0xF2E2C8, W::Umbrella, M::Wood, A::Grow, T::Smoke, S::Feather, S::Smoke, V::Float, P::Dust, C::None, U::None, O::Wings, H::None},
        {"Alquimista", 0x6BE04D, 0xFFD27A, W::Staff, M::Gold, A::Dissolve, T::Smooth, S::Bubble, S::RuneB, V::Float, P::Symbol, C::Runes, U::None, O::Visor, H::Orb}}},
    {"Celestial", W::Bow, {
        {"Ángel", 0xFFE8A8, 0xFFFFFF, W::Spear, M::Gold, A::Dissolve, T::Smooth, S::Feather, S::Spark, V::Fall, P::Ripple, C::Runes, U::Column, O::Wings, H::Crescent},
        {"Estrellas", 0x6C7BFF, 0xFFF6C9, W::Wand, M::Crystal, A::Dissolve, T::Smooth, S::Star, S::Spark, V::Swirl, P::Symbol, C::Polygons, U::Orbit, O::None, H::Symbol},
        {"Sol", 0xFFB01E, 0xFFF8D6, W::Greatsword, M::Gold, A::Flash, T::Flame, S::Sun, S::Dot, V::Float, P::Ripple, C::Symbols, U::Column, O::Halo, H::Orb},
        {"Eclipse", 0xFF6A3D, 0x1B1030, W::Scythe, M::Shadow, A::Dissolve, T::Smoke, S::Moon, S::Ring, V::Orbit, P::Symbol, C::Shadow, U::Rings, O::Halo, H::Crescent},
        {"Nebulosa", 0xB84DFF, 0x4DE8FF, W::Orb, M::Crystal, A::Grow, T::Smooth, S::Smoke, S::Star, V::Orbit, P::Ripple, C::Ripples, U::Ribbons, O::None, H::Orb},
        {"Aurora", 0x4DFFC9, 0xB48CFF, W::Rapier, M::Crystal, A::Dissolve, T::Stave, S::Spark, S::Dot, V::Float, P::Bloom, C::Ripples, U::Ribbons, O::Crown, H::Crescent}}},
};

glm::vec3 Hex(uint32_t c) {
    return glm::vec3(static_cast<float>(c >> 16 & 255u), static_cast<float>(c >> 8 & 255u), static_cast<float>(c & 255u)) / 255.0f;
}

struct Dice {
    uint32_t s;
    float operator()(float lo, float hi) {
        s = s * 1664525u + 1013904223u;
        return lo + (hi - lo) * static_cast<float>((s ^ (s >> 15)) & 0xFFFFu) / 65535.0f;
    }
    int Pick(int n) { return std::min(static_cast<int>((*this)(0.0f, static_cast<float>(n))), n - 1); }
};

/// Turns a colour around the colour wheel.
glm::vec3 TurnHue(const glm::vec3& c, float turns) {
    const float a = turns * 6.2831853f, cs = std::cos(a), sn = std::sin(a);
    const glm::vec3 k(0.57735f);
    return glm::clamp(c * cs + glm::cross(k, c) * sn + k * glm::dot(k, c) * (1.0f - cs), 0.0f, 1.0f);
}

bool HasWord(const std::string& name, std::initializer_list<const char*> words) {
    std::string low = name;
    for (char& c : low) c = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c;
    for (const char* w : words) {
        if (low.find(w) != std::string::npos) return true;
    }
    return false;
}

} // namespace

const char* ExtraThemeName(int t) { return kThemes[std::clamp(t, 0, kExtraThemeCount - 1)].name; }
const char* ExtraVariantName(int t, int v) {
    return kThemes[std::clamp(t, 0, kExtraThemeCount - 1)].styles[std::clamp(v, 0, kExtraVariantCount - 1)].name;
}

const char* ExtraClipKindName(ExtraClipKind k) {
    static const char* kNames[kExtraClipKindCount] = {"Quieto", "Caminar", "Correr", "Salto", "Ataque", "Disparo", "Defensa", "Nado", "Gesto"};
    return kNames[std::clamp(static_cast<int>(k), 0, kExtraClipKindCount - 1)];
}

const AnimExtra* FindAnimExtra(const std::vector<AnimExtra>& all, uint32_t assetId, uint32_t clipId, const std::string& clipName) {
    const AnimExtra* byName = nullptr;
    for (const auto& e : all) {
        if (e.assetId != assetId || e.clipName != clipName) continue;
        if (e.clipId == clipId) return &e;
        if (!byName) byName = &e;
    }
    return byName;
}

AnimExtra* FindAnimExtra(std::vector<AnimExtra>& all, uint32_t assetId, uint32_t clipId, const std::string& clipName) {
    return const_cast<AnimExtra*>(FindAnimExtra(static_cast<const std::vector<AnimExtra>&>(all), assetId, clipId, clipName));
}

void ClampExtraSettings(ExtraSettings& s) {
    auto f = [](float& v, float lo, float hi) { v = std::isfinite(v) ? std::clamp(v, lo, hi) : lo; };
    auto i = [](int32_t& v, int lo, int hi) { v = std::clamp(v, lo, hi); };
    i(s.theme, 0, kExtraThemeCount - 1);
    i(s.variant, 0, kExtraVariantCount - 1);
    i(s.kind, 0, kExtraClipKindCount - 1);
    for (int c = 0; c < 3; ++c) {
        f(s.colorA[c], 0.0f, 1.0f);
        f(s.colorB[c], 0.0f, 1.0f);
    }
    f(s.glow, 0.0f, 2.0f); f(s.size, 0.3f, 3.0f);
    f(s.startAt, 0.0f, 1.0f); f(s.endAt, 0.0f, 1.0f); f(s.strikeAt, 0.0f, 1.0f); f(s.linger, 0.0f, 5.0f);
    i(s.weapon, 0, kExtraWeaponCount - 1); i(s.hand, 0, 2); i(s.material, 0, 7); i(s.appear, 0, 4);
    f(s.appearTime, 0.03f, 2.0f); f(s.weaponLength, 0.3f, 3.0f); f(s.weaponWidth, 0.3f, 3.0f);
    f(s.weaponCurve, -1.0f, 1.0f); f(s.weaponDetail, 0.0f, 1.0f);
    f(s.weaponPitch, -180.0f, 180.0f); f(s.weaponTwist, -180.0f, 180.0f);
    i(s.ornament, 0, 6); f(s.ornamentSize, 0.3f, 3.0f);
    i(s.trail, 0, 9); i(s.trailFrom, 0, 2); f(s.trailTime, 0.05f, 2.0f); f(s.trailWidth, 0.1f, 3.0f);
    i(s.symbolA, 0, kExtraSymbolCount - 1); i(s.symbolB, 0, kExtraSymbolCount - 1); i(s.motion, 0, 4);
    f(s.rate, 0.0f, 200.0f); f(s.symbolSize, 0.2f, 5.0f); f(s.symbolSpeed, 0.0f, 4.0f); f(s.symbolLife, 0.1f, 5.0f);
    i(s.step, 0, 4); i(s.stepSymbol, 0, kExtraSymbolCount - 1); f(s.stepSize, 0.2f, 4.0f); f(s.stepTime, 0.2f, 10.0f);
    i(s.circle, 0, 8); f(s.circleRadius, 0.3f, 5.0f); f(s.circleSpin, -4.0f, 4.0f);
    i(s.aura, 0, 6); i(s.auraCount, 1, 12); f(s.auraRadius, 0.2f, 3.0f); f(s.auraHeight, 0.1f, 3.0f); f(s.auraSpin, -4.0f, 4.0f);
    i(s.emblem, -1, kExtraSymbolCount - 1); f(s.emblemSize, 0.2f, 4.0f);
    f(s.impact, 0.0f, 3.0f); i(s.shot, 0, 5); f(s.shotSpeed, 0.2f, 4.0f); f(s.shotRange, 1.0f, 60.0f);
    f(s.push, 0.0f, 3.0f); f(s.light, 0.0f, 3.0f);
}

ExtraClipInfo AnalyzeExtraClip(const CharacterAsset& ch, const CharacterAnimClip& clip) {
    ExtraClipInfo info;
    const int frames = std::max(clip.frameCount, 1);
    const float fps = std::max(clip.fps, 1.0f);
    info.seconds = static_cast<float>(std::max(frames - 1, 1)) / fps;

    // Speed of hands and feet, measured from the hips so that moving around does not count
    const auto& sb = ch.semanticBones;
    const int32_t limb[4] = {sb.rightHand, sb.leftHand, sb.rightFoot, sb.leftFoot};
    AlsAnimator sampler;
    std::vector<AlsAnimator::BoneLocalPose> pose;
    std::vector<glm::mat4> mats;
    glm::vec3 last[4]{};
    float best[4]{}, smooth[4]{}, when[4]{};
    const int step = std::max(1, frames / 240);
    for (int f = 0; f < frames; f += step) {
        sampler.SamplePose(ch, clip, static_cast<float>(f) / fps, false, pose);
        AlsAnimator::PoseBoneMatrices(ch, pose, mats);
        const glm::vec3 hips = sb.hips >= 0 && static_cast<size_t>(sb.hips) < mats.size() ? glm::vec3(mats[sb.hips][3]) : glm::vec3(0.0f);
        for (int l = 0; l < 4; ++l) {
            if (limb[l] < 0 || static_cast<size_t>(limb[l]) >= mats.size()) continue;
            const glm::vec3 p = glm::vec3(mats[limb[l]][3]) - hips;
            if (f > 0) {
                smooth[l] = glm::mix(smooth[l], glm::length(p - last[l]) * fps / static_cast<float>(step), 0.5f);
                if (smooth[l] > best[l]) {
                    best[l] = smooth[l];
                    when[l] = static_cast<float>(f) / static_cast<float>(std::max(frames - 1, 1));
                }
            }
            last[l] = p;
        }
    }
    int lead = 0; // Most people are right-handed: the others have to be clearly faster
    for (int l = 1; l < 4; ++l) {
        if (best[l] > best[lead] * (lead == 0 ? 1.45f : 1.05f)) lead = l;
    }
    info.leadLimb = std::min(lead, 2);
    info.strikeAt = std::clamp(when[lead], 0.05f, 0.95f);

    using K = ExtraClipKind;
    switch (clip.role) {
    case CharacterAnimRole::Idle:
    case CharacterAnimRole::CrouchIdle: info.kind = K::Still; break;
    case CharacterAnimRole::Walk:
    case CharacterAnimRole::WalkBack:
    case CharacterAnimRole::CrouchWalk: info.kind = K::Walk; break;
    case CharacterAnimRole::Run: info.kind = K::Run; break;
    case CharacterAnimRole::Jump: info.kind = K::Jump; break;
    case CharacterAnimRole::AttackPrimary:
    case CharacterAnimRole::AttackSecondary: info.kind = K::Attack; break;
    case CharacterAnimRole::AimShoot: info.kind = K::Shoot; break;
    case CharacterAnimRole::Block: info.kind = K::Block; break;
    case CharacterAnimRole::Swim: info.kind = K::Swim; break;
    default: {
        const std::string& n = clip.name;
        if (HasWord(n, {"block", "guard", "shield", "defen", "bloque", "escudo"})) info.kind = K::Block;
        else if (HasWord(n, {"shoot", "arrow", "fire", "aim", "dispar", "flecha", "apunt"})) info.kind = K::Shoot;
        else if (HasWord(n, {"attack", "slash", "punch", "kick", "strike", "combo", "cast", "spell", "ataq", "golpe", "patada"})) info.kind = K::Attack;
        else if (HasWord(n, {"swim", "tread", "nadar"})) info.kind = K::Swim;
        else if (HasWord(n, {"jump", "flip", "salto"})) info.kind = K::Jump;
        else if (HasWord(n, {"run", "sprint", "correr"})) info.kind = K::Run;
        else if (HasWord(n, {"walk", "camin"})) info.kind = K::Walk;
        else if (best[lead] > 6.0f) info.kind = K::Attack;
        else info.kind = best[lead] > 1.2f ? K::Gesture : K::Still;
    }
    }
    if (info.kind == K::Shoot && clip.hasHoldPoint) {
        info.strikeAt = std::clamp((clip.holdFrame + 2.0f) / static_cast<float>(std::max(frames - 1, 1)), 0.05f, 0.95f);
    }
    return info;
}

ExtraSettings MakeExtraSettings(int theme, int variant, const ExtraClipInfo& clip, const std::string& clipName, int32_t seed) {
    theme = std::clamp(theme, 0, kExtraThemeCount - 1);
    variant = std::clamp(variant, 0, kExtraVariantCount - 1);
    const Theme& th = kThemes[theme];
    const Style& st = th.styles[variant];
    auto id = [](auto e) { return static_cast<int32_t>(e); };
    using K = ExtraClipKind;

    ExtraSettings s;
    s.theme = theme;
    s.variant = variant;
    s.seed = seed;
    s.kind = id(clip.kind);
    s.colorA = Hex(st.colorA);
    s.colorB = Hex(st.colorB);
    s.strikeAt = clip.strikeAt;
    s.material = id(st.material);
    s.appear = id(st.appear);
    s.symbolA = id(st.symbolA);
    s.symbolB = id(st.symbolB);
    s.motion = id(st.motion);
    s.stepSymbol = id(st.symbolA == S::Smoke || st.symbolA == S::Dot ? S::Footprint : st.symbolA);
    s.ornament = id(st.ornament);
    s.hand = clip.leadLimb == 1 ? 1 : 0;
    const bool sober = st.circle == C::None; // Down-to-earth styles keep only what could be real

    switch (clip.kind) {
    case K::Still:
        s.aura = id(st.aura == U::Column || st.aura == U::Rings ? U::Orbit : st.aura);
        s.auraCount = 4;
        s.auraSpin = 0.4f;
        s.rate = sober ? 0.0f : 6.0f;
        s.symbolSpeed = 0.5f;
        s.symbolLife = 1.8f;
        s.light = 0.25f;
        break;
    case K::Walk:
        s.step = id(st.step);
        s.rate = sober ? 0.0f : 4.0f;
        s.symbolSpeed = 0.5f;
        s.light = 0.2f;
        break;
    case K::Run:
        s.step = id(st.step);
        s.stepSize = 1.25f;
        s.trail = sober ? 0 : id(st.trail);
        s.trailFrom = id(ExtraTrailFrom::Feet);
        s.trailWidth = 0.7f;
        s.rate = sober ? 0.0f : 14.0f;
        break;
    case K::Jump:
        s.trail = sober ? 0 : id(st.trail);
        s.trailFrom = id(ExtraTrailFrom::Feet);
        s.trailTime = 0.4f;
        s.step = id(st.step);
        s.stepSize = 1.5f;
        s.impact = 1.0f;
        s.rate = sober ? 4.0f : 22.0f;
        break;
    case K::Attack:
        s.weapon = id(st.weapon);
        if (st.weapon == W::Claws || st.weapon == W::Fan) s.hand = 2;
        s.trail = st.weapon == W::Pistol || st.weapon == W::Rifle ? 0 : id(st.trail);
        s.trailFrom = id(clip.leadLimb == 2 && st.weapon == W::None ? ExtraTrailFrom::Feet : ExtraTrailFrom::Weapon);
        s.rate = sober ? 10.0f : 34.0f;
        s.impact = sober ? 0.7f : 1.0f;
        s.push = 1.0f;
        s.circle = id(st.circle);
        s.circleRadius = 1.0f;
        s.shot = id(st.shot);
        s.light = sober ? 0.2f : 1.0f;
        if (st.weapon == W::MusicBlade) s.emblem = id(S::Clef);
        s.appearTime = std::clamp(clip.strikeAt * clip.seconds * 0.6f, 0.08f, 0.25f); // Ready before the blow
        break;
    case K::Shoot:
        s.weapon = id(HasWord(clipName, {"arrow", "bow", "flecha", "arco"}) ? W::Bow : HasWord(clipName, {"rifle", "gun"}) ? W::Rifle : th.ranged);
        s.hand = s.weapon == id(W::Bow) ? 1 : 0;
        s.shot = id(s.weapon == id(W::Bow) ? H::Arrow : s.weapon == id(W::Pistol) || s.weapon == id(W::Rifle) ? H::Bullet : H::Orb);
        s.shotRange = 40.0f;
        s.shotSpeed = 2.0f;
        s.rate = sober ? 0.0f : 16.0f;
        s.impact = 0.8f;
        s.push = 1.0f;
        s.circle = sober ? 0 : id(st.circle);
        s.circleRadius = 0.8f;
        s.light = 0.6f;
        break;
    case K::Block:
        s.weapon = id(W::Shield);
        s.hand = 1;
        s.aura = sober ? 0 : id(U::Rings);
        s.auraHeight = 0.6f;
        s.rate = sober ? 0.0f : 12.0f;
        s.circle = id(st.circle);
        break;
    case K::Swim:
        s.symbolA = id(S::Bubble);
        s.motion = id(V::Float);
        s.rate = 16.0f;
        s.symbolSpeed = 0.7f;
        s.trail = sober ? 0 : id(T::Smooth);
        s.trailFrom = id(ExtraTrailFrom::AllLimbs);
        s.trailWidth = 0.6f;
        s.light = 0.3f;
        break;
    case K::Gesture:
        s.circle = id(st.circle == C::None ? C::Ripples : st.circle);
        s.circleRadius = 1.4f;
        s.aura = id(st.aura == U::None ? U::Orbit : st.aura);
        s.rate = 26.0f;
        s.emblem = id(st.weapon == W::MusicBlade ? S::Clef : st.symbolA == S::Smoke || st.symbolA == S::Dot ? st.symbolB : st.symbolA);
        s.trail = id(st.trail);
        s.trailWidth = 0.6f;
        break;
    }
    if (st.trail == T::Ink) s.light = 0.0f;

    if (seed != 1) { // A new version: same idea, other shapes, sizes and tones
        Dice d{static_cast<uint32_t>(seed) * 2654435761u ^ static_cast<uint32_t>(theme * 31 + variant)};
        d(0.0f, 1.0f);
        const float hue = d(-0.07f, 0.07f);
        s.colorA = TurnHue(s.colorA, hue);
        s.colorB = TurnHue(s.colorB, hue + d(-0.05f, 0.05f));
        s.weaponLength = d(0.8f, 1.3f);
        s.weaponWidth = d(0.75f, 1.45f);
        s.weaponCurve = d(-0.35f, 0.35f);
        s.weaponDetail = d(0.0f, 1.0f);
        s.trailWidth *= d(0.8f, 1.25f);
        s.trailTime *= d(0.7f, 1.5f);
        s.rate *= d(0.6f, 1.7f);
        s.symbolSize = d(0.75f, 1.5f);
        s.symbolSpeed *= d(0.7f, 1.5f);
        s.symbolLife *= d(0.8f, 1.4f);
        if (d(0.0f, 1.0f) < 0.5f) s.motion = d.Pick(5);
        s.circleRadius *= d(0.8f, 1.4f);
        s.circleSpin = d(0.0f, 1.0f) < 0.5f ? d(-2.0f, -0.4f) : d(0.4f, 2.0f);
        s.auraCount = 3 + d.Pick(6);
        s.auraRadius *= d(0.8f, 1.35f);
        s.auraSpin *= d(0.6f, 1.6f);
        s.stepSize *= d(0.8f, 1.4f);
        s.ornamentSize = d(0.8f, 1.3f);
        const Style& other = th.styles[d.Pick(kExtraVariantCount)];
        if (d(0.0f, 1.0f) < 0.5f && clip.kind != K::Swim) s.symbolB = id(other.symbolA);
        if (d(0.0f, 1.0f) < 0.35f && s.circle != 0 && other.circle != C::None) s.circle = id(other.circle);
        if (d(0.0f, 1.0f) < 0.35f && s.aura != 0 && other.aura != U::None) s.aura = id(other.aura);
    }
    ClampExtraSettings(s);
    return s;
}

} // namespace oge
