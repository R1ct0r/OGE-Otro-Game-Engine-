#pragma once

#include "scene/scene.hpp"
#include <string>

namespace oge {

/// Imports a Blender .blend scene (meshes, modifiers, curves, constraints, keyframes, #frame/x drivers)
/// using the local Blender installation bridge.
bool ImportBlendScene(const std::string& blendFilePath, Scene& outScene, std::string* outError = nullptr);

} // namespace oge
