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

/// Converts a quaternion to intrinsic XYZ Euler angles matching OGE's localEulerXYZ convention.
glm::vec3 QuaternionToEulerXYZ(const glm::quat& q);

} // namespace oge
