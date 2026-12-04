#pragma once

// Per-frame handling of editor UI actions, split by theme. main() calls them in this order.

#include "editor/editor_actions.hpp"

#include <filesystem>
#include <string>

namespace oge_editor {

// Background jobs, .blend sync, timeline, render mode, material editor and lights.
void HandleGeneralActions(GLFWwindow* window, AppState& state, const oge::UIActions& actions, float dt, double& lastTime);
// Grass, FEGO fluids, BOGE destructibles, triggers, water volumes, GodRays and the nav gizmo.
void HandleWorldObjectActions(GLFWwindow* window, AppState& state, const oge::UIActions& actions, float dt, double& lastTime);
// Playable character / NPC companion import, physics and third-person camera.
void HandleCharacterActions(GLFWwindow* window, AppState& state, const oge::UIActions& actions, float dt, double& lastTime);
// Audio sources, outliner selection, gravity and physics rebuilds.
void HandleAudioAndPhysicsActions(GLFWwindow* window, AppState& state, const oge::UIActions& actions, float dt, double& lastTime);
// Textures, environment image, light baking, video materials and the materials manager.
void HandleMaterialActions(GLFWwindow* window, AppState& state, const oge::UIActions& actions, float dt, double& lastTime);
// Save / open project, import .blend and export game.
void HandleProjectActions(GLFWwindow* window, AppState& state, const oge::UIActions& actions, float dt, double& lastTime);

// Addons: .zip dropped on the window (install), asset library drops and finished downloads.
void HandleAddonActions(GLFWwindow* window, AppState& state, const oge::UIActions& actions, float dt, double& lastTime);
// Scans <OGE>/addons and starts the installed ones (call once after the UI is initialized).
void InitAddons(AppState& state);
// Stops addon worker threads and frees their GPU resources (call before the GL context goes away).
void ShutdownAddons(AppState& state);
// "<folder of the .oge>/textures_<project name>"
std::filesystem::path ProjectTexturesDir(const std::string& ogeFilePathUtf8);
// Copies asset-library textures used by the project into its textures_<project> folder. Returns files linked.
int SyncAssetLibraryTexturesToProject(AppState& state, const std::string& ogeFilePathUtf8);

// Runs all the handlers above in their original order.
inline void HandleUiActions(GLFWwindow* window, AppState& state, const oge::UIActions& actions, float dt, double& lastTime) {
    HandleGeneralActions(window, state, actions, dt, lastTime);
    HandleWorldObjectActions(window, state, actions, dt, lastTime);
    HandleCharacterActions(window, state, actions, dt, lastTime);
    HandleAudioAndPhysicsActions(window, state, actions, dt, lastTime);
    HandleMaterialActions(window, state, actions, dt, lastTime);
    HandleAddonActions(window, state, actions, dt, lastTime);
    HandleProjectActions(window, state, actions, dt, lastTime);
}

} // namespace oge_editor
