#pragma once

#include "character/als_animator.hpp"
#include "cinematics/cinematic_data.hpp"
#include "scene/camera.hpp"
#include "scene/scene.hpp"
#include <vector>

namespace oge {

using CinematicPose = std::vector<AlsAnimator::BoneLocalPose>;

/// Camera at `frame`. False when the cinematic has no camera keyframes.
bool EvaluateCinematicCamera(const Cinematic& cin, float frame, CinematicCameraKey& out);
void ApplyCinematicCamera(const CinematicCameraKey& key, Camera& camera);
CinematicCameraKey CameraKeyFromView(const Camera& camera, float frame);

/// Character placement and full-body pose at `frame`. False when the cinematic does not move the character.
bool EvaluateCinematicCharacter(const Cinematic& cin, const CharacterAsset& ch, float frame,
                                glm::vec3& outPos, float& outYaw, CinematicPose& outPose);
/// Pose of one clip of the set (used while placing an action).
void SampleCinematicClip(const Cinematic& cin, const CharacterAsset& ch, int32_t clip, float timeSec, CinematicPose& outPose);
/// Moves and skins the character object of the scene.
void ApplyCinematicPose(SceneObject& obj, const CharacterAsset& ch, const glm::vec3& pos, float yaw, const CinematicPose& pose);

/// Object used by a cinematic: by id, or by name when the .blend sync changed the ids.
SceneObject* FindCinematicObject(Scene& scene, uint32_t id, const std::string& name);
/// First / last keyframe of an object's own (Blender) animation. False if it has none.
bool ObjectAnimationSpan(const SceneObject& obj, float& outStart, float& outEnd);
/// Moves the Blender animations that belong to the cinematic to `frame` (held before they start and after they end).
void ApplyCinematicMeshAnims(const Cinematic& cin, Scene& scene, float frame);

/// Same pose as the game's third-person camera right after the cinematic: behind the character.
float CameraYawBehindCharacter(float characterYaw);

float WrapPi(float a);

} // namespace oge
