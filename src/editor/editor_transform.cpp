// Keyframes, modal G/R/S transforms, UV edit, face material assignment and video sound helpers.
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

void UpsertKeyframe(oge::SceneObject& obj, oge::AnimTargetProperty prop, int arrayIndex, float frame, float value) {
    oge::AnimationChannel* targetCh = nullptr;
    for (auto& ch : obj.animationChannels) {
        if (ch.property == prop && ch.arrayIndex == arrayIndex) {
            targetCh = &ch;
            break;
        }
    }
    if (!targetCh) {
        oge::AnimationChannel newCh;
        newCh.property = prop;
        newCh.arrayIndex = arrayIndex;
        obj.animationChannels.push_back(std::move(newCh));
        targetCh = &obj.animationChannels.back();
    }

    for (auto& kp : targetCh->keyframes) {
        if (std::abs(kp.frame - frame) < 0.25f) {
            kp.value = value;
            kp.interpolation = oge::KeyframeInterpolation::Linear;
            return;
        }
    }

    oge::Keyframe kf;
    kf.frame = frame;
    kf.value = value;
    kf.interpolation = oge::KeyframeInterpolation::Linear;
    targetCh->keyframes.push_back(kf);
    std::sort(targetCh->keyframes.begin(), targetCh->keyframes.end(), [](const oge::Keyframe& a, const oge::Keyframe& b) {
        return a.frame < b.frame;
    });
}

void InsertLightKeyframes(oge::SceneObject& lightObj, float frame) {
    const float qFrame = std::round(frame);
    lightObj.hasQuaternionChannels = true;
    const glm::quat q = glm::normalize(lightObj.rotation);

    for (int ax = 0; ax < 3; ++ax) {
        UpsertKeyframe(lightObj, oge::AnimTargetProperty::Location, ax, qFrame, lightObj.position[ax]);
    }
    UpsertKeyframe(lightObj, oge::AnimTargetProperty::RotationQuaternion, 0, qFrame, q.w);
    UpsertKeyframe(lightObj, oge::AnimTargetProperty::RotationQuaternion, 1, qFrame, q.x);
    UpsertKeyframe(lightObj, oge::AnimTargetProperty::RotationQuaternion, 2, qFrame, q.y);
    UpsertKeyframe(lightObj, oge::AnimTargetProperty::RotationQuaternion, 3, qFrame, q.z);
    UpsertKeyframe(lightObj, oge::AnimTargetProperty::LightIntensity, 0, qFrame, lightObj.light.intensity);
}

void ApplyModal3DTransform(GLFWwindow* window, AppState& state, double mouseX, double mouseY) {
    if (state.transformMode == Transform3DMode::None) return;
    oge::SceneObject* obj = state.scene.FindById(state.selectedObjectId);
    if (!obj) {
        state.transformMode = Transform3DMode::None;
        return;
    }

    const float dx = static_cast<float>(mouseX - state.transformStartMouseX);
    const float dy = static_cast<float>(mouseY - state.transformStartMouseY);

    if (state.uvEditMode) {
        if (state.transformMode == Transform3DMode::Grab) {
            const float uvSpeed = 0.0028f;
            obj->uvOffset = state.transformOrigUvOffset;
            if (state.transformAxis == 0) {
                obj->uvOffset.x += dx * uvSpeed;
            } else if (state.transformAxis == 1) {
                obj->uvOffset.y -= dy * uvSpeed;
            } else {
                obj->uvOffset.x += dx * uvSpeed;
                obj->uvOffset.y -= dy * uvSpeed;
            }
        } else if (state.transformMode == Transform3DMode::Rotate) {
            obj->uvRotationRad = state.transformOrigUvRot + (dx - dy) * 0.01f;
        } else if (state.transformMode == Transform3DMode::Scale) {
            const float factor = std::clamp(1.0f + (dx - dy) * 0.0055f, 0.05f, 25.0f);
            obj->uvScale = state.transformOrigUvScale;
            if (state.transformAxis == 0) {
                obj->uvScale.x = std::clamp(state.transformOrigUvScale.x * factor, 0.05f, 25.0f);
            } else if (state.transformAxis == 1) {
                obj->uvScale.y = std::clamp(state.transformOrigUvScale.y * factor, 0.05f, 25.0f);
            } else {
                obj->uvScale = glm::clamp(state.transformOrigUvScale * factor, glm::vec2(0.05f), glm::vec2(25.0f));
            }
        }
        return;
    }

    // Objects: one movement for the whole selection, around the middle of it
    const glm::vec3 pivot = state.transformPivot;
    glm::vec3 move(0.0f);
    glm::quat turn(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3 grow(1.0f);
    if (state.transformMode == Transform3DMode::Grab) {
        const glm::vec3 camPos = state.camera.Position();
        const float dist = std::max(glm::length(pivot - camPos), 1.0f);
        const float speed = dist * 0.0022f;

        // Camera basis that also works looking straight down (top view)
        const glm::vec3 right = state.camera.Right();
        const glm::vec3 up = state.camera.Up();

        if (state.transformAxis < 0) {
            move = right * (dx * speed) + up * (-dy * speed);
        } else {
            glm::vec3 axisDir(0.0f);
            axisDir[state.transformAxis] = 1.0f;

            // Project world axis onto view plane so dragging along its visible direction moves 1:1
            int winW = 1280, winH = 720;
            glfwGetWindowSize(window, &winW, &winH);
            const float aspect = static_cast<float>(state.materialEditorOpen ? winW / 2 : winW) / std::max(static_cast<float>(winH), 1.0f);
            const glm::mat4 vp = state.camera.ProjectionMatrix(aspect) * state.camera.ViewMatrix();
            const glm::vec4 c0 = vp * glm::vec4(pivot, 1.0f);
            const glm::vec4 c1 = vp * glm::vec4(pivot + axisDir, 1.0f);
            glm::vec2 screenAxis(1.0f, 0.0f);
            if (std::abs(c0.w) > 1e-4f && std::abs(c1.w) > 1e-4f) {
                const glm::vec2 p0 = glm::vec2(c0) / c0.w;
                const glm::vec2 p1 = glm::vec2(c1) / c1.w;
                const glm::vec2 diff(p1.x - p0.x, -(p1.y - p0.y));
                if (glm::length(diff) > 1e-4f) screenAxis = glm::normalize(diff);
            }
            const float projDelta = glm::dot(glm::vec2(dx, dy), screenAxis);
            move = axisDir * (projDelta * speed);
        }
    } else if (state.transformMode == Transform3DMode::Rotate) {
        const float angle = (dx - dy) * 0.012f;
        glm::vec3 axis = glm::normalize(pivot - state.camera.Position());
        if (state.transformAxis >= 0 && state.transformAxis <= 2) {
            axis = glm::vec3(0.0f);
            axis[state.transformAxis] = 1.0f;
        }
        turn = glm::angleAxis(angle, axis);
    } else if (state.transformMode == Transform3DMode::Scale) {
        const float factor = std::clamp(1.0f + (dx - dy) * 0.0065f, 0.1f, 20.0f);
        if (state.transformAxis >= 0 && state.transformAxis <= 2) grow[state.transformAxis] = factor;
        else grow = glm::vec3(factor);
    }

    bool reevaluate = false;
    for (const AppState::TransformItem& item : state.transformItems) {
        oge::SceneObject* o = state.scene.FindById(item.id);
        if (!o) continue;
        const glm::vec3 pos = pivot + turn * (grow * (item.pos - pivot)) + move;
        const glm::quat rot = glm::normalize(turn * item.rot);
        glm::vec3 scale = item.scale;
        if (item.canScale) {
            const bool classic = o->shape == oge::ShapeType::Trigger || o->shape == oge::ShapeType::GodRay || o->shape == oge::ShapeType::Fluid ||
                                 o->pegoType == oge::PegoPhysicsType::WaterVolume; // Kept as they always were
            scale = classic ? glm::clamp(item.scale * grow, glm::vec3(0.1f), glm::vec3(20.0f))
                            : glm::clamp(item.scale * grow, glm::vec3(0.001f), glm::vec3(1000.0f));
        }
        const glm::vec3 scaleChange = scale / glm::max(item.scale, glm::vec3(1e-6f));
        if (item.live) { // Animation or a parent decides its place: only the move made in OGE changes
            o->ogeMoved = true;
            o->ogeMoveBaked = false;
            o->ogeMovePos = item.movePos + (pos - item.pos);
            o->ogeMoveRot = glm::normalize(turn * item.moveRot);
            o->ogeMoveScale = item.moveScale * scaleChange;
            reevaluate = true;
            continue;
        }
        o->position = o->initialPosition = o->localPosition = pos;
        o->rotation = o->initialRotation = o->localRotation = rot;
        o->scale = o->localScale = scale;
        o->localEulerXYZ = oge::QuaternionToEulerXYZ(rot);
        bool hasEulerAnim = false;
        for (const auto& ch : o->animationChannels) {
            if (ch.property == oge::AnimTargetProperty::RotationEuler) hasEulerAnim = true;
        }
        o->hasQuaternionChannels = item.quatChannels || !hasEulerAnim;
        if (o->fromBlendSource) { // Remembered, so that the next sync from Blender keeps it
            o->ogeMoved = true;
            o->ogeMoveBaked = true;
            o->ogeMovePos = item.movePos + (pos - item.pos);
            o->ogeMoveRot = glm::normalize(turn * item.moveRot);
            o->ogeMoveScale = item.moveScale * scaleChange;
        }
    }
    if (reevaluate) oge::EvaluateSceneAtFrame(state.scene, state.scene.timeline.currentFrame);
}

bool SupportsFreeViewportTransform(const oge::SceneObject& obj) {
    (void)obj; // Every object can be moved and turned, also the meshes that come from Blender
    return true;
}

bool SupportsScaleTransform(const oge::SceneObject& obj) {
    return obj.shape != oge::ShapeType::Light &&
           obj.shape != oge::ShapeType::Audio &&
           obj.shape != oge::ShapeType::Character &&
           obj.shape != oge::ShapeType::Npc;
}

bool SnapUnlockedTriggerToObjectCenter(AppState& state, uint32_t targetObjId) {
    const oge::SceneObject* sel = state.scene.FindById(targetObjId);
    if (!sel) return false;

    oge::SceneObject* trig = state.scene.FindById(state.lastActiveTriggerId);
    if (!trig || trig->shape != oge::ShapeType::Trigger || trig->trigger.lockedToObject) {
        trig = nullptr;
        for (auto it = state.scene.objects.rbegin(); it != state.scene.objects.rend(); ++it) {
            if (it->shape == oge::ShapeType::Trigger && !it->trigger.lockedToObject) {
                trig = &(*it);
                break;
            }
        }
    }

    if (!trig) {
        bool anyTrigger = false;
        for (const auto& o : state.scene.objects) {
            if (o.shape == oge::ShapeType::Trigger) {
                anyTrigger = true;
                break;
            }
        }
        state.statusMessage = anyTrigger
            ? "Todos los Triggers existentes estan fijados a un objeto; agrega un nuevo Trigger para moverlo con Shift+S"
            : "No hay Trigger en la escena (agregalo con Shift+A o clic derecho)";
        state.statusIsError = true;
        return false;
    }

    state.PushCurrentUndoSnapshot("Mover Trigger al Centro de Masa");
    const glm::vec3 comWorld = oge::ComputeObjectCenterOfMassWorld(state.scene, *sel);
    trig->position = comWorld;
    trig->initialPosition = comWorld;
    trig->localPosition = comWorld;
    state.lastActiveTriggerId = trig->id;
    state.physics.BuildFromScene(state.scene);
    state.statusMessage = trig->name + " movido al centro de masa de " + sel->name;
    state.statusIsError = false;
    return true;
}

void ComputeGizmoAxisAngles(const oge::Camera& cam, int axisIdx, float& outYaw, float& outPitch) {
    constexpr float kPi = 3.14159265359f;
    constexpr float kHalfPi = 1.57079632679f;
    constexpr float kTopPitch = 1.57079632679f; // Exactly straight down/up (orthographic top view)

    auto wrapDiff = [&](float a, float b) -> float {
        float d = a - b;
        while (d > kPi) d -= 2.0f * kPi;
        while (d < -kPi) d += 2.0f * kPi;
        return std::abs(d);
    };
    auto isAlreadyAligned = [&](float y, float p) -> bool {
        return wrapDiff(cam.Yaw(), y) < 0.04f && std::abs(cam.Pitch() - p) < 0.04f;
    };

    switch (axisIdx) {
    case 0: // +X (or toggle to -X if already looking from +X)
        if (isAlreadyAligned(0.0f, 0.0f)) { outYaw = kPi; outPitch = 0.0f; }
        else { outYaw = 0.0f; outPitch = 0.0f; }
        break;
    case 1: // -X
        outYaw = kPi; outPitch = 0.0f;
        break;
    case 2: // +Y (or toggle to -Y)
        if (isAlreadyAligned(kHalfPi, 0.0f)) { outYaw = -kHalfPi; outPitch = 0.0f; }
        else { outYaw = kHalfPi; outPitch = 0.0f; }
        break;
    case 3: // -Y (Front)
        outYaw = -kHalfPi; outPitch = 0.0f;
        break;
    case 4: // +Z (Top cenital; toggle to -Z if already top)
        if (isAlreadyAligned(-kHalfPi, kTopPitch)) { outYaw = -kHalfPi; outPitch = -kTopPitch; }
        else { outYaw = -kHalfPi; outPitch = kTopPitch; }
        break;
    case 5: // -Z (Bottom cenital)
        outYaw = -kHalfPi; outPitch = -kTopPitch;
        break;
    default:
        outYaw = cam.Yaw();
        outPitch = cam.Pitch();
        break;
    }
}

void ApplyNavGizmo(AppState& state, const oge::UIActions& actions) {
    if (glm::length(actions.gizmoOrbitDelta) > 1e-4f) {
        state.camTweenActive = false;
        state.camTweenToOrtho = false;
        if (state.camera.IsOrthographic() && state.orthoIsAuto) {
            state.camera.SetOrthographic(false);
            state.orthoIsAuto = false;
        }
        state.camera.Orbit(actions.gizmoOrbitDelta.x, actions.gizmoOrbitDelta.y);
    }
    if (actions.gizmoSnapAxis >= 0) {
        float ty = state.camera.Yaw();
        float tp = state.camera.Pitch();
        ComputeGizmoAxisAngles(state.camera, actions.gizmoSnapAxis, ty, tp);
        state.camTweenStartYaw = state.camera.Yaw();
        state.camTweenStartPitch = state.camera.Pitch();
        state.camTweenTargetYaw = ty;
        state.camTweenTargetPitch = tp;
        state.camTweenTime = 0.0f;
        state.camTweenActive = true;
        state.camTweenToOrtho = true;
    }
}

bool ApplyViewKey(AppState& state, int key, int mods) {
    // Blender numpad views: 1 Frontal, 3 Derecha, 7 Superior (Ctrl = opuesta), 5 Perspectiva/Ortografica
    if (key == GLFW_KEY_KP_5) {
        const bool toOrtho = !state.camera.IsOrthographic();
        state.camera.SetOrthographic(toOrtho);
        state.orthoIsAuto = false;
        state.camTweenToOrtho = false;
        state.statusMessage = toOrtho ? "Vista Ortografica (Num 5 para volver a Perspectiva)" : "Vista en Perspectiva";
        state.statusIsError = false;
        return true;
    }
    if (key == GLFW_KEY_KP_1 || key == GLFW_KEY_KP_3 || key == GLFW_KEY_KP_7) {
        constexpr float kPi = 3.14159265359f;
        constexpr float kHalfPi = 1.57079632679f;
        const bool opposite = (mods & GLFW_MOD_CONTROL) != 0;
        float ty = state.camera.Yaw();
        float tp = 0.0f;
        if (key == GLFW_KEY_KP_1) ty = opposite ? kHalfPi : -kHalfPi;     // Frontal / Posterior
        else if (key == GLFW_KEY_KP_3) ty = opposite ? kPi : 0.0f;        // Derecha / Izquierda
        else { ty = -kHalfPi; tp = opposite ? -kHalfPi : kHalfPi; }       // Superior / Inferior
        state.camTweenStartYaw = state.camera.Yaw();
        state.camTweenStartPitch = state.camera.Pitch();
        state.camTweenTargetYaw = ty;
        state.camTweenTargetPitch = tp;
        state.camTweenTime = 0.0f;
        state.camTweenActive = true;
        state.camTweenToOrtho = true;
        return true;
    }
    return false;
}

bool SupportsUvEdit(oge::ShapeType shape) {
    return shape != oge::ShapeType::Light &&
           shape != oge::ShapeType::Trigger &&
           shape != oge::ShapeType::Audio &&
           shape != oge::ShapeType::Empty &&
           shape != oge::ShapeType::Curve;
}

void StartModalTransform(GLFWwindow* window, AppState& state, const oge::SceneObject& sel, Transform3DMode mode) {
    const char* modeLbl = (mode == Transform3DMode::Grab) ? "Mover" : ((mode == Transform3DMode::Rotate) ? "Rotar" : "Escalar");
    std::vector<uint32_t> ids = state.uvEditMode ? std::vector<uint32_t>{sel.id} : state.SelectedObjectIds();
    if (ids.empty()) ids.push_back(sel.id);
    // A child moves with its parent: moving both would move it twice
    std::vector<uint32_t> roots;
    for (uint32_t id : ids) {
        bool parentMoves = false;
        const oge::SceneObject* o = state.scene.FindById(id);
        for (int depth = 0; o && o->parentId != 0 && depth < 32; ++depth) {
            if (std::find(ids.begin(), ids.end(), o->parentId) != ids.end()) parentMoves = true;
            o = state.scene.FindById(o->parentId);
        }
        if (!parentMoves) roots.push_back(id);
    }
    state.pendingTransformUndo = state.CaptureUndoEntry(
        std::string(state.uvEditMode ? "Ajustar UV (" : "Transformar (") + modeLbl + (roots.size() > 1 ? ", varios)" : ")"),
        false
    );
    state.hasPendingTransformUndo = true;
    state.transformMode = mode;
    state.transformAxis = -1;
    state.transformOrigPos = sel.position;
    state.transformOrigRot = sel.rotation;
    state.transformOrigScale = sel.scale;
    state.transformOrigUvOffset = sel.uvOffset;
    state.transformOrigUvScale = sel.uvScale;
    state.transformOrigUvRot = sel.uvRotationRad;
    state.transformItems.clear();
    glm::vec3 sum(0.0f);
    for (uint32_t id : roots) {
        const oge::SceneObject* o = state.scene.FindById(id);
        if (!o) continue;
        AppState::TransformItem item;
        item.id = id;
        item.live = o->HasLivePlacement();
        item.canScale = SupportsScaleTransform(*o);
        item.pos = o->position;
        item.rot = o->rotation;
        item.scale = o->scale;
        item.localPos = o->localPosition;
        item.localRot = o->localRotation;
        item.localEuler = o->localEulerXYZ;
        item.localScale = o->localScale;
        item.initialPos = o->initialPosition;
        item.initialRot = o->initialRotation;
        item.quatChannels = o->hasQuaternionChannels;
        item.moved = o->ogeMoved;
        item.baked = o->ogeMoveBaked;
        item.movePos = o->ogeMoved ? o->ogeMovePos : glm::vec3(0.0f);
        item.moveRot = o->ogeMoved ? o->ogeMoveRot : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        item.moveScale = o->ogeMoved ? o->ogeMoveScale : glm::vec3(1.0f);
        if (item.live && o->ogeMoved && o->ogeMoveBaked) { // Got animation after a simple move: start over from what it shows
            item.movePos = glm::vec3(0.0f);
            item.moveRot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
            item.moveScale = glm::vec3(1.0f);
        }
        sum += o->position;
        state.transformItems.push_back(item);
    }
    state.transformPivot = state.transformItems.empty() ? sel.position : sum / static_cast<float>(state.transformItems.size());
    glfwGetCursorPos(window, &state.transformStartMouseX, &state.transformStartMouseY);
}

int SelectObjectsInBox(AppState& state, GLFWwindow* window, const glm::vec2& a, const glm::vec2& b, bool add, bool remove) {
    int winW = 0, winH = 0;
    glfwGetWindowSize(window, &winW, &winH);
    const int vpStartX = state.materialEditorOpen ? (winW / 2) : 0;
    const float vpW = static_cast<float>(std::max(winW - vpStartX, 1));
    const float vpH = static_cast<float>(std::max(winH, 1));
    const glm::mat4 vp = state.camera.ProjectionMatrix(vpW / vpH) * state.camera.ViewMatrix();
    const glm::vec2 lo = glm::min(a, b), hi = glm::max(a, b);
    if (!add && !remove) state.SelectOnly(0);
    int count = 0;
    std::vector<oge::MeshVertex> tris;
    for (const auto& obj : state.scene.objects) {
        // Middle of what it looks like, not its origin (Blender meshes often keep it far away)
        glm::vec3 center = obj.position;
        oge::BuildObjectLocalTriangles(state.scene, obj, tris);
        if (!tris.empty()) {
            glm::vec3 mn(std::numeric_limits<float>::max()), mx(-std::numeric_limits<float>::max());
            for (const auto& v : tris) {
                mn = glm::min(mn, v.position);
                mx = glm::max(mx, v.position);
            }
            center = obj.position + glm::normalize(obj.rotation) * (obj.scale * (0.5f * (mn + mx)));
        }
        const glm::vec4 c = vp * glm::vec4(center, 1.0f);
        if (c.w <= 1e-4f) continue; // Behind the camera
        const glm::vec2 ndc = glm::vec2(c) / c.w;
        const glm::vec2 px(static_cast<float>(vpStartX) + (ndc.x * 0.5f + 0.5f) * vpW, (0.5f - ndc.y * 0.5f) * vpH);
        if (px.x < lo.x || px.x > hi.x || px.y < lo.y || px.y > hi.y) continue;
        if (remove) {
            state.Deselect(obj.id);
        } else if (!state.IsObjectSelected(obj.id)) {
            if (state.selectedObjectId == 0) state.selectedObjectId = obj.id;
            else state.multiSelectedIds.push_back(obj.id);
        }
        ++count;
    }
    return count;
}

void SelectAllObjects(AppState& state, bool select) {
    state.SelectOnly(0);
    if (!select) return;
    for (const auto& obj : state.scene.objects) {
        if (state.selectedObjectId == 0) state.selectedObjectId = obj.id;
        else state.multiSelectedIds.push_back(obj.id);
    }
}

bool SupportsMaterialFaceAssign(oge::ShapeType shape) {
    return shape == oge::ShapeType::Mesh ||
           shape == oge::ShapeType::Box ||
           shape == oge::ShapeType::Sphere ||
           shape == oge::ShapeType::Cylinder ||
           shape == oge::ShapeType::Capsule;
}

int IntersectRayObjectFace(
    const glm::vec3& rayOrigin,
    const glm::vec3& rayDir,
    const oge::Scene& scene,
    const oge::SceneObject& obj,
    std::vector<oge::MeshVertex>* outTris
) {
    std::vector<oge::MeshVertex> localTris;
    oge::BuildObjectLocalTriangles(scene, obj, localTris);
    if (localTris.size() < 3) {
        if (outTris) outTris->clear();
        return -1;
    }

    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale);
    const glm::mat4 invModel = glm::inverse(model);
    const glm::vec3 localOrigin = glm::vec3(invModel * glm::vec4(rayOrigin, 1.0f));
    const glm::vec3 localDir = glm::vec3(invModel * glm::vec4(rayDir, 0.0f));

    int bestTri = -1;
    float bestT = std::numeric_limits<float>::max();
    const size_t triCount = localTris.size() / 3;
    for (size_t i = 0; i < triCount; ++i) {
        const glm::vec3& v0 = localTris[i * 3 + 0].position;
        const glm::vec3& v1 = localTris[i * 3 + 1].position;
        const glm::vec3& v2 = localTris[i * 3 + 2].position;
        const glm::vec3 e1 = v1 - v0;
        const glm::vec3 e2 = v2 - v0;
        const glm::vec3 pvec = glm::cross(localDir, e2);
        const float det = glm::dot(e1, pvec);
        if (std::abs(det) < 1e-7f) continue;
        const float invDet = 1.0f / det;
        const glm::vec3 tvec = localOrigin - v0;
        const float u = glm::dot(tvec, pvec) * invDet;
        if (u < -1e-4f || u > 1.0001f) continue;
        const glm::vec3 qvec = glm::cross(tvec, e1);
        const float v = glm::dot(localDir, qvec) * invDet;
        if (v < -1e-4f || u + v > 1.0001f) continue;
        const float t = glm::dot(e2, qvec) * invDet;
        if (t > 1e-4f && t < bestT) {
            bestT = t;
            bestTri = static_cast<int>(i);
        }
    }

    if (outTris) {
        *outTris = std::move(localTris);
    }
    return bestTri;
}

void ApplyFaceSelectionBrush(
    AppState& state,
    const std::vector<oge::MeshVertex>& tris,
    int triIdx,
    bool addFlag
) {
    const size_t triCount = tris.size() / 3;
    if (triIdx < 0 || static_cast<size_t>(triIdx) >= triCount) return;
    if (state.materialAssignSelectedFaces.size() != triCount) {
        state.materialAssignSelectedFaces.assign(triCount, 0);
    }
    state.materialAssignSelectedFaces[static_cast<size_t>(triIdx)] = addFlag ? 1 : 0;
    const size_t partner = oge::FindCoplanarQuadPartnerTriangle(tris, static_cast<size_t>(triIdx));
    if (partner < triCount) {
        state.materialAssignSelectedFaces[partner] = addFlag ? 1 : 0;
    }
}

void AssignMaterialSlotToSelectedFaces(AppState& state, int slotIdx) {
    if (slotIdx < 0 || slotIdx >= 9) return;
    oge::SceneObject* sel = state.scene.FindById(state.materialAssignObjectId);
    if (!sel) {
        state.ClearMaterialAssignMode();
        return;
    }
    std::vector<oge::MeshVertex> tris;
    oge::BuildObjectLocalTriangles(state.scene, *sel, tris);
    if (tris.size() < 3) return;
    const size_t triCount = tris.size() / 3;

    int chosenCount = 0;
    for (size_t t = 0; t < triCount && t < state.materialAssignSelectedFaces.size(); ++t) {
        if (state.materialAssignSelectedFaces[t] != 0) ++chosenCount;
    }
    if (chosenCount == 0) {
        state.statusMessage = "Primero selecciona una o mas caras arrastrando con el raton";
        state.statusIsError = true;
        return;
    }

    state.PushCurrentUndoSnapshot("Asignar Material a Caras (Slot " + std::to_string(slotIdx + 1) + ")");
    sel->SyncSlotZeroToMaterialId();
    while (static_cast<int>(sel->materialSlots.size()) <= slotIdx) {
        const uint32_t newMatId = state.AllocateUniqueMaterialId();
        auto& ng = state.materials.GetOrCreateGraph(newMatId);
        ng.name = "Slot " + std::to_string(sel->materialSlots.size() + 1);
        const uint32_t baseId = ng.AddNode(oge::OgreNodeType::Base, {-80.0f, 110.0f});
        ng.AddOrReplaceLink(baseId, 0, 1, 0);
        sel->materialSlots.push_back(newMatId);
    }
    if (sel->faceMaterialSlots.size() != triCount) {
        sel->faceMaterialSlots.resize(triCount, 0);
    }
    for (size_t t = 0; t < triCount && t < state.materialAssignSelectedFaces.size(); ++t) {
        if (state.materialAssignSelectedFaces[t] != 0) {
            sel->faceMaterialSlots[t] = static_cast<uint8_t>(slotIdx);
        }
    }
    ++sel->faceSlotsRevision;
    state.activeMaterialSlotIdx = slotIdx;

    const uint32_t slotMatId = sel->GetSlotMaterialId(static_cast<size_t>(slotIdx));
    const auto* g = state.materials.FindGraph(slotMatId);
    state.statusMessage = "Slot " + std::to_string(slotIdx + 1) + " (" +
                          (g ? g->name : ("#" + std::to_string(slotMatId))) +
                          ") asignado a " + std::to_string(chosenCount) + " caras";
    state.statusIsError = false;
}

bool SegmentIntersectsRect2D(const glm::vec2& p0, const glm::vec2& p1, const glm::vec2& rMin, const glm::vec2& rMax) {
    float t0 = 0.0f;
    float t1 = 1.0f;
    const float dx = p1.x - p0.x;
    const float dy = p1.y - p0.y;
    auto clip = [&](float p, float q) -> bool {
        if (std::abs(p) < 1e-6f) return q >= 0.0f;
        const float r = q / p;
        if (p < 0.0f) {
            if (r > t1) return false;
            if (r > t0) t0 = r;
        } else {
            if (r < t0) return false;
            if (r < t1) t1 = r;
        }
        return true;
    };
    return clip(-dx, p0.x - rMin.x) &&
           clip( dx, rMax.x - p0.x) &&
           clip(-dy, p0.y - rMin.y) &&
           clip( dy, rMax.y - p0.y);
}

int SelectFacesInBox(
    AppState& state,
    GLFWwindow* window,
    const glm::vec2& boxStartWin,
    const glm::vec2& boxEndWin,
    bool ctrlHeld,
    bool shiftHeld
) {
    const oge::SceneObject* sel = state.scene.FindById(state.materialAssignObjectId);
    if (!sel) return 0;

    std::vector<oge::MeshVertex> tris;
    oge::BuildObjectLocalTriangles(state.scene, *sel, tris);
    const size_t triCount = tris.size() / 3;
    if (triCount == 0) return 0;
    if (state.materialAssignSelectedFaces.size() != triCount) {
        state.materialAssignSelectedFaces.assign(triCount, static_cast<uint8_t>(0));
    }
    if (!ctrlHeld && !shiftHeld) {
        std::fill(
            state.materialAssignSelectedFaces.begin(),
            state.materialAssignSelectedFaces.end(),
            static_cast<uint8_t>(0)
        );
    }

    int winW = 0, winH = 0;
    glfwGetWindowSize(window, &winW, &winH);
    const float vpStartX = state.materialEditorOpen ? static_cast<float>(winW / 2) : 0.0f;
    const float vpWinW = static_cast<float>(winW) - vpStartX;
    const float vpWinH = static_cast<float>(winH);
    if (vpWinW <= 1.0f || vpWinH <= 1.0f) return 0;

    const glm::vec2 rMin(std::min(boxStartWin.x, boxEndWin.x), std::min(boxStartWin.y, boxEndWin.y));
    const glm::vec2 rMax(std::max(boxStartWin.x, boxEndWin.x), std::max(boxStartWin.y, boxEndWin.y));

    const glm::mat4 viewProj = state.camera.ProjectionMatrix(vpWinW / vpWinH) * state.camera.ViewMatrix();
    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), sel->position) *
        glm::mat4_cast(sel->rotation) *
        glm::scale(glm::mat4(1.0f), sel->scale);
    const glm::vec3 camPos = state.camera.Position();
    const bool includeBackfaces = state.wireframeMode;

    auto projectWorld = [&](const glm::vec3& wp, glm::vec2& outScreen) -> bool {
        const glm::vec4 clip = viewProj * glm::vec4(wp, 1.0f);
        if (clip.w <= 1e-4f) return false;
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        if (ndc.z < -1.0f || ndc.z > 1.05f) return false;
        outScreen.x = vpStartX + (ndc.x * 0.5f + 0.5f) * vpWinW;
        outScreen.y = (0.5f - ndc.y * 0.5f) * vpWinH;
        return true;
    };
    auto inRect = [&](const glm::vec2& p) -> bool {
        return p.x >= rMin.x && p.x <= rMax.x && p.y >= rMin.y && p.y <= rMax.y;
    };

    const uint8_t targetVal = ctrlHeld ? 0 : 1;
    int affected = 0;
    for (size_t t = 0; t < triCount; ++t) {
        const glm::vec3 w0 = glm::vec3(model * glm::vec4(tris[t * 3 + 0].position, 1.0f));
        const glm::vec3 w1 = glm::vec3(model * glm::vec4(tris[t * 3 + 1].position, 1.0f));
        const glm::vec3 w2 = glm::vec3(model * glm::vec4(tris[t * 3 + 2].position, 1.0f));
        const glm::vec3 wc = (w0 + w1 + w2) / 3.0f;

        if (!includeBackfaces) {
            const glm::vec3 wn = glm::cross(w1 - w0, w2 - w0);
            if (glm::dot(wn, camPos - wc) <= 0.0f) continue;
        }

        glm::vec2 s0{}, s1{}, s2{}, sc{};
        if (!projectWorld(w0, s0) || !projectWorld(w1, s1) || !projectWorld(w2, s2) || !projectWorld(wc, sc)) {
            continue;
        }
        const bool overlaps =
            inRect(sc) || inRect(s0) || inRect(s1) || inRect(s2) ||
            SegmentIntersectsRect2D(s0, s1, rMin, rMax) ||
            SegmentIntersectsRect2D(s1, s2, rMin, rMax) ||
            SegmentIntersectsRect2D(s2, s0, rMin, rMax);
        if (overlaps) {
            state.materialAssignSelectedFaces[t] = targetVal;
            ++affected;
        }
    }
    return affected;
}

std::string CreateLocalizedSoundForVideoMaterial(
    AppState& state,
    uint32_t targetMatId,
    const std::string& videoPath,
    const std::string& displayName
) {
    const oge::SceneObject* ownerObj = nullptr;
    if (const oge::SceneObject* sel = state.scene.FindById(state.selectedObjectId)) {
        if (sel->shape != oge::ShapeType::Light && sel->shape != oge::ShapeType::Trigger && sel->shape != oge::ShapeType::Audio) {
            if (sel->materialId == targetMatId ||
                std::find(sel->materialSlots.begin(), sel->materialSlots.end(), targetMatId) != sel->materialSlots.end()) {
                ownerObj = sel;
            }
        }
    }
    if (!ownerObj) {
        for (const auto& candidate : state.scene.objects) {
            if (candidate.shape == oge::ShapeType::Light || candidate.shape == oge::ShapeType::Trigger ||
                candidate.shape == oge::ShapeType::Audio) {
                continue;
            }
            if (candidate.materialId == targetMatId ||
                std::find(candidate.materialSlots.begin(), candidate.materialSlots.end(), targetMatId) != candidate.materialSlots.end()) {
                ownerObj = &candidate;
                break;
            }
        }
    }

    std::vector<uint8_t> wavBytes;
    const bool hasAudioStream = oge::ExtractAudioWavFromVideoFile(videoPath, wavBytes);
    if (!hasAudioStream || wavBytes.empty()) {
        wavBytes = oge::BuildSilentWavBytes(0.5f);
    }

    oge::AudioAsset asset;
    asset.displayName = hasAudioStream ? ("Audio_" + displayName) : ("Silencio_" + displayName);
    asset.encodedBytes = std::move(wavBytes);
    const uint32_t audioAssetId = state.audio.InsertPackedAsset(std::move(asset));

    oge::SceneObject audObj;
    audObj.id = state.scene.NextObjectId();
    audObj.materialId = state.AllocateUniqueMaterialId();
    audObj.name = std::string("Sonido Video - ") + (ownerObj ? ownerObj->name : displayName);
    audObj.shape = oge::ShapeType::Audio;
    audObj.motion = oge::MotionType::Static;
    audObj.physicsEnabled = false;
    audObj.audio.spatialMode = oge::AudioSpatialMode::Localized;
    audObj.audio.audioAssetId = audioAssetId;
    audObj.audio.fileName = hasAudioStream ? displayName : ("(Sin pista audio) " + displayName);
    audObj.audio.sourcePath = videoPath;
    audObj.audio.loop = true;
    audObj.audio.playing = true;

    const glm::vec3 spawnPos = ownerObj
        ? oge::ComputeObjectCenterOfMassWorld(state.scene, *ownerObj)
        : glm::vec3(0.0f, 0.0f, 1.5f);
    audObj.localPosition = spawnPos;
    audObj.initialPosition = spawnPos;
    audObj.position = spawnPos;

    if (ownerObj) {
        for (const auto& t : state.scene.objects) {
            if (t.shape == oge::ShapeType::Trigger &&
                t.trigger.action == oge::TriggerActionType::InteractCharacter &&
                t.trigger.lockedToObject &&
                t.trigger.targetObjectId == ownerObj->id &&
                t.trigger.playVideoOnInteract) {
                audObj.audio.playOnTriggerOnly = true;
                audObj.audio.playOncePerTrigger = false;
                audObj.audio.linkedTriggerId = t.id;
                break;
            }
        }
    }

    const oge::AcousticSceneAnalysis analysis = oge::EvaluateSceneAcousticsForLocalizedSound(
        state.scene,
        audObj,
        ownerObj ? ownerObj->id : 0u
    );
    state.scene.objects.push_back(std::move(audObj));
    return analysis.summary;
}

} // namespace oge_editor
