#include "cinematics/cinematic_player.hpp"

#include "animation/scene_evaluator.hpp"
#include "audio/audio_engine.hpp"
#include "extras/extras_world.hpp"
#include "physics/physics_world.hpp"
#include "runtime/game_runner.hpp"
#include <algorithm>
#include <cmath>

namespace oge {

namespace {

SceneObject* PlayerObject(Scene& scene) {
    for (auto& o : scene.objects) {
        if (o.shape == ShapeType::Character && o.characterAssetId != 0) return &o;
    }
    return nullptr;
}

} // namespace

bool GameplayCameraPose(const Scene& scene, const PhysicsWorld& physics, uint32_t characterId, const glm::vec3& charPos,
                        float camYaw, float camPitch, CinematicCameraKey& out) {
    const ThirdPersonCameraConfig& cfg = scene.thirdPersonCamera;
    if (!cfg.enabled) return false;
    const glm::vec2 fwd(-std::cos(camYaw), -std::sin(camYaw));
    const glm::vec3 base = charPos + glm::vec3(0.0f, 0.0f, cfg.heightOffsetMeters);
    const glm::vec3 shoulder(fwd.y * cfg.shoulderOffsetMeters, -fwd.x * cfg.shoulderOffsetMeters, 0.0f);
    glm::vec3 focus = base + shoulder;
    const float mag = glm::length(shoulder);
    if (mag > 0.02f) {
        const RaycastHit hit = physics.RaycastScene(scene, base, shoulder, mag + cfg.collisionRadiusMeters, characterId);
        if (hit.hit) focus = base + (shoulder / mag) * std::max(0.0f, hit.distance - cfg.collisionRadiusMeters);
    }
    const float cosP = std::cos(camPitch);
    const glm::vec3 dir(cosP * std::cos(camYaw), cosP * std::sin(camYaw), std::sin(camPitch));
    float dist = cfg.distanceMeters;
    const RaycastHit wall = physics.RaycastScene(scene, focus, dir, dist + cfg.collisionRadiusMeters, characterId);
    if (wall.hit) dist = std::clamp(wall.distance - cfg.collisionRadiusMeters, 0.08f, cfg.distanceMeters);
    dist = std::max(dist, 0.55f); // Closest the camera can be
    out.position = focus + dir * dist;
    out.yaw = camYaw;
    out.pitch = camPitch;
    out.distance = dist;
    return true;
}

void CinematicSoundTrack::Wait(const Cinematic& cin, Scene& scene) {
    for (const auto& s : cin.sounds) {
        SceneObject* o = FindCinematicObject(scene, s.objectId, s.objectName);
        if (o && o->shape == ShapeType::Audio) o->audio.cinematic = AudioCinematicState::Waiting;
    }
}

void CinematicSoundTrack::Step(const Cinematic& cin, Scene& scene, AudioEngine* audio, float frame) {
    for (const auto& s : cin.sounds) {
        if (frame < s.startFrame || !started_.insert(s.objectId).second) continue;
        SceneObject* o = FindCinematicObject(scene, s.objectId, s.objectName);
        if (o && audio) audio->StartCinematicSound(*o, s.mode == CinematicSoundMode::InGame, (frame - s.startFrame) / std::max(cin.fps, 1.0f));
    }
}

void CinematicSoundTrack::End(const Cinematic& cin, Scene& scene) {
    for (const auto& s : cin.sounds) {
        SceneObject* o = FindCinematicObject(scene, s.objectId, s.objectName);
        if (o && o->audio.cinematic == AudioCinematicState::Once) o->audio.cinematic = AudioCinematicState::Waiting;
    }
}

void CinematicPlayer::Clear() {
    *this = CinematicPlayer{};
}

void CinematicPlayer::BeginSession(Scene& scene, const Camera& camera) {
    Clear();
    startPitch_ = scene.thirdPersonCamera.pitch;
    viewBefore_ = CameraKeyFromView(camera, 1.0f);
    for (const auto& c : scene.cinematics) CinematicSoundTrack::Wait(c, scene);
    if (scene.startCinematicNumber != 0) Start(scene, scene.startCinematicNumber);
}

bool CinematicPlayer::Start(Scene& scene, int32_t number) {
    const Cinematic* c = scene.FindCinematic(number);
    if (!c) return false;
    active_ = number;
    frame_ = 1.0f;
    firstFrame_ = true;
    handoff_ = 1.0f;
    sounds_.Restart();
    animsBefore_.clear();
    for (const auto& m : c->meshAnims) {
        if (const SceneObject* o = FindCinematicObject(scene, m.objectId, m.objectName)) animsBefore_[o->id] = o->triggerAnim;
    }
    return true;
}

bool CinematicPlayer::Step(Scene& scene, PhysicsWorld& physics, Camera& camera, PlayCharacterSession& session, float dt,
                           AudioEngine* audio) {
    SceneObject* ch = PlayerObject(scene);
    if (active_ == 0) {
        if (!ch) return false;
        int32_t fire = 0;
        std::unordered_set<uint32_t> now;
        for (const auto& t : scene.objects) {
            if (t.shape != ShapeType::Trigger || t.trigger.action != TriggerActionType::PlayCinematic) continue;
            if (!IsPointNearTriggerVolume(scene, ch->position + glm::vec3(0.0f, 0.0f, 0.90f), t, 0.25f, 0.35f)) continue;
            now.insert(t.id);
            if (inside_.count(t.id) != 0 || (t.trigger.cinematicOnce && played_.count(t.id) != 0)) continue;
            if (fire == 0 && scene.FindCinematic(t.trigger.cinematicNumber)) {
                fire = t.trigger.cinematicNumber;
                played_.insert(t.id);
            }
        }
        inside_ = std::move(now);
        if (fire == 0 || !Start(scene, fire)) return false;
        viewBefore_ = CameraKeyFromView(camera, 1.0f);
    }

    const Cinematic* cin = scene.FindCinematic(active_);
    if (!cin) {
        active_ = 0;
        return false;
    }
    if (!firstFrame_) frame_ += std::clamp(dt, 0.0f, 0.1f) * std::max(cin->fps, 1.0f);
    firstFrame_ = false;
    const float frame = std::min(frame_, cin->lengthFrames);

    float yaw = 0.0f;
    if (ch) {
        const CharacterAsset* asset = scene.FindCharacterAsset(ch->characterAssetId);
        glm::vec3 pos(0.0f);
        CinematicPose pose;
        if (asset && EvaluateCinematicCharacter(*cin, *asset, frame, pos, yaw, pose)) {
            ApplyCinematicPose(*ch, *asset, pos, yaw, pose);
            physics.TeleportCharacter(ch->id, pos); // Things it touches keep reacting to it
            ExtraPose extra;
            extra.pose = &pose;
            for (const auto& span : cin->spans) { // The animation keeps its weapons and magic during the cinematic
                if (!cin->clipSet || span.clip < 0 || span.clip >= static_cast<int32_t>(cin->clipSet->clips.size()) || frame < span.startFrame) continue;
                const CharacterAnimClip& c = cin->clipSet->clips[static_cast<size_t>(span.clip)];
                const float len = static_cast<float>(std::max(c.frameCount - 1, 1)) / std::max(c.fps, 1.0f);
                const float u = span.timing == CinematicSpanTiming::Stretch
                    ? std::clamp((frame - span.startFrame) / std::max(span.endFrame - span.startFrame, 1e-3f), 0.0f, 1.0f)
                    : std::fmod((frame - span.startFrame) / std::max(cin->fps, 1.0f) / len, 1.0f);
                extra.layers[1] = {c.id, c.name, u};
            }
            SubmitExtras(scene, *ch, *asset, extra);
        }
    }
    ApplyCinematicMeshAnims(*cin, scene, frame);
    sounds_.Step(*cin, scene, audio, frame);
    CinematicCameraKey shot;
    if (EvaluateCinematicCamera(*cin, frame, shot)) {
        ApplyCinematicCamera(shot, camera);
    } else if (ch && GameplayCameraPose(scene, physics, ch->id, ch->position, scene.thirdPersonCamera.yaw, scene.thirdPersonCamera.pitch, shot)) {
        ApplyCinematicCamera(shot, camera); // No camera keyframes: the game camera follows
    }
    if (frame_ >= cin->lengthFrames) Finish(scene, physics, camera, session);
    return true;
}

void CinematicPlayer::Finish(Scene& scene, PhysicsWorld& physics, Camera& camera, PlayCharacterSession& session) {
    const Cinematic* cin = scene.FindCinematic(active_);
    active_ = 0;
    lastShot_ = CameraKeyFromView(camera, 1.0f);
    handoff_ = 0.0f;
    if (cin) CinematicSoundTrack::End(*cin, scene);
    // Outside the cinematic the animations are exactly as they were, unless they were asked to stay as they ended
    std::unordered_set<uint32_t> staying;
    if (cin) {
        for (const auto& m : cin->meshAnims) {
            const SceneObject* o = m.staysAfter ? FindCinematicObject(scene, m.objectId, m.objectName) : nullptr;
            if (o) staying.insert(o->id);
        }
    }
    for (const auto& [id, before] : animsBefore_) {
        SceneObject* o = scene.FindById(id);
        if (!o) continue;
        ObjectTriggerAnimRuntime anim = before; // Keeps the trigger that controls it
        if (staying.count(id) != 0) {
            anim.state = TriggerAnimState::HeldAtEnd;
            anim.animStartFrame = o->triggerAnim.animStartFrame;
            anim.animEndFrame = o->triggerAnim.animEndFrame;
            anim.currentAnimFrame = o->triggerAnim.currentAnimFrame;
            anim.heldByCinematic = true;
            anim.heldZoneLeft = false;
        }
        o->triggerAnim = anim;
    }
    if (!animsBefore_.empty() && !scene.timeline.isPlaying) EvaluateSceneAtFrame(scene, scene.timeline.currentFrame);
    animsBefore_.clear();
    SceneObject* ch = PlayerObject(scene);
    const CharacterAsset* asset = ch ? scene.FindCharacterAsset(ch->characterAssetId) : nullptr;
    glm::vec3 pos(0.0f);
    float yaw = 0.0f;
    CinematicPose pose;
    if (cin && asset && EvaluateCinematicCharacter(*cin, *asset, cin->lengthFrames, pos, yaw, pose)) {
        physics.TeleportCharacter(ch->id, pos);
        physics.SnapCharacterToGround(ch->id, scene, 0.6f, 0.5f);
        session.ResumeFromPose(ch->id, yaw, pose);
        scene.thirdPersonCamera.yaw = CameraYawBehindCharacter(yaw);
        scene.thirdPersonCamera.pitch = startPitch_;
    }
    scene.thirdPersonCamera.initialized = false;
    if (!scene.thirdPersonCamera.enabled) ApplyCinematicCamera(viewBefore_, camera);
    // Standing inside a box when a cinematic ends must not fire it: it has to be entered
    inside_.clear();
    for (const auto& t : scene.objects) {
        if (ch && t.shape == ShapeType::Trigger && t.trigger.action == TriggerActionType::PlayCinematic &&
            IsPointNearTriggerVolume(scene, ch->position + glm::vec3(0.0f, 0.0f, 0.90f), t, 0.25f, 0.35f)) {
            inside_.insert(t.id);
        }
    }
}

void CinematicPlayer::BlendToGameplay(Camera& camera, float dt) {
    if (active_ != 0 || handoff_ >= 1.0f) return;
    handoff_ = std::min(1.0f, handoff_ + std::clamp(dt, 0.0f, 0.05f) / 0.8f);
    const float u = handoff_ * handoff_ * (3.0f - 2.0f * handoff_);
    const CinematicCameraKey now = CameraKeyFromView(camera, 1.0f);
    CinematicCameraKey mix;
    mix.position = glm::mix(lastShot_.position, now.position, u);
    mix.yaw = lastShot_.yaw + WrapPi(now.yaw - lastShot_.yaw) * u;
    mix.pitch = glm::mix(lastShot_.pitch, now.pitch, u);
    mix.distance = glm::mix(lastShot_.distance, now.distance, u);
    ApplyCinematicCamera(mix, camera);
}

} // namespace oge
