#include "material/light_baker.hpp"

#include "animation/scene_evaluator.hpp"
#include "scene/camera.hpp"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

namespace oge {

namespace {

constexpr float kPi = 3.14159265359f;
constexpr float kTwoPi = 6.28318530718f;

struct LocalVert {
    glm::vec3 pos;
    glm::vec3 norm;
};

void AppendTri(std::vector<LocalVert>& out, glm::vec3 a, glm::vec3 na, glm::vec3 b, glm::vec3 nb, glm::vec3 c, glm::vec3 nc) {
    out.push_back({a, na});
    out.push_back({b, nb});
    out.push_back({c, nc});
}

std::vector<LocalVert> BuildLocalTrianglesForObject(const Scene& scene, const SceneObject& obj) {
    std::vector<LocalVert> verts;

    switch (obj.shape) {
    case ShapeType::Box: {
        const glm::vec3 h = obj.halfExtents;
        const LocalVert raw[] = {
            {{-h.x,-h.y, h.z},{0,0,1}}, {{ h.x,-h.y, h.z},{0,0,1}}, {{ h.x, h.y, h.z},{0,0,1}},
            {{-h.x,-h.y, h.z},{0,0,1}}, {{ h.x, h.y, h.z},{0,0,1}}, {{-h.x, h.y, h.z},{0,0,1}},
            {{-h.x, h.y,-h.z},{0,0,-1}},{{ h.x, h.y,-h.z},{0,0,-1}},{{ h.x,-h.y,-h.z},{0,0,-1}},
            {{-h.x, h.y,-h.z},{0,0,-1}},{{ h.x,-h.y,-h.z},{0,0,-1}},{{-h.x,-h.y,-h.z},{0,0,-1}},
            {{ h.x,-h.y,-h.z},{1,0,0}}, {{ h.x, h.y,-h.z},{1,0,0}}, {{ h.x, h.y, h.z},{1,0,0}},
            {{ h.x,-h.y,-h.z},{1,0,0}}, {{ h.x, h.y, h.z},{1,0,0}}, {{ h.x,-h.y, h.z},{1,0,0}},
            {{-h.x, h.y,-h.z},{-1,0,0}},{{-h.x,-h.y,-h.z},{-1,0,0}},{{-h.x,-h.y, h.z},{-1,0,0}},
            {{-h.x, h.y,-h.z},{-1,0,0}},{{-h.x,-h.y, h.z},{-1,0,0}},{{-h.x, h.y, h.z},{-1,0,0}},
            {{ h.x, h.y,-h.z},{0,1,0}}, {{-h.x, h.y,-h.z},{0,1,0}}, {{-h.x, h.y, h.z},{0,1,0}},
            {{ h.x, h.y,-h.z},{0,1,0}}, {{-h.x, h.y, h.z},{0,1,0}}, {{ h.x, h.y, h.z},{0,1,0}},
            {{-h.x,-h.y,-h.z},{0,-1,0}},{{ h.x,-h.y,-h.z},{0,-1,0}},{{ h.x,-h.y, h.z},{0,-1,0}},
            {{-h.x,-h.y,-h.z},{0,-1,0}},{{ h.x,-h.y, h.z},{0,-1,0}},{{-h.x,-h.y, h.z},{0,-1,0}},
        };
        verts.assign(std::begin(raw), std::end(raw));
        break;
    }
    case ShapeType::Sphere: {
        constexpr int kSlices = 28;
        constexpr int kStacks = 16;
        const float r = obj.halfExtents.x;
        for (int i = 0; i < kStacks; ++i) {
            const float phi0 = -kPi * 0.5f + kPi * static_cast<float>(i) / kStacks;
            const float phi1 = -kPi * 0.5f + kPi * static_cast<float>(i + 1) / kStacks;
            for (int j = 0; j < kSlices; ++j) {
                const float theta0 = kTwoPi * static_cast<float>(j) / kSlices;
                const float theta1 = kTwoPi * static_cast<float>(j + 1) / kSlices;
                auto pt = [](float phi, float theta) {
                    const float cp = std::cos(phi);
                    return glm::vec3(cp * std::cos(theta), cp * std::sin(theta), std::sin(phi));
                };
                const glm::vec3 p00 = pt(phi0, theta0), p10 = pt(phi0, theta1);
                const glm::vec3 p11 = pt(phi1, theta1), p01 = pt(phi1, theta0);
                AppendTri(verts, p00 * r, p00, p10 * r, p10, p11 * r, p11);
                AppendTri(verts, p00 * r, p00, p11 * r, p11, p01 * r, p01);
            }
        }
        break;
    }
    case ShapeType::Cylinder: {
        constexpr int kSlices = 28;
        const float r = obj.halfExtents.x;
        const float hh = obj.halfExtents.z;
        for (int j = 0; j < kSlices; ++j) {
            const float a0 = kTwoPi * static_cast<float>(j) / kSlices;
            const float a1 = kTwoPi * static_cast<float>(j + 1) / kSlices;
            const glm::vec3 n0(std::cos(a0), std::sin(a0), 0.0f);
            const glm::vec3 n1(std::cos(a1), std::sin(a1), 0.0f);
            const glm::vec3 b0(n0.x * r, n0.y * r, -hh), b1(n1.x * r, n1.y * r, -hh);
            const glm::vec3 t0(n0.x * r, n0.y * r,  hh), t1(n1.x * r, n1.y * r,  hh);
            AppendTri(verts, b0, n0, b1, n1, t1, n1);
            AppendTri(verts, b0, n0, t1, n1, t0, n0);
            AppendTri(verts, {0,0,hh}, {0,0,1}, t0, {0,0,1}, t1, {0,0,1});
            AppendTri(verts, {0,0,-hh}, {0,0,-1}, b1, {0,0,-1}, b0, {0,0,-1});
        }
        break;
    }
    case ShapeType::Capsule: {
        constexpr int kSlices = 28;
        constexpr int kStacks = 8;
        const float r = obj.halfExtents.x;
        const float hh = obj.halfExtents.z;
        for (int j = 0; j < kSlices; ++j) {
            const float a0 = kTwoPi * static_cast<float>(j) / kSlices;
            const float a1 = kTwoPi * static_cast<float>(j + 1) / kSlices;
            const glm::vec3 n0(std::cos(a0), std::sin(a0), 0.0f);
            const glm::vec3 n1(std::cos(a1), std::sin(a1), 0.0f);
            const glm::vec3 b0(n0.x * r, n0.y * r, -hh), b1(n1.x * r, n1.y * r, -hh);
            const glm::vec3 t0(n0.x * r, n0.y * r,  hh), t1(n1.x * r, n1.y * r,  hh);
            AppendTri(verts, b0, n0, b1, n1, t1, n1);
            AppendTri(verts, b0, n0, t1, n1, t0, n0);
        }
        for (int sign : {1, -1}) {
            for (int i = 0; i < kStacks; ++i) {
                const float phi0 = (kPi * 0.5f) * static_cast<float>(i) / kStacks;
                const float phi1 = (kPi * 0.5f) * static_cast<float>(i + 1) / kStacks;
                for (int j = 0; j < kSlices; ++j) {
                    const float theta0 = kTwoPi * static_cast<float>(j) / kSlices;
                    const float theta1 = kTwoPi * static_cast<float>(j + 1) / kSlices;
                    auto pt = [&](float phi, float theta) {
                        const float cp = std::cos(phi);
                        return glm::vec3(cp * std::cos(theta), cp * std::sin(theta), std::sin(phi) * sign);
                    };
                    const glm::vec3 n00 = pt(phi0, theta0), n10 = pt(phi0, theta1);
                    const glm::vec3 n11 = pt(phi1, theta1), n01 = pt(phi1, theta0);
                    const glm::vec3 off(0.0f, 0.0f, hh * sign);
                    AppendTri(verts, n00 * r + off, n00, n10 * r + off, n10, n11 * r + off, n11);
                    AppendTri(verts, n00 * r + off, n00, n11 * r + off, n11, n01 * r + off, n01);
                }
            }
        }
        break;
    }
    case ShapeType::Mesh: {
        uint32_t assetId = obj.meshAssetId;
        if (const MeshFrame* mf = obj.FindMeshFrame(obj.evaluatedFrame)) {
            assetId = mf->meshAssetId;
        }
        const MeshAsset* asset = scene.FindMeshAsset(assetId);
        if (asset) {
            verts.reserve(asset->vertices.size());
            for (const auto& v : asset->vertices) {
                verts.push_back({v.position, v.normal});
            }
        }
        break;
    }
    case ShapeType::Curve:
    case ShapeType::Empty:
    case ShapeType::Light:
    case ShapeType::Fluid:
        break;
    }

    return verts;
}

// Invisible helpers (wall-hand triggers, sounds, god rays, lights...) must never leave baked shadows or AO.
bool BlocksBakedLight(const SceneObject& obj) {
    switch (obj.shape) {
    case ShapeType::Light:
    case ShapeType::Curve:
    case ShapeType::Empty:
    case ShapeType::Fluid:
    case ShapeType::Trigger:
    case ShapeType::Audio:
    case ShapeType::GodRay:
        return false;
    default:
        return true;
    }
}

bool FirstHitDistance(
    const Scene& scene,
    uint32_t selfId,
    const glm::vec3& origin,
    const glm::vec3& dir,
    float maxDist,
    float& outDist
) {
    bool found = false;
    outDist = maxDist;
    for (const auto& other : scene.objects) {
        if (other.id == selfId || !BlocksBakedLight(other)) {
            continue;
        }
        float hitDist = 0.0f;
        if (IntersectRaySceneObject(origin, dir, scene, other, hitDist)) {
            if (hitDist > 0.005f && hitDist < outDist) {
                outDist = hitDist;
                found = true;
            }
        }
    }
    return found;
}

bool IsOccludedByScene(
    const Scene& scene,
    uint32_t selfId,
    const glm::vec3& origin,
    const glm::vec3& dir,
    float maxDist
) {
    for (const auto& other : scene.objects) {
        if (other.id == selfId || !BlocksBakedLight(other)) {
            continue;
        }
        float hitDist = 0.0f;
        if (IntersectRaySceneObject(origin, dir, scene, other, hitDist)) {
            if (hitDist > 0.005f && hitDist < maxDist - 0.03f) {
                return true;
            }
        }
    }
    return false;
}

} // namespace

std::vector<glm::vec3> LightBaker::BakeObjectVertices(const Scene& scene, const SceneObject& obj) {
    const std::vector<LocalVert> localVerts = BuildLocalTrianglesForObject(scene, obj);
    std::vector<glm::vec3> baked(localVerts.size(), glm::vec3(1.0f));
    if (localVerts.empty()) return baked;

    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale);
    const glm::mat3 normalMat = glm::mat3(glm::transpose(glm::inverse(model)));

    std::vector<const SceneObject*> lights;
    for (const auto& item : scene.objects) {
        if (item.shape == ShapeType::Light) {
            lights.push_back(&item);
        }
    }

    const float aoStrength = std::clamp(scene.ogreSettings.bakeAoStrength, 0.0f, 1.0f);
    const float bounceIntensity = std::clamp(scene.ogreSettings.bakeBounceIntensity, 0.0f, 1.0f);
    const float softness = std::clamp(scene.ogreSettings.bakeSoftness, 0.0f, 1.0f);

    for (size_t i = 0; i < localVerts.size(); ++i) {
        const glm::vec3 worldPos = glm::vec3(model * glm::vec4(localVerts[i].pos, 1.0f));
        const glm::vec3 N = glm::normalize(normalMat * localVerts[i].norm);

        // Construct tangent frame around N for hemisphere AO & bounce rays
        const glm::vec3 refUp = (std::abs(N.z) < 0.9f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 nT = glm::normalize(glm::cross(refUp, N));
        const glm::vec3 nB = glm::cross(N, nT);

        float aoFactor = 1.0f;
        if (aoStrength > 0.01f) {
            // Cosine-weighted hemisphere (golden-angle spiral), rotated per position so neighbouring vertices
            // sample different directions instead of producing identical banding. Hits are weighted by
            // distance: near occluders (creases, contact points) darken more than distant ones.
            constexpr int kAoRays = 12;
            constexpr float kAoMaxDist = 1.75f;
            // Rotation hashed from the (quantised) position: vertices shared by several triangles get the
            // exact same rays, so no seams appear between faces.
            const glm::vec3 q = glm::floor(worldPos * 256.0f + 0.5f);
            const float h = std::sin(q.x * 12.9898f + q.y * 78.233f + q.z * 37.719f) * 43758.5453f;
            const float rot = (h - std::floor(h)) * kTwoPi;
            float occlusion = 0.0f;
            const glm::vec3 aoOrigin = worldPos + N * 0.03f;
            for (int r = 0; r < kAoRays; ++r) {
                const float u = (static_cast<float>(r) + 0.5f) / static_cast<float>(kAoRays);
                const float radius = std::sqrt(u);
                const float phi = static_cast<float>(r) * 2.399963f + rot;
                const glm::vec3 hd(radius * std::cos(phi), radius * std::sin(phi), std::sqrt(std::max(1.0f - u, 0.0f)));
                const glm::vec3 rayDir = glm::normalize(nT * hd.x + nB * hd.y + N * hd.z);
                float hitDist = 0.0f;
                if (FirstHitDistance(scene, obj.id, aoOrigin, rayDir, kAoMaxDist, hitDist)) {
                    occlusion += 1.0f - 0.5f * (hitDist / kAoMaxDist);
                }
            }
            aoFactor = 1.0f - std::clamp(occlusion / static_cast<float>(kAoRays), 0.0f, 1.0f) * aoStrength;
        }
        // PS2-style hemisphere ambient (same sky/ground colours as the real-time VU1 path) + bounce boost, modulated by AO
        const float hemi = N.z * 0.5f + 0.5f;
        const float ambientScale = 0.82f + 0.25f * bounceIntensity;
        const glm::vec3 groundCol = scene.ogreSettings.ambientGroundColor * ambientScale +
            glm::vec3(0.02f, 0.015f, 0.0f) * bounceIntensity;
        const glm::vec3 skyCol = scene.ogreSettings.ambientSkyColor * ambientScale;
        glm::vec3 accum = glm::mix(groundCol, skyCol, hemi) * aoFactor;

        for (const SceneObject* lObj : lights) {
            const LightData& l = lObj->light;
            const glm::vec3 lightForward = glm::normalize(lObj->rotation * glm::vec3(0.0f, 0.0f, -1.0f));

            glm::vec3 toLight(0.0f);
            float dist = 100.0f;
            float attenuation = 1.0f;

            if (l.type == LightType::Sun) {
                toLight = -lightForward;
                dist = 120.0f;
                attenuation = l.intensity * 0.16f;
            } else {
                const glm::vec3 diff = lObj->position - worldPos;
                dist = glm::length(diff);
                if (dist > l.rangeMeters || dist < 1e-4f) continue;
                toLight = diff / dist;
                const float rNorm = std::clamp(1.0f - (dist / std::max(l.rangeMeters, 0.5f)), 0.0f, 1.0f);
                attenuation = (l.intensity / (1.0f + 0.22f * dist * dist)) * (rNorm * rNorm);

                if (l.type == LightType::Spot) {
                    const float cosTheta = glm::dot(-toLight, lightForward);
                    const float outerCos = std::cos(glm::radians(l.spotAngleDeg * 0.5f));
                    const float innerCos = std::max(
                        std::cos(glm::radians(l.spotAngleDeg * 0.5f * (1.0f - std::clamp(l.spotBlend, 0.0f, 1.0f)))),
                        outerCos + 0.001f);
                    // Smoothstep cone, identical to the real-time OGRE shader
                    const float t = std::clamp((cosTheta - outerCos) / (innerCos - outerCos), 0.0f, 1.0f);
                    attenuation *= t * t * (3.0f - 2.0f * t);
                } else if (l.type == LightType::Area) {
                    const float facing = std::max(glm::dot(-toLight, lightForward), 0.0f);
                    attenuation *= facing;
                }
            }

            if (attenuation <= 1e-4f) continue;

            // Indirect light bounce on back/side surfaces even before direct N*L shadow cutoff
            const float ndl = std::max(glm::dot(N, toLight), 0.0f);
            if (bounceIntensity > 0.01f) {
                const float wrapBounce = std::clamp((glm::dot(N, toLight) + 0.55f) / 1.55f, 0.0f, 1.0f);
                accum += l.color * (wrapBounce * attenuation * bounceIntensity * 0.16f * aoFactor);
            }

            if (ndl <= 0.0f) continue;

            float visibility = 1.0f;
            if (l.castShadows) {
                const glm::vec3 shOrigin = worldPos + N * 0.025f;
                if (softness > 0.02f) {
                    const glm::vec3 lUp = (std::abs(toLight.z) < 0.9f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
                    const glm::vec3 lT = glm::normalize(glm::cross(lUp, toLight));
                    const glm::vec3 lB = glm::cross(toLight, lT);
                    const float jitterAng = softness * 0.065f;
                    static constexpr glm::vec2 kPenumbraTaps[5] = {
                        {0.0f, 0.0f}, {1.0f, 0.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f}
                    };
                    float clearSum = 0.0f;
                    for (const glm::vec2& tap : kPenumbraTaps) {
                        const glm::vec3 tapDir = glm::normalize(toLight + (lT * tap.x + lB * tap.y) * jitterAng);
                        if (!IsOccludedByScene(scene, obj.id, shOrigin, tapDir, dist)) {
                            clearSum += 1.0f;
                        }
                    }
                    visibility = clearSum * 0.2f;
                } else if (IsOccludedByScene(scene, obj.id, shOrigin, toLight, dist)) {
                    visibility = 0.0f;
                }
            }

            accum += l.color * (ndl * attenuation * visibility);
        }

        baked[i] = glm::clamp(accum, glm::vec3(0.0f), glm::vec3(3.0f));
    }

    return baked;
}

bool LightBaker::SceneHasAnimation(const Scene& scene) {
    if (scene.timeline.frameEnd <= scene.timeline.frameStart) {
        return false;
    }
    for (const auto& obj : scene.objects) {
        if (!obj.animationChannels.empty() || !obj.drivers.empty() ||
            !obj.constraints.empty() || !obj.instanceFrames.empty() ||
            !obj.meshFrames.empty() || obj.kinematicBehavior != KinematicBehavior::None) {
            return true;
        }
    }
    return false;
}

std::vector<BakedFrameData> LightBaker::BakeObjectAnimated(const Scene& scene, uint32_t objectId) {
    std::vector<BakedFrameData> result;
    const SceneObject* origObj = scene.FindById(objectId);
    if (!origObj) return result;

    if (!SceneHasAnimation(scene)) {
        BakedFrameData single;
        single.frame = scene.timeline.currentFrame;
        single.colors = BakeObjectVertices(scene, *origObj);
        if (!single.colors.empty()) {
            result.push_back(std::move(single));
        }
        return result;
    }

    const float fStart = scene.timeline.frameStart;
    const float fEnd = scene.timeline.frameEnd;
    const float span = std::max(fEnd - fStart, 1.0f);

    // Sample every frame for <= 60 frames, or ~61 evenly spaced snapshots for long animations
    const int sampleCount = (span <= 60.0f) ? (static_cast<int>(std::round(span)) + 1) : 61;

    Scene evalScene = scene;
    result.reserve(static_cast<size_t>(sampleCount));

    for (int i = 0; i < sampleCount; ++i) {
        const float t = (sampleCount > 1) ? (static_cast<float>(i) / static_cast<float>(sampleCount - 1)) : 0.0f;
        const float frame = fStart + t * span;
        EvaluateSceneAtFrame(evalScene, frame);

        const SceneObject* evalObj = evalScene.FindById(objectId);
        if (!evalObj) continue;

        BakedFrameData bfd;
        bfd.frame = frame;
        bfd.colors = BakeObjectVertices(evalScene, *evalObj);
        if (!bfd.colors.empty()) {
            result.push_back(std::move(bfd));
        }
    }

    return result;
}

void LightBaker::SampleBakedFrame(
    const std::vector<BakedFrameData>& frames,
    float frame,
    std::vector<glm::vec3>& outColors
) {
    outColors.clear();
    if (frames.empty()) return;
    if (frames.size() == 1 || frame <= frames.front().frame) {
        outColors = frames.front().colors;
        return;
    }
    if (frame >= frames.back().frame) {
        outColors = frames.back().colors;
        return;
    }

    auto it = std::upper_bound(
        frames.begin(),
        frames.end(),
        frame,
        [](float f, const BakedFrameData& b) { return f < b.frame; }
    );
    const size_t idx1 = static_cast<size_t>(it - frames.begin());
    const BakedFrameData& b0 = frames[idx1 - 1];
    const BakedFrameData& b1 = frames[idx1];

    const float span = std::max(b1.frame - b0.frame, 1e-5f);
    const float alpha = std::clamp((frame - b0.frame) / span, 0.0f, 1.0f);
    const size_t count = std::min(b0.colors.size(), b1.colors.size());
    outColors.resize(count);
    for (size_t i = 0; i < count; ++i) {
        outColors[i] = glm::mix(b0.colors[i], b1.colors[i], alpha);
    }
}

} // namespace oge
