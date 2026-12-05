#pragma once

#include "scene/scene.hpp"
#include <string_view>

namespace oge {

/// Evaluates Blender driver expressions including "#frame/x" (for any number x) and general math.
float EvaluateDriverExpression(std::string_view expression, float frame, bool* outValid = nullptr);

/// Evaluates a single F-Curve channel (Constant, Linear, or Cubic Bezier) at the given frame.
float EvaluateAnimationChannel(const AnimationChannel& channel, float frame);

/// Evaluates all keyframes, #frame/x drivers, parent hierarchies, and native constraints at `frame`.
void EvaluateSceneAtFrame(Scene& scene, float frame);
/// Adds what the object was moved in OGE (G, R, S) to a world matrix.
glm::mat4 ApplyOgeMove(const SceneObject& obj, const glm::mat4& world);

/// Converts a quaternion to intrinsic XYZ Euler angles matching OGE's localEulerXYZ convention.
glm::vec3 QuaternionToEulerXYZ(const glm::quat& q);

/// Builds object-local triangle soup matching OGE's renderer geometry for raycasting & multi-material splitting.
void BuildObjectLocalTriangles(const Scene& scene, const SceneObject& obj, std::vector<MeshVertex>& outTris);

/// Finds an adjacent coplanar triangle forming a quad with `triIdx` (returns SIZE_MAX if none).
size_t FindCoplanarQuadPartnerTriangle(const std::vector<MeshVertex>& tris, size_t triIdx);

} // namespace oge
