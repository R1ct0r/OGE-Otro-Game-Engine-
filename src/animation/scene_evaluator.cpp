#include "animation/scene_evaluator.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <unordered_map>
#include <vector>

namespace oge {

namespace {

// Recursive-descent math expression parser supporting #frame/x, arithmetic, and trig.
class ExprParser {
public:
    ExprParser(std::string_view expr, float frame) : src_(expr), frame_(frame) {
        if (!src_.empty() && src_[0] == '#') {
            pos_ = 1;
        }
    }

    bool Parse(float& outValue) {
        outValue = ParseExpr();
        SkipSpaces();
        return ok_ && pos_ == src_.size() && std::isfinite(outValue);
    }

private:
    void SkipSpaces() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    bool Match(char c) {
        SkipSpaces();
        if (pos_ < src_.size() && src_[pos_] == c) {
            ++pos_;
            return true;
        }
        return false;
    }

    float ParseExpr() {
        float val = ParseTerm();
        while (ok_) {
            if (Match('+')) {
                val += ParseTerm();
            } else if (Match('-')) {
                val -= ParseTerm();
            } else {
                break;
            }
        }
        return val;
    }

    float ParseTerm() {
        float val = ParseFactor();
        while (ok_) {
            if (Match('*')) {
                val *= ParseFactor();
            } else if (Match('/')) {
                const float denom = ParseFactor();
                if (std::abs(denom) < 1e-8f) {
                    val = 0.0f;
                } else {
                    val /= denom;
                }
            } else {
                break;
            }
        }
        return val;
    }

    float ParseFactor() {
        SkipSpaces();
        if (Match('+')) return ParseFactor();
        if (Match('-')) return -ParseFactor();
        if (Match('(')) {
            const float inner = ParseExpr();
            if (!Match(')')) {
                ok_ = false;
            }
            return inner;
        }

        if (pos_ < src_.size() && (std::isdigit(static_cast<unsigned char>(src_[pos_])) || src_[pos_] == '.')) {
            const char* start = src_.data() + pos_;
            char* endPtr = nullptr;
            const float num = std::strtof(start, &endPtr);
            if (endPtr == start) {
                ok_ = false;
                return 0.0f;
            }
            pos_ = static_cast<size_t>(endPtr - src_.data());
            return num;
        }

        if (pos_ < src_.size() && std::isalpha(static_cast<unsigned char>(src_[pos_]))) {
            const size_t start = pos_;
            while (pos_ < src_.size() && (std::isalnum(static_cast<unsigned char>(src_[pos_])) || src_[pos_] == '_')) {
                ++pos_;
            }
            const std::string_view ident = src_.substr(start, pos_ - start);

            if (ident == "frame") return frame_;
            if (ident == "pi") return 3.14159265359f;
            if (ident == "tau") return 6.28318530718f;

            if (Match('(')) {
                const float arg = ParseExpr();
                if (!Match(')')) {
                    ok_ = false;
                    return 0.0f;
                }
                if (ident == "sin") return std::sin(arg);
                if (ident == "cos") return std::cos(arg);
                if (ident == "tan") return std::tan(arg);
                if (ident == "abs") return std::abs(arg);
                if (ident == "sqrt") return arg >= 0.0f ? std::sqrt(arg) : 0.0f;
                if (ident == "radians") return glm::radians(arg);
            }
            ok_ = false;
            return 0.0f;
        }

        ok_ = false;
        return 0.0f;
    }

    std::string_view src_;
    float frame_ = 0.0f;
    size_t pos_ = 0;
    bool ok_ = true;
};

float EvalCubicBezier1D(float p0, float p1, float p2, float p3, float t) {
    const float u = 1.0f - t;
    return u * u * u * p0 + 3.0f * u * u * t * p1 + 3.0f * u * t * t * p2 + t * t * t * p3;
}

float EvalCubicBezierDeriv(float p0, float p1, float p2, float p3, float t) {
    const float u = 1.0f - t;
    return 3.0f * u * u * (p1 - p0) + 6.0f * u * t * (p2 - p1) + 3.0f * t * t * (p3 - p2);
}

glm::mat4 EulerXYZToMat4(const glm::vec3& euler) {
    const glm::mat4 rx = glm::rotate(glm::mat4(1.0f), euler.x, glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::mat4 ry = glm::rotate(glm::mat4(1.0f), euler.y, glm::vec3(0.0f, 1.0f, 0.0f));
    const glm::mat4 rz = glm::rotate(glm::mat4(1.0f), euler.z, glm::vec3(0.0f, 0.0f, 1.0f));
    return rz * ry * rx;
}

glm::vec3 Mat3ToEulerXYZ(const glm::mat3& m) {
    // Extracts XYZ intrinsic (R = Rz * Ry * Rx) Euler angles
    const float sy = std::clamp(-m[0][2], -1.0f, 1.0f);
    const float y = std::asin(sy);
    float x = 0.0f;
    float z = 0.0f;
    if (std::abs(sy) < 0.9999f) {
        x = std::atan2(m[1][2], m[2][2]);
        z = std::atan2(m[0][1], m[0][0]);
    } else {
        x = std::atan2(-m[2][1], m[1][1]);
        z = 0.0f;
    }
    return glm::vec3(x, y, z);
}

void DecomposeMatrix(const glm::mat4& m, glm::vec3& outPos, glm::quat& outRot, glm::vec3& outScale) {
    outPos = glm::vec3(m[3]);
    glm::vec3 col0(m[0]);
    glm::vec3 col1(m[1]);
    glm::vec3 col2(m[2]);

    outScale.x = glm::length(col0);
    outScale.y = glm::length(col1);
    outScale.z = glm::length(col2);

    if (outScale.x > 1e-6f) col0 /= outScale.x;
    if (outScale.y > 1e-6f) col1 /= outScale.y;
    if (outScale.z > 1e-6f) col2 /= outScale.z;

    glm::mat3 rotMat(col0, col1, col2);
    if (glm::determinant(rotMat) < 0.0f) {
        outScale.x = -outScale.x;
        rotMat[0] = -rotMat[0];
    }
    outRot = glm::normalize(glm::quat_cast(rotMat));
}

glm::mat4 ComposeMatrix(const glm::vec3& pos, const glm::quat& rot, const glm::vec3& scale) {
    return glm::translate(glm::mat4(1.0f), pos) * glm::mat4_cast(rot) * glm::scale(glm::mat4(1.0f), scale);
}

glm::vec3 AxisToVec3(AxisDirection dir) {
    switch (dir) {
    case AxisDirection::PosX: return { 1.0f,  0.0f,  0.0f};
    case AxisDirection::PosY: return { 0.0f,  1.0f,  0.0f};
    case AxisDirection::PosZ: return { 0.0f,  0.0f,  1.0f};
    case AxisDirection::NegX: return {-1.0f,  0.0f,  0.0f};
    case AxisDirection::NegY: return { 0.0f, -1.0f,  0.0f};
    case AxisDirection::NegZ: return { 0.0f,  0.0f, -1.0f};
    }
    return {0.0f, 1.0f, 0.0f};
}

glm::quat BuildLookRotation(const glm::vec3& targetDir, AxisDirection trackAxis, AxisDirection upAxis) {
    const glm::vec3 dir = glm::length(targetDir) > 1e-6f ? glm::normalize(targetDir) : glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec3 worldUp(0.0f, 0.0f, 1.0f);
    if (std::abs(glm::dot(dir, worldUp)) > 0.999f) {
        worldUp = glm::vec3(0.0f, 1.0f, 0.0f);
    }

    const glm::vec3 localTrack = AxisToVec3(trackAxis);
    glm::vec3 localUp = AxisToVec3(upAxis);
    if (std::abs(glm::dot(localTrack, localUp)) > 0.99f) {
        localUp = (std::abs(localTrack.z) < 0.9f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
    }

    const glm::vec3 localRight = glm::normalize(glm::cross(localUp, localTrack));
    const glm::vec3 localOrthoUp = glm::cross(localTrack, localRight);

    const glm::vec3 worldRight = glm::normalize(glm::cross(worldUp, dir));
    const glm::vec3 worldOrthoUp = glm::cross(dir, worldRight);

    const glm::mat3 localBasis(localRight, localOrthoUp, localTrack);
    const glm::mat3 worldBasis(worldRight, worldOrthoUp, dir);
    return glm::normalize(glm::quat_cast(worldBasis * glm::transpose(localBasis)));
}

void SampleCurvePath(
    const MeshAsset& asset,
    const glm::mat4& curveWorldMat,
    float factor,
    glm::vec3& outWorldPos,
    glm::vec3& outWorldTangent
) {
    const auto& pts = asset.curvePath;
    if (pts.empty()) {
        outWorldPos = glm::vec3(curveWorldMat[3]);
        outWorldTangent = glm::vec3(0.0f, 1.0f, 0.0f);
        return;
    }
    if (pts.size() == 1) {
        outWorldPos = glm::vec3(curveWorldMat * glm::vec4(pts[0], 1.0f));
        outWorldTangent = glm::vec3(0.0f, 1.0f, 0.0f);
        return;
    }

    const size_t segCount = asset.curveClosed ? pts.size() : (pts.size() - 1);
    float f = asset.curveClosed ? (factor - std::floor(factor)) : std::clamp(factor, 0.0f, 1.0f);

    std::vector<float> cumLen(segCount + 1, 0.0f);
    for (size_t i = 0; i < segCount; ++i) {
        const glm::vec3 a = glm::vec3(curveWorldMat * glm::vec4(pts[i], 1.0f));
        const glm::vec3 b = glm::vec3(curveWorldMat * glm::vec4(pts[(i + 1) % pts.size()], 1.0f));
        cumLen[i + 1] = cumLen[i] + glm::length(b - a);
    }

    const float totalLen = cumLen.back();
    if (totalLen < 1e-6f) {
        outWorldPos = glm::vec3(curveWorldMat * glm::vec4(pts[0], 1.0f));
        outWorldTangent = glm::vec3(0.0f, 1.0f, 0.0f);
        return;
    }

    const float targetDist = f * totalLen;
    size_t seg = 0;
    for (size_t i = 0; i < segCount; ++i) {
        if (targetDist <= cumLen[i + 1] || i + 1 == segCount) {
            seg = i;
            break;
        }
    }

    const float segStart = cumLen[seg];
    const float segLen = std::max(cumLen[seg + 1] - segStart, 1e-6f);
    const float localT = std::clamp((targetDist - segStart) / segLen, 0.0f, 1.0f);

    const glm::vec3 a = glm::vec3(curveWorldMat * glm::vec4(pts[seg], 1.0f));
    const glm::vec3 b = glm::vec3(curveWorldMat * glm::vec4(pts[(seg + 1) % pts.size()], 1.0f));
    outWorldPos = glm::mix(a, b, localT);
    outWorldTangent = glm::length(b - a) > 1e-6f ? glm::normalize(b - a) : glm::vec3(0.0f, 1.0f, 0.0f);
}

} // namespace

float EvaluateDriverExpression(std::string_view expression, float frame, bool* outValid) {
    ExprParser parser(expression, frame);
    float value = 0.0f;
    const bool ok = parser.Parse(value);
    if (outValid) *outValid = ok;
    return ok ? value : 0.0f;
}

float EvaluateAnimationChannel(const AnimationChannel& channel, float frame) {
    const auto& kps = channel.keyframes;
    if (kps.empty()) return 0.0f;
    if (kps.size() == 1 || frame <= kps.front().frame) return kps.front().value;
    if (frame >= kps.back().frame) return kps.back().value;

    auto it = std::upper_bound(
        kps.begin(),
        kps.end(),
        frame,
        [](float f, const Keyframe& k) { return f < k.frame; }
    );
    const size_t idx1 = static_cast<size_t>(it - kps.begin());
    const Keyframe& k0 = kps[idx1 - 1];
    const Keyframe& k1 = kps[idx1];

    if (k0.interpolation == KeyframeInterpolation::Constant) {
        return k0.value;
    }

    const float span = k1.frame - k0.frame;
    if (span <= 1e-6f) return k1.value;

    if (k0.interpolation == KeyframeInterpolation::Linear) {
        const float alpha = (frame - k0.frame) / span;
        return glm::mix(k0.value, k1.value, alpha);
    }

    // Cubic Bezier interpolation solving B_x(t) = frame
    const float x0 = k0.frame;
    const float x1 = std::min(k0.handleRight.x, k1.frame);
    const float x2 = std::max(k1.handleLeft.x, k0.frame);
    const float x3 = k1.frame;

    float t = (frame - x0) / span;
    float lo = 0.0f;
    float hi = 1.0f;
    for (int iter = 0; iter < 8; ++iter) {
        const float x = EvalCubicBezier1D(x0, x1, x2, x3, t);
        const float err = x - frame;
        if (std::abs(err) < 1e-4f) break;
        if (err < 0.0f) lo = t;
        else hi = t;

        const float dx = EvalCubicBezierDeriv(x0, x1, x2, x3, t);
        if (std::abs(dx) > 1e-5f) {
            const float next = t - err / dx;
            t = (next > lo && next < hi) ? next : 0.5f * (lo + hi);
        } else {
            t = 0.5f * (lo + hi);
        }
    }

    return EvalCubicBezier1D(k0.value, k0.handleRight.y, k1.handleLeft.y, k1.value, t);
}

void EvaluateSceneAtFrame(Scene& scene, float frame) {
    if (scene.objects.empty()) return;

    std::unordered_map<uint32_t, size_t> idToIndex;
    idToIndex.reserve(scene.objects.size());
    for (size_t i = 0; i < scene.objects.size(); ++i) {
        idToIndex[scene.objects[i].id] = i;
    }

    // 1. Evaluate local transform (keyframes + #frame/x drivers)
    std::vector<glm::mat4> localBases(scene.objects.size(), glm::mat4(1.0f));
    for (size_t i = 0; i < scene.objects.size(); ++i) {
        auto& obj = scene.objects[i];
        obj.evaluatedFrame = frame;

        // Skip physics-only objects without animation/drivers/constraints/parents
        const bool isAnimControlled =
            !obj.physicsEnabled ||
            !obj.animationChannels.empty() ||
            !obj.drivers.empty() ||
            !obj.constraints.empty() ||
            obj.parentId != 0;

        if (!isAnimControlled) {
            localBases[i] = ComposeMatrix(obj.position, obj.rotation, obj.scale);
            continue;
        }

        glm::vec3 loc = obj.localPosition;
        glm::vec3 euler = obj.localEulerXYZ;
        glm::quat quat = obj.localRotation;
        glm::vec3 scl = obj.localScale;
        glm::vec3 col = obj.initialColor;
        float pathEvalT = obj.initialPathEvalTime;
        float lightIntensity = obj.light.intensity;
        bool useQuat = obj.hasQuaternionChannels;

        auto applyProp = [&](AnimTargetProperty prop, int idx, float val) {
            switch (prop) {
            case AnimTargetProperty::Location:
                if (idx >= 0 && idx < 3) loc[idx] = val;
                break;
            case AnimTargetProperty::RotationEuler:
                if (idx >= 0 && idx < 3) { euler[idx] = val; useQuat = false; }
                break;
            case AnimTargetProperty::RotationQuaternion:
                if (idx == 0) quat.w = val;
                else if (idx == 1) quat.x = val;
                else if (idx == 2) quat.y = val;
                else if (idx == 3) quat.z = val;
                useQuat = true;
                break;
            case AnimTargetProperty::Scale:
                if (idx >= 0 && idx < 3) scl[idx] = val;
                break;
            case AnimTargetProperty::Color:
                if (idx >= 0 && idx < 3) col[idx] = std::clamp(val, 0.0f, 1.0f);
                break;
            case AnimTargetProperty::PathEvalTime:
                pathEvalT = val;
                break;
            case AnimTargetProperty::LightIntensity:
                lightIntensity = std::max(0.0f, val);
                break;
            }
        };

        for (const auto& ch : obj.animationChannels) {
            applyProp(ch.property, ch.arrayIndex, EvaluateAnimationChannel(ch, frame));
        }

        for (const auto& drv : obj.drivers) {
            bool valid = false;
            const float val = EvaluateDriverExpression(drv.expression, frame, &valid);
            if (valid) {
                applyProp(drv.property, drv.arrayIndex, val);
            }
        }

        obj.color = col;
        obj.pathEvalTime = pathEvalT;
        obj.light.intensity = lightIntensity;
        const glm::mat4 rotMat = useQuat ? glm::mat4_cast(glm::normalize(quat)) : EulerXYZToMat4(euler);
        localBases[i] = glm::translate(glm::mat4(1.0f), loc) * rotMat * glm::scale(glm::mat4(1.0f), scl);
    }

    // 2. Resolve parent hierarchy
    std::vector<glm::mat4> worldMats(scene.objects.size(), glm::mat4(1.0f));
    std::vector<uint8_t> resolved(scene.objects.size(), 0);

    auto resolveWorld = [&](auto& self, size_t idx, int depth) -> const glm::mat4& {
        if (resolved[idx] || depth > 32) {
            return worldMats[idx];
        }
        resolved[idx] = 1;
        const auto& obj = scene.objects[idx];
        if (obj.parentId != 0) {
            auto it = idToIndex.find(obj.parentId);
            if (it != idToIndex.end() && it->second != idx) {
                const glm::mat4& parentWorld = self(self, it->second, depth + 1);
                worldMats[idx] = parentWorld * obj.parentInverse * localBases[idx];
                return worldMats[idx];
            }
        }
        worldMats[idx] = localBases[idx];
        return worldMats[idx];
    };

    for (size_t i = 0; i < scene.objects.size(); ++i) {
        resolveWorld(resolveWorld, i, 0);
    }

    // 3. Evaluate native Blender constraints
    for (size_t i = 0; i < scene.objects.size(); ++i) {
        const auto& obj = scene.objects[i];
        if (obj.constraints.empty()) continue;

        glm::mat4 currentWorld = worldMats[i];
        for (const auto& con : obj.constraints) {
            const float inf = std::clamp(con.influence, 0.0f, 1.0f);
            if (inf <= 1e-5f) continue;

            glm::vec3 pos{};
            glm::quat rot{};
            glm::vec3 scl{};
            DecomposeMatrix(currentWorld, pos, rot, scl);

            const SceneObject* targetObj = nullptr;
            glm::mat4 targetWorld(1.0f);
            glm::vec3 tPos(0.0f);
            glm::quat tRot(1.0f, 0.0f, 0.0f, 0.0f);
            glm::vec3 tScl(1.0f);

            if (con.targetId != 0) {
                auto it = idToIndex.find(con.targetId);
                if (it != idToIndex.end()) {
                    targetObj = &scene.objects[it->second];
                    targetWorld = worldMats[it->second];
                    DecomposeMatrix(targetWorld, tPos, tRot, tScl);
                }
            }

            switch (con.type) {
            case ConstraintType::CopyLocation: {
                if (!targetObj) break;
                glm::vec3 dst = pos;
                for (int ax = 0; ax < 3; ++ax) {
                    if (con.useAxis[ax]) {
                        const float v = con.invertAxis[ax] ? -tPos[ax] : tPos[ax];
                        dst[ax] = con.useOffset ? (pos[ax] + v) : v;
                    }
                }
                pos = glm::mix(pos, dst, inf);
                currentWorld = ComposeMatrix(pos, rot, scl);
                break;
            }
            case ConstraintType::CopyRotation: {
                if (!targetObj) break;
                glm::vec3 eCur = Mat3ToEulerXYZ(glm::mat3_cast(rot));
                const glm::vec3 eTgt = Mat3ToEulerXYZ(glm::mat3_cast(tRot));
                for (int ax = 0; ax < 3; ++ax) {
                    if (con.useAxis[ax]) {
                        const float v = con.invertAxis[ax] ? -eTgt[ax] : eTgt[ax];
                        eCur[ax] = con.useOffset ? (eCur[ax] + v) : v;
                    }
                }
                const glm::quat dstRot = glm::normalize(glm::quat_cast(EulerXYZToMat4(eCur)));
                rot = glm::slerp(rot, dstRot, inf);
                currentWorld = ComposeMatrix(pos, rot, scl);
                break;
            }
            case ConstraintType::CopyScale: {
                if (!targetObj) break;
                glm::vec3 dst = scl;
                for (int ax = 0; ax < 3; ++ax) {
                    if (con.useAxis[ax]) {
                        dst[ax] = con.useOffset ? (scl[ax] * tScl[ax]) : tScl[ax];
                    }
                }
                scl = glm::mix(scl, dst, inf);
                currentWorld = ComposeMatrix(pos, rot, scl);
                break;
            }
            case ConstraintType::CopyTransforms: {
                if (!targetObj) break;
                pos = glm::mix(pos, tPos, inf);
                rot = glm::slerp(rot, tRot, inf);
                scl = glm::mix(scl, tScl, inf);
                currentWorld = ComposeMatrix(pos, rot, scl);
                break;
            }
            case ConstraintType::TrackTo:
            case ConstraintType::DampedTrack: {
                if (!targetObj) break;
                const glm::quat lookRot = BuildLookRotation(tPos - pos, con.trackAxis, con.upAxis);
                rot = glm::slerp(rot, lookRot, inf);
                currentWorld = ComposeMatrix(pos, rot, scl);
                break;
            }
            case ConstraintType::LimitLocation: {
                glm::vec3 clamped = pos;
                for (int ax = 0; ax < 3; ++ax) {
                    if (con.useMin[ax]) clamped[ax] = std::max(clamped[ax], con.minVal[ax]);
                    if (con.useMax[ax]) clamped[ax] = std::min(clamped[ax], con.maxVal[ax]);
                }
                pos = glm::mix(pos, clamped, inf);
                currentWorld = ComposeMatrix(pos, rot, scl);
                break;
            }
            case ConstraintType::LimitRotation: {
                glm::vec3 e = Mat3ToEulerXYZ(glm::mat3_cast(rot));
                for (int ax = 0; ax < 3; ++ax) {
                    if (con.useMin[ax]) e[ax] = std::max(e[ax], con.minVal[ax]);
                    if (con.useMax[ax]) e[ax] = std::min(e[ax], con.maxVal[ax]);
                }
                const glm::quat dstRot = glm::normalize(glm::quat_cast(EulerXYZToMat4(e)));
                rot = glm::slerp(rot, dstRot, inf);
                currentWorld = ComposeMatrix(pos, rot, scl);
                break;
            }
            case ConstraintType::FollowPath: {
                if (!targetObj || targetObj->meshAssetId == 0) break;
                const MeshAsset* curveAsset = scene.FindMeshAsset(targetObj->meshAssetId);
                if (!curveAsset || curveAsset->curvePath.empty()) break;

                const float factor = con.useFixedLocation
                    ? con.pathOffsetFactor
                    : ((targetObj->pathEvalTime - con.pathOffsetFrames) / std::max(targetObj->pathDuration, 1.0f));

                glm::vec3 curvePos{};
                glm::vec3 curveTan{};
                SampleCurvePath(*curveAsset, targetWorld, factor, curvePos, curveTan);
                pos = glm::mix(pos, pos + curvePos, inf);
                if (con.followCurveOrientation) {
                    const glm::quat pathRot = BuildLookRotation(curveTan, con.trackAxis, con.upAxis);
                    rot = glm::slerp(rot, pathRot, inf);
                }
                currentWorld = ComposeMatrix(pos, rot, scl);
                break;
            }
            case ConstraintType::ChildOf: {
                if (!targetObj) break;
                const glm::mat4 childWorld = targetWorld * con.childOfInverse * localBases[i];
                glm::vec3 cPos{}, cScl{};
                glm::quat cRot{};
                DecomposeMatrix(childWorld, cPos, cRot, cScl);
                pos = glm::mix(pos, cPos, inf);
                rot = glm::slerp(rot, cRot, inf);
                scl = glm::mix(scl, cScl, inf);
                currentWorld = ComposeMatrix(pos, rot, scl);
                break;
            }
            }
        }
        worldMats[i] = currentWorld;
    }

    // 4. Write evaluated transforms back to SceneObject
    for (size_t i = 0; i < scene.objects.size(); ++i) {
        auto& obj = scene.objects[i];
        const bool isAnimControlled =
            !obj.physicsEnabled ||
            !obj.animationChannels.empty() ||
            !obj.drivers.empty() ||
            !obj.constraints.empty() ||
            obj.parentId != 0;
        if (!isAnimControlled) continue;

        DecomposeMatrix(worldMats[i], obj.position, obj.rotation, obj.scale);
    }
}

glm::vec3 QuaternionToEulerXYZ(const glm::quat& q) {
    return Mat3ToEulerXYZ(glm::mat3_cast(glm::normalize(q)));
}

} // namespace oge
