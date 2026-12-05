#include "character/als_animator.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>

namespace oge {

namespace {

bool IsLocomotionCycleRole(CharacterAnimRole r) {
    return r == CharacterAnimRole::Walk || r == CharacterAnimRole::Run ||
           r == CharacterAnimRole::WalkBack || r == CharacterAnimRole::CrouchWalk;
}

glm::mat4 ComposeRigMat(const glm::vec3& p, const glm::quat& q) {
    return glm::translate(glm::mat4(1.0f), p) * glm::mat4_cast(glm::normalize(q));
}

bool IsBindingTriggered(const CharacterKeyBinding& b, const CharacterInputState& in, bool isMoving) {
    if ((b.modifierMask & 1) != 0 && !in.shiftHeld) return false;
    if ((b.modifierMask & 2) != 0 && !in.crouchHeld) return false;
    switch (b.kind) {
    case InputTriggerKind::Key:
        if (b.primaryKey <= 0 || b.primaryKey >= 512) return false;
        return in.keyStates[b.primaryKey];
    case InputTriggerKind::MouseLeft:
        return in.lmbPressed && !in.shiftHeld;
    case InputTriggerKind::MouseRight:
        return in.rmbPressed;
    case InputTriggerKind::ShiftMouseLeft:
        return in.shiftHeld && in.lmbHeld;
    case InputTriggerKind::MovePlusKey:
        return isMoving && b.primaryKey > 0 && b.primaryKey < 512 && in.keyStates[b.primaryKey];
    case InputTriggerKind::None:
    case InputTriggerKind::AutoIdle:
    case InputTriggerKind::AutoSwim:
        return false;
    }
    return false;
}

void ComputeWorldBoneMatrices(
    const CharacterAsset& ch,
    const std::vector<glm::mat4>& localMats,
    std::vector<glm::mat4>& outWorldMats
) {
    outWorldMats.resize(ch.bones.size(), glm::mat4(1.0f));
    for (size_t i = 0; i < ch.bones.size(); ++i) {
        const int32_t p = ch.bones[i].parentIndex;
        outWorldMats[i] = (p >= 0 && static_cast<size_t>(p) < i)
            ? (outWorldMats[static_cast<size_t>(p)] * localMats[i])
            : localMats[i];
    }
}

// Analytical 2-bone IK solver on world-space bone chain (A -> B -> C), updating bone A & B rotations cleanly
void SolveTwoBoneWorldChain(
    const CharacterAsset& ch,
    int32_t idxA,
    int32_t idxB,
    int32_t idxC,
    const glm::vec3& targetCharLocal,
    const glm::vec3& poleDirCharLocal,
    float blendWeight,
    std::vector<glm::mat4>& worldMats
) {
    if (blendWeight <= 0.005f || idxA < 0 || idxB < 0 || idxC < 0) return;

    const glm::vec3 posA(worldMats[idxA][3]);
    const glm::vec3 posB(worldMats[idxB][3]);
    const glm::vec3 posC(worldMats[idxC][3]);

    const float lenAB = std::max(glm::length(posB - posA), 0.02f);
    const float lenBC = std::max(glm::length(posC - posB), 0.02f);

    const glm::vec3 toTarget = targetCharLocal - posA;
    const float rawDist = glm::length(toTarget);
    const float minReach = std::abs(lenAB - lenBC) + 0.02f;
    const float maxReach = (lenAB + lenBC) * 0.985f;
    const float d = std::clamp(rawDist, minReach, maxReach);
    if (rawDist < 1e-4f) return;

    const glm::vec3 dirAT = toTarget / rawDist;

    // Cosine law angle at joint A between dirAT and bone AB
    const float cosAlpha = std::clamp((lenAB * lenAB + d * d - lenBC * lenBC) / (2.0f * lenAB * d), -0.999f, 0.999f);
    const float sinAlpha = std::sqrt(std::max(0.0f, 1.0f - cosAlpha * cosAlpha));

    glm::vec3 bendNormal = glm::cross(dirAT, poleDirCharLocal);
    if (glm::length(bendNormal) < 1e-4f) {
        bendNormal = glm::cross(dirAT, glm::vec3(1.0f, 0.0f, 0.0f));
    }
    bendNormal = glm::normalize(bendNormal);
    const glm::vec3 orthoPole = glm::normalize(glm::cross(bendNormal, dirAT));

    const glm::vec3 desiredDirAB = dirAT * cosAlpha + orthoPole * sinAlpha;
    const glm::vec3 desiredPosB = posA + desiredDirAB * lenAB;
    const glm::vec3 desiredDirBC = glm::normalize((posA + dirAT * d) - desiredPosB);

    const glm::vec3 curDirAB = glm::normalize(posB - posA);
    const glm::vec3 curDirBC = glm::normalize(posC - posB);

    auto slerpRotAlign = [](const glm::vec3& from, const glm::vec3& to, float w) -> glm::quat {
        const float dotV = std::clamp(glm::dot(from, to), -1.0f, 1.0f);
        if (dotV > 0.9999f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        glm::vec3 axis = glm::cross(from, to);
        if (glm::length(axis) < 1e-5f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        const float ang = std::acos(dotV) * std::clamp(w, 0.0f, 1.0f);
        return glm::angleAxis(ang, glm::normalize(axis));
    };

    const glm::quat deltaA = slerpRotAlign(curDirAB, desiredDirAB, blendWeight);
    const glm::mat4 rotA = glm::mat4_cast(deltaA);

    // Rotate subtree of A around posA
    auto rotateSubtree = [&](int32_t rootIdx, const glm::vec3& pivot, const glm::mat4& rMat) {
        for (size_t i = static_cast<size_t>(rootIdx); i < ch.bones.size(); ++i) {
            int32_t cur = static_cast<int32_t>(i);
            bool inTree = (cur == rootIdx);
            while (!inTree && cur >= 0) {
                cur = ch.bones[cur].parentIndex;
                if (cur == rootIdx) inTree = true;
            }
            if (!inTree) continue;
            glm::vec3 offset = glm::vec3(worldMats[i][3]) - pivot;
            glm::mat4 rotated = rMat * glm::mat4(glm::mat3(worldMats[i]));
            rotated[3] = glm::vec4(pivot + glm::mat3(rMat) * offset, 1.0f);
            worldMats[i] = rotated;
        }
    };

    rotateSubtree(idxA, posA, rotA);

    // Recompute current B->C after A rotated, then align BC
    const glm::vec3 updatedPosB(worldMats[idxB][3]);
    const glm::vec3 updatedPosC(worldMats[idxC][3]);
    const glm::vec3 updatedDirBC = glm::normalize(updatedPosC - updatedPosB);
    const glm::quat deltaB = slerpRotAlign(updatedDirBC, desiredDirBC, blendWeight);
    rotateSubtree(idxB, updatedPosB, glm::mat4_cast(deltaB));
}

} // namespace

void AlsAnimator::Reset(const CharacterAsset& character) {
    currBaseClipId_ = 0;
    currBaseTime_ = 0.0f;
    prevBaseClipId_ = 0;
    prevBaseTime_ = 0.0f;
    baseBlendAlpha_ = 1.0f;
    currBaseStateKey_ = 0;
    activeActionClipId_ = 0;
    activeActionTime_ = 0.0f;
    upperLayerWeight_ = 0.0f;
    actionFullBody_ = false;
    aimPhase_ = AimPhase::Inactive;
    prevLmbHeld_ = false;
    wasAirborne_ = false;
    airborneElapsed_ = 0.0f;
    jumpPeakVz_ = std::max(character.jumpSpeed, 1.0f);
    lastAirVz_ = 0.0f;
    landingRecoverySec_ = 0.0f;
    prevPhysZ_ = 0.0f;
    hasPrevPhysZ_ = false;
    visualStepOffsetZ_ = 0.0f;
    interactSuppressTimer_ = 0.0f;
    smoothedHipOffsetZ_ = 0.0f;
    footNormalL_ = glm::vec3(0.0f, 0.0f, 1.0f);
    footNormalR_ = glm::vec3(0.0f, 0.0f, 1.0f);
    lastFootTiltDeg_ = 0.0f;
    swimHipSinkZ_ = 0.0f;
    wallLeftBlend_ = 0.0f;
    wallRightBlend_ = 0.0f;
    stateLabel_ = "Reposo";

    currentPose_.resize(character.bones.size());
    for (size_t i = 0; i < character.bones.size(); ++i) {
        currentPose_[i] = {character.bones[i].restLocalPos, character.bones[i].restLocalRot};
    }
    prevPoseSnapshot_ = currentPose_;
}

const CharacterAnimClip* AlsAnimator::FindClipByRole(const CharacterAsset& ch, CharacterAnimRole role) const {
    for (const auto& c : ch.animations) {
        if (c.role == role && c.frameCount > 0) return &c;
    }
    return nullptr;
}

const CharacterAnimClip* AlsAnimator::FindCustomTriggeredClip(
    const CharacterAsset& ch,
    const CharacterInputState& input,
    bool moving,
    bool& outUpperOnly
) const {
    for (const auto& c : ch.animations) {
        if (c.frameCount <= 0) continue;
        if (c.binding.kind == InputTriggerKind::None ||
            c.binding.kind == InputTriggerKind::AutoIdle ||
            c.binding.kind == InputTriggerKind::AutoSwim) {
            continue;
        }
        if (c.role == CharacterAnimRole::Walk || c.role == CharacterAnimRole::WalkBack ||
            c.role == CharacterAnimRole::Run || c.role == CharacterAnimRole::CrouchIdle ||
            c.role == CharacterAnimRole::CrouchWalk || c.role == CharacterAnimRole::Jump) {
            continue;
        }
        if (IsBindingTriggered(c.binding, input, moving)) {
            outUpperOnly = c.upperBodyOnly;
            return &c;
        }
    }
    outUpperOnly = false;
    return nullptr;
}

namespace {

std::string NormalizeMixamoBoneSuffix(const std::string& rawName) {
    std::string low;
    low.reserve(rawName.size());
    for (char ch : rawName) {
        low.push_back((ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch);
    }
    const size_t colon = low.rfind(':');
    return (colon != std::string::npos) ? low.substr(colon + 1) : low;
}

} // namespace

void AlsAnimator::SampleClipPose(
    const CharacterAsset& ch,
    const CharacterAnimClip& clip,
    float timeSec,
    bool loop,
    std::vector<BoneLocalPose>& outPose,
    const CharacterAsset* clipSourceRig,
    bool organicReverse,
    float organicProgress01
) const {
    outPose.resize(ch.bones.size());
    const bool exactLayout = (clip.boneCount == static_cast<int32_t>(ch.bones.size())) &&
                             (clipSourceRig == nullptr || clipSourceRig == &ch);
    const bool canRetarget = (clipSourceRig != nullptr && clip.frameCount > 0 &&
                              clip.boneCount == static_cast<int32_t>(clipSourceRig->bones.size()) &&
                              !clip.samples.empty());
    if (clip.frameCount <= 0 || (!exactLayout && !canRetarget)) {
        for (size_t i = 0; i < ch.bones.size(); ++i) {
            outPose[i] = {ch.bones[i].restLocalPos, ch.bones[i].restLocalRot};
        }
        return;
    }

    // Build cross-rig Mixamo bone index mapping when borrowing a clip from another character (e.g. Swim onto NPC)
    std::vector<int32_t> boneRemap;
    if (!exactLayout) {
        boneRemap.assign(ch.bones.size(), -1);
        for (size_t b = 0; b < ch.bones.size(); ++b) {
            const std::string want = NormalizeMixamoBoneSuffix(ch.bones[b].name);
            for (size_t sbIdx = 0; sbIdx < clipSourceRig->bones.size(); ++sbIdx) {
                if (NormalizeMixamoBoneSuffix(clipSourceRig->bones[sbIdx].name) == want) {
                    boneRemap[b] = static_cast<int32_t>(sbIdx);
                    break;
                }
            }
        }
    }

    const float fps = std::max(clip.fps, 1.0f);
    const float maxFrame = static_cast<float>(std::max(clip.frameCount - 1, 1));
    const float totalDur = maxFrame / fps;

    auto sampleAtFrameFloat = [&](size_t targetBone, float fVal, glm::vec3& outPos, glm::quat& outRot) -> bool {
        const size_t srcBone = exactLayout ? targetBone
            : (targetBone < boneRemap.size() && boneRemap[targetBone] >= 0 ? static_cast<size_t>(boneRemap[targetBone]) : SIZE_MAX);
        if (srcBone == SIZE_MAX || static_cast<int32_t>(srcBone) >= clip.boneCount) {
            return false;
        }
        const float fClamped = std::clamp(fVal, 0.0f, static_cast<float>(clip.frameCount - 1));
        const int32_t f0 = std::clamp(static_cast<int32_t>(std::floor(fClamped)), 0, clip.frameCount - 1);
        const int32_t f1 = std::min(f0 + 1, clip.frameCount - 1);
        const float t = fClamped - static_cast<float>(f0);

        const size_t stride = static_cast<size_t>(clip.boneCount);
        const auto& s0 = clip.samples[static_cast<size_t>(f0) * stride + srcBone];
        const auto& s1 = clip.samples[static_cast<size_t>(f1) * stride + srcBone];
        if (!s0.hasTrack) {
            return false;
        }
        outPos = (ch.bones[targetBone].parentIndex < 0)
            ? glm::mix(s0.localPos, s1.localPos, t)
            : ch.bones[targetBone].restLocalPos;
        const glm::quat q0 = glm::normalize(s0.localRot);
        glm::quat q1 = glm::normalize(s1.localRot);
        if (glm::dot(q0, q1) < 0.0f) q1 = -q1;
        outRot = glm::normalize(glm::slerp(q0, q1, t));
        return true;
    };

    if (organicReverse) {
        constexpr float kPi = 3.14159265359f;
        const float u = (organicProgress01 >= 0.0f)
            ? std::clamp(organicProgress01, 0.0f, 1.0f)
            : std::clamp(timeSec / std::max(totalDur, 0.1f), 0.0f, 1.0f);
        // Smooth S-curve settle with gentle cushioning & torso secondary lag so reversal looks organic rather than tape-rewound
        const float smoothU = u * u * (3.0f - 2.0f * u);
        const float shapedU = glm::mix(u, smoothU, 0.72f);
        const float baseRevU = std::clamp(1.0f - shapedU - 0.025f * std::sin(u * kPi), 0.0f, 1.0f);
        const float holdAtten = (u >= 0.995f) ? 0.0f : 1.0f;
        const float upperLag = 0.068f * std::sin(u * kPi) * holdAtten;
        const float armLag = 0.045f * std::sin(u * 2.0f * kPi) * 0.5f * holdAtten;
        const float breathSway = (u >= 0.995f)
            ? (std::sin(timeSec * 1.45f) * 0.022f)
            : (std::sin(timeSec * 2.05f + u * kPi) * 0.032f);

        for (size_t b = 0; b < ch.bones.size(); ++b) {
            const auto reg = ch.bones[b].region;
            float boneU = baseRevU;
            if (reg == BoneBodyRegion::UpperBody) {
                boneU = std::clamp(baseRevU + upperLag, 0.0f, 1.0f);
            } else if (reg == BoneBodyRegion::LeftArm || reg == BoneBodyRegion::RightArm) {
                boneU = std::clamp(baseRevU + upperLag * 0.85f + armLag, 0.0f, 1.0f);
            }
            glm::vec3 pos = ch.bones[b].restLocalPos;
            glm::quat rot = ch.bones[b].restLocalRot;
            if (!sampleAtFrameFloat(b, boneU * maxFrame, pos, rot)) {
                outPose[b] = {ch.bones[b].restLocalPos, ch.bones[b].restLocalRot};
                continue;
            }
            if (ch.bones[b].parentIndex < 0) {
                pos.z += 0.014f * std::sin(u * kPi);
                const glm::quat gentleYaw = glm::angleAxis(breathSway * 0.65f, glm::vec3(0.0f, 0.0f, 1.0f));
                rot = glm::normalize(gentleYaw * rot);
            } else if (static_cast<int32_t>(b) == ch.semanticBones.spine ||
                       static_cast<int32_t>(b) == ch.semanticBones.spine2 ||
                       static_cast<int32_t>(b) == ch.semanticBones.head) {
                const glm::quat tilt = glm::angleAxis(breathSway, glm::vec3(1.0f, 0.0f, 0.0f)) *
                                       glm::angleAxis(breathSway * 0.55f, glm::vec3(0.0f, 1.0f, 0.0f));
                rot = glm::normalize(rot * tilt);
            }
            outPose[b] = {pos, rot};
        }
        return;
    }

    float f = (organicProgress01 >= 0.0f)
        ? (std::clamp(organicProgress01, 0.0f, 1.0f) * maxFrame)
        : (timeSec * fps);
    if (organicProgress01 < 0.0f) {
        if (loop && maxFrame > 0.0f) {
            f = std::fmod(f, maxFrame);
            if (f < 0.0f) f += maxFrame;
        } else {
            f = std::clamp(f, 0.0f, maxFrame);
        }
    }

    for (size_t b = 0; b < ch.bones.size(); ++b) {
        glm::vec3 pos = ch.bones[b].restLocalPos;
        glm::quat rot = ch.bones[b].restLocalRot;
        if (!sampleAtFrameFloat(b, f, pos, rot)) {
            outPose[b] = {ch.bones[b].restLocalPos, ch.bones[b].restLocalRot};
        } else {
            outPose[b] = {pos, rot};
        }
    }
}

void AlsAnimator::BlendPoses(
    const std::vector<BoneLocalPose>& a,
    const std::vector<BoneLocalPose>& b,
    float alpha,
    std::vector<BoneLocalPose>& out
) const {
    const float w = std::clamp(alpha, 0.0f, 1.0f);
    out.resize(b.size());
    for (size_t i = 0; i < b.size(); ++i) {
        if (i >= a.size()) {
            out[i] = b[i];
            continue;
        }
        glm::quat qb = b[i].rot;
        if (glm::dot(a[i].rot, qb) < 0.0f) qb = -qb;
        out[i].pos = glm::mix(a[i].pos, b[i].pos, w);
        out[i].rot = glm::normalize(glm::slerp(a[i].rot, qb, w));
    }
}

void AlsAnimator::ApplyUpperBodyMask(
    const CharacterAsset& ch,
    const std::vector<BoneLocalPose>& lower,
    const std::vector<BoneLocalPose>& upper,
    float weight,
    std::vector<BoneLocalPose>& out
) const {
    const float w = std::clamp(weight, 0.0f, 1.0f);
    out = lower;
    if (w <= 0.001f) return;

    const int32_t hipsIdx = ch.semanticBones.hips;
    const int32_t spineIdx = ch.semanticBones.spine;
    const bool canCompensateSpine = (hipsIdx >= 0 && spineIdx >= 0 &&
                                     static_cast<size_t>(hipsIdx) < lower.size() &&
                                     static_cast<size_t>(spineIdx) < upper.size() &&
                                     ch.bones[spineIdx].parentIndex == hipsIdx);

    for (size_t i = 0; i < ch.bones.size(); ++i) {
        const auto reg = ch.bones[i].region;
        const bool isUpper = (reg == BoneBodyRegion::UpperBody || reg == BoneBodyRegion::LeftArm || reg == BoneBodyRegion::RightArm);
        if (!isUpper) continue;

        glm::quat qu = upper[i].rot;
        if (canCompensateSpine && static_cast<int32_t>(i) == spineIdx) {
            // Preserve the clip's true world-facing torso direction regardless of lower Hips facing
            const glm::quat targetSpineWorld = glm::normalize(upper[hipsIdx].rot * upper[spineIdx].rot);
            qu = glm::normalize(glm::inverse(lower[hipsIdx].rot) * targetSpineWorld);
        }
        if (glm::dot(out[i].rot, qu) < 0.0f) qu = -qu;
        out[i].rot = glm::normalize(glm::slerp(out[i].rot, qu, w));
    }
}

void AlsAnimator::SolveProceduralFootIK(
    const CharacterAsset& ch,
    const CharacterPhysicsState& phys,
    const SceneRaycastCallback& raycast,
    float dt,
    bool isMoving,
    std::vector<BoneLocalPose>& pose
) {
    const auto& sb = ch.semanticBones;
    if (hasPrevPhysZ_ && phys.isGrounded && !phys.inWater && sb.hips >= 0) {
        const float dz = phys.worldPosition.z - prevPhysZ_;
        if (std::abs(dz) > 0.028f && std::abs(dz) < 0.52f) {
            visualStepOffsetZ_ = std::clamp(visualStepOffsetZ_ - dz, -0.34f, 0.34f);
        }
    }
    prevPhysZ_ = phys.worldPosition.z;
    hasPrevPhysZ_ = true;
    visualStepOffsetZ_ = glm::mix(visualStepOffsetZ_, 0.0f, std::clamp(dt * 15.0f, 0.0f, 1.0f));
    if (!phys.isGrounded || phys.inWater) {
        visualStepOffsetZ_ = glm::mix(visualStepOffsetZ_, 0.0f, std::clamp(dt * 18.0f, 0.0f, 1.0f));
    }

    if (!ch.enableFootIK || !raycast || !phys.isGrounded || phys.inWater) {
        smoothedHipOffsetZ_ = glm::mix(smoothedHipOffsetZ_, 0.0f, std::clamp(dt * 10.0f, 0.0f, 1.0f));
        if (sb.hips >= 0 && static_cast<size_t>(sb.hips) < pose.size()) {
            pose[sb.hips].pos.z += visualStepOffsetZ_;
        }
        return;
    }
    if (sb.hips < 0 || sb.leftUpLeg < 0 || sb.leftLeg < 0 || sb.leftFoot < 0 ||
        sb.rightUpLeg < 0 || sb.rightLeg < 0 || sb.rightFoot < 0) {
        return;
    }

    std::vector<glm::mat4> localMats(ch.bones.size());
    for (size_t i = 0; i < ch.bones.size(); ++i) localMats[i] = ComposeRigMat(pose[i].pos, pose[i].rot);
    std::vector<glm::mat4> worldMats;
    ComputeWorldBoneMatrices(ch, localMats, worldMats);

    const glm::mat4 charToWorld =
        glm::translate(glm::mat4(1.0f), phys.worldPosition) *
        glm::rotate(glm::mat4(1.0f), phys.facingYaw, glm::vec3(0.0f, 0.0f, 1.0f));

    glm::vec3 probedNormal(0.0f, 0.0f, 1.0f);
    auto probeFootDelta = [&](int32_t footIdx, float& outFootTargetZ, float& outDeltaZ) {
        const glm::vec3 footLocal(worldMats[footIdx][3]);
        const glm::vec3 heelWorld = glm::vec3(charToWorld * glm::vec4(footLocal, 1.0f));
        const glm::vec3 toeWorld = glm::vec3(charToWorld * glm::vec4(footLocal + glm::vec3(0.0f, -0.11f, 0.0f), 1.0f));

        float maxGroundZ = -1e9f;
        bool anyHit = false;
        for (const glm::vec3& probePt : {heelWorld, toeWorld}) {
            const glm::vec3 rayOrigin(probePt.x, probePt.y, phys.worldPosition.z + 0.72f);
            const RaycastHitResult hit = raycast(rayOrigin, glm::vec3(0.0f, 0.0f, -1.0f), 1.45f);
            if (hit.hit) {
                if (hit.point.z > maxGroundZ) probedNormal = hit.normal;
                maxGroundZ = std::max(maxGroundZ, hit.point.z);
                anyHit = true;
            }
        }
        if (!anyHit) probedNormal = glm::vec3(0.0f, 0.0f, 1.0f);
        if (anyHit) {
            const float relGroundZ = maxGroundZ - phys.worldPosition.z;
            outDeltaZ = std::clamp(relGroundZ, -0.38f, 0.42f);
            outFootTargetZ = std::max(footLocal.z + outDeltaZ, relGroundZ + 0.075f);
        } else {
            outDeltaZ = 0.0f;
            outFootTargetZ = footLocal.z;
        }
    };

    float lTargetZ = 0.0f, lDelta = 0.0f;
    float rTargetZ = 0.0f, rDelta = 0.0f;
    const float lFootBeforeHipZ = worldMats[sb.leftFoot][3].z;
    const float rFootBeforeHipZ = worldMats[sb.rightFoot][3].z;
    probeFootDelta(sb.leftFoot, lTargetZ, lDelta);
    const glm::vec3 lGroundN = probedNormal;
    probeFootDelta(sb.rightFoot, rTargetZ, rDelta);
    const glm::vec3 rGroundN = probedNormal;

    // While climbing stairs or standing over a step edge (large left-right foot height delta),
    // cap pelvis drop so a trailing/overhanging foot never drags the character down into the step.
    const bool stepDiscontinuity = (std::abs(lDelta - rDelta) > 0.10f);
    const float minHipDrop = (isMoving || stepDiscontinuity) ? -0.06f : -0.26f;
    const float desiredHipDrop = std::clamp(std::min(lDelta, rDelta), minHipDrop, 0.05f);
    smoothedHipOffsetZ_ = glm::mix(smoothedHipOffsetZ_, desiredHipDrop, std::clamp(dt * 14.0f, 0.0f, 1.0f));
    pose[sb.hips].pos.z += smoothedHipOffsetZ_ + visualStepOffsetZ_;

    // Recompute FK with pelvis offset applied before solving leg 2-bone IK
    for (size_t i = 0; i < ch.bones.size(); ++i) localMats[i] = ComposeRigMat(pose[i].pos, pose[i].rot);
    ComputeWorldBoneMatrices(ch, localMats, worldMats);

    const glm::vec3 kneePole(0.0f, -1.0f, 0.15f); // Mixamo knees bend forward toward -Y
    if (std::abs(lDelta - smoothedHipOffsetZ_) > 0.015f) {
        glm::vec3 lTgt(worldMats[sb.leftFoot][3]);
        lTgt.z = lFootBeforeHipZ + lDelta;
        SolveTwoBoneWorldChain(ch, sb.leftUpLeg, sb.leftLeg, sb.leftFoot, lTgt, kneePole, 0.85f, worldMats);
    }
    if (std::abs(rDelta - smoothedHipOffsetZ_) > 0.015f) {
        glm::vec3 rTgt(worldMats[sb.rightFoot][3]);
        rTgt.z = rFootBeforeHipZ + rDelta;
        SolveTwoBoneWorldChain(ch, sb.rightUpLeg, sb.rightLeg, sb.rightFoot, rTgt, kneePole, 0.85f, worldMats);
    }

    // Write back updated world orientations into local bone rotations
    for (int32_t legBone : {sb.leftUpLeg, sb.leftLeg, sb.rightUpLeg, sb.rightLeg}) {
        const int32_t p = ch.bones[legBone].parentIndex;
        const glm::mat4 localM = (p >= 0) ? (glm::inverse(worldMats[p]) * worldMats[legBone]) : worldMats[legBone];
        pose[legBone].rot = glm::normalize(glm::quat_cast(glm::mat3(localM)));
    }

    // Foot-to-slope alignment: planted feet tilt with the ground (ramps, sloped terrain) instead of staying
    // flat and sinking heel/toes into the slope. Smoothed, limited to 35 deg, fades out while the foot swings.
    for (size_t i = 0; i < ch.bones.size(); ++i) localMats[i] = ComposeRigMat(pose[i].pos, pose[i].rot);
    ComputeWorldBoneMatrices(ch, localMats, worldMats);
    const float cy = std::cos(-phys.facingYaw);
    const float sy = std::sin(-phys.facingYaw);
    auto rotOf = [](const glm::mat4& m) {
        glm::mat3 r(m);
        for (int c = 0; c < 3; ++c) {
            const float len = glm::length(r[c]);
            if (len > 1e-8f) r[c] /= len;
        }
        return glm::normalize(glm::quat_cast(r));
    };
    lastFootTiltDeg_ = 0.0f;
    const float nk = std::clamp(dt * 12.0f, 0.0f, 1.0f);
    struct FootSide { int32_t foot; glm::vec3 groundN; float relGroundZ; glm::vec3* smoothN; };
    FootSide sides[2] = {
        {sb.leftFoot, lGroundN, lDelta, &footNormalL_},
        {sb.rightFoot, rGroundN, rDelta, &footNormalR_},
    };
    for (FootSide& side : sides) {
        // Ground normal into character-local space (inverse facing yaw); ignore walls / steep faces
        glm::vec3 nLocal(cy * side.groundN.x - sy * side.groundN.y, sy * side.groundN.x + cy * side.groundN.y, side.groundN.z);
        if (nLocal.z < 0.5f) nLocal = glm::vec3(0.0f, 0.0f, 1.0f);
        *side.smoothN = glm::normalize(glm::mix(*side.smoothN, glm::normalize(nLocal), nk));
        const glm::vec3 n = *side.smoothN;
        const float angle = std::acos(std::clamp(n.z, -1.0f, 1.0f));
        if (angle < glm::radians(1.0f)) continue;
        // Planted weight: full when the ankle is within 12 cm of the ground under it, none above 27 cm
        const float ankleAbove = worldMats[side.foot][3].z - side.relGroundZ;
        const float planted = 1.0f - std::clamp((ankleAbove - 0.12f) / 0.15f, 0.0f, 1.0f);
        if (planted <= 0.0f) continue;
        const float tilt = std::min(angle, glm::radians(35.0f)) * planted;
        const glm::vec3 axis = glm::normalize(glm::cross(glm::vec3(0.0f, 0.0f, 1.0f), n));
        const glm::quat q = glm::angleAxis(tilt, axis);
        const int32_t p = ch.bones[side.foot].parentIndex;
        const glm::quat footWorld = rotOf(worldMats[side.foot]);
        const glm::quat parentWorld = (p >= 0) ? rotOf(worldMats[p]) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        pose[side.foot].rot = glm::normalize(glm::inverse(parentWorld) * (q * footWorld));
        lastFootTiltDeg_ = std::max(lastFootTiltDeg_, glm::degrees(tilt));
    }
}

void AlsAnimator::SolveProceduralWallHandIK(
    const CharacterAsset& ch,
    const CharacterPhysicsState& phys,
    const SceneRaycastCallback& raycast,
    float dt,
    std::vector<BoneLocalPose>& pose
) {
    const auto& sb = ch.semanticBones;
    if (!ch.enableWallHandIK || !raycast || !phys.inWallTouchTrigger ||
        sb.leftArm < 0 || sb.leftForeArm < 0 || sb.leftHand < 0 ||
        sb.rightArm < 0 || sb.rightForeArm < 0 || sb.rightHand < 0) {
        wallLeftBlend_ = glm::mix(wallLeftBlend_, 0.0f, std::clamp(dt * 8.0f, 0.0f, 1.0f));
        wallRightBlend_ = glm::mix(wallRightBlend_, 0.0f, std::clamp(dt * 8.0f, 0.0f, 1.0f));
        if (wallLeftBlend_ < 0.01f && wallRightBlend_ < 0.01f) return;
    }

    std::vector<glm::mat4> localMats(ch.bones.size());
    for (size_t i = 0; i < ch.bones.size(); ++i) localMats[i] = ComposeRigMat(pose[i].pos, pose[i].rot);
    std::vector<glm::mat4> worldMats;
    ComputeWorldBoneMatrices(ch, localMats, worldMats);

    const glm::mat4 charToWorld =
        glm::translate(glm::mat4(1.0f), phys.worldPosition) *
        glm::rotate(glm::mat4(1.0f), phys.facingYaw, glm::vec3(0.0f, 0.0f, 1.0f));
    const glm::mat4 worldToChar = glm::inverse(charToWorld);

    auto probeSideWall = [&](int32_t armIdx, int32_t foreIdx, int32_t handIdx,
                             const glm::vec3& dirA, const glm::vec3& dirB, float& ioBlend) {
        bool found = false;
        float bestDist = 1e9f;
        glm::vec3 bestTargetChar{0.0f};
        if (phys.inWallTouchTrigger && raycast) {
            const glm::vec3 shWorld = glm::vec3(charToWorld * worldMats[armIdx][3]);
            for (const glm::vec3& localDir : {dirA, dirB}) {
                const glm::vec3 rayDirWorld = glm::normalize(glm::mat3(charToWorld) * localDir);
                const RaycastHitResult hit = raycast(shWorld, rayDirWorld, 0.88f);
                if (hit.hit && hit.distance > 0.16f && hit.distance < bestDist) {
                    bestDist = hit.distance;
                    const glm::vec3 targetWorld = hit.point + hit.normal * 0.055f;
                    bestTargetChar = glm::vec3(worldToChar * glm::vec4(targetWorld, 1.0f));
                    found = true;
                }
            }
        }
        ioBlend = glm::mix(ioBlend, found ? 0.82f : 0.0f, std::clamp(dt * 10.0f, 0.0f, 1.0f));
        if (ioBlend > 0.02f && found) {
            const glm::vec3 elbowPole(0.0f, 0.65f, -0.35f);
            SolveTwoBoneWorldChain(ch, armIdx, foreIdx, handIdx, bestTargetChar, elbowPole, ioBlend, worldMats);
        }
    };

    // Character faces -Y (+Z up): Left arm is on +X side, Right arm is on -X side!
    probeSideWall(
        sb.leftArm, sb.leftForeArm, sb.leftHand,
        glm::normalize(glm::vec3(0.92f, -0.38f, 0.0f)),
        glm::normalize(glm::vec3(0.42f, -0.90f, 0.0f)),
        wallLeftBlend_
    );
    probeSideWall(
        sb.rightArm, sb.rightForeArm, sb.rightHand,
        glm::normalize(glm::vec3(-0.92f, -0.38f, 0.0f)),
        glm::normalize(glm::vec3(-0.42f, -0.90f, 0.0f)),
        wallRightBlend_
    );

    for (int32_t armBone : {sb.leftArm, sb.leftForeArm, sb.rightArm, sb.rightForeArm}) {
        const int32_t p = ch.bones[armBone].parentIndex;
        const glm::mat4 localM = (p >= 0) ? (glm::inverse(worldMats[p]) * worldMats[armBone]) : worldMats[armBone];
        pose[armBone].rot = glm::normalize(glm::quat_cast(glm::mat3(localM)));
    }
}

AlsStepResult AlsAnimator::Update(
    const CharacterAsset& character,
    const CharacterInputState& input,
    const CharacterPhysicsState& physics,
    const SceneRaycastCallback& raycast,
    float dt,
    const CharacterAnimOverride* externalOverride
) {
    AlsStepResult out;
    if (character.bones.empty() || character.bindVertices.empty()) return out;
    if (currentPose_.size() != character.bones.size()) {
        Reset(character);
    }

    const float clampedDt = std::clamp(dt, 0.0f, 0.08f);
    const float horizSpeed = glm::length(glm::vec2(physics.horizontalVelocity.x, physics.horizontalVelocity.y));
    const bool moveInput = input.moveForward || input.moveBackward || input.moveLeft || input.moveRight;
    const bool isMoving = moveInput || horizSpeed > 0.25f;

    // 1. Select Base / Locomotion Clip cleanly without conflicting overlaps
    const CharacterAnimClip* targetBase = nullptr;
    const CharacterAsset* overrideSrcRig = nullptr;
    bool baseLoop = true;
    bool organicReverse = false;
    float overrideProgress01 = -1.0f;
    float overrideBlendDur = 0.28f;
    float basePlaybackRate = 1.0f;
    const bool useOverride = (externalOverride != nullptr && externalOverride->active && externalOverride->clip != nullptr);

    if (useOverride) {
        wasAirborne_ = false;
        landingRecoverySec_ = 0.0f;
        targetBase = externalOverride->clip;
        overrideSrcRig = externalOverride->sourceRig;
        baseLoop = externalOverride->loop;
        organicReverse = externalOverride->organicReverse;
        overrideProgress01 = externalOverride->normalizedProgress01;
        overrideBlendDur = std::max(externalOverride->blendDurationSec, 0.12f);
        stateLabel_ = externalOverride->stateLabel.empty() ? targetBase->name : externalOverride->stateLabel;
    } else if (physics.inWater) {
        wasAirborne_ = false;
        landingRecoverySec_ = 0.0f;
        targetBase = FindClipByRole(character, CharacterAnimRole::Swim);
        stateLabel_ = "Nadando (Superficie)";
        baseLoop = true;
    } else if (!physics.isGrounded) {
        targetBase = FindClipByRole(character, CharacterAnimRole::Jump);
        stateLabel_ = "Saltando";
        baseLoop = false;
        if (!wasAirborne_) {
            wasAirborne_ = true;
            airborneElapsed_ = 0.0f;
            jumpPeakVz_ = std::max(std::abs(physics.verticalVelocity), character.jumpSpeed * 0.85f);
            const float g = std::max(std::abs(physics.gravityZ), 1.0f);
            estimatedAirDuration_ = std::max(0.45f, (2.0f * jumpPeakVz_) / g);
        }
        airborneElapsed_ += clampedDt;
        jumpPeakVz_ = std::max(jumpPeakVz_, std::abs(physics.verticalVelocity));
        lastAirVz_ = physics.verticalVelocity;
        landingRecoverySec_ = 0.0f;
    } else {
        const CharacterAnimClip* landClip = FindClipByRole(character, CharacterAnimRole::Jump);
        if (wasAirborne_) {
            // Just touched down: after a real fall, finish the jump clip's own landing (knees absorb the impact)
            // instead of snapping straight into idle/walk. Longer for harder falls, short when already moving.
            const float fallSpeed = -lastAirVz_;
            if (landClip && fallSpeed > 3.0f && airborneElapsed_ > 0.25f) {
                landingRecoverySec_ = moveInput ? 0.12f : std::clamp(0.18f + (fallSpeed - 3.0f) * 0.04f, 0.18f, 0.42f);
            }
        }
        wasAirborne_ = false;
        if (landingRecoverySec_ > 0.0f && moveInput) {
            landingRecoverySec_ = std::min(landingRecoverySec_, 0.12f);
        }
        if (landingRecoverySec_ > 0.0f && landClip && !input.crouchHeld) {
            landingRecoverySec_ -= clampedDt;
            targetBase = landClip;
            stateLabel_ = "Aterrizando";
            baseLoop = false;
        } else if (input.crouchHeld) {
            if (isMoving) {
                targetBase = FindClipByRole(character, CharacterAnimRole::CrouchWalk);
                if (!targetBase) targetBase = FindClipByRole(character, CharacterAnimRole::CrouchIdle);
                basePlaybackRate = std::clamp(horizSpeed / std::max(character.crouchSpeed, 0.5f), 0.75f, 1.45f);
                stateLabel_ = "Agachado (Caminando)";
                baseLoop = true;
            } else {
                targetBase = FindClipByRole(character, CharacterAnimRole::CrouchIdle);
                stateLabel_ = "Agachado";
                baseLoop = false; // Freeze comfortably at crouched posture frame
            }
        } else if (isMoving) {
            if (input.runHeld) {
                targetBase = FindClipByRole(character, CharacterAnimRole::Run);
                if (!targetBase) targetBase = FindClipByRole(character, CharacterAnimRole::Walk);
                basePlaybackRate = std::clamp(horizSpeed / std::max(character.runSpeed, 1.0f), 0.7f, 1.55f);
                stateLabel_ = "Corriendo";
            } else if (input.moveBackward && !input.moveForward && !input.moveLeft && !input.moveRight) {
                targetBase = FindClipByRole(character, CharacterAnimRole::WalkBack);
                if (!targetBase) targetBase = FindClipByRole(character, CharacterAnimRole::Walk);
                basePlaybackRate = std::clamp(horizSpeed / std::max(character.walkSpeed, 0.5f), 0.75f, 1.45f);
                stateLabel_ = "Retrocediendo";
            } else {
                targetBase = FindClipByRole(character, CharacterAnimRole::Walk);
                basePlaybackRate = std::clamp(horizSpeed / std::max(character.walkSpeed, 0.5f), 0.75f, 1.45f);
                stateLabel_ = "Caminando";
            }
            baseLoop = true;
        } else {
            targetBase = FindClipByRole(character, CharacterAnimRole::Idle);
            stateLabel_ = "Reposo";
            baseLoop = true;
        }
    }

    if (!targetBase && !character.animations.empty()) {
        targetBase = &character.animations.front();
    }

    if (targetBase) {
        const uint64_t nextStateKey =
            (static_cast<uint64_t>(targetBase->id) & 0xFFFFFFFFull) |
            (organicReverse ? (1ull << 40) : 0ull) |
            (overrideSrcRig != nullptr ? (1ull << 41) : 0ull);
        if (nextStateKey != currBaseStateKey_) {
            // Locomotion phase matching: walk <-> run <-> walk back <-> crouch walk keep the step phase
            // (same foot forward) instead of restarting the new cycle at frame 0 (double step / foot slide).
            float carriedPhase01 = -1.0f;
            if (!useOverride && currBaseClipId_ != 0 && IsLocomotionCycleRole(targetBase->role)) {
                for (const auto& c : character.animations) {
                    if (c.id == currBaseClipId_ && IsLocomotionCycleRole(c.role) && c.frameCount > 1) {
                        const float prevDur = static_cast<float>(c.frameCount - 1) / std::max(c.fps, 1.0f);
                        float ph = std::fmod(std::max(currBaseTime_, 0.0f), prevDur) / prevDur;
                        // Walking backwards runs the cycle in mirrored phase relative to forward cycles
                        if ((c.role == CharacterAnimRole::WalkBack) != (targetBase->role == CharacterAnimRole::WalkBack)) {
                            ph = std::fmod(ph + 0.5f, 1.0f);
                        }
                        carriedPhase01 = ph;
                        break;
                    }
                }
            }
            prevPoseSnapshot_ = currentPose_;
            prevBaseClipId_ = currBaseClipId_;
            prevBaseTime_ = currBaseTime_;
            currBaseClipId_ = targetBase->id;
            currBaseStateKey_ = nextStateKey;
            currBaseTime_ = (carriedPhase01 >= 0.0f && targetBase->frameCount > 1)
                ? carriedPhase01 * static_cast<float>(targetBase->frameCount - 1) / std::max(targetBase->fps, 1.0f)
                : 0.0f;
            baseBlendAlpha_ = (prevBaseClipId_ == 0 && prevPoseSnapshot_.empty()) ? 1.0f : 0.0f;
        } else {
            currBaseTime_ += clampedDt * basePlaybackRate * targetBase->speedScale;
        }

        // Synchronize Jump clip directly with physics takeoff -> apex -> landing arc (skipping grounded anticipation)
        if (!useOverride && !physics.isGrounded && targetBase->role == CharacterAnimRole::Jump && targetBase->frameCount >= 8) {
            const float fps = std::max(targetBase->fps, 1.0f);
            const int32_t fc = targetBase->frameCount;
            const int32_t hipsIdx = character.semanticBones.hips;
            int32_t takeoffF = static_cast<int32_t>(fc * 0.24f);
            int32_t apexF = static_cast<int32_t>(fc * 0.43f);
            int32_t landF = static_cast<int32_t>(fc * 0.62f);

            if (hipsIdx >= 0 && static_cast<size_t>(fc) * character.bones.size() <= targetBase->samples.size()) {
                auto hipsZAt = [&](int32_t f) {
                    return targetBase->samples[static_cast<size_t>(f) * character.bones.size() + hipsIdx].localPos.z;
                };
                const float startZ = hipsZAt(0);
                int32_t minPreF = 0;
                for (int32_t f = 1; f < (fc * 45) / 100; ++f) {
                    if (hipsZAt(f) < hipsZAt(minPreF)) minPreF = f;
                }
                apexF = minPreF;
                for (int32_t f = minPreF; f < fc; ++f) {
                    if (hipsZAt(f) > hipsZAt(apexF)) apexF = f;
                }
                takeoffF = minPreF;
                for (int32_t f = minPreF; f < apexF; ++f) {
                    if (hipsZAt(f) >= startZ * 0.96f) { takeoffF = f; break; }
                }
                landF = fc - 1;
                for (int32_t f = apexF; f < fc; ++f) {
                    if (hipsZAt(f) <= startZ * 1.02f) { landF = f; break; }
                }
            }

            const float takeoffT = static_cast<float>(takeoffF) / fps;
            const float apexT = static_cast<float>(std::max(apexF, takeoffF + 1)) / fps;
            const float landT = static_cast<float>(std::max(landF, apexF + 1)) / fps;

            if (physics.verticalVelocity > 0.1f) {
                const float uUp = 1.0f - std::clamp(physics.verticalVelocity / std::max(jumpPeakVz_, 1.0f), 0.0f, 1.0f);
                currBaseTime_ = glm::mix(takeoffT, apexT, uUp);
            } else {
                float uFall = std::clamp((-physics.verticalVelocity) / std::max(jumpPeakVz_, 1.0f), 0.0f, 1.0f);
                if (raycast) {
                    const RaycastHitResult groundHit = raycast(physics.worldPosition + glm::vec3(0.0f, 0.0f, 0.35f), glm::vec3(0.0f, 0.0f, -1.0f), 4.0f);
                    if (groundHit.hit) {
                        const float hAbove = std::max(0.0f, groundHit.distance - 0.35f);
                        const float proxFall = 1.0f - std::clamp(hAbove / 1.45f, 0.0f, 1.0f);
                        uFall = std::max(uFall * 0.65f, proxFall);
                    }
                }
                currBaseTime_ = glm::mix(apexT, landT, uFall);
            }
        }

        prevBaseTime_ += clampedDt;
        const float blendDur = useOverride
            ? overrideBlendDur
            : ((physics.inWater || prevBaseClipId_ == 0) ? 0.24f : (targetBase->role == CharacterAnimRole::Jump ? 0.10f : 0.18f));
        baseBlendAlpha_ = std::min(1.0f, baseBlendAlpha_ + clampedDt / blendDur);
        out.activeBaseClipName = targetBase->name;
        out.activeBaseClipId = targetBase->id;
        const float baseSeconds = static_cast<float>(std::max(targetBase->frameCount - 1, 1)) / std::max(targetBase->fps, 1.0f);
        out.baseProgress = overrideProgress01 >= 0.0f ? std::min(overrideProgress01, 1.0f)
            : baseLoop ? std::fmod(std::max(currBaseTime_, 0.0f), baseSeconds) / baseSeconds
                       : std::clamp(currBaseTime_ / baseSeconds, 0.0f, 1.0f);
    }

    std::vector<BoneLocalPose> currPose(character.bones.size());
    if (targetBase) {
        SampleClipPose(character, *targetBase, currBaseTime_, baseLoop, currPose, overrideSrcRig, organicReverse, overrideProgress01);
        if (baseBlendAlpha_ < 0.999f && prevPoseSnapshot_.size() == character.bones.size()) {
            const float smoothAlpha = baseBlendAlpha_ * baseBlendAlpha_ * (3.0f - 2.0f * baseBlendAlpha_);
            BlendPoses(prevPoseSnapshot_, currPose, smoothAlpha, currPose);
        }
    } else {
        for (size_t i = 0; i < character.bones.size(); ++i) {
            currPose[i] = {character.bones[i].restLocalPos, character.bones[i].restLocalRot};
        }
    }

    // 2. Intelligent Aim Hold State Machine & Combat/Action Layering
    const CharacterAnimClip* aimClip = FindClipByRole(character, CharacterAnimRole::AimShoot);
    const bool aimComboHeld = input.shiftHeld && input.lmbHeld;
    prevLmbHeld_ = input.lmbHeld;

    if (aimClip && !physics.inWater) {
        const float fps = std::max(aimClip->fps, 1.0f);
        const float holdTime = std::clamp(aimClip->holdFrame / fps, 0.5f, 4.0f);
        const float relEndTime = std::clamp(aimClip->releaseEndFrame / fps, holdTime + 0.25f, 4.8f);
        const float totalTime = static_cast<float>(std::max(aimClip->frameCount - 1, 1)) / fps;
        const float drawStartTime = (holdTime > 1.8f) ? (holdTime * 0.42f) : 0.0f;

        if (aimComboHeld && (aimPhase_ == AimPhase::Inactive || aimPhase_ == AimPhase::Closing || aimPhase_ == AimPhase::PostShotReady)) {
            const bool fromPostShot = (aimPhase_ == AimPhase::PostShotReady);
            aimPhase_ = AimPhase::Drawing;
            activeActionClipId_ = aimClip->id;
            activeActionTime_ = fromPostShot ? (holdTime * 0.68f) : drawStartTime;
        }

        if (aimPhase_ == AimPhase::Drawing) {
            activeActionTime_ += clampedDt * 1.65f;
            // Keep aiming while at least Shift or LMB remains held after starting!
            if (!input.shiftHeld && !input.lmbHeld) {
                aimPhase_ = AimPhase::Closing;
            } else if (!input.lmbHeld && input.shiftHeld) {
                aimPhase_ = AimPhase::Shooting;
                activeActionTime_ = std::max(activeActionTime_, holdTime);
                out.aimShotFired = true;
            } else if (activeActionTime_ >= holdTime) {
                activeActionTime_ = holdTime;
                aimPhase_ = AimPhase::Holding;
            }
            upperLayerWeight_ = std::min(1.0f, upperLayerWeight_ + clampedDt * 8.0f);
            stateLabel_ = "Apuntando";
        } else if (aimPhase_ == AimPhase::Holding) {
            activeActionTime_ = holdTime; // Intelligent pause while aiming buttons held!
            if (!input.lmbHeld) {
                aimPhase_ = AimPhase::Shooting;
                out.aimShotFired = true;
            }
            upperLayerWeight_ = std::min(1.0f, upperLayerWeight_ + clampedDt * 8.0f);
            stateLabel_ = "Apuntando (Pausa)";
        } else if (aimPhase_ == AimPhase::Shooting) {
            activeActionTime_ += clampedDt * 1.35f;
            stateLabel_ = "Disparando";
            if (activeActionTime_ >= relEndTime) {
                activeActionTime_ = relEndTime;
                aimPhase_ = (input.shiftHeld || input.lmbHeld) ? AimPhase::PostShotReady : AimPhase::Closing;
            }
            upperLayerWeight_ = 1.0f;
        } else if (aimPhase_ == AimPhase::PostShotReady) {
            activeActionTime_ = relEndTime;
            stateLabel_ = "Listo (Shift)";
            if (input.lmbHeld) {
                aimPhase_ = AimPhase::Drawing;
                activeActionTime_ = holdTime * 0.68f;
            } else if (!input.shiftHeld) {
                aimPhase_ = AimPhase::Closing;
            }
            upperLayerWeight_ = 1.0f;
        } else if (aimPhase_ == AimPhase::Closing) {
            activeActionTime_ += clampedDt * 1.45f;
            stateLabel_ = "Bajando Arco";
            if (activeActionTime_ >= totalTime) {
                aimPhase_ = AimPhase::Inactive;
                activeActionClipId_ = 0;
                upperLayerWeight_ = 0.0f;
            } else {
                const float remaining = totalTime - activeActionTime_;
                upperLayerWeight_ = (remaining < 0.22f) ? std::clamp(remaining / 0.22f, 0.0f, 1.0f) : 1.0f;
            }
        }
    }

    actionFullBody_ = (!isMoving && !input.crouchHeld && physics.isGrounded && !physics.inWater);

    if (interactSuppressTimer_ > 0.0f) {
        interactSuppressTimer_ = std::max(0.0f, interactSuppressTimer_ - clampedDt);
    }

    // Trigger one-shot attacks / interact / custom keys when not locked in Aiming
    if (aimPhase_ == AimPhase::Inactive && !physics.inWater) {
        const CharacterAnimClip* triggered = nullptr;
        if (input.lmbPressed && !input.shiftHeld) {
            out.primaryAttackStarted = true;
            triggered = FindClipByRole(character, CharacterAnimRole::AttackPrimary);
        } else if (input.rmbPressed) {
            out.secondaryAttackStarted = true;
            triggered = FindClipByRole(character, CharacterAnimRole::AttackSecondary);
        } else if (input.lmbPressed && input.shiftHeld && !aimClip) {
            out.aimShotFired = true;
        } else if (input.interactPressed) {
            if (physics.inInteractTrigger) {
                // F was used to activate an Interaction Trigger: suppress its combat/block animation
                // for a prudent cooldown so the interaction plays cleanly without unwanted animation.
                interactSuppressTimer_ = 1.25f;
                out.interactTriggered = true;
            } else if (interactSuppressTimer_ <= 0.0f) {
                triggered = FindClipByRole(character, CharacterAnimRole::Interact);
                if (!triggered) triggered = FindClipByRole(character, CharacterAnimRole::Block);
                out.interactTriggered = true;
            }
        } else {
            bool customUpper = false;
            const CharacterAnimClip* cand = FindCustomTriggeredClip(character, input, isMoving, customUpper);
            const bool isInteractBound = cand && (cand->binding.kind == InputTriggerKind::Key && cand->binding.primaryKey == GLFW_KEY_F);
            if (cand && !(isInteractBound && (physics.inInteractTrigger || interactSuppressTimer_ > 0.0f))) {
                triggered = cand;
            }
        }

        if (triggered && triggered->id != activeActionClipId_) {
            activeActionClipId_ = triggered->id;
            activeActionTime_ = 0.0f;
            upperLayerWeight_ = 0.0f;
        }

        if (activeActionClipId_ != 0) {
            const CharacterAnimClip* act = nullptr;
            for (const auto& c : character.animations) {
                if (c.id == activeActionClipId_) { act = &c; break; }
            }
            if (act && act->frameCount > 0) {
                activeActionTime_ += clampedDt * act->speedScale;
                const float totalDur = static_cast<float>(std::max(act->frameCount - 1, 1)) / std::max(act->fps, 1.0f);
                if (activeActionTime_ >= totalDur) {
                    activeActionClipId_ = 0;
                    upperLayerWeight_ = 0.0f;
                } else {
                    const float fadeIn = std::clamp(activeActionTime_ / 0.14f, 0.0f, 1.0f);
                    const float fadeOut = std::clamp((totalDur - activeActionTime_) / 0.20f, 0.0f, 1.0f);
                    upperLayerWeight_ = std::min(fadeIn, fadeOut);
                    stateLabel_ = act->name;
                }
            } else {
                activeActionClipId_ = 0;
                upperLayerWeight_ = 0.0f;
            }
        }
    }

    if (activeActionClipId_ != 0 && upperLayerWeight_ > 0.005f) {
        for (const auto& actClip : character.animations) {
            if (actClip.id == activeActionClipId_) {
                std::vector<BoneLocalPose> actPose;
                SampleClipPose(character, actClip, activeActionTime_, false, actPose);
                if (actionFullBody_) {
                    BlendPoses(currPose, actPose, upperLayerWeight_, currPose);
                } else {
                    ApplyUpperBodyMask(character, currPose, actPose, upperLayerWeight_, currPose);
                }
                out.activeUpperClipName = actClip.name;
                out.activeUpperClipId = actClip.id;
                out.upperProgress = std::clamp(activeActionTime_ * std::max(actClip.fps, 1.0f) / static_cast<float>(std::max(actClip.frameCount - 1, 1)), 0.0f, 1.0f);
                break;
            }
        }
    } else {
        upperLayerWeight_ = std::max(0.0f, upperLayerWeight_ - clampedDt * 8.0f);
    }

    // 3. Procedural Advanced Locomotion System IK (Foot Slope/Stairs + Wall-Touch Hands)
    bool allowStandingFootIK = true;
    const int32_t hipsBone = character.semanticBones.hips;
    if (hipsBone >= 0 && static_cast<size_t>(hipsBone) < currPose.size()) {
        const float restHipsZ = character.bones[static_cast<size_t>(hipsBone)].restLocalPos.z;
        if (restHipsZ > 0.25f && currPose[static_cast<size_t>(hipsBone)].pos.z < restHipsZ * 0.55f) {
            allowStandingFootIK = false; // Do not fight full-body lying / floor-sit animations
        }
    }
    if (allowStandingFootIK) {
        SolveProceduralFootIK(character, physics, raycast, clampedDt, isMoving, currPose);
    } else {
        smoothedHipOffsetZ_ = glm::mix(smoothedHipOffsetZ_, 0.0f, std::clamp(clampedDt * 8.0f, 0.0f, 1.0f));
    }
    SolveProceduralWallHandIK(character, physics, raycast, clampedDt, currPose);

    // 3b. Gentle water bobbing near surface without sinking head/shoulders underwater
    const auto& sb = character.semanticBones;
    const float targetSwimSink = 0.0f;
    swimHipSinkZ_ = glm::mix(swimHipSinkZ_, targetSwimSink, std::clamp(clampedDt * 8.0f, 0.0f, 1.0f));
    if (std::abs(swimHipSinkZ_) > 0.002f && sb.hips >= 0 && static_cast<size_t>(sb.hips) < currPose.size()) {
        std::vector<glm::mat4> preLocal(character.bones.size());
        for (size_t i = 0; i < character.bones.size(); ++i) {
            preLocal[i] = ComposeRigMat(currPose[i].pos, currPose[i].rot);
        }
        std::vector<glm::mat4> preWorld;
        ComputeWorldBoneMatrices(character, preLocal, preWorld);
        float minRigZ = 1.0f;
        if (sb.leftFoot >= 0 && static_cast<size_t>(sb.leftFoot) < preWorld.size()) {
            minRigZ = std::min(minRigZ, preWorld[sb.leftFoot][3].z);
        }
        if (sb.rightFoot >= 0 && static_cast<size_t>(sb.rightFoot) < preWorld.size()) {
            minRigZ = std::min(minRigZ, preWorld[sb.rightFoot][3].z);
        }
        const float safeMaxDrop = std::max(0.0f, minRigZ - 0.08f);
        const float appliedSink = std::max(swimHipSinkZ_, -safeMaxDrop);
        currPose[sb.hips].pos.z += appliedSink;
    }

    currentPose_ = currPose;

    // 4. Skin the character mesh into local Z-up space
    SkinPose(character, currPose, out.vertices);

    out.stateDebugLabel = stateLabel_;
    return out;
}

void AlsAnimator::PoseBoneMatrices(const CharacterAsset& character, const std::vector<BoneLocalPose>& pose, std::vector<glm::mat4>& outMats) {
    std::vector<glm::mat4> localMats(character.bones.size());
    for (size_t i = 0; i < character.bones.size(); ++i) {
        localMats[i] = (i < pose.size()) ? ComposeRigMat(pose[i].pos, pose[i].rot)
                                         : ComposeRigMat(character.bones[i].restLocalPos, character.bones[i].restLocalRot);
    }
    outMats.clear();
    ComputeWorldBoneMatrices(character, localMats, outMats);
}

void AlsAnimator::StartFromPose(const std::vector<BoneLocalPose>& pose) {
    currentPose_ = pose;
    prevPoseSnapshot_ = pose;
    currBaseClipId_ = 0;
    currBaseStateKey_ = 0; // The next update starts a new base clip, cross-fading from this pose
}

void AlsAnimator::SkinPose(const CharacterAsset& character, const std::vector<BoneLocalPose>& pose,
                           std::vector<SkinnedRenderVertex>& outVertices, bool includeHidden) {
    // 4. Compute Skinning Matrices & Skin Character Mesh into Local Z-up Space
    std::vector<glm::mat4> localMats(character.bones.size());
    for (size_t i = 0; i < character.bones.size(); ++i) {
        localMats[i] = ComposeRigMat(pose[i].pos, pose[i].rot);
    }
    std::vector<glm::mat4> worldMats;
    ComputeWorldBoneMatrices(character, localMats, worldMats);

    std::vector<glm::mat4> skinMats(character.bones.size());
    std::vector<glm::mat3> normalMats(character.bones.size());
    for (size_t i = 0; i < character.bones.size(); ++i) {
        skinMats[i] = worldMats[i] * character.bones[i].invBindMatrix;
        // Normals need the inverse-transpose (keeps shading right on bones with non-uniform scale)
        const glm::mat3 m3(skinMats[i]);
        const float det = glm::determinant(m3);
        normalMats[i] = (std::abs(det) > 1e-8f) ? glm::transpose(glm::inverse(m3)) : m3;
    }

    auto skinSingleVertex = [&](const SkinnedVertex& sv) -> SkinnedRenderVertex {
        glm::vec3 pos(0.0f);
        glm::vec3 norm(0.0f);
        float wSum = 0.0f;
        for (int k = 0; k < 4; ++k) {
            const float w = sv.boneWeights[k];
            if (w <= 1e-5f) continue;
            const int32_t bid = sv.boneIds[k];
            if (bid < 0 || static_cast<size_t>(bid) >= skinMats.size()) continue;
            pos += w * glm::vec3(skinMats[bid] * glm::vec4(sv.position, 1.0f));
            norm += w * (normalMats[bid] * sv.normal);
            wSum += w;
        }
        if (wSum < 1e-4f) {
            // No usable influence: keep the rest position instead of collapsing the vertex onto the origin
            return {sv.position, sv.normal, sv.color, sv.uv};
        }
        // Weights that do not add up to 1 (e.g. >4 influences truncated) would shrink the vertex toward the origin
        pos /= wSum;
        const float nLen = glm::length(norm);
        return {pos, (nLen > 1e-5f) ? (norm / nLen) : glm::vec3(0.0f, 0.0f, 1.0f), sv.color, sv.uv};
    };

    if (character.submeshes.empty() || includeHidden) {
        outVertices.resize(character.bindVertices.size());
        for (size_t vIdx = 0; vIdx < character.bindVertices.size(); ++vIdx) {
            outVertices[vIdx] = skinSingleVertex(character.bindVertices[vIdx]);
        }
    } else {
        size_t visCount = 0;
        for (const auto& sm : character.submeshes) {
            if (sm.visible) visCount += sm.vertexCount;
        }
        outVertices.reserve(visCount);
        for (const auto& sm : character.submeshes) {
            if (!sm.visible) continue;
            const size_t start = sm.vertexStart;
            const size_t end = std::min(start + sm.vertexCount, character.bindVertices.size());
            for (size_t vIdx = start; vIdx < end; ++vIdx) {
                outVertices.push_back(skinSingleVertex(character.bindVertices[vIdx]));
            }
        }
    }
}

} // namespace oge
