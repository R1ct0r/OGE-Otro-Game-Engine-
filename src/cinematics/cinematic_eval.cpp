#include "cinematics/cinematic_eval.hpp"

#include <algorithm>
#include <cmath>

namespace oge {

namespace {

constexpr float kPi = 3.14159265359f;

/// Smooth interpolation through keyframes: eases in and out at both ends and never overshoots a key.
struct KeySegment {
    size_t i = 0;         // Keys i and i+1
    float t = 0.0f;       // 0..1 inside the segment
    bool clamped = false; // Before the first / after the last key: use key i
};

template <typename FrameAt>
KeySegment FindSegment(size_t count, float frame, FrameAt frameAt) {
    KeySegment s;
    if (count < 2 || frame <= frameAt(0)) {
        s.clamped = true;
        return s;
    }
    if (frame >= frameAt(count - 1)) {
        s.i = count - 1;
        s.clamped = true;
        return s;
    }
    while (s.i + 2 < count && frame >= frameAt(s.i + 1)) ++s.i;
    const float a = frameAt(s.i), b = frameAt(s.i + 1);
    s.t = (frame - a) / std::max(b - a, 1e-4f);
    return s;
}

template <typename FrameAt, typename ValueAt>
float SmoothValue(const KeySegment& s, size_t count, FrameAt frameAt, ValueAt valueAt) {
    if (s.clamped) return valueAt(s.i);
    auto slope = [&](size_t i) { return (valueAt(i + 1) - valueAt(i)) / std::max(frameAt(i + 1) - frameAt(i), 1e-4f); };
    auto tangent = [&](size_t i) {
        if (i == 0 || i + 1 >= count) return 0.0f;
        const float a = slope(i - 1), b = slope(i);
        return (a * b <= 0.0f) ? 0.0f : 2.0f * a * b / (a + b);
    };
    const float h = frameAt(s.i + 1) - frameAt(s.i);
    const float t = s.t, t2 = t * t, t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * valueAt(s.i) + (t3 - 2 * t2 + t) * h * tangent(s.i) +
           (-2 * t3 + 3 * t2) * valueAt(s.i + 1) + (t3 - t2) * h * tangent(s.i + 1);
}

/// Values of an angle made continuous around key `ref` (shortest turn between consecutive keys).
template <typename AngleAt>
float UnwrappedAngle(size_t i, size_t ref, AngleAt angleAt) {
    float v = angleAt(ref);
    for (size_t k = ref; k < i; ++k) v += WrapPi(angleAt(k + 1) - angleAt(k));
    for (size_t k = ref; k > i; --k) v += WrapPi(angleAt(k - 1) - angleAt(k));
    return v;
}

const CharacterAsset* RetargetRig(const Cinematic& cin, const CharacterAsset& ch, CharacterAsset& storage) {
    const auto& names = cin.clipSet->boneNames;
    bool same = (names.size() == ch.bones.size());
    for (size_t i = 0; same && i < names.size(); ++i) same = (names[i] == ch.bones[i].name);
    if (same) return nullptr;
    storage.bones.resize(names.size());
    for (size_t i = 0; i < names.size(); ++i) {
        storage.bones[i].name = names[i];
        storage.bones[i].parentIndex = cin.clipSet->boneParents[i];
    }
    return &storage;
}

struct ClipSampler {
    const Cinematic& cin;
    const CharacterAsset& ch;
    CharacterAsset rigStorage;
    const CharacterAsset* rig = nullptr;
    AlsAnimator animator;

    ClipSampler(const Cinematic& c, const CharacterAsset& a) : cin(c), ch(a) {
        if (cin.clipSet) rig = RetargetRig(cin, ch, rigStorage);
    }

    /// Looping clips whose last frame does not match the first get a short cross-fade at the seam.
    /// The net displacement of clips downloaded without "In Place" is removed: the cinematic moves the character.
    void Sample(int32_t clipIdx, float timeSec, bool loop, CinematicPose& out) {
        if (!cin.clipSet || clipIdx < 0 || static_cast<size_t>(clipIdx) >= cin.clipSet->clips.size()) {
            out.resize(ch.bones.size());
            for (size_t i = 0; i < out.size(); ++i) out[i] = {ch.bones[i].restLocalPos, ch.bones[i].restLocalRot};
            return;
        }
        const CharacterAnimClip& clip = cin.clipSet->clips[static_cast<size_t>(clipIdx)];
        const float dur = static_cast<float>(std::max(clip.frameCount - 1, 1)) / std::max(clip.fps, 1.0f);
        const glm::vec2 drift = RootDrift(clip);
        auto sampleAt = [&](float t, CinematicPose& pose) {
            animator.SamplePose(ch, clip, t, false, pose, rig);
            const glm::vec2 d = drift * std::clamp(t / dur, 0.0f, 1.0f);
            for (size_t b = 0; b < pose.size(); ++b) {
                if (ch.bones[b].parentIndex < 0) pose[b].pos -= glm::vec3(d, 0.0f);
            }
        };
        if (!loop) {
            sampleAt(std::clamp(timeSec, 0.0f, dur), out);
            return;
        }
        const float seam = SeamMatches(clip) ? 0.0f : std::min(0.35f, dur * 0.3f);
        const float period = std::max(dur - seam, 0.02f);
        const bool firstCycle = timeSec < period;
        float t = std::fmod(timeSec, period);
        if (t < 0.0f) t += period;
        sampleAt(t, out);
        if (!firstCycle && t < seam) {
            CinematicPose tail;
            sampleAt(t + period, tail);
            const float u = t / seam;
            animator.MixPoses(tail, out, u * u * (3.0f - 2.0f * u), out);
        }
    }

private:
    size_t RootBone(const CharacterAnimClip& clip) const {
        const auto& parents = cin.clipSet->boneParents;
        for (size_t b = 0; b < parents.size() && b < static_cast<size_t>(clip.boneCount); ++b) {
            if (parents[b] < 0 && clip.samples[b].hasTrack) return b;
        }
        return 0;
    }
    glm::vec2 RootDrift(const CharacterAnimClip& clip) const {
        if (clip.frameCount < 2 || clip.samples.empty()) return glm::vec2(0.0f);
        const size_t b = RootBone(clip);
        const size_t last = static_cast<size_t>(clip.frameCount - 1) * static_cast<size_t>(clip.boneCount) + b;
        const glm::vec2 d = glm::vec2(clip.samples[last].localPos) - glm::vec2(clip.samples[b].localPos);
        return (glm::length(d) > 0.25f) ? d : glm::vec2(0.0f);
    }
    static bool SeamMatches(const CharacterAnimClip& clip) {
        if (clip.frameCount < 2) return true;
        const size_t n = static_cast<size_t>(clip.boneCount);
        const size_t last = static_cast<size_t>(clip.frameCount - 1) * n;
        for (size_t b = 0; b < n; ++b) {
            if (!clip.samples[b].hasTrack) continue;
            if (std::abs(glm::dot(clip.samples[b].localRot, clip.samples[last + b].localRot)) < 0.9985f) return false; // ~6 degrees
            if (std::abs(clip.samples[b].localPos.z - clip.samples[last + b].localPos.z) > 0.03f) return false;
        }
        return true;
    }
};

void SampleSpan(ClipSampler& sampler, const CinematicSpan& s, float frame, float distance, float fps, CinematicPose& out) {
    switch (s.timing) {
    case CinematicSpanTiming::Distance:
        sampler.Sample(s.clip, std::max(distance - s.distanceOffset, 0.0f) / std::max(s.metersPerSecond, 0.1f), true, out);
        break;
    case CinematicSpanTiming::Stretch: {
        const float u = std::clamp((frame - s.startFrame) / std::max(s.endFrame - s.startFrame, 1e-3f), 0.0f, 1.0f);
        sampler.Sample(s.clip, glm::mix(s.clipIn, s.clipOut, u), false, out);
        break;
    }
    case CinematicSpanTiming::Loop:
        sampler.Sample(s.clip, std::max(frame - s.startFrame, 0.0f) / std::max(fps, 1.0f), true, out);
        break;
    }
}

} // namespace

float WrapPi(float a) {
    while (a > kPi) a -= 2.0f * kPi;
    while (a < -kPi) a += 2.0f * kPi;
    return a;
}

float CameraYawBehindCharacter(float characterYaw) {
    return std::atan2(std::cos(characterYaw), -std::sin(characterYaw));
}

bool EvaluateCinematicCamera(const Cinematic& cin, float frame, CinematicCameraKey& out) {
    const auto& keys = cin.cameraKeys;
    if (keys.empty()) return false;
    // Only the keys joined by movement with the current one count: static cameras and cuts separate the shots
    auto moves = [&](size_t i) { return !keys[i].still && !keys[i + 1].cut; };
    size_t first = 0;
    while (first + 1 < keys.size() && frame >= keys[first + 1].frame) ++first;
    size_t last = first;
    while (first > 0 && moves(first - 1)) --first;
    while (last + 1 < keys.size() && moves(last)) ++last;
    const CinematicCameraKey* k = &keys[first];
    const size_t n = last - first + 1;
    auto frameAt = [&](size_t i) { return k[i].frame; };
    const KeySegment s = FindSegment(n, frame, frameAt);
    out.frame = frame;
    for (int a = 0; a < 3; ++a) {
        out.position[a] = SmoothValue(s, n, frameAt, [&](size_t i) { return k[i].position[a]; });
    }
    out.yaw = SmoothValue(s, n, frameAt, [&](size_t i) { return UnwrappedAngle(i, s.i, [&](size_t j) { return k[j].yaw; }); });
    out.pitch = SmoothValue(s, n, frameAt, [&](size_t i) { return k[i].pitch; });
    out.distance = SmoothValue(s, n, frameAt, [&](size_t i) { return k[i].distance; });
    return true;
}

void ApplyCinematicCamera(const CinematicCameraKey& key, Camera& camera) {
    const float cosP = std::cos(key.pitch);
    const glm::vec3 offset(cosP * std::cos(key.yaw), cosP * std::sin(key.yaw), std::sin(key.pitch));
    const float dist = std::max(key.distance, 0.55f);
    camera.FrameScene(key.position - offset * dist, dist, key.yaw, key.pitch);
}

CinematicCameraKey CameraKeyFromView(const Camera& camera, float frame) {
    CinematicCameraKey k;
    k.frame = frame;
    k.position = camera.Position();
    k.yaw = camera.Yaw();
    k.pitch = camera.Pitch();
    k.distance = camera.Distance();
    return k;
}

void SampleCinematicClip(const Cinematic& cin, const CharacterAsset& ch, int32_t clip, float timeSec, CinematicPose& outPose) {
    ClipSampler sampler(cin, ch);
    sampler.Sample(clip, timeSec, true, outPose);
}

bool EvaluateCinematicCharacter(const Cinematic& cin, const CharacterAsset& ch, float frame,
                                glm::vec3& outPos, float& outYaw, CinematicPose& outPose) {
    if (cin.mode == CinematicMode::Manual) {
        const auto& k = cin.poseKeys;
        if (k.empty()) return false;
        const size_t n = k.size();
        auto frameAt = [&](size_t i) { return k[i].frame; };
        const KeySegment s = FindSegment(n, frame, frameAt);
        for (int a = 0; a < 3; ++a) {
            outPos[a] = SmoothValue(s, n, frameAt, [&](size_t i) { return k[i].position[a]; });
        }
        outYaw = SmoothValue(s, n, frameAt, [&](size_t i) { return UnwrappedAngle(i, s.i, [&](size_t j) { return k[j].yaw; }); });
        outPose.resize(ch.bones.size());
        for (size_t b = 0; b < ch.bones.size(); ++b) {
            bool ok = true;
            for (const auto& key : k) ok = ok && b < key.boneRot.size() && b < key.bonePos.size();
            if (!ok) {
                outPose[b] = {ch.bones[b].restLocalPos, ch.bones[b].restLocalRot};
                continue;
            }
            for (int a = 0; a < 3; ++a) {
                outPose[b].pos[a] = SmoothValue(s, n, frameAt, [&](size_t i) { return k[i].bonePos[b][a]; });
            }
            // Keys on the same side of the rotation sphere as key s.i, then smooth per component
            const glm::quat ref = k[s.i].boneRot[b];
            auto aligned = [&](size_t i) {
                glm::quat q = k[i].boneRot[b];
                return glm::dot(q, ref) < 0.0f ? -q : q;
            };
            glm::quat q;
            q.w = SmoothValue(s, n, frameAt, [&](size_t i) { return aligned(i).w; });
            q.x = SmoothValue(s, n, frameAt, [&](size_t i) { return aligned(i).x; });
            q.y = SmoothValue(s, n, frameAt, [&](size_t i) { return aligned(i).y; });
            q.z = SmoothValue(s, n, frameAt, [&](size_t i) { return aligned(i).z; });
            outPose[b].rot = (glm::dot(q, q) > 1e-6f) ? glm::normalize(q) : ref;
        }
        return true;
    }

    if (cin.rootKeys.empty() || cin.spans.empty()) return false;
    const auto& rk = cin.rootKeys;
    float distance = 0.0f;
    if (frame <= rk.front().frame || rk.size() == 1) {
        outPos = rk.front().position;
        outYaw = rk.front().yaw;
        distance = rk.front().distance;
    } else if (frame >= rk.back().frame) {
        outPos = rk.back().position;
        outYaw = rk.back().yaw;
        distance = rk.back().distance;
    } else {
        auto it = std::upper_bound(rk.begin(), rk.end(), frame, [](float f, const CinematicRootKey& k) { return f < k.frame; });
        const CinematicRootKey& b = *it;
        const CinematicRootKey& a = *(it - 1);
        const float t = (frame - a.frame) / std::max(b.frame - a.frame, 1e-4f);
        outPos = glm::mix(a.position, b.position, t);
        outYaw = glm::mix(a.yaw, b.yaw, t);
        distance = glm::mix(a.distance, b.distance, t);
    }

    size_t cur = 0;
    while (cur + 1 < cin.spans.size() && frame >= cin.spans[cur + 1].startFrame) ++cur;
    // Short spans can still be fading when the next one starts: go back to the last fully faded one and blend up
    size_t first = cur;
    while (first > 0 && frame - cin.spans[first].startFrame < cin.spans[first].blendFrames) --first;
    ClipSampler sampler(cin, ch);
    SampleSpan(sampler, cin.spans[first], frame, distance, cin.fps, outPose);
    for (size_t i = first + 1; i <= cur; ++i) {
        CinematicPose next;
        SampleSpan(sampler, cin.spans[i], frame, distance, cin.fps, next);
        const float u = std::clamp((frame - cin.spans[i].startFrame) / std::max(cin.spans[i].blendFrames, 1e-3f), 0.0f, 1.0f);
        sampler.animator.MixPoses(outPose, next, u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f), outPose);
    }
    return true;
}

void ApplyCinematicPose(SceneObject& obj, const CharacterAsset& ch, const glm::vec3& pos, float yaw, const CinematicPose& pose) {
    obj.position = pos;
    obj.rotation = glm::angleAxis(yaw, glm::vec3(0.0f, 0.0f, 1.0f));
    std::vector<SkinnedRenderVertex> verts;
    AlsAnimator::SkinPose(ch, pose, verts, true);
    obj.skinnedCharacterVertices.resize(verts.size());
    for (size_t i = 0; i < verts.size(); ++i) {
        obj.skinnedCharacterVertices[i].position = verts[i].position;
        obj.skinnedCharacterVertices[i].normal = verts[i].normal;
        obj.skinnedCharacterVertices[i].color = verts[i].color;
    }
}

bool ObjectAnimationSpan(const SceneObject& obj, float& outStart, float& outEnd) {
    float lo = 1e9f, hi = -1e9f;
    for (const auto& ch : obj.animationChannels) {
        for (const auto& kp : ch.keyframes) {
            lo = std::min(lo, kp.frame);
            hi = std::max(hi, kp.frame);
        }
    }
    for (const auto& f : obj.meshFrames) {
        lo = std::min(lo, f.frame);
        hi = std::max(hi, f.frame);
    }
    for (const auto& f : obj.instanceFrames) {
        lo = std::min(lo, f.frame);
        hi = std::max(hi, f.frame);
    }
    if (hi <= lo) return false;
    outStart = lo;
    outEnd = hi;
    return true;
}

SceneObject* FindCinematicObject(Scene& scene, uint32_t id, const std::string& name) {
    SceneObject* obj = scene.FindById(id);
    if (obj && (name.empty() || obj->name == name)) return obj;
    for (auto& o : scene.objects) {
        if (o.name == name) return &o;
    }
    return obj;
}

void ApplyCinematicMeshAnims(const Cinematic& cin, Scene& scene, float frame) {
    for (const auto& m : cin.meshAnims) {
        SceneObject* obj = FindCinematicObject(scene, m.objectId, m.objectName);
        float a = 0.0f, b = 0.0f;
        if (!obj || !ObjectAnimationSpan(*obj, a, b)) continue;
        auto& ta = obj->triggerAnim;
        ta.animStartFrame = a;
        ta.animEndFrame = b;
        ta.currentAnimFrame = std::clamp(frame - m.shiftFrames, a, b);
        // HeldAtEnd without a controller trigger keeps whatever frame is set here (until the cinematic ends)
        ta.state = TriggerAnimState::HeldAtEnd;
        ta.controllerTriggerId = 0;
        ta.reverseWhenExited = false;
        ta.autoTriggerZone = false;
    }
}

} // namespace oge
