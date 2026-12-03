#pragma once

#include "scene/scene.hpp"

namespace oge {

/// Builds the technical physics showcase scene in strict Z-up metric coordinates.
Scene CreateTechnicalPhysicsDemoScene();

/// Builds the complete ALS Character + Mixamo + Water Buoyancy + 3rd-Person Camera demo scene.
Scene CreateCharacterAlsDemoScene(const std::string& fbxFolder = "" /* empty = <project>/character_and_animations */);

/// Builds a playable BOGE (NVIDIA Blast) + PEGO Destruction showcase demo scene.
Scene CreateBogeDestructionDemoScene(const std::string& fbxFolder = "" /* empty = <project>/character_and_animations */);

} // namespace oge
