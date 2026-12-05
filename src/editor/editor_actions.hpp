#pragma once

// Editor operations shared by the editor executable and the self-test executable:
// keyframes, modal G/R/S transforms, face material assignment, GLFW input callbacks,
// light baking and wall-trigger generation.
// Moved verbatim from src/main.cpp during the Step 3 reorganisation (no behaviour change).

#include "editor/app_state.hpp"

namespace oge_editor {

void UpsertKeyframe(oge::SceneObject& obj, oge::AnimTargetProperty prop, int arrayIndex, float frame, float value);

void InsertLightKeyframes(oge::SceneObject& lightObj, float frame);

void ApplyModal3DTransform(GLFWwindow* window, AppState& state, double mouseX, double mouseY);

bool SupportsFreeViewportTransform(const oge::SceneObject& obj);

bool SupportsScaleTransform(const oge::SceneObject& obj);

bool SnapUnlockedTriggerToObjectCenter(AppState& state, uint32_t targetObjId);

void ComputeGizmoAxisAngles(const oge::Camera& cam, int axisIdx, float& outYaw, float& outPitch);

// Camera views: orbit / axis click on the 3D gizmo, and the numpad (true when the key was one of them).
void ApplyNavGizmo(AppState& state, const oge::UIActions& actions);
bool ApplyViewKey(AppState& state, int key, int mods);

bool SupportsUvEdit(oge::ShapeType shape);

void StartModalTransform(GLFWwindow* window, AppState& state, const oge::SceneObject& sel, Transform3DMode mode);

/// Objects whose middle is inside a rectangle of the window (pixels). add: Shift, remove: Ctrl.
int SelectObjectsInBox(AppState& state, GLFWwindow* window, const glm::vec2& a, const glm::vec2& b, bool add, bool remove);
/// A selects everything, Alt + A nothing.
void SelectAllObjects(AppState& state, bool select);

bool SupportsMaterialFaceAssign(oge::ShapeType shape);

int IntersectRayObjectFace(
    const glm::vec3& rayOrigin,
    const glm::vec3& rayDir,
    const oge::Scene& scene,
    const oge::SceneObject& obj,
    std::vector<oge::MeshVertex>* outTris = nullptr
);

void ApplyFaceSelectionBrush(
    AppState& state,
    const std::vector<oge::MeshVertex>& tris,
    int triIdx,
    bool addFlag
);

void AssignMaterialSlotToSelectedFaces(AppState& state, int slotIdx);

bool SegmentIntersectsRect2D(const glm::vec2& p0, const glm::vec2& p1, const glm::vec2& rMin, const glm::vec2& rMax);

int SelectFacesInBox(
    AppState& state,
    GLFWwindow* window,
    const glm::vec2& boxStartWin,
    const glm::vec2& boxEndWin,
    bool ctrlHeld,
    bool shiftHeld
);

std::string CreateLocalizedSoundForVideoMaterial(
    AppState& state,
    uint32_t targetMatId,
    const std::string& videoPath,
    const std::string& displayName
);

void KeyCallback(GLFWwindow* window, int key, int /*scancode*/, int action, int mods);

void ScrollCallback(GLFWwindow* window, double /*xoffset*/, double yoffset);

// Files dropped on the window (addon .zip files); handled next frame by HandleAddonActions.
void DropCallback(GLFWwindow* window, int count, const char** paths);

void MouseButtonCallback(GLFWwindow* window, int button, int action, int /*mods*/);

void CursorPosCallback(GLFWwindow* window, double xpos, double ypos);

void SyncBakedLightsAtFrame(AppState& state, float frame);

bool IsBakeProtectedObject(const oge::SceneObject& obj);

bool HasAnyNonBaseSurfaceNode(const oge::OgreMaterialGraph& g);

bool IsMaterialBakeableBase(const oge::OgreMaterialLibrary& materials, uint32_t materialId);

void RunBakeLights(AppState& state, uint32_t materialId);

void RunBakeAllSceneLights(AppState& state);

oge::MeshAsset BuildWallTriggerProxyMeshAsset(const oge::MeshAsset& src, uint32_t newAssetId);

bool AssignWallTriggerToMeshInScene(
    oge::Scene& scene,
    uint32_t materialId,
    uint32_t targetObjId,
    uint32_t& outTriggerId
);

} // namespace oge_editor
