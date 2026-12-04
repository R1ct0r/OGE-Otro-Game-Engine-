#pragma once

#include "scene/scene.hpp"
#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

namespace oge {

/// Runs scripts/<script> in a hidden Blender. blend: file to open first (empty: none). Blocks: call it from a thread.
bool RunBlenderScript(const std::string& script, const std::filesystem::path& blend, const std::vector<std::filesystem::path>& args, int timeoutSeconds, std::string* outError, const std::atomic<bool>* cancel = nullptr);
/// Opens a .blend for the user.
bool OpenInBlender(const std::filesystem::path& blend);

/// Imports a Blender .blend scene (meshes, modifiers, curves, constraints, keyframes, #frame/x drivers)
/// using the local Blender installation bridge.
bool ImportBlendScene(const std::string& blendFilePath, Scene& outScene, std::string* outError = nullptr);

} // namespace oge
