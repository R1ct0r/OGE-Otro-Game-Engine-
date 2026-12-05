// GLFW keyboard / mouse / scroll callbacks for the editor viewport.
// Moved verbatim from src/main.cpp during the Step 3 reorganisation (no behaviour change).

#include "editor/editor_actions.hpp"

#include "animation/scene_evaluator.hpp"
#include "audio/audio_engine.hpp"
#include "character/fbx_importer.hpp"
#include "core/file_dialog.hpp"
#include "core/gl_loader.hpp"
#include "core/paths.hpp"
#include "environment/env_systems.hpp"
#include "export/game_exporter.hpp"
#include "import/blend_importer.hpp"
#include "material/light_baker.hpp"
#include "material/ogre_material.hpp"
#include "material/texture_manager.hpp"
#include "physics/boge_world.hpp"
#include "physics/fego_fluid.hpp"
#include "physics/physics_world.hpp"
#include "render/renderer.hpp"
#include "runtime/game_pack.hpp"
#include "runtime/game_runner.hpp"
#include "scene/camera.hpp"
#include "scene/uv_projection.hpp"
#include "scene/demo_scene.hpp"
#include "scene/oge_format.hpp"
#include "scene/scene.hpp"
#include "tests/test_report.hpp"
#include "ui/editor_ui.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace oge_editor {

namespace {

/// Blender-style Cube Projection for the selected object (UV mode + U).
/// Meshes: writes per-face UVs into the mesh data (shared by linked duplicates, as in Blender).
/// Primitives: their built-in mapping already is the size-2 cube projection, so only the manual UV
/// adjustment (G/R/S of the UV mode) is reset. Undo (Ctrl+Z) restores the previous UVs.
void ApplyCubeProjectionToSelection(AppState& state) {
    oge::SceneObject* sel = state.scene.FindById(state.selectedObjectId);
    if (!sel || !SupportsUvEdit(sel->shape)) {
        state.statusMessage = "Proyeccion Cubica: selecciona un objeto con malla o primitiva";
        state.statusIsError = true;
        return;
    }
    std::vector<uint32_t> assetIds;
    if (sel->shape == oge::ShapeType::Mesh) {
        if (sel->meshAssetId != 0) assetIds.push_back(sel->meshAssetId);
        for (const auto& mf : sel->meshFrames) {
            if (mf.meshAssetId != 0 && std::find(assetIds.begin(), assetIds.end(), mf.meshAssetId) == assetIds.end()) {
                assetIds.push_back(mf.meshAssetId);
            }
        }
    }
    state.PushCurrentUndoSnapshot("Proyeccion Cubica (U)", !assetIds.empty());
    size_t faces = 0;
    for (uint32_t id : assetIds) {
        for (auto& asset : state.scene.meshAssets) {
            if (asset.id == id && asset.vertices.size() >= 3) {
                oge::CubeProjectMeshUvs(asset);
                faces += asset.vertices.size() / 3;
            }
        }
    }
    sel->uvOffset = glm::vec2(0.0f);
    sel->uvScale = glm::vec2(1.0f);
    sel->uvRotationRad = 0.0f;
    if (faces > 0) {
        state.renderer.UploadSceneAssets(state.scene);
        state.statusMessage = "Proyeccion Cubica aplicada a " + sel->name + " (" + std::to_string(faces) +
                              " caras). Ctrl+Z para deshacer";
    } else {
        state.statusMessage = "Proyeccion Cubica: UVs de " + sel->name + " restablecidas (las primitivas ya usan proyeccion cubica)";
    }
    state.statusIsError = false;
}

} // namespace

void KeyCallback(GLFWwindow* window, int key, int /*scancode*/, int action, int mods) {
    auto* state = static_cast<AppState*>(glfwGetWindowUserPointer(window));
    if (!state || action != GLFW_PRESS) return;

    // Play Mode keys take priority while playing (Escape exits back to Editor)
    if (state->playMode) {
        if (key == GLFW_KEY_ESCAPE) {
            state->ExitPlayMode();
        } else if (key == GLFW_KEY_SPACE && state->scene.characterAssets.empty()) {
            state->scene.timeline.isPlaying = !state->scene.timeline.isPlaying;
        }
        return;
    }

    // Typing in a text field (material or object names, search boxes, numeric fields...): every key
    // belongs to the field. Editor shortcuts (P = Modo Prueba, Shift+A menus, Shift+S, G/R/S, Q, H, I,
    // Supr, Espacio...) must never fire while writing. Only Ctrl+S keeps saving the project.
    if (state->ui.WantCaptureKeyboard()) {
        if (key == GLFW_KEY_S && (mods & GLFW_MOD_CONTROL) != 0 && !state->cinematicEditor.Editing()) {
            state->requestSaveProject = true;
        }
        return;
    }

    // Cinematics creation mode: it owns the keyboard while open
    if (state->cinematicEditor.Open()) {
        state->cinematicEditor.OnKey(*state, key, mods);
        return;
    }

    // Grass Paint Mode: Enter exits back to full scene cleanly
    if (state->grassPaintObjectId != 0) {
        if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER || key == GLFW_KEY_ESCAPE) {
            state->grassPaintObjectId = 0;
            state->grassBrushHoverValid = false;
            state->statusMessage = "Pintado de zonas de pasto finalizado";
            state->statusIsError = false;
            return;
        }
        if (key == GLFW_KEY_Z && (mods & GLFW_MOD_CONTROL) != 0) {
            state->PerformUndo();
            return;
        }
        return;
    }

    // Material Assigner Mode (Q): isolate object, select faces with drag/Shift/Ctrl, press 1-9 to assign slot, Q to exit
    if (state->materialAssignObjectId != 0) {
        if (key == GLFW_KEY_Q || key == GLFW_KEY_ESCAPE) {
            state->ClearMaterialAssignMode();
            state->statusMessage = "Asignador de Materiales cerrado";
            state->statusIsError = false;
            return;
        }
        if (key == GLFW_KEY_Z && (mods & GLFW_MOD_CONTROL) != 0) {
            state->PerformUndo();
            return;
        }
        if (key == GLFW_KEY_A && (mods & GLFW_MOD_CONTROL) == 0 && !state->ui.WantCaptureKeyboard()) {
            const size_t nFaces = state->materialAssignSelectedFaces.size();
            if (nFaces > 0) {
                bool allSel = true;
                for (uint8_t v : state->materialAssignSelectedFaces) {
                    if (v == 0) { allSel = false; break; }
                }
                std::fill(
                    state->materialAssignSelectedFaces.begin(),
                    state->materialAssignSelectedFaces.end(),
                    static_cast<uint8_t>(allSel ? 0 : 1)
                );
            }
            return;
        }
        if (!state->ui.WantCaptureKeyboard() && !state->ui.IsMouseOverNodeEditor()) {
            int digitSlot = -1;
            if (key >= GLFW_KEY_1 && key <= GLFW_KEY_9) digitSlot = key - GLFW_KEY_1;
            else if (key >= GLFW_KEY_KP_1 && key <= GLFW_KEY_KP_9) digitSlot = key - GLFW_KEY_KP_1;
            if (digitSlot >= 0) {
                AssignMaterialSlotToSelectedFaces(*state, digitSlot);
                return;
            }
        }
        return;
    }

    if (state->audioEyedropperSourceId != 0 && key == GLFW_KEY_ESCAPE) {
        state->audioEyedropperSourceId = 0;
        glfwSetCursor(window, nullptr);
        state->statusMessage = "Cuentagotas de Audio cancelado";
        state->statusIsError = false;
        return;
    }

    // Modal 3D transform keys take priority while active
    if (state->transformMode != Transform3DMode::None) {
        double mx = 0.0, my = 0.0;
        glfwGetCursorPos(window, &mx, &my);
        if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) {
            state->ConfirmTransform();
            return;
        }
        if (key == GLFW_KEY_ESCAPE) {
            state->CancelTransform();
            return;
        }
        if (key == GLFW_KEY_X) {
            state->transformAxis = (state->transformAxis == 0) ? -1 : 0;
            ApplyModal3DTransform(window, *state, mx, my);
            return;
        }
        if (key == GLFW_KEY_Y) {
            state->transformAxis = (state->transformAxis == 1) ? -1 : 1;
            ApplyModal3DTransform(window, *state, mx, my);
            return;
        }
        if (key == GLFW_KEY_Z) {
            state->transformAxis = (state->transformAxis == 2) ? -1 : 2;
            ApplyModal3DTransform(window, *state, mx, my);
            return;
        }
    }

    if (key == GLFW_KEY_C && mods == 0 && !state->ui.IsMouseOverNodeEditor()) {
        state->cinematicEditor.OpenMenu(*state);
        return;
    }

    if (key == GLFW_KEY_Z && (mods & GLFW_MOD_CONTROL) != 0) {
        if (!state->ui.WantCaptureKeyboard()) {
            state->PerformUndo();
        }
        return;
    }

    if (key == GLFW_KEY_S && (mods & GLFW_MOD_CONTROL) != 0) {
        state->requestSaveProject = true;
        return;
    }

    if (key == GLFW_KEY_T && (mods & GLFW_MOD_CONTROL) != 0) {
        if (state->materialEditorOpen) {
            state->requestNodeTextures = true;
        }
        return;
    }

    if (key == GLFW_KEY_TAB && (mods & GLFW_MOD_CONTROL) == 0) {
        if (!state->ui.IsMouseOverNodeEditor() && !state->ui.WantCaptureKeyboard()) {
            if (!state->uvEditMode) {
                const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId);
                if (sel && SupportsUvEdit(sel->shape)) {
                    state->CancelTransform();
                    state->uvEditMode = true;
                    state->statusMessage = "Modo Ajuste de UV activo (G: Mover | R: Rotar | S: Escalar | U: Proyeccion Cubica | Tab: Salir)";
                    state->statusIsError = false;
                } else {
                    state->statusMessage = "Selecciona un objeto con malla o primitiva para ajustar sus UVs";
                    state->statusIsError = true;
                }
            } else {
                if (state->transformMode != Transform3DMode::None) {
                    state->ConfirmTransform();
                }
                state->uvEditMode = false;
                state->statusMessage = "Modo Ajuste de UV cerrado";
                state->statusIsError = false;
            }
        }
        return;
    }

    // U inside the UV mode (Tab): Blender "Cube Projection" unwrap of the selected object
    if (key == GLFW_KEY_U && mods == 0 && state->uvEditMode) {
        if (!state->ui.IsMouseOverNodeEditor() && !state->ui.WantCaptureKeyboard() &&
            state->transformMode == Transform3DMode::None) {
            ApplyCubeProjectionToSelection(*state);
        }
        return;
    }

    if (key == GLFW_KEY_DELETE && (mods & GLFW_MOD_CONTROL) == 0) {
        if (!state->ui.IsMouseOverNodeEditor() && !state->ui.WantCaptureKeyboard() &&
            state->transformMode == Transform3DMode::None && !state->uvEditMode) {
            state->DeleteSelectedRemovableObject();
        }
        return;
    }

    // A: select everything, Alt + A: nothing (as in Blender)
    if (key == GLFW_KEY_A && (mods & (GLFW_MOD_SHIFT | GLFW_MOD_CONTROL)) == 0) {
        if (!state->playMode && !state->ui.IsMouseOverNodeEditor() && !state->ui.WantCaptureKeyboard() &&
            state->transformMode == Transform3DMode::None && !state->uvEditMode && state->grassPaintObjectId == 0) {
            SelectAllObjects(*state, (mods & GLFW_MOD_ALT) == 0);
            const size_t n = state->SelectedObjectIds().size();
            state->statusMessage = n > 0 ? std::to_string(n) + " objetos seleccionados (G: Mover | R: Rotar | S: Escalar)" : "Nada seleccionado";
            state->statusIsError = false;
        }
        return;
    }

    if (key == GLFW_KEY_A && (mods & GLFW_MOD_SHIFT) != 0 && (mods & GLFW_MOD_CONTROL) == 0) {
        if (state->materialEditorOpen && state->ui.IsMouseOverNodeEditor()) {
            state->requestNodeAddMenu = true;
        } else {
            state->requestContextMenu = true;
        }
        return;
    }

    if (key == GLFW_KEY_S && (mods & GLFW_MOD_SHIFT) != 0 && (mods & GLFW_MOD_CONTROL) == 0) {
        SnapUnlockedTriggerToObjectCenter(*state, state->selectedObjectId);
        return;
    }

    if (key == GLFW_KEY_G && (mods & GLFW_MOD_CONTROL) == 0) {
        if (state->materialEditorOpen && state->ui.IsMouseOverNodeEditor()) {
            state->PushCurrentUndoSnapshot("Mover Nodo OGRE");
            state->ui.TriggerNodeGrab(state->materials, state->ActiveMaterialId());
            return;
        }
        if (const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
            if (state->uvEditMode ? SupportsUvEdit(sel->shape) : SupportsFreeViewportTransform(*sel)) {
                StartModalTransform(window, *state, *sel, Transform3DMode::Grab);
            }
        }
        return;
    }

    if (key == GLFW_KEY_R && (mods & GLFW_MOD_CONTROL) == 0) {
        if (!state->ui.IsMouseOverNodeEditor()) {
            if (const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
                if (state->uvEditMode ? SupportsUvEdit(sel->shape) : SupportsFreeViewportTransform(*sel)) {
                    StartModalTransform(window, *state, *sel, Transform3DMode::Rotate);
                }
            }
        }
        return;
    }

    if (key == GLFW_KEY_S && (mods & GLFW_MOD_CONTROL) == 0 && (mods & GLFW_MOD_SHIFT) == 0) {
        if (!state->ui.IsMouseOverNodeEditor()) {
            if (const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
                bool anyScales = false; // Several selected: enough that one of them can grow
                for (uint32_t id : state->SelectedObjectIds()) {
                    if (const oge::SceneObject* o = state->scene.FindById(id)) anyScales |= SupportsScaleTransform(*o);
                }
                if (state->uvEditMode ? SupportsUvEdit(sel->shape) : anyScales) {
                    StartModalTransform(window, *state, *sel, Transform3DMode::Scale);
                }
            }
        }
        return;
    }

    if (key == GLFW_KEY_Q && (mods & GLFW_MOD_CONTROL) == 0 && (mods & GLFW_MOD_SHIFT) == 0) {
        if (!state->ui.IsMouseOverNodeEditor() && !state->ui.WantCaptureKeyboard()) {
            const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId);
            if (sel && SupportsMaterialFaceAssign(sel->shape) && sel->instanceFrames.empty()) {
                std::vector<oge::MeshVertex> tris;
                oge::BuildObjectLocalTriangles(state->scene, *sel, tris);
                if (tris.size() >= 3) {
                    state->CancelTransform();
                    state->uvEditMode = false;
                    state->grassPaintObjectId = 0;
                    state->grassBrushHoverValid = false;
                    state->materialAssignObjectId = sel->id;
                    state->materialAssignSelectedFaces.assign(tris.size() / 3, 0);
                    state->materialAssignHoverFace = -1;
                    state->materialAssignDragging = false;
                    state->materialAssignDragMode = AppState::MatAssignDragMode::None;
                    state->statusMessage = "Asignador de Materiales activo: Arrastra caras (Shift: + | Ctrl: -), 1-9: Slot, Q: Salir";
                    state->statusIsError = false;
                } else {
                    state->statusMessage = "El objeto seleccionado no tiene geometria de caras asignable";
                    state->statusIsError = true;
                }
            } else {
                state->statusMessage = "Selecciona un objeto 3D (malla o primitiva) para entrar al Asignador de Materiales";
                state->statusIsError = true;
            }
        }
        return;
    }

    if (key == GLFW_KEY_H && (mods & GLFW_MOD_CONTROL) == 0 && (mods & GLFW_MOD_SHIFT) == 0) {
        if (!state->ui.IsMouseOverNodeEditor() && !state->ui.WantCaptureKeyboard()) {
            state->wireframeMode = !state->wireframeMode;
            state->statusMessage = state->wireframeMode
                ? "Vista Wireframe activa (H para volver a vista normal)"
                : "Vista normal restaurada";
            state->statusIsError = false;
        }
        return;
    }

    if (key == GLFW_KEY_I && (mods & GLFW_MOD_CONTROL) == 0 && !state->ui.IsMouseOverNodeEditor()) {
        if (oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
            if (sel->shape == oge::ShapeType::Light) {
                state->PushCurrentUndoSnapshot("Insertar Keyframe de Luz");
                InsertLightKeyframes(*sel, state->scene.timeline.currentFrame);
                const int fInt = static_cast<int>(std::round(state->scene.timeline.currentFrame));
                state->statusMessage = "Keyframe de luz insertado (frame " + std::to_string(fInt) + ")";
                state->statusIsError = false;
            }
        }
        return;
    }

    if (ApplyViewKey(*state, key, mods)) return;

    if (key == GLFW_KEY_P && (mods & GLFW_MOD_CONTROL) == 0) {
        state->EnterPlayMode();
        return;
    }

    if (key == GLFW_KEY_SPACE) {
        state->scene.timeline.isPlaying = !state->scene.timeline.isPlaying;
    }
}

void DropCallback(GLFWwindow* window, int count, const char** paths) {
    auto* state = static_cast<AppState*>(glfwGetWindowUserPointer(window));
    if (!state || !paths) return;
    for (int i = 0; i < count; ++i) {
        if (paths[i]) state->droppedFiles.emplace_back(paths[i]);
    }
}

void ScrollCallback(GLFWwindow* window, double /*xoffset*/, double yoffset) {
    auto* state = static_cast<AppState*>(glfwGetWindowUserPointer(window));
    if (!state) return;

    if (!state->playMode) {
        double mouseX = 0.0;
        double mouseY = 0.0;
        glfwGetCursorPos(window, &mouseX, &mouseY);
        const bool altHeld =
            glfwGetKey(window, GLFW_KEY_LEFT_ALT) == GLFW_PRESS ||
            glfwGetKey(window, GLFW_KEY_RIGHT_ALT) == GLFW_PRESS;
        if (altHeld && state->ui.IsPointOverInspectorPanel(static_cast<float>(mouseX), static_cast<float>(mouseY))) {
            state->ui.ScrollInspectorTabs(static_cast<float>(yoffset));
            return;
        }
    }

    if (!state->ui.WantCaptureMouse()) {
        state->camera.Zoom(static_cast<float>(yoffset));
    }
}

void MouseButtonCallback(GLFWwindow* window, int button, int action, int /*mods*/) {
    auto* state = static_cast<AppState*>(glfwGetWindowUserPointer(window));
    if (!state) return;

    if (state->playMode) {
        if (button == GLFW_MOUSE_BUTTON_MIDDLE || button == GLFW_MOUSE_BUTTON_RIGHT) {
            if (action == GLFW_PRESS) {
                state->middleDragging = true;
                state->firstDragSample = true;
                glfwGetCursorPos(window, &state->lastMouseX, &state->lastMouseY);
            } else if (action == GLFW_RELEASE) {
                state->middleDragging = false;
            }
        }
        return;
    }

    if (state->cinematicEditor.Open() && state->cinematicEditor.OnMouseButton(*state, button, action == GLFW_PRESS)) return;

    // Handle 3D modal Grab/Rotate confirmation or cancellation first
    if (state->transformMode != Transform3DMode::None && action == GLFW_PRESS) {
        if (button == GLFW_MOUSE_BUTTON_LEFT) {
            state->ConfirmTransform();
            return;
        }
        if (button == GLFW_MOUSE_BUTTON_RIGHT) {
            state->CancelTransform();
            return;
        }
    }

    if (button == GLFW_MOUSE_BUTTON_MIDDLE) {
        if (action == GLFW_PRESS && !state->ui.WantCaptureMouse()) {
            state->middleDragging = true;
            state->firstDragSample = true;
            glfwGetCursorPos(window, &state->lastMouseX, &state->lastMouseY);
        } else if (action == GLFW_RELEASE) {
            state->middleDragging = false;
        }
        return;
    }

    if (state->grassPaintObjectId != 0) {
        if ((button == GLFW_MOUSE_BUTTON_LEFT || button == GLFW_MOUSE_BUTTON_RIGHT) &&
            action == GLFW_PRESS && !state->ui.WantCaptureMouse()) {
            state->PushCurrentUndoSnapshot("Pintar Zonas de Pasto");
        }
        return;
    }

    if (state->materialAssignObjectId != 0 && button == GLFW_MOUSE_BUTTON_LEFT) {
        if (action == GLFW_RELEASE) {
            if (state->materialAssignDragging) {
                const bool ctrlHeld =
                    glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                    glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS;
                const bool shiftHeld =
                    glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
                    glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;
                double mouseX = 0.0, mouseY = 0.0;
                glfwGetCursorPos(window, &mouseX, &mouseY);
                state->matAssignBoxEnd = glm::vec2(static_cast<float>(mouseX), static_cast<float>(mouseY));
                const float dragDist = glm::length(state->matAssignBoxEnd - state->matAssignBoxStart);
                if (dragDist >= 5.0f) {
                    SelectFacesInBox(
                        *state,
                        window,
                        state->matAssignBoxStart,
                        state->matAssignBoxEnd,
                        ctrlHeld,
                        shiftHeld
                    );
                } else {
                    if (const oge::SceneObject* sel = state->scene.FindById(state->materialAssignObjectId)) {
                        int winW = 0, winH = 0;
                        glfwGetWindowSize(window, &winW, &winH);
                        const int vpStartX = state->materialEditorOpen ? (winW / 2) : 0;
                        const int vpWinW = winW - vpStartX;
                        if (mouseX >= static_cast<double>(vpStartX) && vpWinW > 0 && winH > 0) {
                            glm::vec3 rayO{}, rayD{};
                            state->camera.ScreenToRay(
                                static_cast<float>(mouseX - vpStartX), static_cast<float>(mouseY),
                                static_cast<float>(vpWinW), static_cast<float>(winH),
                                rayO, rayD
                            );
                            std::vector<oge::MeshVertex> tris;
                            const int hitTri = IntersectRayObjectFace(rayO, rayD, state->scene, *sel, &tris);
                            state->materialAssignHoverFace = hitTri;
                            if (!ctrlHeld && !shiftHeld) {
                                std::fill(
                                    state->materialAssignSelectedFaces.begin(),
                                    state->materialAssignSelectedFaces.end(),
                                    static_cast<uint8_t>(0)
                                );
                            }
                            if (hitTri >= 0) {
                                ApplyFaceSelectionBrush(*state, tris, hitTri, !ctrlHeld);
                            }
                        }
                    }
                }
            }
            state->materialAssignDragging = false;
            state->matAssignBoxSelecting = false;
            state->materialAssignDragMode = AppState::MatAssignDragMode::None;
            return;
        }
        if (action == GLFW_PRESS) {
            if (state->ui.WantCaptureMouse()) return;
            const oge::SceneObject* sel = state->scene.FindById(state->materialAssignObjectId);
            if (!sel) {
                state->ClearMaterialAssignMode();
                return;
            }
            double mouseX = 0.0, mouseY = 0.0;
            glfwGetCursorPos(window, &mouseX, &mouseY);
            state->materialAssignDragging = true;
            state->matAssignBoxSelecting = false;
            state->matAssignBoxStart = glm::vec2(static_cast<float>(mouseX), static_cast<float>(mouseY));
            state->matAssignBoxEnd = state->matAssignBoxStart;
            const bool ctrlHeld =
                glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS ||
                glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS;
            state->materialAssignDragMode = ctrlHeld ? AppState::MatAssignDragMode::Remove : AppState::MatAssignDragMode::Add;
            return;
        }
    }

    if (button == GLFW_MOUSE_BUTTON_RIGHT && action == GLFW_PRESS) {
        if (state->audioEyedropperSourceId != 0) {
            state->audioEyedropperSourceId = 0;
            glfwSetCursor(window, nullptr);
            state->statusMessage = "Cuentagotas de Audio cancelado";
            state->statusIsError = false;
            return;
        }
        // Do not open any context menu when right-clicking on Light objects
        if (const oge::SceneObject* sel = state->scene.FindById(state->selectedObjectId)) {
            if (sel->shape == oge::ShapeType::Light) {
                return;
            }
        }
        if (!state->ui.WantCaptureMouse()) {
            double mouseX = 0.0, mouseY = 0.0;
            glfwGetCursorPos(window, &mouseX, &mouseY);
            int winW = 0, winH = 0;
            glfwGetWindowSize(window, &winW, &winH);
            const int vpStartX = state->materialEditorOpen ? (winW / 2) : 0;
            const int vpWinW = winW - vpStartX;
            if (mouseX >= static_cast<double>(vpStartX) && vpWinW > 0 && winH > 0) {
                glm::vec3 rayOrigin{}, rayDir{};
                state->camera.ScreenToRay(
                    static_cast<float>(mouseX - vpStartX),
                    static_cast<float>(mouseY),
                    static_cast<float>(vpWinW),
                    static_cast<float>(winH),
                    rayOrigin,
                    rayDir
                );
                float closestDist = std::numeric_limits<float>::max();
                const oge::SceneObject* closestObj = nullptr;
                for (const auto& obj : state->scene.objects) {
                    float hitDist = 0.0f;
                    if (oge::IntersectRaySceneObject(rayOrigin, rayDir, state->scene, obj, hitDist)) {
                        if (hitDist < closestDist) {
                            closestDist = hitDist;
                            closestObj = &obj;
                        }
                    }
                }
                if (closestObj && closestObj->shape == oge::ShapeType::Light) {
                    return;
                }
            }
            state->requestContextMenu = true;
        } else if (state->ui.IsContextMenuOpen()) {
            state->requestContextMenu = true;
        }
        return;
    }

    // Box selection: dragging from empty space (Shift adds, Ctrl takes out)
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE && state->boxSelectPending) {
        const bool shiftHeld = glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;
        const bool ctrlHeld = glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS;
        if (state->boxSelecting) {
            SelectObjectsInBox(*state, window, state->boxSelectStart, state->boxSelectEnd, shiftHeld, ctrlHeld);
            const size_t n = state->SelectedObjectIds().size();
            state->statusMessage = n > 1 ? std::to_string(n) + " objetos seleccionados (G: Mover | R: Rotar | S: Escalar)" : (n == 1 ? "1 objeto seleccionado" : "Nada seleccionado");
            state->statusIsError = false;
        } else if (!shiftHeld && !ctrlHeld) {
            state->SelectOnly(0); // A click on nothing deselects, as before
        }
        state->boxSelectPending = false;
        state->boxSelecting = false;
        return;
    }

    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
        if (state->ui.WantCaptureMouse()) {
            return;
        }

        double mouseX = 0.0;
        double mouseY = 0.0;
        glfwGetCursorPos(window, &mouseX, &mouseY);

        int winW = 0;
        int winH = 0;
        glfwGetWindowSize(window, &winW, &winH);

        const int vpStartX = state->materialEditorOpen ? (winW / 2) : 0;
        const int vpWinW = winW - vpStartX;
        if (mouseX < static_cast<double>(vpStartX) || vpWinW <= 0 || winH <= 0) {
            return;
        }

        glm::vec3 rayOrigin{};
        glm::vec3 rayDir{};
        state->camera.ScreenToRay(
            static_cast<float>(mouseX - vpStartX),
            static_cast<float>(mouseY),
            static_cast<float>(vpWinW),
            static_cast<float>(winH),
            rayOrigin,
            rayDir
        );

        // Audio Trigger Eyedropper mode: pick a Box Trigger directly in 3D space
        if (state->audioEyedropperSourceId != 0) {
            float bestTrigDist = std::numeric_limits<float>::max();
            oge::SceneObject* bestTrig = nullptr;
            for (auto& obj : state->scene.objects) {
                if (obj.shape != oge::ShapeType::Trigger) continue;
                float hitDist = 0.0f;
                if (oge::IntersectRaySceneObject(rayOrigin, rayDir, state->scene, obj, hitDist)) {
                    if (hitDist < bestTrigDist) {
                        bestTrigDist = hitDist;
                        bestTrig = &obj;
                    }
                }
            }
            if (bestTrig) {
                if (oge::SceneObject* audObj = state->scene.FindById(state->audioEyedropperSourceId)) {
                    state->PushCurrentUndoSnapshot("Vincular Audio a Box Trigger");
                    audObj->audio.playOnTriggerOnly = true;
                    audObj->audio.linkedTriggerId = bestTrig->id;
                    bestTrig->trigger.action = oge::TriggerActionType::TriggerAudio;
                    bestTrig->trigger.targetAudioObjectId = audObj->id;
                    state->SelectOnly(audObj->id);
                    state->statusMessage = audObj->name + " vinculado a " + bestTrig->name;
                    state->statusIsError = false;
                }
                state->audioEyedropperSourceId = 0;
                glfwSetCursor(window, nullptr);
            } else {
                state->statusMessage = "Haz clic sobre un Box Trigger en 3D (o ESC para cancelar)";
                state->statusIsError = true;
            }
            return;
        }

        struct RayHitCandidate {
            float dist = 0.0f;
            uint32_t id = 0;
        };
        std::vector<RayHitCandidate> hits;
        for (const auto& obj : state->scene.objects) {
            float hitDist = 0.0f;
            if (oge::IntersectRaySceneObject(rayOrigin, rayDir, state->scene, obj, hitDist)) {
                hits.push_back({hitDist, obj.id});
            }
        }
        std::sort(hits.begin(), hits.end(), [](const RayHitCandidate& a, const RayHitCandidate& b) {
            if (std::abs(a.dist - b.dist) > 1e-4f) return a.dist < b.dist;
            return a.id < b.id;
        });

        std::vector<uint32_t> stackIds;
        stackIds.reserve(hits.size());
        for (const auto& h : hits) {
            stackIds.push_back(h.id);
        }

        uint32_t pickedId = 0;
        if (!stackIds.empty()) {
            const double distMoved = std::hypot(mouseX - state->lastPickMouseX, mouseY - state->lastPickMouseY);
            const bool sameSpot = (distMoved <= 6.5);
            if (sameSpot && stackIds == state->lastPickStackIds && stackIds.size() > 1) {
                state->lastPickCycleIndex = (state->lastPickCycleIndex + 1) % stackIds.size();
            } else {
                state->lastPickCycleIndex = 0;
            }
            pickedId = stackIds[state->lastPickCycleIndex];
        } else {
            state->lastPickCycleIndex = 0;
        }
        state->lastPickMouseX = mouseX;
        state->lastPickMouseY = mouseY;
        state->lastPickStackIds = std::move(stackIds);

        const bool shiftPick = glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;
        if (pickedId == 0) { // Empty space: a click deselects, a drag draws a box
            state->boxSelectPending = true;
            state->boxSelecting = false;
            state->boxSelectStart = state->boxSelectEnd = glm::vec2(static_cast<float>(mouseX), static_cast<float>(mouseY));
            return;
        }
        if (shiftPick) state->ToggleSelected(pickedId);
        else state->SelectOnly(pickedId);
        if (const oge::SceneObject* picked = state->scene.FindById(pickedId)) {
            if (picked->shape == oge::ShapeType::Trigger) {
                state->lastActiveTriggerId = picked->id;
            }
        }
    }
}

void CursorPosCallback(GLFWwindow* window, double xpos, double ypos) {
    auto* state = static_cast<AppState*>(glfwGetWindowUserPointer(window));
    if (!state) return;

    if (state->playMode && state->thirdPersonMouseCaptured) {
        if (state->firstDragSample) {
            state->lastMouseX = xpos;
            state->lastMouseY = ypos;
            state->firstDragSample = false;
            return;
        }
        state->playMouseDx += static_cast<float>(xpos - state->lastMouseX);
        state->playMouseDy += static_cast<float>(ypos - state->lastMouseY);
        state->lastMouseX = xpos;
        state->lastMouseY = ypos;
        return;
    }

    if (state->transformMode != Transform3DMode::None) {
        ApplyModal3DTransform(window, *state, xpos, ypos);
        return;
    }

    if (state->boxSelectPending) {
        state->boxSelectEnd = glm::vec2(static_cast<float>(xpos), static_cast<float>(ypos));
        if (glm::length(state->boxSelectEnd - state->boxSelectStart) >= 5.0f) state->boxSelecting = true;
    }

    if (!state->middleDragging) return;

    if (state->firstDragSample) {
        state->lastMouseX = xpos;
        state->lastMouseY = ypos;
        state->firstDragSample = false;
        return;
    }

    const float dx = static_cast<float>(xpos - state->lastMouseX);
    const float dy = static_cast<float>(ypos - state->lastMouseY);
    state->lastMouseX = xpos;
    state->lastMouseY = ypos;

    const bool shiftHeld =
        glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS ||
        glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS;

    if (shiftHeld) {
        state->camera.Pan(dx, dy);
    } else {
        // Auto Perspective: orbiting away from an axis view returns to the perspective camera
        if (state->camera.IsOrthographic() && state->orthoIsAuto) {
            state->camera.SetOrthographic(false);
            state->orthoIsAuto = false;
        }
        state->camTweenToOrtho = false;
        state->camera.Orbit(dx, dy);
    }
}

} // namespace oge_editor
