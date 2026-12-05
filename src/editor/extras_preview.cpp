#include "editor/extras_preview.hpp"

#include "extras/extras_world.hpp"
#include <algorithm>

using namespace oge;

static const CharacterAsset* AssetOf(const Scene& scene, const SceneObject& o) {
    return scene.FindCharacterAsset(o.shape == ShapeType::Npc && o.npc.characterAssetId != 0 ? o.npc.characterAssetId : o.characterAssetId);
}

void ExtrasPreview::Update(Scene& scene, uint32_t objectId, uint32_t clipId, bool playMode, float dt) {
    if (playMode) objectId = 0;
    if (objectId != object_ && object_ != 0) {
        SceneObject* old = scene.FindById(object_);
        const CharacterAsset* ch = old ? AssetOf(scene, *old) : nullptr;
        if (!playMode) {
            scene.extrasWorld.reset();
            if (ch) {
                old->skinnedCharacterVertices.resize(ch->bindVertices.size());
                for (size_t i = 0; i < ch->bindVertices.size(); ++i) {
                    old->skinnedCharacterVertices[i].position = ch->bindVertices[i].position;
                    old->skinnedCharacterVertices[i].normal = ch->bindVertices[i].normal;
                    old->skinnedCharacterVertices[i].color = ch->bindVertices[i].color;
                }
            }
        }
        object_ = 0;
    }
    SceneObject* obj = objectId != 0 ? scene.FindById(objectId) : nullptr;
    const CharacterAsset* ch = obj ? AssetOf(scene, *obj) : nullptr;
    const CharacterAnimClip* clip = nullptr;
    if (ch) {
        for (const auto& c : ch->animations) {
            if (c.id == clipId) clip = &c;
        }
    }
    if (!clip || clip->frameCount < 2) return;
    if (object_ != objectId || clip_ != clipId) time_ = 0.0f;
    object_ = objectId;
    clip_ = clipId;

    // One-off actions rest for a moment before they repeat, so that it is seen how everything comes and goes
    const float seconds = static_cast<float>(clip->frameCount - 1) / std::max(clip->fps, 1.0f);
    const bool cycle = clip->role == CharacterAnimRole::Idle || clip->role == CharacterAnimRole::Walk || clip->role == CharacterAnimRole::WalkBack ||
                       clip->role == CharacterAnimRole::Run || clip->role == CharacterAnimRole::CrouchWalk || clip->role == CharacterAnimRole::Swim;
    const float rest = cycle ? 0.0f : 0.9f;
    time_ += std::clamp(dt, 0.0f, 0.1f) * std::max(clip->speedScale, 0.1f);
    while (time_ > seconds + rest) time_ -= seconds + rest;

    AlsAnimator sampler;
    std::vector<AlsAnimator::BoneLocalPose> pose;
    sampler.SamplePose(*ch, *clip, std::min(time_, seconds), cycle, pose);
    if (time_ > seconds) {
        std::vector<AlsAnimator::BoneLocalPose> first;
        sampler.SamplePose(*ch, *clip, 0.0f, false, first);
        const float u = (time_ - seconds) / rest;
        sampler.MixPoses(pose, first, u * u * (3.0f - 2.0f * u), pose);
    }
    std::vector<SkinnedRenderVertex> verts;
    AlsAnimator::SkinPose(*ch, pose, verts, true);
    obj->skinnedCharacterVertices.resize(verts.size());
    for (size_t i = 0; i < verts.size(); ++i) {
        obj->skinnedCharacterVertices[i].position = verts[i].position;
        obj->skinnedCharacterVertices[i].normal = verts[i].normal;
        obj->skinnedCharacterVertices[i].color = verts[i].color;
    }

    ExtraPose in;
    in.pose = &pose;
    if (time_ <= seconds) in.layers[0] = {clip->id, clip->name, time_ / seconds};
    float speed = 0.0f;
    if (clip->role == CharacterAnimRole::Walk) speed = ch->walkSpeed;
    if (clip->role == CharacterAnimRole::WalkBack) speed = -ch->walkSpeed;
    if (clip->role == CharacterAnimRole::CrouchWalk) speed = ch->crouchSpeed;
    if (clip->role == CharacterAnimRole::Run) speed = ch->runSpeed;
    in.drift = obj->rotation * glm::vec3(0.0f, -speed, 0.0f);
    SubmitExtras(scene, *obj, *ch, in);
}
