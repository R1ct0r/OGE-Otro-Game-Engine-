#include "runtime/npc_navigation.hpp"

#include <algorithm>
#include <cmath>

namespace oge {

float MaxJumpableLedgeHeight(float jumpSpeed, float gravityZ) {
    const float g = std::max(std::abs(gravityZ), 0.5f);
    const float apex = (jumpSpeed * jumpSpeed) / (2.0f * g);
    return std::clamp(apex * 0.8f, 0.0f, 3.0f);
}

bool FindJumpableLedge(
    const Scene& scene,
    const PhysicsWorld& physics,
    uint32_t ignoreObjectId,
    const glm::vec3& feetPos,
    const glm::vec2& dirXY,
    float maxJumpHeight,
    float& outLedgeHeight
) {
    outLedgeHeight = 0.0f;
    const float dirLen = glm::length(dirXY);
    if (dirLen < 1e-4f || maxJumpHeight < 0.3f) return false;
    const glm::vec3 dir(dirXY.x / dirLen, dirXY.y / dirLen, 0.0f);

    // 1. Something blocks the way at shin height (higher than a normal stair step)
    const RaycastHit shin = physics.RaycastScene(scene, feetPos + glm::vec3(0.0f, 0.0f, 0.30f), dir, 1.05f, ignoreObjectId);
    if (!shin.hit || shin.distance > 0.95f || std::abs(shin.normal.z) > 0.5f) return false;

    // 2. Its top: cast down from above the highest reachable point, a bit past the front face
    const float probeTopZ = maxJumpHeight + 0.9f;
    const glm::vec3 probeOrig = feetPos + dir * (shin.distance + 0.35f) + glm::vec3(0.0f, 0.0f, probeTopZ);
    const RaycastHit top = physics.RaycastScene(scene, probeOrig, glm::vec3(0.0f, 0.0f, -1.0f), probeTopZ + 0.2f, ignoreObjectId);
    if (!top.hit || top.normal.z < 0.7f) return false;
    const float h = top.position.z - feetPos.z;
    if (h < 0.38f || h > maxJumpHeight) return false; // lower steps are walked up (step-up 0.35 m)

    // 3. Room to stand on it: nothing right above the landing spot, and the path over the edge is free
    const RaycastHit headroom = physics.RaycastScene(scene, top.position + glm::vec3(0.0f, 0.0f, 0.05f),
                                                     glm::vec3(0.0f, 0.0f, 1.0f), 1.75f, ignoreObjectId);
    if (headroom.hit) return false;
    const RaycastHit overEdge = physics.RaycastScene(scene, feetPos + glm::vec3(0.0f, 0.0f, h + 0.45f), dir,
                                                     shin.distance + 0.6f, ignoreObjectId);
    if (overEdge.hit) return false;

    outLedgeHeight = h;
    return true;
}

} // namespace oge
