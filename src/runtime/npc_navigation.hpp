#pragma once

#include "physics/physics_world.hpp"
#include "scene/scene.hpp"
#include <glm/glm.hpp>

namespace oge {

/// Looks for a ledge right in front of a character (box, step, platform) that it can jump onto.
/// feetPos: bottom of the capsule. dirXY: normalized walking direction.
/// Returns true when there is an obstacle within ~1 m whose flat top is between 0.38 m and
/// maxJumpHeight above the feet, with free head room on top. outLedgeHeight gets that height.
bool FindJumpableLedge(
    const Scene& scene,
    const PhysicsWorld& physics,
    uint32_t ignoreObjectId,
    const glm::vec3& feetPos,
    const glm::vec2& dirXY,
    float maxJumpHeight,
    float& outLedgeHeight
);

/// Highest ledge a jump of initial speed jumpSpeed (m/s) can safely reach under gravity |gravityZ|
/// (80% of the ballistic apex, so the capsule clears the edge with margin).
float MaxJumpableLedgeHeight(float jumpSpeed, float gravityZ);

} // namespace oge
