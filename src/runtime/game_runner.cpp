#include "runtime/game_runner.hpp"
#include "extras/extras_world.hpp"
#include "procgen/terrain_world.hpp"
#include "runtime/npc_navigation.hpp"

#include "animation/scene_evaluator.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <glm/gtc/quaternion.hpp>

namespace oge {

namespace {

float DistSqPointToTriangle(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    const glm::vec3 ab = b - a;
    const glm::vec3 ac = c - a;
    const glm::vec3 ap = p - a;
    const float d1 = glm::dot(ab, ap);
    const float d2 = glm::dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) return glm::dot(ap, ap);

    const glm::vec3 bp = p - b;
    const float d3 = glm::dot(ab, bp);
    const float d4 = glm::dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) return glm::dot(bp, bp);

    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        const float v = d1 / std::max(d1 - d3, 1e-8f);
        const glm::vec3 q = a + v * ab;
        return glm::dot(p - q, p - q);
    }

    const glm::vec3 cp = p - c;
    const float d5 = glm::dot(ab, cp);
    const float d6 = glm::dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) return glm::dot(cp, cp);

    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        const float w = d2 / std::max(d2 - d6, 1e-8f);
        const glm::vec3 q = a + w * ac;
        return glm::dot(p - q, p - q);
    }

    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        const glm::vec3 bc = c - b;
        const float w = (d4 - d3) / std::max((d4 - d3) + (d5 - d6), 1e-8f);
        const glm::vec3 q = b + w * bc;
        return glm::dot(p - q, p - q);
    }

    const float denom = 1.0f / std::max(va + vb + vc, 1e-8f);
    const float v = vb * denom;
    const float w = vc * denom;
    const glm::vec3 q = a + ab * v + ac * w;
    return glm::dot(p - q, p - q);
}

bool IsPointInsideTriggerVolumeBox(const SceneObject& trigObj, const glm::vec3& localUnscaled, float padXY, float padZ) {
    const glm::vec3 hx = glm::abs(trigObj.halfExtents * trigObj.scale);
    return std::abs(localUnscaled.x) <= (hx.x + padXY) &&
           std::abs(localUnscaled.y) <= (hx.y + padXY) &&
           std::abs(localUnscaled.z) <= (hx.z + padZ);
}

bool ObjectHasTimelineAnimation(const SceneObject& obj) {
    return !obj.animationChannels.empty() || !obj.drivers.empty() || !obj.constraints.empty() ||
           !obj.instanceFrames.empty() || !obj.meshFrames.empty();
}

void ComputeObjectAnimFrameSpan(const Scene& scene, const SceneObject& obj, float& outStart, float& outEnd) {
    float minF = 1e9f;
    float maxF = -1e9f;
    for (const auto& ch : obj.animationChannels) {
        for (const auto& kp : ch.keyframes) {
            minF = std::min(minF, kp.frame);
            maxF = std::max(maxF, kp.frame);
        }
    }
    for (const auto& ifr : obj.instanceFrames) {
        minF = std::min(minF, ifr.frame);
        maxF = std::max(maxF, ifr.frame);
    }
    for (const auto& mfr : obj.meshFrames) {
        minF = std::min(minF, mfr.frame);
        maxF = std::max(maxF, mfr.frame);
    }
    if (minF <= maxF) {
        outStart = minF;
        outEnd = maxF;
        return;
    }
    outStart = scene.timeline.frameStart;
    outEnd = std::max(scene.timeline.frameEnd, scene.timeline.frameStart);
}

bool AnyInteractTriggerObjectControlled(const Scene& scene) {
    for (const auto& obj : scene.objects) {
        if (obj.triggerAnim.state != TriggerAnimState::IdleUncontrolled) {
            return true;
        }
    }
    return false;
}

} // namespace

bool IsPointNearTriggerVolume(const Scene& scene, const glm::vec3& worldPos, const SceneObject& trigObj, float padXY, float padZ) {
    const glm::vec3 local = glm::inverse(glm::normalize(trigObj.rotation)) * (worldPos - trigObj.position);
    if (trigObj.trigger.matchTargetShape && trigObj.meshAssetId != 0) {
        if (const MeshAsset* proxy = scene.FindMeshAsset(trigObj.meshAssetId)) {
            if (proxy->vertices.size() >= 3) {
                const glm::vec3 s = glm::max(glm::abs(trigObj.scale), glm::vec3(1e-3f));
                const glm::vec3 bMin = glm::min(proxy->boundsMin * s, proxy->boundsMax * s);
                const glm::vec3 bMax = glm::max(proxy->boundsMin * s, proxy->boundsMax * s);
                const float reach = std::max(padXY + 0.14f, 0.56f);
                if (local.x < bMin.x - reach || local.x > bMax.x + reach ||
                    local.y < bMin.y - reach || local.y > bMax.y + reach ||
                    local.z < bMin.z - padZ - 0.18f || local.z > bMax.z + padZ + 0.18f) {
                    return false;
                }
                const float reachSq = reach * reach;
                for (size_t i = 0; i + 2 < proxy->vertices.size(); i += 3) {
                    if (DistSqPointToTriangle(
                            local,
                            proxy->vertices[i].position * s,
                            proxy->vertices[i + 1].position * s,
                            proxy->vertices[i + 2].position * s
                        ) <= reachSq) {
                        return true;
                    }
                }
                return false;
            }
        }
    }
    return IsPointInsideTriggerVolumeBox(trigObj, local, padXY, padZ);
}

void SyncLockedTriggersToObjects(Scene& scene) {
    for (auto& trig : scene.objects) {
        if (trig.shape != ShapeType::Trigger || !trig.trigger.lockedToObject || trig.trigger.targetObjectId == 0) {
            continue;
        }
        if (const SceneObject* tgt = scene.FindById(trig.trigger.targetObjectId)) {
            const glm::quat tRot = glm::normalize(tgt->rotation);
            trig.position = tgt->position + tRot * trig.trigger.lockedLocalOffset;
            if (trig.trigger.matchTargetShape) {
                trig.rotation = tRot;
                trig.scale = tgt->scale;
                trig.halfExtents = tgt->halfExtents;
            }
        }
    }
}

void PrepareInteractTriggerAnimations(Scene& scene) {
    SyncLockedTriggersToObjects(scene);
    for (auto& obj : scene.objects) {
        obj.triggerAnim = ObjectTriggerAnimRuntime{};
        if (obj.shape == ShapeType::Trigger) {
            obj.trigger.triggeredByInteract = false;
        }
    }
    for (const auto& trig : scene.objects) {
        const bool isInteract = (trig.trigger.action == TriggerActionType::InteractCharacter);
        const bool isAutoAnim = (trig.trigger.action == TriggerActionType::AnimationTrigger);
        if (trig.shape != ShapeType::Trigger || (!isInteract && !isAutoAnim) ||
            trig.trigger.targetObjectId == 0) {
            continue;
        }
        SceneObject* tgt = scene.FindById(trig.trigger.targetObjectId);
        if (!tgt || tgt->shape == ShapeType::Audio || tgt->shape == ShapeType::Light || tgt->shape == ShapeType::Trigger) {
            continue;
        }
        float startF = scene.timeline.frameStart;
        float endF = scene.timeline.frameEnd;
        ComputeObjectAnimFrameSpan(scene, *tgt, startF, endF);
        tgt->triggerAnim.state = TriggerAnimState::PausedAtStart;
        tgt->triggerAnim.controllerTriggerId = trig.id;
        tgt->triggerAnim.animStartFrame = startF;
        tgt->triggerAnim.animEndFrame = endF;
        tgt->triggerAnim.currentAnimFrame = startF;
        tgt->triggerAnim.kinematicElapsed = 0.0f;
        tgt->triggerAnim.reverseWaitTimer = 0.0f;
        tgt->triggerAnim.autoTriggerZone = isAutoAnim;
        tgt->triggerAnim.autoLoop = isAutoAnim && trig.trigger.animTriggerLoop;
        // "Reproducir y Reversa": the F-key trigger and (new) the automatic trigger without loop return to the start
        tgt->triggerAnim.reverseWhenExited = (isInteract || (isAutoAnim && !trig.trigger.animTriggerLoop)) &&
                                             (trig.trigger.interactPlayMode == TriggerInteractPlayMode::PlayAndReverse);
        if (isInteract && trig.trigger.lockedToObject && trig.trigger.playVideoOnInteract) {
            tgt->triggerAnim.videoTriggeredControlled = true;
            tgt->triggerAnim.videoPlayheadActive = false;
        }
    }
}

std::unordered_map<uint32_t, bool> BuildTriggerVideoActiveMap(
    const Scene& scene,
    const OgreMaterialLibrary& materials
) {
    std::unordered_map<uint32_t, bool> result;
    for (const auto& obj : scene.objects) {
        if (!obj.triggerAnim.videoTriggeredControlled) continue;
        auto checkMat = [&](uint32_t matId) {
            const auto ev = materials.EvaluateSurface(matId);
            if (ev.hasVideo && ev.colorTexId != 0) {
                bool& active = result[ev.colorTexId];
                active = active || obj.triggerAnim.videoPlayheadActive;
            }
        };
        checkMat(obj.materialId);
        for (uint32_t sid : obj.materialSlots) {
            if (sid != 0) checkMat(sid);
        }
    }
    return result;
}

void StepInteractTriggerAnimations(Scene& scene, float dt) {
    const float clampedDt = std::clamp(dt, 0.0f, 0.05f);
    if (clampedDt <= 0.0f) return;

    const SceneObject* charObj = nullptr;
    for (const auto& obj : scene.objects) {
        if (obj.shape == ShapeType::Character && obj.characterAssetId != 0) {
            charObj = &obj;
            break;
        }
    }

    const float fps = std::max(scene.timeline.fps, 1.0f);
    for (auto& obj : scene.objects) {
        auto& ta = obj.triggerAnim;
        if (ta.state == TriggerAnimState::IdleUncontrolled) continue;

        bool playerInside = false;
        bool zoneActivated = false;
        if (SceneObject* trig = scene.FindById(ta.controllerTriggerId)) {
            if (ta.autoTriggerZone) {
                ta.autoLoop = trig->trigger.animTriggerLoop;
            }
            ta.reverseWhenExited = (!ta.autoTriggerZone || !ta.autoLoop) &&
                (trig->trigger.interactPlayMode == TriggerInteractPlayMode::PlayAndReverse);
            if (charObj) {
                playerInside = IsPointNearTriggerVolume(scene, charObj->position + glm::vec3(0.0f, 0.0f, 0.90f), *trig, 0.45f, 0.35f);
            }
            zoneActivated = playerInside || (trig->trigger.activeOverlapCount > 0);
            // Automatic zones count anything inside (player or a physics body) as "still occupied"
            if (ta.autoTriggerZone) playerInside = zoneActivated;
        }

        const bool hasTimeline = ObjectHasTimelineAnimation(obj) && (ta.animEndFrame > ta.animStartFrame + 1e-3f);
        const bool hasKin = (obj.kinematicBehavior != KinematicBehavior::None);

        switch (ta.state) {
        case TriggerAnimState::IdleUncontrolled:
            break;
        case TriggerAnimState::PausedAtStart:
            ta.currentAnimFrame = ta.animStartFrame;
            ta.kinematicElapsed = 0.0f;
            ta.reverseWaitTimer = 0.0f;
            if (ta.autoTriggerZone && zoneActivated) {
                ta.state = TriggerAnimState::PlayingForward;
            }
            break;
        case TriggerAnimState::PlayingForward:
            if (hasKin) {
                ta.kinematicElapsed += clampedDt;
            }
            if (hasTimeline) {
                ta.currentAnimFrame += clampedDt * fps;
                if (ta.currentAnimFrame >= ta.animEndFrame) {
                    if (ta.autoTriggerZone && ta.autoLoop) {
                        const float span = std::max(ta.animEndFrame - ta.animStartFrame, 1e-3f);
                        ta.currentAnimFrame = ta.animStartFrame + std::fmod(ta.currentAnimFrame - ta.animStartFrame, span);
                    } else {
                        ta.currentAnimFrame = ta.animEndFrame;
                        if (ta.reverseWhenExited && !playerInside) {
                            ta.state = TriggerAnimState::WaitingReverse;
                            ta.reverseWaitTimer = 1.0f;
                        } else {
                            ta.state = TriggerAnimState::HeldAtEnd;
                        }
                    }
                }
            } else if (hasKin) {
                if (ta.reverseWhenExited && !playerInside) {
                    ta.state = TriggerAnimState::WaitingReverse;
                    ta.reverseWaitTimer = 1.0f;
                }
            } else {
                ta.state = (ta.reverseWhenExited && !playerInside) ? TriggerAnimState::WaitingReverse : TriggerAnimState::HeldAtEnd;
                ta.reverseWaitTimer = 1.0f;
            }
            break;
        case TriggerAnimState::HeldAtEnd:
            if (ta.heldByCinematic) {
                if (!ta.autoTriggerZone) break; // Waits for the F key
                if (!zoneActivated) {
                    ta.heldZoneLeft = true;
                } else if (ta.heldZoneLeft) {
                    ta.heldByCinematic = ta.heldZoneLeft = false;
                    if (!ta.reverseWhenExited) { // Plays again; with reverse, it returns when the zone is left
                        ta.currentAnimFrame = ta.animStartFrame;
                        ta.kinematicElapsed = 0.0f;
                        ta.state = TriggerAnimState::PlayingForward;
                    }
                }
                break;
            }
            if (ta.reverseWhenExited && !playerInside) {
                ta.state = TriggerAnimState::WaitingReverse;
                ta.reverseWaitTimer = 1.0f;
            }
            break;
        case TriggerAnimState::WaitingReverse:
            if (!ta.reverseWhenExited) {
                ta.state = TriggerAnimState::HeldAtEnd;
            } else if (playerInside) {
                // Player returned into trigger zone: reset 1s exit countdown
                ta.reverseWaitTimer = 1.0f;
            } else {
                ta.reverseWaitTimer -= clampedDt;
                if (ta.reverseWaitTimer <= 0.0f) {
                    ta.reverseWaitTimer = 0.0f;
                    ta.state = TriggerAnimState::PlayingReverse;
                }
            }
            break;
        case TriggerAnimState::PlayingReverse:
            if (ta.autoTriggerZone && zoneActivated) {
                // Someone stepped back in while it was returning (e.g. an elevator going down): go forward again
                ta.state = TriggerAnimState::PlayingForward;
                break;
            }
            if (hasTimeline) {
                ta.currentAnimFrame -= clampedDt * fps;
                if (hasKin) {
                    ta.kinematicElapsed = std::max(0.0f, ta.kinematicElapsed - clampedDt);
                }
                if (ta.currentAnimFrame <= ta.animStartFrame) {
                    ta.currentAnimFrame = ta.animStartFrame;
                    ta.kinematicElapsed = 0.0f;
                    ta.state = TriggerAnimState::PausedAtStart;
                }
            } else if (hasKin) {
                ta.kinematicElapsed -= clampedDt;
                if (ta.kinematicElapsed <= 0.0f) {
                    ta.kinematicElapsed = 0.0f;
                    ta.state = TriggerAnimState::PausedAtStart;
                }
            } else {
                ta.state = TriggerAnimState::PausedAtStart;
            }
            break;
        }
    }
}

void ApplyAppWindowIcon(GLFWwindow* window) {
#ifdef _WIN32
    if (!window) return;
    HWND hwnd = glfwGetWin32Window(window);
    if (!hwnd) return;
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    if (HANDLE hBig = LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                 GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR)) {
        SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hBig));
    }
    if (HANDLE hSmall = LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR)) {
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hSmall));
    }
#else
    (void)window;
#endif
}

bool SceneHasAnimatedPlayback(const Scene& scene) {
    for (const auto& obj : scene.objects) {
        if (!obj.animationChannels.empty() || !obj.drivers.empty() ||
            !obj.constraints.empty() || !obj.instanceFrames.empty() ||
            !obj.meshFrames.empty()) {
            return true;
        }
        if (obj.zego.enabled && obj.zego.bake) {
            return true; // ZEGO baked cloth plays with the timeline
        }
    }
    return false;
}

void SyncBakedLightsForScene(
    const std::unordered_map<uint32_t, std::vector<BakedFrameData>>& bakedLights,
    float frame,
    Renderer& renderer
) {
    if (bakedLights.empty()) return;
    std::vector<glm::vec3> sampled;
    for (const auto& [objId, frames] : bakedLights) {
        LightBaker::SampleBakedFrame(frames, frame, sampled);
        if (!sampled.empty()) {
            renderer.UploadBakedLighting(objId, sampled);
        }
    }
}

void StepPlaySimulation(
    Scene& scene,
    PhysicsWorld& physics,
    const std::unordered_map<uint32_t, std::vector<BakedFrameData>>& bakedLights,
    Renderer& renderer,
    float dt,
    AudioEngine* audio,
    const Camera* listenerCamera,
    FegoFluidWorld* fegoFluids,
    BogeBlastWorld* bogeBlast,
    ZegoLiveWorld* zegoLive
) {
    SyncTerrain(scene);
    StepInteractTriggerAnimations(scene, dt);
    SyncLockedTriggersToObjects(scene);

    if (scene.timeline.isPlaying) {
        auto& tl = scene.timeline;
        tl.currentFrame += dt * tl.fps;
        if (tl.currentFrame > tl.frameEnd) {
            tl.currentFrame = tl.frameStart;
        }
        EvaluateSceneAtFrame(scene, tl.currentFrame);
        SyncBakedLightsForScene(bakedLights, tl.currentFrame, renderer);
    } else if (AnyInteractTriggerObjectControlled(scene)) {
        EvaluateSceneAtFrame(scene, scene.timeline.currentFrame);
    }

    physics.Step(scene, dt);

    if (bogeBlast) {
        bogeBlast->Step(scene, physics, dt);
    }

    if (fegoFluids) {
        fegoFluids->Step(scene, &physics, dt, static_cast<float>(physics.ElapsedSimulationTime()));
        fegoFluids->ApplyBuoyancyToBodies(scene, physics, dt);
    }

    if (zegoLive) {
        // ZEGO Vivo: cloth reacts to characters / moving bodies (after they moved this frame)
        zegoLive->Step(scene, dt, listenerCamera ? listenerCamera->Position() : glm::vec3(0.0f));
    }

    // Weapons and magic follow the pose of this frame. BOGE only runs while playing: the editor preview pushes nothing
    if (scene.extrasWorld) scene.extrasWorld->Step(scene, bogeBlast ? &physics : nullptr, dt);

    if (audio) {
        (void)physics.ConsumeTriggeredAudioIds();
        const auto triggeredEvents = physics.ConsumeTriggeredAudioEvents();
        for (const auto& ev : triggeredEvents) {
            audio->TriggerByTriggerBox(scene, ev.triggerObjectId, ev.targetAudioObjectId);
        }
        if (listenerCamera) {
            audio->Update(scene, *listenerCamera, dt);
        }
    }
}

void ApplyPlayCameraInput(
    Camera& camera,
    bool forward,
    bool backward,
    bool left,
    bool right,
    bool up,
    bool down,
    bool speedBoost,
    float dt
) {
    const float f = (forward ? 1.0f : 0.0f) - (backward ? 1.0f : 0.0f);
    const float r = (right ? 1.0f : 0.0f) - (left ? 1.0f : 0.0f);
    const float u = (up ? 1.0f : 0.0f) - (down ? 1.0f : 0.0f);
    if (f == 0.0f && r == 0.0f && u == 0.0f) return;

    const float clampedDt = std::clamp(dt, 0.0f, 0.1f);
    const float speed = std::max(camera.Distance() * 0.85f, 3.5f) * (speedBoost ? 2.2f : 1.0f);
    camera.MoveLocal(f * speed * clampedDt, r * speed * clampedDt, u * speed * clampedDt);
}

namespace {

float NpcRand01(uint32_t& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(state & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

float NpcRandRange(uint32_t& state, float lo, float hi) {
    return lo + (hi - lo) * NpcRand01(state);
}

} // namespace

void PlayCharacterSession::Reset(Scene& scene) {
    animators_.clear();
    facingYawByObj_.clear();
    lastActionClipIdByObj_.clear();
    npcStates_.clear();
    lastDebugState_.clear();
    scene.thirdPersonCamera.initialized = false;
    scene.extrasWorld.reset();

    for (auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Character && obj.shape != ShapeType::Npc) continue;
        const uint32_t assetId = (obj.shape == ShapeType::Npc && obj.npc.characterAssetId != 0)
            ? obj.npc.characterAssetId
            : obj.characterAssetId;
        const CharacterAsset* ca = scene.FindCharacterAsset(assetId);
        if (!ca) continue;

        AlsAnimator& anim = animators_[obj.id];
        anim.Reset(*ca);

        const glm::vec3 euler = glm::eulerAngles(glm::normalize(obj.initialRotation));
        facingYawByObj_[obj.id] = euler.z;

        if (obj.shape == ShapeType::Npc) {
            std::string summary;
            BuildNpcBehaviorSchedule(*ca, &summary);
            obj.npc.runtimeScheduleSummary = summary;
            obj.npc.runtimeStateLabel = "Acompaniando (listo)";
            NpcAiRuntime rt;
            const uint32_t clockLow = static_cast<uint32_t>(
                std::chrono::steady_clock::now().time_since_epoch().count() & 0xFFFFFFFFull);
            rt.rngState = (obj.id * 2654435761u) ^ clockLow ^ 0xA511E9B3u;
            if (rt.rngState == 0) rt.rngState = 0x9E3779B9u;
            rt.flankSideSign = (NpcRand01(rt.rngState) < 0.5f) ? 1.0f : -1.0f;
            rt.mode = NpcBehaviorMode::Follow;
            rt.modeDurationSec = NpcRandRange(rt.rngState, 5.5f, 11.5f);
            rt.initialized = true;
            npcStates_[obj.id] = std::move(rt);
        }

        obj.skinnedCharacterVertices.resize(ca->bindVertices.size());
        for (size_t i = 0; i < ca->bindVertices.size(); ++i) {
            obj.skinnedCharacterVertices[i].position = ca->bindVertices[i].position;
            obj.skinnedCharacterVertices[i].normal = ca->bindVertices[i].normal;
            obj.skinnedCharacterVertices[i].color = ca->bindVertices[i].color;
        }
    }
}

CharacterInputState PlayCharacterSession::PollInput(
    GLFWwindow* window,
    bool& inOutPrevLmb,
    bool& inOutPrevRmb,
    bool& inOutPrevSpace,
    bool& inOutPrevInteract
) {
    CharacterInputState inp;
    if (!window) return inp;

    inp.moveForward = (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS);
    inp.moveBackward = (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS);
    inp.moveLeft = (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS);
    inp.moveRight = (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS);
    inp.runHeld = (glfwGetKey(window, GLFW_KEY_R) == GLFW_PRESS);
    inp.crouchHeld = (glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS);
    inp.shiftHeld = (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS);

    const bool lmbDown = (glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS);
    const bool rmbDown = (glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS);
    const bool spaceDown = (glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS);
    const bool fDown = (glfwGetKey(window, GLFW_KEY_F) == GLFW_PRESS);

    inp.lmbHeld = lmbDown;
    inp.lmbPressed = (lmbDown && !inOutPrevLmb);
    inp.rmbPressed = (rmbDown && !inOutPrevRmb);
    inp.jumpPressed = (spaceDown && !inOutPrevSpace);
    inp.interactPressed = (fDown && !inOutPrevInteract);

    inOutPrevLmb = lmbDown;
    inOutPrevRmb = rmbDown;
    inOutPrevSpace = spaceDown;
    inOutPrevInteract = fDown;

    for (int k = 32; k <= 348; ++k) {
        if (glfwGetKey(window, k) == GLFW_PRESS) {
            inp.keyStates[k] = true;
        }
    }
    return inp;
}

namespace {

float WrapAngleRadians(float a) {
    constexpr float kPi = 3.14159265359f;
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

bool IsLocomotionOrAmbientSkipClip(const CharacterAnimClip& clip) {
    return clip.role == CharacterAnimRole::Walk ||
           clip.role == CharacterAnimRole::WalkBack ||
           clip.role == CharacterAnimRole::Run ||
           clip.role == CharacterAnimRole::CrouchWalk ||
           clip.role == CharacterAnimRole::CrouchIdle ||
           clip.role == CharacterAnimRole::Jump ||
           clip.role == CharacterAnimRole::Swim;
}

const CharacterAnimClip* FindClipById(const CharacterAsset& ch, uint32_t id) {
    for (const auto& c : ch.animations) {
        if (c.id == id && c.frameCount > 0) return &c;
    }
    return nullptr;
}

const CharacterAnimClip* FindCharacterRoleClip(const CharacterAsset& ch, CharacterAnimRole role) {
    for (const auto& c : ch.animations) {
        if (c.role == role && c.frameCount > 0) return &c;
    }
    return nullptr;
}

} // namespace

std::vector<NpcScheduleSlice> BuildNpcBehaviorSchedule(
    const CharacterAsset& npcChar,
    std::string* outSummary
) {
    std::vector<const CharacterAnimClip*> extraClips;
    for (const auto& c : npcChar.animations) {
        if (c.frameCount <= 0) continue;
        if (IsLocomotionOrAmbientSkipClip(c)) continue;
        extraClips.push_back(&c);
    }

    std::vector<NpcScheduleSlice> plan;
    if (extraClips.empty()) {
        // Fallback: 60% predictive follow + 40% neutral stationary pause near player
        const CharacterAnimClip* idleClip = FindCharacterRoleClip(npcChar, CharacterAnimRole::Idle);
        plan.push_back({NpcSliceKind::FollowPlayer, 0, "Seguir Jugador", 0.60f});
        plan.push_back({NpcSliceKind::ClipForward, idleClip ? idleClip->id : 0u, idleClip ? idleClip->name : "Pausa Neutra", 0.40f});
        if (outSummary) {
            *outSummary = "Seguir (lado/delante): 60% | Reposo neutro: 40%";
        }
        return plan;
    }

    const size_t k = extraClips.size();
    const float followEach = 0.60f / static_cast<float>(k);
    const float extraEach = 0.40f / static_cast<float>(k);
    std::string summary = "Seguir jugador: 60%";

    for (size_t i = 0; i < k; ++i) {
        const CharacterAnimClip* ec = extraClips[i];
        plan.push_back({NpcSliceKind::FollowPlayer, 0, "Seguir Jugador", followEach});
        if (ClipHasAndReverseTag(ec->name)) {
            const float halfShare = extraEach * 0.5f;
            plan.push_back({NpcSliceKind::ClipOrganicReverse, ec->id, ec->name + " (Reversa Organica)", halfShare});
            plan.push_back({NpcSliceKind::ClipForward, ec->id, ec->name + " (Normal)", halfShare});
            summary += " | " + ec->name + ": " + std::to_string(static_cast<int>(std::round(halfShare * 100.0f))) +
                       "% rev + " + std::to_string(static_cast<int>(std::round(halfShare * 100.0f))) + "%";
        } else {
            plan.push_back({NpcSliceKind::ClipForward, ec->id, ec->name, extraEach});
            summary += " | " + ec->name + ": " + std::to_string(static_cast<int>(std::round(extraEach * 100.0f))) + "%";
        }
    }

    if (outSummary) {
        *outSummary = std::move(summary);
    }
    return plan;
}

namespace {

void FillBindVerticesFromStep(const AlsStepResult& animOut, const CharacterAsset& /*ca*/, SceneObject& obj) {
    obj.skinnedCharacterVertices.assign(animOut.vertices.begin(), animOut.vertices.end());
}

bool HasWallTouchTriggerNear(const Scene& scene, const glm::vec3& pos) {
    for (const auto& trig : scene.objects) {
        if (trig.shape != ShapeType::Trigger || trig.trigger.action != TriggerActionType::WallTouchIK) continue;
        if (IsPointNearTriggerVolume(scene, pos + glm::vec3(0.0f, 0.0f, 0.90f), trig, 0.45f, 0.35f)) {
            return true;
        }
    }
    return false;
}

enum class NpcClipCategory : uint8_t {
    AmbientContinuous = 0,
    ExpressiveOneShot = 1,
    PostureToggle = 2
};

NpcClipCategory ClassifyNpcExtraClip(const CharacterAnimClip& clip) {
    if (ClipHasAndReverseTag(clip.name)) {
        return NpcClipCategory::PostureToggle;
    }
    std::string low = clip.name;
    for (char& ch : low) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    const bool isAmbient =
        low.find("idle") != std::string::npos ||
        low.find("breath") != std::string::npos ||
        low.find("stand") != std::string::npos ||
        low.find("look") != std::string::npos ||
        low.find("listen") != std::string::npos ||
        low.find("wait") != std::string::npos ||
        low.find("dance") != std::string::npos ||
        low.find("sit") != std::string::npos ||
        low.find("sleep") != std::string::npos;
    if (!isAmbient &&
        (low.find("wave") != std::string::npos || low.find("salut") != std::string::npos ||
         low.find("clap") != std::string::npos || low.find("point") != std::string::npos ||
         low.find("stretch") != std::string::npos || low.find("pick") != std::string::npos ||
         low.find("greet") != std::string::npos || low.find("cheer") != std::string::npos ||
         low.find("laugh") != std::string::npos || low.find("nod") != std::string::npos ||
         low.find("bow") != std::string::npos)) {
        return NpcClipCategory::ExpressiveOneShot;
    }
    return NpcClipCategory::AmbientContinuous;
}

float ClipNaturalDurationSec(const CharacterAnimClip& clip) {
    const float fps = std::max(clip.fps, 1.0f);
    return static_cast<float>(std::max(clip.frameCount - 1, 1)) / fps;
}

float SampleNaturalHoldDuration(uint32_t& rng, float minShort, float maxShort, float minLong, float maxLong) {
    const float r = NpcRand01(rng);
    if (r < 0.30f) {
        return NpcRandRange(rng, minShort, maxShort);
    }
    if (r < 0.72f) {
        return NpcRandRange(rng, maxShort, (maxShort + minLong) * 0.55f + 1.8f);
    }
    return NpcRandRange(rng, minLong, maxLong);
}

void ChooseNextNpcBehavior(
    const CharacterAsset& npcChar,
    PlayCharacterSession::NpcAiRuntime& ai,
    bool forceFollowOnly
) {
    std::vector<const CharacterAnimClip*> extraClips;
    for (const auto& c : npcChar.animations) {
        if (c.frameCount <= 0) continue;
        if (IsLocomotionOrAmbientSkipClip(c)) continue;
        extraClips.push_back(&c);
    }

    if (forceFollowOnly || extraClips.empty()) {
        ai.mode = PlayCharacterSession::NpcBehaviorMode::Follow;
        ai.activeClipId = 0;
        ai.activeClipName = "Acompaniar Jugador";
        ai.modeElapsedSec = 0.0f;
        ai.modeDurationSec = NpcRandRange(ai.rngState, 5.5f, 12.5f);
        ai.exitFollowUrgent = false;
        return;
    }

    // Weighted probabilistic choice biased gently toward maintaining ~60% Follow / ~40% Extra behavior over time
    const double tot = std::max(ai.totalElapsedSec, 1.0);
    const double followRatio = ai.followAccumSec / tot;
    const float followBias = std::clamp(1.0f + static_cast<float>((0.60 - followRatio) * 1.6), 0.55f, 1.65f);
    const float wFollow = 0.60f * followBias;

    const size_t k = extraClips.size();
    const double targetPerClipRatio = 0.40 / static_cast<double>(k);
    float totalWeight = wFollow;
    std::vector<float> clipWeights(k, 0.0f);
    for (size_t i = 0; i < k; ++i) {
        const double clipRatio = ai.clipUsageSec[extraClips[i]->id] / tot;
        float bias = std::clamp(1.0f + static_cast<float>((targetPerClipRatio - clipRatio) * 2.2), 0.45f, 1.75f);
        if (ai.activeClipId == extraClips[i]->id && k > 1) {
            bias *= 0.45f; // Avoid immediately repeating the exact same animation twice in a row
        }
        clipWeights[i] = (0.40f / static_cast<float>(k)) * bias;
        totalWeight += clipWeights[i];
    }

    float pick = NpcRand01(ai.rngState) * totalWeight;
    if (pick <= wFollow) {
        ai.mode = PlayCharacterSession::NpcBehaviorMode::Follow;
        ai.activeClipId = 0;
        ai.activeClipName = "Acompaniar Jugador";
        ai.modeElapsedSec = 0.0f;
        ai.modeDurationSec = NpcRandRange(ai.rngState, 5.5f, 13.0f);
        ai.exitFollowUrgent = false;
        return;
    }

    pick -= wFollow;
    const CharacterAnimClip* chosen = extraClips.back();
    for (size_t i = 0; i < k; ++i) {
        if (pick <= clipWeights[i]) {
            chosen = extraClips[i];
            break;
        }
        pick -= clipWeights[i];
    }

    ai.activeClipId = chosen->id;
    ai.activeClipName = chosen->name;
    ai.modeElapsedSec = 0.0f;
    ai.exitFollowUrgent = false;
    ai.idleGazeYawOffset = NpcRandRange(ai.rngState, -0.45f, 0.45f);

    const float natDur = std::clamp(ClipNaturalDurationSec(*chosen), 0.9f, 6.0f);
    switch (ClassifyNpcExtraClip(*chosen)) {
    case NpcClipCategory::PostureToggle:
        ai.mode = PlayCharacterSession::NpcBehaviorMode::PostureEnterReverse;
        ai.modeDurationSec = std::clamp(natDur * NpcRandRange(ai.rngState, 1.05f, 1.25f), 1.3f, 3.6f);
        break;
    case NpcClipCategory::ExpressiveOneShot: {
        ai.mode = PlayCharacterSession::NpcBehaviorMode::ExpressiveOneShot;
        const int reps = (natDur < 1.35f && NpcRand01(ai.rngState) < 0.45f) ? 2 : 1;
        ai.modeDurationSec = natDur * static_cast<float>(reps);
        break;
    }
    case NpcClipCategory::AmbientContinuous:
        ai.mode = PlayCharacterSession::NpcBehaviorMode::AmbientContinuous;
        ai.modeDurationSec = SampleNaturalHoldDuration(ai.rngState, 2.4f, 4.6f, 8.8f, 14.5f);
        break;
    }
}

bool ComputeTerrainSafeSteerXY(
    const Scene& scene,
    const PhysicsWorld& physics,
    uint32_t npcObjId,
    const glm::vec3& npcPos,
    const glm::vec2& desiredDirXY,
    glm::vec2& outSafeDirXY,
    float& outSpeedScale
) {
    static constexpr float kAnglesDeg[] = {0.0f, 26.0f, -26.0f, 54.0f, -54.0f, 84.0f, -84.0f};
    constexpr float kDegToRad = 0.0174532925f;

    float bestScore = -1e9f;
    bool foundSafe = false;
    glm::vec2 bestDir(0.0f);
    float bestScale = 0.0f;

    for (float deg : kAnglesDeg) {
        const float a = deg * kDegToRad;
        const float ca = std::cos(a);
        const float sa = std::sin(a);
        const glm::vec2 cand(desiredDirXY.x * ca - desiredDirXY.y * sa,
                             desiredDirXY.x * sa + desiredDirXY.y * ca);

        // 1. Check wall / obstacle clearance ahead at torso & knee heights
        const RaycastHit torsoHit = physics.RaycastScene(
            scene, npcPos + glm::vec3(0.0f, 0.0f, 0.92f), glm::vec3(cand.x, cand.y, 0.0f), 1.10f, npcObjId
        );
        if (torsoHit.hit && torsoHit.distance < 0.72f) {
            continue;
        }
        const RaycastHit kneeHit = physics.RaycastScene(
            scene, npcPos + glm::vec3(0.0f, 0.0f, 0.48f), glm::vec3(cand.x, cand.y, 0.0f), 0.90f, npcObjId
        );
        if (kneeHit.hit && kneeHit.distance < 0.60f) {
            continue;
        }

        // 2. Check ground presence & drop-off cliff avoidance at near (0.65m) and lookahead (1.25m)
        const glm::vec3 probeNearOrig(npcPos.x + cand.x * 0.65f, npcPos.y + cand.y * 0.65f, npcPos.z + 1.15f);
        const RaycastHit nearFloor = physics.RaycastScene(scene, probeNearOrig, glm::vec3(0.0f, 0.0f, -1.0f), 2.70f, npcObjId);
        if (!nearFloor.hit || nearFloor.normal.z < 0.56f || (npcPos.z - nearFloor.position.z) > 1.25f) {
            continue; // Drop-off cliff or void directly ahead!
        }

        const glm::vec3 probeFarOrig(npcPos.x + cand.x * 1.25f, npcPos.y + cand.y * 1.25f, npcPos.z + 1.35f);
        const RaycastHit farFloor = physics.RaycastScene(scene, probeFarOrig, glm::vec3(0.0f, 0.0f, -1.0f), 2.95f, npcObjId);
        const bool farOk = farFloor.hit && farFloor.normal.z >= 0.54f && (npcPos.z - farFloor.position.z) <= 1.35f;

        const float alignScore = ca; // 1.0 straight ahead, lower for sharper turns
        const float floorScore = farOk ? 0.55f : -0.25f;
        const float score = alignScore + floorScore;
        if (score > bestScore) {
            bestScore = score;
            foundSafe = true;
            bestDir = cand;
            bestScale = farOk ? 1.0f : 0.42f;
        }
    }

    if (!foundSafe) {
        outSafeDirXY = glm::vec2(0.0f);
        outSpeedScale = 0.0f;
        return false;
    }
    outSafeDirXY = bestDir;
    outSpeedScale = bestScale;
    return true;
}

bool HasClearChestLos(
    const Scene& scene,
    const PhysicsWorld& physics,
    uint32_t npcObjId,
    uint32_t playerObjId,
    const glm::vec3& fromPos,
    const glm::vec3& toPos
) {
    const glm::vec3 a = fromPos + glm::vec3(0.0f, 0.0f, 1.0f);
    const glm::vec3 b = toPos + glm::vec3(0.0f, 0.0f, 1.0f);
    const glm::vec3 diff = b - a;
    const float dist = glm::length(diff);
    if (dist < 0.35f) return true;
    const RaycastHit hit = physics.RaycastScene(scene, a, diff / dist, dist, npcObjId);
    if (!hit.hit) return true;
    if (playerObjId != 0 && hit.objectId == playerObjId) return true;
    return hit.distance >= (dist - 0.55f);
}

glm::vec3 SelectNpcSearchTarget(
    const Scene& scene,
    const PhysicsWorld& physics,
    uint32_t npcObjId,
    uint32_t playerObjId,
    const glm::vec3& npcPos,
    const glm::vec3& playerPos,
    std::vector<glm::vec3>& breadcrumbs
) {
    while (!breadcrumbs.empty() && glm::length(breadcrumbs.front() - npcPos) < 1.65f) {
        breadcrumbs.erase(breadcrumbs.begin());
    }

    const float zDiffDirect = std::abs(playerPos.z - npcPos.z);
    if (zDiffDirect < 3.2f && HasClearChestLos(scene, physics, npcObjId, playerObjId, npcPos, playerPos)) {
        return playerPos;
    }

    // Prefer the newest breadcrumb with clear LOS so NPC navigates cleanly around walls and ramps
    for (size_t i = breadcrumbs.size(); i > 0; --i) {
        const glm::vec3& bc = breadcrumbs[i - 1];
        if (std::abs(bc.z - npcPos.z) < 3.2f &&
            HasClearChestLos(scene, physics, npcObjId, playerObjId, npcPos, bc)) {
            return bc;
        }
    }

    if (!breadcrumbs.empty()) {
        return breadcrumbs.front();
    }
    return playerPos;
}

} // namespace

void PlayCharacterSession::Step(
    Scene& scene,
    PhysicsWorld& physics,
    Camera& camera,
    AudioEngine* audio,
    const CharacterInputState& input,
    float mouseDeltaX,
    float mouseDeltaY,
    float dt,
    BogeBlastWorld* bogeBlast
) {
    SceneObject* charObj = nullptr;
    for (auto& obj : scene.objects) {
        if (obj.shape == ShapeType::Character && obj.characterAssetId != 0) {
            charObj = &obj;
            break;
        }
    }
    const CharacterAsset* ca = charObj ? scene.FindCharacterAsset(charObj->characterAssetId) : nullptr;
    const float clampedDt = std::clamp(dt, 1e-4f, 0.05f);

    if (charObj && ca) {

    auto& camCfg = scene.thirdPersonCamera;
    if (camCfg.enabled) {
        camCfg.yaw -= mouseDeltaX * camCfg.sensitivity;
        camCfg.pitch = std::clamp(camCfg.pitch + mouseDeltaY * camCfg.sensitivity, -0.65f, 1.15f);
    }

    const float viewYaw = camCfg.enabled ? camCfg.yaw : camera.Yaw();
    const glm::vec2 camForwardXY = glm::normalize(glm::vec2(-std::cos(viewYaw), -std::sin(viewYaw)));
    const glm::vec2 camRightXY = glm::vec2(camForwardXY.y, -camForwardXY.x);

    const float moveF = (input.moveForward ? 1.0f : 0.0f) - (input.moveBackward ? 1.0f : 0.0f);
    const float moveR = (input.moveRight ? 1.0f : 0.0f) - (input.moveLeft ? 1.0f : 0.0f);
    glm::vec2 moveDirXY = camForwardXY * moveF + camRightXY * moveR;
    const float moveLen = glm::length(moveDirXY);
    if (moveLen > 1e-4f) {
        moveDirXY /= moveLen;
    } else {
        moveDirXY = glm::vec2(0.0f);
    }

    const PegoCharacterState prePhys = physics.GetCharacterState(charObj->id);
    const bool inWaterPre = prePhys.inWater;
    float targetSpeed = ca->walkSpeed;
    if (inWaterPre) {
        targetSpeed = ca->swimSpeed;
    } else if (input.crouchHeld || physics.IsCharacterCrouched(charObj->id)) {
        // Still crouched under a low ceiling after releasing Ctrl: keep the crouch speed until there is room
        targetSpeed = ca->crouchSpeed;
    } else if (input.runHeld) {
        targetSpeed = ca->runSpeed;
    }
    if (!inWaterPre && prePhys.wadingDepth > 0.30f) {
        // Wading through knee-to-chest deep water slows you down (up to 45% at chest height)
        targetSpeed *= std::clamp(1.0f - (prePhys.wadingDepth - 0.30f) * 0.5f, 0.55f, 1.0f);
    }
    const glm::vec3 desiredVelXY(moveDirXY.x * targetSpeed, moveDirXY.y * targetSpeed, 0.0f);

    if (ca->characterPhysicsApplied && charObj->physicsEnabled) {
        physics.StepCharacter(
            scene,
            *charObj,
            desiredVelXY,
            input.jumpPressed,
            ca->jumpSpeed,
            input.crouchHeld && !inWaterPre,
            ca->stepUpHeight,
            clampedDt
        );
    } else {
        charObj->position += desiredVelXY * clampedDt;
    }

    const PegoCharacterState postPhys = physics.GetCharacterState(charObj->id);

    float& yaw = facingYawByObj_[charObj->id];
    const std::string& prevLabel = animators_[charObj->id].CurrentStateLabel();
    const bool isAimState = (prevLabel.find("Apunt") != std::string::npos ||
                             prevLabel.find("Dispar") != std::string::npos ||
                             prevLabel.find("Listo") != std::string::npos);
    const bool aimingOrStrafing = (input.shiftHeld && input.lmbHeld) ||
                                  (isAimState && (input.shiftHeld || input.lmbHeld)) ||
                                  (input.moveBackward && !input.moveForward);
    if (aimingOrStrafing) {
        const float targetYaw = std::atan2(camForwardXY.x, -camForwardXY.y);
        yaw += WrapAngleRadians(targetYaw - yaw) * std::clamp(clampedDt * 16.0f, 0.0f, 1.0f);
    } else if (moveLen > 1e-4f) {
        const float targetYaw = std::atan2(moveDirXY.x, -moveDirXY.y);
        yaw += WrapAngleRadians(targetYaw - yaw) * std::clamp(clampedDt * 12.0f, 0.0f, 1.0f);
    }
    charObj->rotation = glm::angleAxis(yaw, glm::vec3(0.0f, 0.0f, 1.0f));

    bool inWallTouch = false;
    SceneObject* activeInteractTrigger = nullptr;
    bool inSoundTriggerWithKey = false; // inside a sound trigger that listens to F
    for (auto& trig : scene.objects) {
        if (trig.shape != ShapeType::Trigger) continue;
        if (!IsPointNearTriggerVolume(scene, charObj->position + glm::vec3(0.0f, 0.0f, 0.90f), trig, 0.45f, 0.35f)) {
            continue;
        }
        if (trig.trigger.action == TriggerActionType::WallTouchIK) {
            inWallTouch = true;
        } else if (trig.trigger.action == TriggerActionType::InteractCharacter) {
            activeInteractTrigger = &trig;
        } else if (trig.trigger.action == TriggerActionType::TriggerAudio &&
                   trig.trigger.audioActivation != TriggerAudioActivation::OnEnter) {
            inSoundTriggerWithKey = true;
            if (input.interactPressed && audio) {
                audio->TriggerByTriggerBox(scene, trig.id, trig.trigger.targetAudioObjectId);
            }
        }
    }

    if (input.interactPressed && activeInteractTrigger) {
        activeInteractTrigger->trigger.triggeredByInteract = true;
        if (audio) {
            audio->TriggerByTriggerBox(scene, activeInteractTrigger->id, activeInteractTrigger->trigger.targetAudioObjectId);
        }
        if (activeInteractTrigger->trigger.targetObjectId != 0) {
            if (SceneObject* tgt = scene.FindById(activeInteractTrigger->trigger.targetObjectId)) {
                if (tgt->shape == ShapeType::Audio && audio) {
                    audio->TriggerByTriggerBox(scene, activeInteractTrigger->id, tgt->id);
                } else if (tgt->shape == ShapeType::Light) {
                    tgt->light.intensity = (tgt->light.intensity > 0.1f) ? 0.0f : 4.5f;
                } else {
                    auto& ta = tgt->triggerAnim;
                    if (ta.state == TriggerAnimState::IdleUncontrolled) {
                        float sF = scene.timeline.frameStart;
                        float eF = scene.timeline.frameEnd;
                        ComputeObjectAnimFrameSpan(scene, *tgt, sF, eF);
                        ta.controllerTriggerId = activeInteractTrigger->id;
                        ta.animStartFrame = sF;
                        ta.animEndFrame = eF;
                        ta.currentAnimFrame = sF;
                        ta.kinematicElapsed = 0.0f;
                        ta.state = TriggerAnimState::PausedAtStart;
                    }
                    ta.reverseWhenExited = (activeInteractTrigger->trigger.interactPlayMode == TriggerInteractPlayMode::PlayAndReverse);

                    if (ta.state == TriggerAnimState::PausedAtStart ||
                        ta.state == TriggerAnimState::WaitingReverse ||
                        ta.state == TriggerAnimState::PlayingReverse) {
                        ta.reverseWaitTimer = 0.0f;
                        ta.state = TriggerAnimState::PlayingForward;
                    } else if (ta.state == TriggerAnimState::HeldAtEnd) {
                        if (!ta.reverseWhenExited) {
                            ta.currentAnimFrame = ta.animStartFrame;
                            ta.kinematicElapsed = 0.0f;
                            ta.state = TriggerAnimState::PlayingForward;
                        } else if (ta.heldByCinematic) {
                            ta.state = TriggerAnimState::PlayingReverse; // Left open by a cinematic: F closes it
                        }
                        ta.heldByCinematic = ta.heldZoneLeft = false;
                    } else if (ta.state == TriggerAnimState::PlayingForward &&
                               !ta.reverseWhenExited &&
                               activeInteractTrigger->trigger.togglePlayOnInteract &&
                               !ObjectHasTimelineAnimation(*tgt) &&
                               tgt->kinematicBehavior != KinematicBehavior::None) {
                        ta.state = TriggerAnimState::HeldAtEnd;
                    }
                    if (activeInteractTrigger->trigger.lockedToObject && activeInteractTrigger->trigger.playVideoOnInteract) {
                        ta.videoTriggeredControlled = true;
                        ta.videoPlayheadActive = !(ta.videoPlayheadActive && activeInteractTrigger->trigger.togglePlayOnInteract);
                        if (audio) {
                            if (ta.videoPlayheadActive) {
                                audio->TriggerByTriggerBox(scene, activeInteractTrigger->id, activeInteractTrigger->trigger.targetAudioObjectId);
                            } else {
                                audio->StopByTriggerBox(scene, activeInteractTrigger->id);
                            }
                        }
                    }
                }
            }
        }
    }

    CharacterPhysicsState alsPhys;
    alsPhys.worldPosition = charObj->position;
    alsPhys.facingYaw = yaw;
    alsPhys.horizontalVelocity = postPhys.hasCharacter
        ? glm::vec3(postPhys.linearVelocity.x, postPhys.linearVelocity.y, 0.0f)
        : desiredVelXY;
    alsPhys.verticalVelocity = postPhys.hasCharacter ? postPhys.linearVelocity.z : 0.0f;
    // Debounce tiny <90ms step-down gaps on stairs/spawn while still jumping immediately when jump impulse fires
    alsPhys.isGrounded = postPhys.hasCharacter
        ? (postPhys.grounded || (!input.jumpPressed && postPhys.airtimeSeconds < 0.09f && postPhys.linearVelocity.z <= 1.2f))
        : true;
    alsPhys.inWater = postPhys.inWater;
    alsPhys.waterSurfaceZ = postPhys.waterSurfaceZ;
    alsPhys.inWallTouchTrigger = inWallTouch;
    // F belongs to the trigger while inside it: the character's own F animation stays suspended
    alsPhys.inInteractTrigger = (activeInteractTrigger != nullptr) || inSoundTriggerWithKey;
    alsPhys.gravityZ = scene.pegoGlobal.gravityZ;

    const SceneRaycastCallback rayCb = [&](const glm::vec3& orig, const glm::vec3& dir, float maxDist) {
        const RaycastHit rh = physics.RaycastScene(scene, orig, dir, maxDist, charObj->id);
        RaycastHitResult res;
        res.hit = rh.hit;
        res.point = rh.position;
        res.normal = rh.normal;
        res.distance = rh.distance;
        return res;
    };

    AlsAnimator& animator = animators_[charObj->id];
    // The pose follows the physics capsule: under a low ceiling the character stays crouched (no head through it)
    CharacterInputState animInput = input;
    if (!postPhys.inWater && physics.IsCharacterCrouched(charObj->id)) animInput.crouchHeld = true;
    const AlsStepResult animOut = animator.Update(*ca, animInput, alsPhys, rayCb, clampedDt);
    lastDebugState_ = animOut.stateDebugLabel;
    if (animOut.vertices.size() == ca->bindVertices.size()) {
        charObj->skinnedCharacterVertices.resize(animOut.vertices.size());
        for (size_t i = 0; i < animOut.vertices.size(); ++i) {
            charObj->skinnedCharacterVertices[i].position = animOut.vertices[i].position;
            charObj->skinnedCharacterVertices[i].normal = animOut.vertices[i].normal;
            charObj->skinnedCharacterVertices[i].color = animOut.vertices[i].color;
        }
    }

    {
        glm::vec3 aim(0.0f);
        if (animOut.activeUpperClipId != 0 && !scene.animExtras.empty()) { // Shots go to the point the camera looks at
            const glm::vec3 eye = camera.Position(), look = glm::normalize(camera.Target() - eye);
            const RaycastHit seen = physics.RaycastScene(scene, eye + look * 1.0f, look, 60.0f, charObj->id);
            aim = (seen.hit ? seen.position : eye + look * 60.0f) - (charObj->position + glm::vec3(0.0f, 0.0f, 1.35f));
            if (glm::dot(aim, look) < 1.0f) aim = look;
        }
        SubmitExtras(scene, *charObj, *ca, animator, animOut, alsPhys.isGrounded, aim);
    }

    if (bogeBlast) {
        const glm::vec3 charForward(std::sin(yaw), -std::cos(yaw), 0.0f);
        const glm::vec3 camDir = camera.Target() - camera.Position();
        const glm::vec3 camForward = (glm::length(camDir) > 1e-4f) ? glm::normalize(camDir) : charForward;
        const glm::vec3 runStrikerVel(desiredVelXY.x, desiredVelXY.y, postPhys.linearVelocity.z);
        const glm::vec3 meleeStrikerVel = (glm::length(desiredVelXY) > 1.0f) ? runStrikerVel : (charForward * 4.5f);
        if (animOut.aimShotFired) {
            bogeBlast->TriggerCharacterActionDamage(
                scene, physics, charObj->id, charObj->position,
                camera.Position(), camForward, CharacterAnimRole::AimShoot, animOut.activeUpperClipId, 1.35f,
                camForward * 24.0f, 2.5f
            );
        }
        if (animOut.primaryAttackStarted) {
            bogeBlast->TriggerCharacterActionDamage(
                scene, physics, charObj->id, charObj->position,
                charObj->position + glm::vec3(0, 0, 1.0f), charForward,
                CharacterAnimRole::AttackPrimary, animOut.activeUpperClipId, 1.15f,
                meleeStrikerVel, 70.0f
            );
        }
        if (animOut.secondaryAttackStarted) {
            bogeBlast->TriggerCharacterActionDamage(
                scene, physics, charObj->id, charObj->position,
                charObj->position + glm::vec3(0, 0, 1.0f), charForward,
                CharacterAnimRole::AttackSecondary, animOut.activeUpperClipId, 1.15f,
                meleeStrikerVel, 75.0f
            );
        }
        if (animOut.interactTriggered) {
            bogeBlast->TriggerCharacterActionDamage(
                scene, physics, charObj->id, charObj->position,
                charObj->position + glm::vec3(0, 0, 1.0f), charForward,
                CharacterAnimRole::Interact, animOut.activeUpperClipId, 1.0f,
                charForward * 2.8f, 60.0f
            );
        }
        if (input.runHeld && glm::length(desiredVelXY) > 0.5f) {
            bogeBlast->TriggerCharacterActionDamage(
                scene, physics, charObj->id, charObj->position,
                charObj->position + glm::vec3(0, 0, 0.9f), charForward,
                CharacterAnimRole::Run, animOut.activeBaseClipId, 0.90f,
                runStrikerVel, 75.0f
            );
        }
        if (input.jumpPressed || (!prePhys.grounded && postPhys.grounded && prePhys.linearVelocity.z < -2.4f)) {
            const glm::vec3 slamVel(desiredVelXY.x, desiredVelXY.y, std::min(postPhys.linearVelocity.z, -2.5f));
            bogeBlast->TriggerCharacterActionDamage(
                scene, physics, charObj->id, charObj->position,
                charObj->position + glm::vec3(0, 0, 0.8f), charForward,
                CharacterAnimRole::Jump, animOut.activeBaseClipId, 1.15f,
                slamVel + charForward * 1.8f, 75.0f
            );
        }
        uint32_t& prevClip = lastActionClipIdByObj_[charObj->id];
        if (animOut.activeUpperClipId != 0 && animOut.activeUpperClipId != prevClip) {
            bogeBlast->TriggerCharacterActionDamage(
                scene, physics, charObj->id, charObj->position,
                charObj->position + glm::vec3(0, 0, 1.0f), charForward,
                CharacterAnimRole::Custom, animOut.activeUpperClipId, 1.1f,
                meleeStrikerVel, 70.0f
            );
        }
        prevClip = animOut.activeUpperClipId;
    }

    if (camCfg.enabled) {
        const glm::vec3 baseFocus = charObj->position + glm::vec3(0.0f, 0.0f, camCfg.heightOffsetMeters);
        const glm::vec3 shoulderDelta(camRightXY.x * camCfg.shoulderOffsetMeters, camRightXY.y * camCfg.shoulderOffsetMeters, 0.0f);
        glm::vec3 targetFocus = baseFocus + shoulderDelta;
        const float shoulderMag = glm::length(shoulderDelta);
        if (shoulderMag > 0.02f) {
            const RaycastHit shHit = physics.RaycastScene(
                scene, baseFocus, shoulderDelta, shoulderMag + camCfg.collisionRadiusMeters, charObj->id
            );
            if (shHit.hit && shHit.distance < shoulderMag + camCfg.collisionRadiusMeters) {
                const float safeSpan = std::max(0.0f, shHit.distance - camCfg.collisionRadiusMeters);
                targetFocus = baseFocus + (shoulderDelta / shoulderMag) * safeSpan;
            }
        }

        if (!camCfg.initialized) {
            camCfg.smoothedFocus = targetFocus;
            camCfg.smoothedDistance = camCfg.distanceMeters;
            camCfg.initialized = true;
        } else {
            const float focusAlpha = std::clamp(clampedDt * camCfg.smoothSpeed, 0.0f, 1.0f);
            camCfg.smoothedFocus = glm::mix(camCfg.smoothedFocus, targetFocus, focusAlpha);
            // Prevent lagging focus from clipping inside solid walls
            const glm::vec3 focusDelta = camCfg.smoothedFocus - baseFocus;
            const float focusDist = glm::length(focusDelta);
            if (focusDist > 0.02f) {
                const RaycastHit focusHit = physics.RaycastScene(
                    scene, baseFocus, focusDelta, focusDist + camCfg.collisionRadiusMeters, charObj->id
                );
                if (focusHit.hit && focusHit.distance < focusDist + camCfg.collisionRadiusMeters) {
                    camCfg.smoothedFocus = baseFocus + (focusDelta / focusDist) * std::max(0.0f, focusHit.distance - camCfg.collisionRadiusMeters);
                }
            }
        }

        const float cosP = std::cos(camCfg.pitch);
        const glm::vec3 springDir(cosP * std::cos(camCfg.yaw), cosP * std::sin(camCfg.yaw), std::sin(camCfg.pitch));
        float desiredDist = camCfg.distanceMeters;
        const RaycastHit wallHit = physics.RaycastScene(
            scene,
            camCfg.smoothedFocus,
            springDir,
            camCfg.distanceMeters + camCfg.collisionRadiusMeters,
            charObj->id
        );
        if (wallHit.hit) {
            desiredDist = std::clamp(wallHit.distance - camCfg.collisionRadiusMeters, 0.08f, camCfg.distanceMeters);
        }

        if (desiredDist < camCfg.smoothedDistance) {
            // Instant pull-in when colliding with a wall so the camera never clips into dark interior geometry
            camCfg.smoothedDistance = desiredDist;
        } else {
            const float outRate = camCfg.smoothSpeed * 0.60f;
            camCfg.smoothedDistance = glm::mix(
                camCfg.smoothedDistance,
                desiredDist,
                std::clamp(clampedDt * outRate, 0.0f, 1.0f)
            );
        }
        camera.FrameScene(camCfg.smoothedFocus, camCfg.smoothedDistance, camCfg.yaw, camCfg.pitch);
    }
    } // end if (charObj && ca)

    // Companion NPC AI Simulation Loop (Probabilistic Behavior Director + Terrain-Safe Navigation)
    const CharacterAsset* playerCharAsset = ca;
    const CharacterAnimClip* playerSwimClip = playerCharAsset
        ? FindCharacterRoleClip(*playerCharAsset, CharacterAnimRole::Swim)
        : nullptr;

    for (auto& npcObj : scene.objects) {
        if (npcObj.shape != ShapeType::Npc || !npcObj.npc.enabled) continue;
        const uint32_t npcAid = (npcObj.npc.characterAssetId != 0) ? npcObj.npc.characterAssetId : npcObj.characterAssetId;
        const CharacterAsset* npcChar = scene.FindCharacterAsset(npcAid);
        if (!npcChar || npcChar->bones.empty() || npcChar->bindVertices.empty()) continue;

        NpcAiRuntime& ai = npcStates_[npcObj.id];
        if (!ai.initialized) {
            const uint32_t clockLow = static_cast<uint32_t>(
                std::chrono::steady_clock::now().time_since_epoch().count() & 0xFFFFFFFFull);
            ai.rngState = (npcObj.id * 2654435761u) ^ clockLow ^ 0xA511E9B3u;
            if (ai.rngState == 0) ai.rngState = 0x9E3779B9u;
            ai.flankSideSign = (NpcRand01(ai.rngState) < 0.5f) ? 1.0f : -1.0f;
            ai.mode = NpcBehaviorMode::Follow;
            ai.modeDurationSec = NpcRandRange(ai.rngState, 5.5f, 11.5f);
            ai.initialized = true;
        }
        // The behavior plan only depends on the NPC's clip list: rebuild it when that changes, not every frame
        const size_t planKey = npcChar->animations.size() * 2654435761u ^ static_cast<size_t>(npcAid);
        if (!ai.hasPlanSummary || ai.planSummaryKey != planKey || npcObj.npc.runtimeScheduleSummary.empty()) {
            std::string planSummary;
            BuildNpcBehaviorSchedule(*npcChar, &planSummary);
            npcObj.npc.runtimeScheduleSummary = planSummary;
            ai.planSummaryKey = planKey;
            ai.hasPlanSummary = true;
        }

        // Track playable character (or camera reference if standalone) velocity & heading for smooth side/ahead prediction
        const glm::vec3 playerRefPos = charObj ? charObj->position : camera.Target();
        const glm::vec2 playerPosXY(playerRefPos.x, playerRefPos.y);
        if (!ai.hasPlayerPrevPos) {
            ai.prevPlayerPosXY = playerPosXY;
            ai.hasPlayerPrevPos = true;
        } else {
            const glm::vec2 instVel = (playerPosXY - ai.prevPlayerPosXY) / std::max(clampedDt, 1e-4f);
            ai.smoothedPlayerVelXY = glm::mix(ai.smoothedPlayerVelXY, instVel, std::clamp(clampedDt * 6.0f, 0.0f, 1.0f));
            ai.prevPlayerPosXY = playerPosXY;
        }
        const float playerSpeed = glm::length(ai.smoothedPlayerVelXY);
        const float pYaw = charObj ? facingYawByObj_[charObj->id] : camera.Yaw();
        const glm::vec2 playerFwdXY = (playerSpeed > 0.35f)
            ? (ai.smoothedPlayerVelXY / playerSpeed)
            : glm::vec2(std::sin(pYaw), -std::cos(pYaw));
        const glm::vec2 playerRightXY(playerFwdXY.y, -playerFwdXY.x);

        ai.flankSwitchTimerSec += clampedDt;
        if (ai.flankSwitchTimerSec >= 6.4f) {
            ai.flankSwitchTimerSec = 0.0f;
            if (playerSpeed > 0.45f) {
                ai.leadAheadMode = (NpcRand01(ai.rngState) < std::clamp(npcObj.npc.leadAheadRatio, 0.0f, 1.0f));
            } else {
                ai.leadAheadMode = false;
            }
            if (!ai.leadAheadMode && NpcRand01(ai.rngState) < 0.60f) {
                ai.flankSideSign = -ai.flankSideSign;
            }
        }

        const glm::vec2 npcPosXY(npcObj.position.x, npcObj.position.y);
        const float distToPlayer = glm::length(playerPosXY - npcPosXY);
        const float dist3DToPlayer = glm::length(playerRefPos - npcObj.position);
        const float distMaxPlayer = std::max(distToPlayer, dist3DToPlayer);
        const float followDist = std::clamp(npcObj.npc.followDistanceMeters, 1.80f, 8.0f);
        constexpr float kNpcActiveSearchDistMeters = 10.0f;
        const bool beyondSearchThreshold = (distMaxPlayer > kNpcActiveSearchDistMeters);

        // Record player terrain breadcrumbs when grounded (helps NPC trace corners/ramps during >10m search)
        const bool playerGrounded = (!charObj) || physics.GetCharacterState(charObj->id).grounded;
        if (playerGrounded) {
            if (ai.playerBreadcrumbs.empty() ||
                glm::length(playerRefPos - ai.playerBreadcrumbs.back()) >= 1.6f) {
                ai.playerBreadcrumbs.push_back(playerRefPos);
                if (ai.playerBreadcrumbs.size() > 48) {
                    ai.playerBreadcrumbs.erase(ai.playerBreadcrumbs.begin());
                }
            }
        }

        const PegoCharacterState preNpcPhys = physics.GetCharacterState(npcObj.id);
        const bool npcInWater = preNpcPhys.inWater;

        // Track weighted time stats & drive state transitions
        ai.totalElapsedSec += clampedDt;
        ai.modeElapsedSec += clampedDt;
        if (ai.mode == NpcBehaviorMode::Follow || ai.mode == NpcBehaviorMode::SearchingPlayer) {
            ai.followAccumSec += clampedDt;
        } else {
            ai.extraAccumSec += clampedDt;
            if (ai.activeClipId != 0) {
                ai.clipUsageSec[ai.activeClipId] += clampedDt;
            }
        }

        // Preserve NPC autonomous own-life inside <= 10.0m; switch to active Search ONLY when player exceeds 10.0m!
        if (!npcInWater) {
            if (ai.mode == NpcBehaviorMode::SearchingPlayer) {
                const uint32_t playerObjId = charObj ? charObj->id : 0u;
                const bool reunited = (distMaxPlayer <= std::max(followDist * 1.65f, 3.8f)) &&
                                      HasClearChestLos(scene, physics, npcObj.id, playerObjId, npcObj.position, playerRefPos);
                if (reunited || distMaxPlayer <= followDist * 1.35f) {
                    ai.mode = NpcBehaviorMode::Follow;
                    ai.activeClipId = 0;
                    ai.activeClipName = "Acompaniar Jugador";
                    ai.modeElapsedSec = 0.0f;
                    ai.modeDurationSec = NpcRandRange(ai.rngState, 5.5f, 12.5f);
                    ai.exitFollowUrgent = false;
                }
            } else if (beyondSearchThreshold) {
                if (ai.mode == NpcBehaviorMode::PostureEnterReverse) {
                    ai.mode = NpcBehaviorMode::PostureExitForward;
                    ai.exitFollowUrgent = true;
                    const CharacterAnimClip* c = FindClipById(*npcChar, ai.activeClipId);
                    const float exitDur = c ? std::clamp(ClipNaturalDurationSec(*c), 1.1f, 3.2f) : 1.6f;
                    const float equivU = 1.0f - (ai.modeElapsedSec / std::max(ai.modeDurationSec, 0.2f));
                    ai.modeElapsedSec = exitDur * std::clamp(equivU, 0.0f, 0.85f);
                    ai.modeDurationSec = exitDur;
                } else if (ai.mode == NpcBehaviorMode::PostureHold) {
                    ai.mode = NpcBehaviorMode::PostureExitForward;
                    ai.exitFollowUrgent = true;
                    ai.modeElapsedSec = 0.0f;
                    const CharacterAnimClip* c = FindClipById(*npcChar, ai.activeClipId);
                    ai.modeDurationSec = c ? std::clamp(ClipNaturalDurationSec(*c), 1.2f, 3.4f) : 1.8f;
                } else if (ai.mode != NpcBehaviorMode::PostureExitForward) {
                    ai.mode = NpcBehaviorMode::SearchingPlayer;
                    ai.activeClipId = 0;
                    ai.activeClipName = "Buscar Jugador";
                    ai.modeElapsedSec = 0.0f;
                    ai.modeDurationSec = 10.0f;
                    ai.runningPace = true;
                    ai.searchScanTimerSec = 0.0f;
                }
            } else if (ai.mode == NpcBehaviorMode::Follow) {
                if (ai.modeElapsedSec >= ai.modeDurationSec && distToPlayer <= followDist * 1.45f && playerSpeed < 0.45f) {
                    ChooseNextNpcBehavior(*npcChar, ai, false);
                } else if (ai.modeElapsedSec >= ai.modeDurationSec && playerSpeed >= 0.45f) {
                    // Stay following smoothly while player travels
                    ai.modeDurationSec = ai.modeElapsedSec + NpcRandRange(ai.rngState, 3.0f, 6.0f);
                }
            } else if (ai.mode == NpcBehaviorMode::AmbientContinuous || ai.mode == NpcBehaviorMode::ExpressiveOneShot) {
                if (ai.modeElapsedSec >= ai.modeDurationSec) {
                    ChooseNextNpcBehavior(*npcChar, ai, false);
                }
            } else if (ai.mode == NpcBehaviorMode::PostureEnterReverse) {
                if (ai.modeElapsedSec >= ai.modeDurationSec) {
                    // Transition seamlessly from lying-down entry into variable-duration rest on the ground!
                    ai.mode = NpcBehaviorMode::PostureHold;
                    ai.modeElapsedSec = 0.0f;
                    ai.modeDurationSec = SampleNaturalHoldDuration(ai.rngState, 3.2f, 5.2f, 8.8f, 13.5f);
                }
            } else if (ai.mode == NpcBehaviorMode::PostureHold) {
                if (ai.modeElapsedSec >= ai.modeDurationSec) {
                    // Stand up smoothly when own natural resting duration ends
                    ai.mode = NpcBehaviorMode::PostureExitForward;
                    ai.exitFollowUrgent = false;
                    ai.modeElapsedSec = 0.0f;
                    const CharacterAnimClip* c = FindClipById(*npcChar, ai.activeClipId);
                    ai.modeDurationSec = c ? std::clamp(ClipNaturalDurationSec(*c), 1.2f, 3.4f) : 1.8f;
                }
            } else if (ai.mode == NpcBehaviorMode::PostureExitForward) {
                if (ai.modeElapsedSec >= ai.modeDurationSec) {
                    if (beyondSearchThreshold) {
                        ai.mode = NpcBehaviorMode::SearchingPlayer;
                        ai.activeClipId = 0;
                        ai.activeClipName = "Buscar Jugador";
                        ai.modeElapsedSec = 0.0f;
                        ai.modeDurationSec = 10.0f;
                        ai.runningPace = true;
                        ai.searchScanTimerSec = 0.0f;
                    } else {
                        ChooseNextNpcBehavior(*npcChar, ai, ai.exitFollowUrgent || distToPlayer > followDist * 2.0f);
                    }
                }
            }
        }

        glm::vec2 desiredVelXY(0.0f);
        CharacterInputState npcInput;
        CharacterAnimOverride animOverride;
        bool useOverride = false;

        if (npcInWater) {
            const glm::vec2 toFollow = (playerPosXY + playerRightXY * (followDist * 0.9f)) - npcPosXY;
            const float d = glm::length(toFollow);
            if (d > 0.75f) {
                const float spd = std::min(beyondSearchThreshold ? npcObj.npc.runSpeed : npcObj.npc.walkSpeed, (d - 0.55f) * 1.35f);
                desiredVelXY = (toFollow / d) * std::max(spd, 0.0f);
                if (spd > 0.2f) npcInput.moveForward = true;
            }
            const CharacterAnimClip* npcOwnSwim = FindCharacterRoleClip(*npcChar, CharacterAnimRole::Swim);
            if (!npcOwnSwim && playerSwimClip) {
                useOverride = true;
                animOverride.active = true;
                animOverride.clip = playerSwimClip;
                animOverride.sourceRig = playerCharAsset;
                animOverride.loop = true;
                animOverride.blendDurationSec = 0.28f;
                animOverride.stateLabel = beyondSearchThreshold ? "Buscando (Nadando)" : "Nadando (Companero)";
            }
            npcObj.npc.runtimeStateLabel = beyondSearchThreshold ? "Buscando al jugador (nadando)" : "Nadando junto al jugador";
        } else if (ai.mode == NpcBehaviorMode::SearchingPlayer) {
            const uint32_t playerObjId = charObj ? charObj->id : 0u;
            const glm::vec3 searchTarget = SelectNpcSearchTarget(
                scene, physics, npcObj.id, playerObjId, npcObj.position, playerRefPos, ai.playerBreadcrumbs
            );
            const glm::vec2 toTarget = glm::vec2(searchTarget.x, searchTarget.y) - npcPosXY;
            const float distToTarget = glm::length(toTarget);
            if (distToTarget > 0.35f) {
                const glm::vec2 rawDir = toTarget / distToTarget;
                glm::vec2 safeDir(0.0f);
                float terrainSpeedScale = 1.0f;
                const bool terrainOk = ComputeTerrainSafeSteerXY(
                    scene, physics, npcObj.id, npcObj.position, rawDir, safeDir, terrainSpeedScale
                );
                if (terrainOk && terrainSpeedScale > 0.05f) {
                    ai.runningPace = (distToPlayer > followDist * 1.8f);
                    const float seekSpd = ai.runningPace ? npcObj.npc.runSpeed : npcObj.npc.walkSpeed;
                    desiredVelXY = safeDir * (seekSpd * terrainSpeedScale);
                    npcInput.moveForward = true;
                    npcInput.runHeld = ai.runningPace && (terrainSpeedScale > 0.65f);
                    npcObj.npc.runtimeStateLabel = "Buscando al jugador (>10m)";
                } else {
                    ai.searchScanTimerSec += clampedDt;
                    ai.runningPace = false;
                    npcObj.npc.runtimeStateLabel = "Buscando ruta segura hacia jugador";
                }
            } else {
                ai.runningPace = false;
                npcObj.npc.runtimeStateLabel = "Buscando al jugador (>10m)";
            }
        } else if (ai.mode == NpcBehaviorMode::Follow) {
            // Comfort zone: if NPC is already comfortably near stationary player, stay calm and NEVER back away/flee
            const bool playerStationary = (playerSpeed < 0.35f);
            const bool withinComfortRing = (distToPlayer <= followDist * 1.25f);
            if (playerStationary && withinComfortRing) {
                ai.runningPace = false;
                npcObj.npc.runtimeStateLabel = "Acompaniando (cerca en calma)";
            } else {
                const float predictedDist = (ai.leadAheadMode && playerSpeed > 0.45f)
                    ? (followDist * 1.15f)
                    : 0.0f;
                const float sideOffsetScale = ai.leadAheadMode ? (followDist * 0.60f) : followDist;
                glm::vec2 desiredSlotXY = playerPosXY +
                    playerFwdXY * predictedDist +
                    playerRightXY * (ai.flankSideSign * sideOffsetScale);

                // Ensure target ring point stays comfortably clear of player's capsule (never aim directly through player body)
                glm::vec2 slotFromPlayer = desiredSlotXY - playerPosXY;
                float slotDistP = glm::length(slotFromPlayer);
                if (slotDistP < 1.55f) {
                    const glm::vec2 fallbackDir = (slotDistP > 0.05f) ? (slotFromPlayer / slotDistP) : playerRightXY;
                    desiredSlotXY = playerPosXY + fallbackDir * followDist;
                    slotFromPlayer = desiredSlotXY - playerPosXY;
                    slotDistP = glm::length(slotFromPlayer);
                }

                // Wall raycast check from player toward side slot
                if (slotDistP > 0.25f) {
                    const glm::vec3 pChest(playerPosXY.x, playerPosXY.y, playerRefPos.z + 1.0f);
                    const RaycastHit slotHit = physics.RaycastScene(
                        scene, pChest, glm::vec3(slotFromPlayer.x / slotDistP, slotFromPlayer.y / slotDistP, 0.0f), slotDistP + 0.45f, npcObj.id
                    );
                    if (slotHit.hit && slotHit.distance < slotDistP + 0.35f) {
                        desiredSlotXY = playerPosXY - playerRightXY * (ai.flankSideSign * sideOffsetScale);
                    }
                }

                glm::vec2 toTarget = desiredSlotXY - npcPosXY;
                float distToSlot = glm::length(toTarget);

                // Also guard minimum personal-space buffer (~1.05m) so approaching NPC slows & yields cleanly without bumping player
                if (distToSlot > 0.45f) {
                    glm::vec2 rawDir = toTarget / distToSlot;
                    if (distToPlayer < 1.35f && glm::dot(rawDir, playerPosXY - npcPosXY) > 0.15f) {
                        // Tangential slide around player rather than pushing straight into player's chest
                        const glm::vec2 toPl = glm::normalize(playerPosXY - npcPosXY);
                        const glm::vec2 tangent(-toPl.y * ai.flankSideSign, toPl.x * ai.flankSideSign);
                        rawDir = glm::normalize(rawDir * 0.35f + tangent * 0.85f);
                    }

                    // Dynamic Walk vs Run with generous deceleration zone before arriving
                    if (!ai.runningPace && (distToSlot > followDist * 1.80f || playerSpeed > npcObj.npc.walkSpeed * 1.22f)) {
                        ai.runningPace = true;
                    } else if (ai.runningPace && (distToSlot < std::max(followDist * 1.28f, 2.35f) && playerSpeed <= npcObj.npc.walkSpeed * 1.18f)) {
                        ai.runningPace = false;
                    }
                    const float baseMaxSpd = ai.runningPace ? npcObj.npc.runSpeed : npcObj.npc.walkSpeed;
                    const float rampU = std::clamp((distToSlot - 0.38f) / 1.95f, 0.0f, 1.0f);
                    const float smoothArrival = rampU * rampU * (3.0f - 2.0f * rampU);
                    const float rawSpeed = baseMaxSpd * std::clamp(smoothArrival, 0.22f, 1.0f);

                    // Proactive terrain/cliff/obstacle steering so NPC follows ramps/floors safely instead of walking off edges!
                    glm::vec2 safeDir(0.0f);
                    float terrainSpeedScale = 1.0f;
                    const bool terrainOk = ComputeTerrainSafeSteerXY(
                        scene, physics, npcObj.id, npcObj.position, rawDir, safeDir, terrainSpeedScale
                    );

                    if (terrainOk && terrainSpeedScale > 0.05f) {
                        desiredVelXY = safeDir * (rawSpeed * terrainSpeedScale);
                        npcInput.moveForward = true;
                        npcInput.runHeld = ai.runningPace && (terrainSpeedScale > 0.7f);
                        npcObj.npc.runtimeStateLabel = std::string(npcInput.runHeld ? "Corriendo (" : "Caminando (") +
                            (ai.leadAheadMode ? "adelante)" : "al lado)");
                    } else {
                        ai.runningPace = false;
                        npcObj.npc.runtimeStateLabel = "Detenido (borde/terreno seguro)";
                    }
                } else {
                    ai.runningPace = false;
                    npcObj.npc.runtimeStateLabel = "Acompaniando (en espera)";
                }
            }
        } else {
            // Extra folder animation behaviors (Idle / Continuous / OneShot / Posture Reverse+Hold+Exit)
            ai.runningPace = false;
            const CharacterAnimClip* extraClip = FindClipById(*npcChar, ai.activeClipId);
            if (extraClip) {
                useOverride = true;
                animOverride.active = true;
                animOverride.clip = extraClip;
                animOverride.sourceRig = nullptr;
                animOverride.blendDurationSec = 0.42f;
                const float phase01 = std::clamp(ai.modeElapsedSec / std::max(ai.modeDurationSec, 0.1f), 0.0f, 1.0f);

                if (ai.mode == NpcBehaviorMode::PostureEnterReverse) {
                    animOverride.loop = false;
                    animOverride.organicReverse = true;
                    animOverride.normalizedProgress01 = phase01;
                    animOverride.stateLabel = extraClip->name + " (Recostandose)";
                } else if (ai.mode == NpcBehaviorMode::PostureHold) {
                    animOverride.loop = false;
                    animOverride.organicReverse = true;
                    animOverride.normalizedProgress01 = 1.0f; // Rest peacefully on ground with subtle organic breathing
                    const float rem = std::max(0.0f, ai.modeDurationSec - ai.modeElapsedSec);
                    animOverride.stateLabel = "En postura (" + std::to_string(static_cast<int>(std::ceil(rem))) + "s)";
                } else if (ai.mode == NpcBehaviorMode::PostureExitForward) {
                    animOverride.loop = false;
                    animOverride.organicReverse = false;
                    animOverride.normalizedProgress01 = phase01;
                    animOverride.stateLabel = extraClip->name + " (Levantandose)";
                } else if (ai.mode == NpcBehaviorMode::ExpressiveOneShot) {
                    animOverride.loop = true;
                    animOverride.organicReverse = false;
                    animOverride.normalizedProgress01 = -1.0f;
                    animOverride.stateLabel = extraClip->name;
                } else {
                    animOverride.loop = true;
                    animOverride.organicReverse = false;
                    animOverride.normalizedProgress01 = -1.0f;
                    animOverride.stateLabel = extraClip->name;
                }
                npcObj.npc.runtimeStateLabel = animOverride.stateLabel;
            } else {
                npcObj.npc.runtimeStateLabel = "Reposo";
            }
        }

        // Ledge jump: when the player stands higher (box, platform, ledge) and a jumpable edge blocks the way
        // toward them, the NPC jumps up instead of circling around or getting stuck searching.
        bool npcJump = false;
        ai.jumpCooldownSec = std::max(0.0f, ai.jumpCooldownSec - clampedDt);
        if (ai.jumpAirSec > 0.0f) {
            ai.jumpAirSec -= clampedDt;
            desiredVelXY = ai.jumpDirXY * ai.jumpSpeedXY;
            ai.smoothedVelXY = desiredVelXY;
        } else if (!npcInWater && preNpcPhys.grounded && ai.jumpCooldownSec <= 0.0f &&
                   npcChar->characterPhysicsApplied && npcObj.physicsEnabled &&
                   (ai.mode == NpcBehaviorMode::Follow || ai.mode == NpcBehaviorMode::SearchingPlayer) &&
                   playerRefPos.z - npcObj.position.z > 0.30f && distToPlayer > 0.9f && distToPlayer < 9.0f) {
            const glm::vec2 toPlayer = playerPosXY - npcPosXY;
            const glm::vec2 jumpDir = toPlayer / std::max(glm::length(toPlayer), 1e-4f);
            float ledgeH = 0.0f;
            const float maxH = MaxJumpableLedgeHeight(npcChar->jumpSpeed, scene.pegoGlobal.gravityZ);
            if (FindJumpableLedge(scene, physics, npcObj.id, npcObj.position, jumpDir, maxH, ledgeH)) {
                npcJump = true;
                ai.jumpDirXY = jumpDir;
                ai.jumpSpeedXY = std::clamp(npcObj.npc.walkSpeed * 1.2f, 1.6f, 3.2f);
                ai.jumpAirSec = 0.65f;
                ai.jumpCooldownSec = 1.1f;
                desiredVelXY = jumpDir * ai.jumpSpeedXY;
                ai.smoothedVelXY = desiredVelXY;
                npcInput.moveForward = true;
                npcObj.npc.runtimeStateLabel = "Saltando a la cornisa";
            }
        }

        // Smooth acceleration & gentler braking for physical weight
        const float velAccelRate = (glm::length(desiredVelXY) > glm::length(ai.smoothedVelXY)) ? 6.5f : 8.5f;
        ai.smoothedVelXY = glm::mix(ai.smoothedVelXY, desiredVelXY, std::clamp(clampedDt * velAccelRate, 0.0f, 1.0f));
        if (glm::length(desiredVelXY) < 0.05f && glm::length(ai.smoothedVelXY) < 0.08f) {
            ai.smoothedVelXY = glm::vec2(0.0f);
        }
        const glm::vec3 stepVelXY(ai.smoothedVelXY.x, ai.smoothedVelXY.y, 0.0f);

        if (npcChar->characterPhysicsApplied && npcObj.physicsEnabled) {
            physics.StepCharacter(
                scene,
                npcObj,
                stepVelXY,
                npcJump,
                npcChar->jumpSpeed,
                false,
                npcChar->stepUpHeight,
                clampedDt
            );
        } else {
            npcObj.position += stepVelXY * clampedDt;
        }

        const PegoCharacterState postNpcPhys = physics.GetCharacterState(npcObj.id);

        // Safe-ground recorder & extreme void-fall recovery (never falls permanently off scenarios like 2A)
        if (npcChar->characterPhysicsApplied && npcObj.physicsEnabled && !npcInWater) {
            const RaycastHit groundCheck = physics.RaycastScene(
                scene, npcObj.position + glm::vec3(0.0f, 0.0f, 0.85f), glm::vec3(0.0f, 0.0f, -1.0f), 1.35f, npcObj.id
            );
            if (postNpcPhys.grounded && groundCheck.hit && groundCheck.normal.z >= 0.62f) {
                ai.lastSafeGroundPos = npcObj.position;
                ai.hasSafeGroundPos = true;
                ai.airborneNoGroundSec = 0.0f;
            } else if (!postNpcPhys.grounded) {
                const RaycastHit deepCheck = physics.RaycastScene(
                    scene, npcObj.position + glm::vec3(0.0f, 0.0f, 1.5f), glm::vec3(0.0f, 0.0f, -1.0f), 28.0f, npcObj.id
                );
                if (!deepCheck.hit && postNpcPhys.linearVelocity.z < -4.0f) {
                    ai.airborneNoGroundSec += clampedDt;
                    if (ai.airborneNoGroundSec > 0.65f) {
                        const glm::vec3 safeAnchor = ai.hasSafeGroundPos
                            ? ai.lastSafeGroundPos
                            : (playerRefPos + glm::vec3(playerRightXY.x * followDist, playerRightXY.y * followDist, 0.3f));
                        npcObj.initialPosition = safeAnchor;
                        npcObj.position = safeAnchor;
                        physics.SnapCharacterToGround(npcObj.id, scene, 2.2f, 4.5f);
                        ai.smoothedVelXY = glm::vec2(0.0f);
                        ai.airborneNoGroundSec = 0.0f;
                    }
                } else {
                    ai.airborneNoGroundSec = 0.0f;
                }
            }
        }

        float& npcYaw = facingYawByObj_[npcObj.id];
        const float moveSpdNow = glm::length(ai.smoothedVelXY);
        const bool lockedFloorPosture = (ai.mode == NpcBehaviorMode::PostureEnterReverse ||
                                         ai.mode == NpcBehaviorMode::PostureHold ||
                                         ai.mode == NpcBehaviorMode::PostureExitForward);
        if (!lockedFloorPosture) {
            if (moveSpdNow > 0.25f) {
                const glm::vec2 dir = ai.smoothedVelXY / moveSpdNow;
                const float targetYaw = std::atan2(dir.x, -dir.y);
                npcYaw += WrapAngleRadians(targetYaw - npcYaw) * std::clamp(clampedDt * 8.0f, 0.0f, 1.0f);
            } else if (distToPlayer > 0.65f && distToPlayer < 12.0f) {
                const glm::vec2 lookVec = glm::normalize(playerPosXY - npcPosXY);
                const float targetYaw = std::atan2(lookVec.x, -lookVec.y) + ai.idleGazeYawOffset * 0.35f;
                npcYaw += WrapAngleRadians(targetYaw - npcYaw) * std::clamp(clampedDt * 3.2f, 0.0f, 1.0f);
            }
        }
        npcObj.rotation = glm::angleAxis(npcYaw, glm::vec3(0.0f, 0.0f, 1.0f));

        CharacterPhysicsState npcAlsPhys;
        npcAlsPhys.worldPosition = npcObj.position;
        npcAlsPhys.facingYaw = npcYaw;
        npcAlsPhys.horizontalVelocity = postNpcPhys.hasCharacter
            ? glm::vec3(postNpcPhys.linearVelocity.x, postNpcPhys.linearVelocity.y, 0.0f)
            : stepVelXY;
        npcAlsPhys.verticalVelocity = postNpcPhys.hasCharacter ? postNpcPhys.linearVelocity.z : 0.0f;
        npcAlsPhys.isGrounded = postNpcPhys.hasCharacter
            ? (postNpcPhys.grounded || (postNpcPhys.airtimeSeconds < 0.09f && postNpcPhys.linearVelocity.z <= 1.2f))
            : true;
        npcAlsPhys.inWater = postNpcPhys.inWater;
        npcAlsPhys.waterSurfaceZ = postNpcPhys.waterSurfaceZ;
        npcAlsPhys.inWallTouchTrigger = HasWallTouchTriggerNear(scene, npcObj.position);
        npcAlsPhys.gravityZ = scene.pegoGlobal.gravityZ;

        const SceneRaycastCallback npcRayCb = [&](const glm::vec3& orig, const glm::vec3& dir, float maxDist) {
            const RaycastHit rh = physics.RaycastScene(scene, orig, dir, maxDist, npcObj.id);
            RaycastHitResult res;
            res.hit = rh.hit;
            res.point = rh.position;
            res.normal = rh.normal;
            res.distance = rh.distance;
            return res;
        };

        AlsAnimator& npcAnim = animators_[npcObj.id];
        const AlsStepResult npcOut = npcAnim.Update(
            *npcChar,
            npcInput,
            npcAlsPhys,
            npcRayCb,
            clampedDt,
            useOverride ? &animOverride : nullptr
        );
        FillBindVerticesFromStep(npcOut, *npcChar, npcObj);
        SubmitExtras(scene, npcObj, *npcChar, npcAnim, npcOut, npcAlsPhys.isGrounded, glm::vec3(0.0f));
    }
}

} // namespace oge
