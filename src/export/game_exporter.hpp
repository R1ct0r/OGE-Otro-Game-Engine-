#pragma once

#include "runtime/game_pack.hpp"
#include <string>

namespace oge {

/// Packages and compiles the complete game (scene, OGRE/Normal settings, materials,
/// PS2-compressed textures, baked lightmaps, Jolt physics, and standalone runtime)
/// into a single portable Windows .exe executable with zero external dependencies.
bool ExportGameExecutable(
    const std::string& outputExePathUtf8,
    const GameBundle& bundle,
    bool* outCompiledWithMsvc = nullptr,
    std::string* outError = nullptr
);

} // namespace oge
