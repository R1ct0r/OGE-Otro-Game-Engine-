#include "runtime/game_runner.hpp"

#include "animation/scene_evaluator.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cmath>
#include <glm/gtc/quaternion.hpp>

namespace oge {

bool SceneHasAnimatedPlayback(const Scene& scene) {
    for (const auto& obj : scene.objects) {
        if (!obj.animationChannels.empty() || !obj.drivers.empty() ||
            !obj.constraints.empty() || !obj.instanceFrames.empty() ||
            !obj.meshFrames.empty()) {
            return true;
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
    FegoFluidWorld* fegoFluids
) {
    if (scene.timeline.isPlaying) {
        auto& tl = scene.timeline;
        tl.currentFrame += dt * tl.fps;
        if (tl.currentFrame > tl.frameEnd) {
            tl.currentFrame = tl.frameStart;
        }
        EvaluateSceneAtFrame(scene, tl.currentFrame);
        SyncBakedLightsForScene(bakedLights, tl.currentFrame, renderer);
    }

    physics.Step(scene, dt);

    if (fegoFluids) {
        fegoFluids->Step(scene, &physics, dt, static_cast<float>(physics.ElapsedSimulationTime()));
    }

    if (audio) {
        const auto triggeredAudio = physics.ConsumeTriggeredAudioIds();
        for (uint32_t audioObjId : triggeredAudio) {
            audio->TriggerObjectPlayback(audioObjId);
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

void PlayCharacterSession::Reset(Scene& scene) {
    animators_.clear();
    facingYawByObj_.clear();
    lastDebugState_.clear();
    scene.thirdPersonCamera.initialized = false;

    for (auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Character) continue;
        const CharacterAsset* ca = scene.FindCharacterAsset(obj.characterAssetId);
        if (!ca) continue;

        AlsAnimator& anim = animators_[obj.id];
        anim.Reset(*ca);

        const glm::vec3 euler = glm::eulerAngles(glm::normalize(obj.initialRotation));
        facingYawByObj_[obj.id] = euler.z;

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

bool IsPointInsideTriggerVolumeBox(const glm::vec3& worldPos, const SceneObject& trigObj, float padXY, float padZ) {
    const glm::vec3 hx = glm::abs(trigObj.halfExtents * trigObj.scale);
    const glm::vec3 local = glm::inverse(glm::normalize(trigObj.rotation)) * (worldPos - trigObj.position);
    return std::abs(local.x) <= (hx.x + padXY) &&
           std::abs(local.y) <= (hx.y + padXY) &&
           std::abs(local.z) <= (hx.z + padZ);
}

float WrapAngleRadians(float a) {
    constexpr float kPi = 3.14159265359f;
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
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
    float dt
) {
    SceneObject* charObj = nullptr;
    for (auto& obj : scene.objects) {
        if (obj.shape == ShapeType::Character && obj.characterAssetId != 0) {
            charObj = &obj;
            break;
        }
    }
    if (!charObj) return;

    const CharacterAsset* ca = scene.FindCharacterAsset(charObj->characterAssetId);
    if (!ca) return;

    const float clampedDt = std::clamp(dt, 1e-4f, 0.05f);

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
    } else if (input.crouchHeld) {
        targetSpeed = ca->crouchSpeed;
    } else if (input.runHeld) {
        targetSpeed = ca->runSpeed;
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
    for (auto& trig : scene.objects) {
        if (trig.shape != ShapeType::Trigger) continue;
        if (!IsPointInsideTriggerVolumeBox(charObj->position + glm::vec3(0.0f, 0.0f, 0.90f), trig, 0.45f, 0.35f)) {
            continue;
        }
        if (trig.trigger.action == TriggerActionType::WallTouchIK) {
            inWallTouch = true;
        } else if (trig.trigger.action == TriggerActionType::InteractCharacter) {
            activeInteractTrigger = &trig;
        }
    }

    if (input.interactPressed && activeInteractTrigger) {
        activeInteractTrigger->trigger.triggeredByInteract = true;
        if (audio && activeInteractTrigger->trigger.targetAudioObjectId != 0) {
            audio->TriggerObjectPlayback(activeInteractTrigger->trigger.targetAudioObjectId);
        }
        if (activeInteractTrigger->trigger.targetObjectId != 0) {
            if (SceneObject* tgt = scene.FindById(activeInteractTrigger->trigger.targetObjectId)) {
                if (tgt->shape == ShapeType::Audio && audio) {
                    audio->TriggerObjectPlayback(tgt->id);
                } else if (tgt->shape == ShapeType::Light) {
                    tgt->light.intensity = (tgt->light.intensity > 0.1f) ? 0.0f : 4.5f;
                } else if (activeInteractTrigger->trigger.togglePlayOnInteract) {
                    if (tgt->kinematicBehavior == KinematicBehavior::None) {
                        tgt->kinematicBehavior = KinematicBehavior::SpinZ;
                        tgt->kinematicSpeed = 1.8f;
                    } else {
                        tgt->kinematicBehavior = KinematicBehavior::None;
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
    alsPhys.inInteractTrigger = (activeInteractTrigger != nullptr);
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
    const AlsStepResult animOut = animator.Update(*ca, input, alsPhys, rayCb, clampedDt);
    lastDebugState_ = animOut.stateDebugLabel;
    if (animOut.vertices.size() == ca->bindVertices.size()) {
        charObj->skinnedCharacterVertices.resize(animOut.vertices.size());
        for (size_t i = 0; i < animOut.vertices.size(); ++i) {
            charObj->skinnedCharacterVertices[i].position = animOut.vertices[i].position;
            charObj->skinnedCharacterVertices[i].normal = animOut.vertices[i].normal;
            charObj->skinnedCharacterVertices[i].color = animOut.vertices[i].color;
        }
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
}

} // namespace oge
