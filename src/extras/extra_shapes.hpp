#pragma once

// Weapons, adornments and symbols of "Extras Animados", all made by code.

#include "extras/extra_settings.hpp"
#include <cstdint>
#include <glm/glm.hpp>
#include <vector>

namespace oge {

enum class ExtraPart : uint8_t { Main = 0, Grip, Accent, Glow, Arrow };

struct ExtraShapeVertex {
    glm::vec3 pos{0.0f}, normal{0.0f, 0.0f, 1.0f};
    float edge = 0.0f;                // 1 on the cutting edge
    ExtraPart part = ExtraPart::Main;
    uint16_t piece = 0;               // Pieces fly apart when the weapon is put together
    bool hasOwn = false;              // Model from the Blender base with a material of the user: its own colour
    glm::vec3 own{1.0f};
    float ownGlow = 0.0f;
};

/// Triangles in the frame of the hand: Z leaves the fist towards the thumb, X points where the fingers point.
struct ExtraShape {
    std::vector<ExtraShapeVertex> verts;
    float zMin = 0.0f, zMax = 1.0f;
    glm::vec3 trailBase{0.0f}, trailTip{0.0f, 0.0f, 1.0f};
    glm::vec3 muzzle{0.0f, 0.0f, 1.0f};
    bool alongArm = false;            // Z follows the forearm instead (pistols, claws)
};

ExtraShape BuildExtraWeapon(const ExtraSettings& s);

/// Head adornments fit a head of half-width 1, with Z up, -Y forwards and the origin at its centre.
/// Wings and thrusters use metres from the back.
ExtraShape BuildExtraOrnament(const ExtraSettings& s);

/// Distance field of every symbol, 8 columns x 6 rows. 128 is the outline.
std::vector<uint8_t> BuildExtraSymbolAtlas(int cellPixels);

} // namespace oge
