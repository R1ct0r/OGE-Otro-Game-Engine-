#include "scene/camera.hpp"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <limits>

namespace oge {

namespace {

bool IntersectRayAABB(
    const glm::vec3& origin,
    const glm::vec3& dir,
    const glm::vec3& halfExtents,
    float& outT
) {
    float tMin = 0.0f;
    float tMax = 1e6f;

    for (int axis = 0; axis < 3; ++axis) {
        const float o = origin[axis];
        const float d = dir[axis];
        const float minB = -halfExtents[axis];
        const float maxB = halfExtents[axis];

        if (std::abs(d) < 1e-6f) {
            if (o < minB || o > maxB) return false;
        } else {
            float t1 = (minB - o) / d;
            float t2 = (maxB - o) / d;
            if (t1 > t2) std::swap(t1, t2);
            tMin = std::max(tMin, t1);
            tMax = std::min(tMax, t2);
            if (tMin > tMax) return false;
        }
    }

    if (tMax < 0.0f) return false;
    outT = (tMin >= 0.0f) ? tMin : tMax;
    return true;
}

bool IntersectRaySphere(
    const glm::vec3& origin,
    const glm::vec3& dir,
    const glm::vec3& center,
    float radius,
    float& outT
) {
    const glm::vec3 oc = origin - center;
    const float a = glm::dot(dir, dir);
    const float b = 2.0f * glm::dot(oc, dir);
    const float c = glm::dot(oc, oc) - radius * radius;
    const float disc = b * b - 4.0f * a * c;
    if (disc < 0.0f) return false;

    const float sqrtDisc = std::sqrt(disc);
    const float t1 = (-b - sqrtDisc) / (2.0f * a);
    const float t2 = (-b + sqrtDisc) / (2.0f * a);
    if (t1 >= 0.0f) {
        outT = t1;
        return true;
    }
    if (t2 >= 0.0f) {
        outT = t2;
        return true;
    }
    return false;
}

bool IntersectRayCylinderBarrelZ(
    const glm::vec3& origin,
    const glm::vec3& dir,
    float radius,
    float halfHeight,
    float& outT
) {
    const float a = dir.x * dir.x + dir.y * dir.y;
    if (a < 1e-8f) return false;

    const float b = 2.0f * (origin.x * dir.x + origin.y * dir.y);
    const float c = origin.x * origin.x + origin.y * origin.y - radius * radius;
    const float disc = b * b - 4.0f * a * c;
    if (disc < 0.0f) return false;

    const float sqrtDisc = std::sqrt(disc);
    const float candidates[2] = {
        (-b - sqrtDisc) / (2.0f * a),
        (-b + sqrtDisc) / (2.0f * a)
    };

    float best = std::numeric_limits<float>::max();
    bool hit = false;
    for (float t : candidates) {
        if (t >= 0.0f) {
            const float z = origin.z + t * dir.z;
            if (std::abs(z) <= halfHeight && t < best) {
                best = t;
                hit = true;
            }
        }
    }
    if (hit) outT = best;
    return hit;
}

bool IntersectRayCylinderZ(
    const glm::vec3& origin,
    const glm::vec3& dir,
    float radius,
    float halfHeight,
    float& outT
) {
    float best = std::numeric_limits<float>::max();
    bool hit = false;

    float tBarrel = 0.0f;
    if (IntersectRayCylinderBarrelZ(origin, dir, radius, halfHeight, tBarrel)) {
        best = std::min(best, tBarrel);
        hit = true;
    }

    if (std::abs(dir.z) > 1e-6f) {
        for (float capZ : {-halfHeight, halfHeight}) {
            const float t = (capZ - origin.z) / dir.z;
            if (t >= 0.0f) {
                const float x = origin.x + t * dir.x;
                const float y = origin.y + t * dir.y;
                if (x * x + y * y <= radius * radius && t < best) {
                    best = t;
                    hit = true;
                }
            }
        }
    }

    if (hit) outT = best;
    return hit;
}

bool IntersectRayCapsuleZ(
    const glm::vec3& origin,
    const glm::vec3& dir,
    float radius,
    float halfHeight,
    float& outT
) {
    float best = std::numeric_limits<float>::max();
    bool hit = false;

    float t = 0.0f;
    if (IntersectRayCylinderBarrelZ(origin, dir, radius, halfHeight, t)) {
        best = std::min(best, t);
        hit = true;
    }
    if (IntersectRaySphere(origin, dir, glm::vec3(0.0f, 0.0f, halfHeight), radius, t)) {
        best = std::min(best, t);
        hit = true;
    }
    if (IntersectRaySphere(origin, dir, glm::vec3(0.0f, 0.0f, -halfHeight), radius, t)) {
        best = std::min(best, t);
        hit = true;
    }

    if (hit) outT = best;
    return hit;
}

bool IntersectRayTriangle(
    const glm::vec3& origin,
    const glm::vec3& dir,
    const glm::vec3& v0,
    const glm::vec3& v1,
    const glm::vec3& v2,
    float& outT
) {
    const glm::vec3 e1 = v1 - v0;
    const glm::vec3 e2 = v2 - v0;
    const glm::vec3 pvec = glm::cross(dir, e2);
    const float det = glm::dot(e1, pvec);
    if (std::abs(det) < 1e-7f) return false;

    const float invDet = 1.0f / det;
    const glm::vec3 tvec = origin - v0;
    const float u = glm::dot(tvec, pvec) * invDet;
    if (u < 0.0f || u > 1.0f) return false;

    const glm::vec3 qvec = glm::cross(tvec, e1);
    const float v = glm::dot(dir, qvec) * invDet;
    if (v < 0.0f || u + v > 1.0f) return false;

    const float t = glm::dot(e2, qvec) * invDet;
    if (t >= 0.0f) {
        outT = t;
        return true;
    }
    return false;
}

bool IntersectRaySegment(
    const glm::vec3& origin,
    const glm::vec3& dir,
    const glm::vec3& p0,
    const glm::vec3& p1,
    float threshold,
    float& outT
) {
    const glm::vec3 u = dir;
    const glm::vec3 v = p1 - p0;
    const glm::vec3 w = origin - p0;
    const float a = glm::dot(u, u);
    const float b = glm::dot(u, v);
    const float c = glm::dot(v, v);
    const float d = glm::dot(u, w);
    const float e = glm::dot(v, w);
    const float denom = a * c - b * b;

    float sc = 0.0f;
    float tc = 0.0f;
    if (denom < 1e-6f) {
        sc = 0.0f;
        tc = (c > 1e-6f) ? std::clamp(e / c, 0.0f, 1.0f) : 0.0f;
    } else {
        sc = (b * e - c * d) / denom;
        tc = (a * e - b * d) / denom;
        if (tc < 0.0f) {
            tc = 0.0f;
            sc = -d / a;
        } else if (tc > 1.0f) {
            tc = 1.0f;
            sc = (-d + b) / a;
        }
    }
    if (sc < 0.0f) return false;

    const glm::vec3 dP = w + sc * u - tc * v;
    if (glm::length(dP) <= threshold) {
        outT = sc;
        return true;
    }
    return false;
}

bool IntersectRayAABBBounds(
    const glm::vec3& origin,
    const glm::vec3& dir,
    const glm::vec3& minB,
    const glm::vec3& maxB
) {
    float tMin = 0.0f;
    float tMax = 1e6f;
    for (int axis = 0; axis < 3; ++axis) {
        const float d = dir[axis];
        if (std::abs(d) < 1e-6f) {
            if (origin[axis] < minB[axis] || origin[axis] > maxB[axis]) return false;
        } else {
            float t1 = (minB[axis] - origin[axis]) / d;
            float t2 = (maxB[axis] - origin[axis]) / d;
            if (t1 > t2) std::swap(t1, t2);
            tMin = std::max(tMin, t1);
            tMax = std::min(tMax, t2);
            if (tMin > tMax) return false;
        }
    }
    return tMax >= 0.0f;
}

} // namespace

Camera::Camera() = default;

void Camera::Orbit(float deltaX, float deltaY) {
    constexpr float kOrbitSensitivity = 0.0065f;
    constexpr float kMaxPitch = 1.535f;

    yaw_ -= deltaX * kOrbitSensitivity;
    pitch_ = std::clamp(pitch_ + deltaY * kOrbitSensitivity, -kMaxPitch, kMaxPitch);
}

void Camera::Pan(float deltaX, float deltaY) {
    const glm::vec3 right = Right();
    const glm::vec3 up = Up();

    const float panSpeed = distance_ * 0.0014f;
    target_ -= right * (deltaX * panSpeed);
    target_ += up * (deltaY * panSpeed);
}

void Camera::Zoom(float scrollDelta) {
    constexpr float kMinDistance = 1.0f;
    constexpr float kMaxDistance = 180.0f;
    distance_ = std::clamp(distance_ * std::pow(0.88f, scrollDelta), kMinDistance, kMaxDistance);
}

void Camera::MoveLocal(float forwardMeters, float rightMeters, float upMeters) {
    const glm::vec3 pos = Position();
    glm::vec3 flatForward = target_ - pos;
    flatForward.z = 0.0f;
    if (glm::length(flatForward) < 1e-4f) {
        flatForward = glm::vec3(1.0f, 0.0f, 0.0f);
    } else {
        flatForward = glm::normalize(flatForward);
    }
    const glm::vec3 right = glm::normalize(glm::cross(flatForward, WorldUp));
    target_ += flatForward * forwardMeters + right * rightMeters + WorldUp * upMeters;
}

void Camera::FrameScene(const glm::vec3& target, float distance, float yaw, float pitch) {
    target_ = target;
    distance_ = std::clamp(distance, 0.55f, 180.0f);
    yaw_ = yaw;
    // Exact +-90 degrees is allowed here (axis views); free orbiting stays within +-88 degrees
    pitch_ = std::clamp(pitch, -1.57079632679f, 1.57079632679f);
}

glm::vec3 Camera::Position() const {
    const float cosPitch = std::cos(pitch_);
    const glm::vec3 offset(
        cosPitch * std::cos(yaw_),
        cosPitch * std::sin(yaw_),
        std::sin(pitch_)
    );
    return target_ + offset * distance_;
}

glm::vec3 Camera::Forward() const {
    const float cosPitch = std::cos(pitch_);
    return -glm::vec3(cosPitch * std::cos(yaw_), cosPitch * std::sin(yaw_), std::sin(pitch_));
}

glm::vec3 Camera::Right() const {
    // Horizontal, from the yaw alone: never degenerates looking straight down or up
    return glm::vec3(-std::sin(yaw_), std::cos(yaw_), 0.0f);
}

glm::vec3 Camera::Up() const {
    // Same as world-up projected onto the view plane for any pitch below 90 degrees
    const float sinPitch = std::sin(pitch_);
    return glm::vec3(-sinPitch * std::cos(yaw_), -sinPitch * std::sin(yaw_), std::cos(pitch_));
}

float Camera::OrthoHalfHeight() const {
    return std::max(distance_, 0.05f) * std::tan(glm::radians(fovDegrees_) * 0.5f);
}

glm::mat4 Camera::ViewMatrix() const {
    return glm::lookAt(Position(), target_, Up());
}

glm::mat4 Camera::ProjectionMatrix(float aspectRatio) const {
    const float safeAspect = aspectRatio > 0.001f ? aspectRatio : 1.0f;
    if (orthographic_) {
        const float halfH = OrthoHalfHeight();
        const float halfW = halfH * safeAspect;
        // The near plane reaches behind the eye so nothing in front of the target is clipped
        return glm::ortho(-halfW, halfW, -halfH, halfH, -farPlane_ * 0.5f, farPlane_);
    }
    return glm::perspective(glm::radians(fovDegrees_), safeAspect, nearPlane_, farPlane_);
}

void Camera::ScreenToRay(
    float mouseX,
    float mouseY,
    float viewportWidth,
    float viewportHeight,
    glm::vec3& outOrigin,
    glm::vec3& outDir
) const {
    const float w = viewportWidth > 1.0f ? viewportWidth : 1.0f;
    const float h = viewportHeight > 1.0f ? viewportHeight : 1.0f;

    const float ndcX = (2.0f * mouseX) / w - 1.0f;
    const float ndcY = 1.0f - (2.0f * mouseY) / h;

    const glm::mat4 invVP = glm::inverse(ProjectionMatrix(w / h) * ViewMatrix());
    glm::vec4 nearWorld = invVP * glm::vec4(ndcX, ndcY, -1.0f, 1.0f);
    glm::vec4 farWorld = invVP * glm::vec4(ndcX, ndcY, 1.0f, 1.0f);
    nearWorld /= nearWorld.w;
    farWorld /= farWorld.w;

    outOrigin = glm::vec3(nearWorld);
    outDir = glm::normalize(glm::vec3(farWorld - nearWorld));
}

bool BuildThirdPersonCameraGizmo(const Scene& scene, float aspectRatio, std::vector<glm::vec3>& outLines,
                                 glm::vec3* outCameraPos, glm::vec3* outFocus) {
    outLines.clear();
    const ThirdPersonCameraConfig& cfg = scene.thirdPersonCamera;
    if (!cfg.enabled) return false;
    const SceneObject* ch = nullptr;
    for (const auto& o : scene.objects) {
        if (o.shape == ShapeType::Character) {
            ch = &o;
            break;
        }
    }
    if (!ch) return false;

    // Same start pose as the game's spring arm (game_runner.cpp): focus over the head + shoulder offset
    const glm::vec2 fwdXY = glm::normalize(glm::vec2(-std::cos(cfg.yaw), -std::sin(cfg.yaw)));
    const glm::vec2 rightXY(fwdXY.y, -fwdXY.x);
    const glm::vec3 focus = ch->position + glm::vec3(rightXY.x * cfg.shoulderOffsetMeters, rightXY.y * cfg.shoulderOffsetMeters,
                                                     cfg.heightOffsetMeters);
    const float cosP = std::cos(cfg.pitch);
    const glm::vec3 springDir(cosP * std::cos(cfg.yaw), cosP * std::sin(cfg.yaw), std::sin(cfg.pitch));
    const glm::vec3 camPos = focus + springDir * std::max(cfg.distanceMeters, 0.55f);
    if (outCameraPos) *outCameraPos = camPos;
    if (outFocus) *outFocus = focus;

    // Camera basis (looking at the focus, world Z up)
    const glm::vec3 viewDir = -springDir;
    glm::vec3 right = glm::cross(viewDir, glm::vec3(0.0f, 0.0f, 1.0f));
    right = (glm::length(right) > 1e-4f) ? glm::normalize(right) : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 up = glm::normalize(glm::cross(right, viewDir));

    // Picture frame 0.8 m in front of the lens, sized by the engine FOV (45 degrees) and the viewport aspect
    constexpr float kDepth = 0.8f;
    const float halfH = kDepth * std::tan(glm::radians(45.0f) * 0.5f);
    const float halfW = halfH * std::clamp(aspectRatio, 0.5f, 3.0f);
    const glm::vec3 c = camPos + viewDir * kDepth;
    const glm::vec3 tl = c - right * halfW + up * halfH;
    const glm::vec3 tr = c + right * halfW + up * halfH;
    const glm::vec3 br = c + right * halfW - up * halfH;
    const glm::vec3 bl = c - right * halfW - up * halfH;
    auto seg = [&](const glm::vec3& a, const glm::vec3& b) {
        outLines.push_back(a);
        outLines.push_back(b);
    };
    // Pyramid edges from the lens to the frame corners, and the frame itself
    seg(camPos, tl); seg(camPos, tr); seg(camPos, br); seg(camPos, bl);
    seg(tl, tr); seg(tr, br); seg(br, bl); seg(bl, tl);
    // "Up" triangle above the frame (shows which side is the top of the picture)
    const glm::vec3 triL = c - right * (halfW * 0.6f) + up * (halfH * 1.12f);
    const glm::vec3 triR = c + right * (halfW * 0.6f) + up * (halfH * 1.12f);
    const glm::vec3 triT = c + up * (halfH * 1.12f + halfW * 0.55f);
    seg(triL, triR); seg(triR, triT); seg(triT, triL);
    return true;
}

bool IntersectRaySceneObject(
    const glm::vec3& rayOrigin,
    const glm::vec3& rayDir,
    const Scene& scene,
    const SceneObject& object,
    float& outDistanceMeters,
    glm::vec3* outWorldHit,
    glm::vec3* outLocalHit
) {
    if (object.shape == ShapeType::Empty) {
        return false;
    }

    const glm::mat4 worldTransform =
        glm::translate(glm::mat4(1.0f), object.position) *
        glm::mat4_cast(object.rotation) *
        glm::scale(glm::mat4(1.0f), object.scale);
    const glm::mat4 invTransform = glm::inverse(worldTransform);

    const glm::vec3 localOrigin = glm::vec3(invTransform * glm::vec4(rayOrigin, 1.0f));
    const glm::vec3 localDir = glm::vec3(invTransform * glm::vec4(rayDir, 0.0f));
    const float localDirLen = glm::length(localDir);
    if (localDirLen < 1e-7f) return false;
    const glm::vec3 normLocalDir = localDir / localDirLen;

    float localT = 0.0f;
    bool hit = false;

    switch (object.shape) {
    case ShapeType::Box:
        hit = IntersectRayAABB(localOrigin, normLocalDir, object.halfExtents, localT);
        break;
    case ShapeType::Sphere:
        hit = IntersectRaySphere(localOrigin, normLocalDir, glm::vec3(0.0f), object.halfExtents.x, localT);
        break;
    case ShapeType::Cylinder:
        hit = IntersectRayCylinderZ(localOrigin, normLocalDir, object.halfExtents.x, object.halfExtents.z, localT);
        break;
    case ShapeType::Capsule:
        hit = IntersectRayCapsuleZ(localOrigin, normLocalDir, object.halfExtents.x, object.halfExtents.z, localT);
        break;
    case ShapeType::Mesh: {
        if (!object.instanceFrames.empty()) {
            const InstanceFrame* iframe = object.FindInstanceFrame(object.evaluatedFrame);
            if (!iframe) return false;
            const MeshAsset* proto = scene.FindMeshAsset(iframe->prototypeAssetId);
            if (!proto || proto->vertices.size() < 3) return false;

            float best = std::numeric_limits<float>::max();
            for (const glm::mat4& instMat : iframe->transforms) {
                const glm::mat4 invInst = glm::inverse(instMat);
                const glm::vec3 instOrig = glm::vec3(invInst * glm::vec4(localOrigin, 1.0f));
                const glm::vec3 instDir = glm::vec3(invInst * glm::vec4(normLocalDir, 0.0f));
                if (!IntersectRayAABBBounds(instOrig, instDir, proto->boundsMin, proto->boundsMax)) continue;
                for (size_t i = 0; i + 2 < proto->vertices.size(); i += 3) {
                    float t = 0.0f;
                    if (IntersectRayTriangle(
                            instOrig,
                            instDir,
                            proto->vertices[i].position,
                            proto->vertices[i + 1].position,
                            proto->vertices[i + 2].position,
                            t
                        )) {
                        if (t < best) {
                            best = t;
                            hit = true;
                        }
                    }
                }
            }
            if (hit) localT = best;
            break;
        }

        uint32_t assetId = object.meshAssetId;
        if (const MeshFrame* mf = object.FindMeshFrame(object.evaluatedFrame)) {
            assetId = mf->meshAssetId;
        }
        const MeshAsset* asset = scene.FindMeshAsset(assetId);
        if (!asset || asset->vertices.size() < 3) return false;
        if (!IntersectRayAABBBounds(localOrigin, normLocalDir, asset->boundsMin, asset->boundsMax)) return false;
        float best = std::numeric_limits<float>::max();
        for (size_t i = 0; i + 2 < asset->vertices.size(); i += 3) {
            float t = 0.0f;
            if (IntersectRayTriangle(
                    localOrigin,
                    normLocalDir,
                    asset->vertices[i].position,
                    asset->vertices[i + 1].position,
                    asset->vertices[i + 2].position,
                    t
                )) {
                if (t < best) {
                    best = t;
                    hit = true;
                }
            }
        }
        if (hit) localT = best;
        break;
    }
    case ShapeType::Curve: {
        const MeshAsset* asset = scene.FindMeshAsset(object.meshAssetId);
        if (!asset || asset->curveSegments.size() < 2) return false;
        float best = std::numeric_limits<float>::max();
        for (size_t i = 0; i + 1 < asset->curveSegments.size(); i += 2) {
            float t = 0.0f;
            if (IntersectRaySegment(
                    localOrigin,
                    normLocalDir,
                    asset->curveSegments[i],
                    asset->curveSegments[i + 1],
                    0.12f,
                    t
                )) {
                if (t < best) {
                    best = t;
                    hit = true;
                }
            }
        }
        if (hit) localT = best;
        break;
    }
    case ShapeType::Light:
        hit = IntersectRaySphere(localOrigin, normLocalDir, glm::vec3(0.0f), 0.28f, localT);
        break;
    case ShapeType::Trigger:
        if (object.meshAssetId != 0) {
            if (const MeshAsset* asset = scene.FindMeshAsset(object.meshAssetId)) {
                if (asset->vertices.size() >= 3 &&
                    IntersectRayAABBBounds(localOrigin, normLocalDir, asset->boundsMin, asset->boundsMax)) {
                    float best = std::numeric_limits<float>::max();
                    for (size_t i = 0; i + 2 < asset->vertices.size(); i += 3) {
                        float t = 0.0f;
                        if (IntersectRayTriangle(
                                localOrigin,
                                normLocalDir,
                                asset->vertices[i].position,
                                asset->vertices[i + 1].position,
                                asset->vertices[i + 2].position,
                                t
                            )) {
                            if (t < best) {
                                best = t;
                                hit = true;
                            }
                        }
                    }
                    if (hit) localT = best;
                    break;
                }
            }
        }
        hit = IntersectRayAABB(localOrigin, normLocalDir, object.halfExtents, localT);
        break;
    case ShapeType::Fluid:
    case ShapeType::GodRay:
        hit = IntersectRayAABB(localOrigin, normLocalDir, object.halfExtents, localT);
        break;
    case ShapeType::Audio:
        hit = IntersectRaySphere(localOrigin, normLocalDir, glm::vec3(0.0f), 0.34f, localT);
        break;
    case ShapeType::Character:
    case ShapeType::Npc: {
        glm::vec3 minB(-0.4f, -0.4f, 0.0f), maxB(0.4f, 0.4f, 1.9f);
        if (const CharacterAsset* ca = scene.FindCharacterAsset(object.characterAssetId)) {
            minB = ca->boundsMin;
            maxB = ca->boundsMax;
        }
        const glm::vec3 c = (minB + maxB) * 0.5f;
        const glm::vec3 hx = glm::max((maxB - minB) * 0.5f, glm::vec3(0.25f));
        hit = IntersectRayAABB(localOrigin - c, normLocalDir, hx, localT);
        break;
    }
    case ShapeType::Empty:
        return false;
    }

    if (!hit) return false;
    const glm::vec3 localHit = localOrigin + normLocalDir * localT;
    const glm::vec3 worldHit = glm::vec3(worldTransform * glm::vec4(localHit, 1.0f));
    if (outLocalHit) *outLocalHit = localHit;
    if (outWorldHit) *outWorldHit = worldHit;
    outDistanceMeters = glm::length(worldHit - rayOrigin);
    return true;
}

bool IntersectRayTriangle(
    const glm::vec3& origin,
    const glm::vec3& dir,
    const glm::vec3& v0,
    const glm::vec3& v1,
    const glm::vec3& v2,
    float& outT
) {
    const glm::vec3 e1 = v1 - v0;
    const glm::vec3 e2 = v2 - v0;
    const glm::vec3 pvec = glm::cross(dir, e2);
    const float det = glm::dot(e1, pvec);
    if (std::abs(det) < 1e-7f) return false;

    const float invDet = 1.0f / det;
    const glm::vec3 tvec = origin - v0;
    const float u = glm::dot(tvec, pvec) * invDet;
    if (u < 0.0f || u > 1.0f) return false;

    const glm::vec3 qvec = glm::cross(tvec, e1);
    const float v = glm::dot(dir, qvec) * invDet;
    if (v < 0.0f || u + v > 1.0f) return false;

    const float t = glm::dot(e2, qvec) * invDet;
    if (t >= 0.0f) {
        outT = t;
        return true;
    }
    return false;
}

bool IntersectRaySegment(
    const glm::vec3& origin,
    const glm::vec3& dir,
    const glm::vec3& p0,
    const glm::vec3& p1,
    float threshold,
    float& outT
) {
    const glm::vec3 u = dir;
    const glm::vec3 v = p1 - p0;
    const glm::vec3 w = origin - p0;
    const float a = glm::dot(u, u);
    const float b = glm::dot(u, v);
    const float c = glm::dot(v, v);
    const float d = glm::dot(u, w);
    const float e = glm::dot(v, w);
    const float denom = a * c - b * b;

    float sc = 0.0f;
    float tc = 0.0f;
    if (denom < 1e-6f) {
        sc = 0.0f;
        tc = (c > 1e-6f) ? std::clamp(e / c, 0.0f, 1.0f) : 0.0f;
    } else {
        sc = (b * e - c * d) / denom;
        tc = (a * e - b * d) / denom;
        if (tc < 0.0f) {
            tc = 0.0f;
            sc = -d / a;
        } else if (tc > 1.0f) {
            tc = 1.0f;
            sc = (-d + b) / a;
        }
    }
    if (sc < 0.0f) return false;

    const glm::vec3 dP = w + sc * u - tc * v;
    if (glm::length(dP) <= threshold) {
        outT = sc;
        return true;
    }
    return false;
}

bool IntersectRayAABBBounds(
    const glm::vec3& origin,
    const glm::vec3& dir,
    const glm::vec3& minB,
    const glm::vec3& maxB
) {
    float tMin = 0.0f;
    float tMax = 1e6f;
    for (int axis = 0; axis < 3; ++axis) {
        const float d = dir[axis];
        if (std::abs(d) < 1e-6f) {
            if (origin[axis] < minB[axis] || origin[axis] > maxB[axis]) return false;
        } else {
            float t1 = (minB[axis] - origin[axis]) / d;
            float t2 = (maxB[axis] - origin[axis]) / d;
            if (t1 > t2) std::swap(t1, t2);
            tMin = std::max(tMin, t1);
            tMax = std::min(tMax, t2);
            if (tMin > tMax) return false;
        }
    }
    return tMax >= 0.0f;
}

} // namespace oge
