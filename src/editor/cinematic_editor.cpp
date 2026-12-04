#include "editor/cinematic_editor.hpp"
#include "procgen/terrain_world.hpp"

#include "animation/scene_evaluator.hpp"
#include "character/fbx_importer.hpp"
#include "core/paths.hpp"
#include "editor/app_state.hpp"
#include "editor/editor_actions.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <limits>

namespace oge_editor {

using namespace oge;

namespace {

CharacterAsset* CharacterOf(AppState& state, uint32_t objectId, SceneObject** outObj = nullptr) {
    SceneObject* o = state.scene.FindById(objectId);
    if (outObj) *outObj = o;
    return o ? state.scene.FindCharacterAsset(o->characterAssetId) : nullptr;
}

const SceneObject* FindPlayer(const Scene& scene) {
    for (const auto& o : scene.objects) {
        if (o.shape == ShapeType::Character && o.characterAssetId != 0) return &o;
    }
    return nullptr;
}

bool KeyDown(const AppState& state, int a, int b = 0) {
    return state.window && (glfwGetKey(state.window, a) == GLFW_PRESS || (b != 0 && glfwGetKey(state.window, b) == GLFW_PRESS));
}

bool CanStandOn(const SceneObject& o) {
    switch (o.shape) {
    case ShapeType::Mesh:
    case ShapeType::Box:
    case ShapeType::Sphere:
    case ShapeType::Cylinder:
    case ShapeType::Capsule:
        return o.pegoType != PegoPhysicsType::WaterVolume;
    default:
        return false;
    }
}

template <typename Key>
int UpsertKey(std::vector<Key>& keys, Key key) {
    for (size_t i = 0; i < keys.size(); ++i) {
        if (std::abs(keys[i].frame - key.frame) < 0.5f) {
            keys[i] = std::move(key);
            return static_cast<int>(i);
        }
    }
    auto it = std::upper_bound(keys.begin(), keys.end(), key.frame, [](float f, const Key& k) { return f < k.frame; });
    return static_cast<int>(keys.insert(it, std::move(key)) - keys.begin());
}

} // namespace

CinematicEditor::~CinematicEditor() {
    if (job_.worker.joinable()) job_.worker.join();
}

void CinematicEditor::Say(const std::string& text, bool error) {
    message_ = text;
    messageError_ = error;
    messageTime_ = error ? 7.0f : 4.5f;
}

// ------------------------------------------------------------------------------------------------
// Opening and closing
// ------------------------------------------------------------------------------------------------
void CinematicEditor::ScanFolders() {
    folders_.clear();
    std::error_code ec;
    for (const auto& dir : std::filesystem::directory_iterator(ProjectPath("cinematics"), ec)) {
        std::error_code fec;
        if (!dir.is_directory(fec)) continue;
        const std::string name = PathToUtf8(dir.path().filename());
        if (name.empty() || name.size() > 4 || name.find_first_not_of("0123456789") != std::string::npos) continue;
        FolderInfo f;
        f.number = std::atoi(name.c_str());
        f.path = PathToUtf8(dir.path());
        for (const auto& file : std::filesystem::directory_iterator(dir.path(), fec)) {
            std::string ext = PathToUtf8(file.path().extension());
            for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (ext != ".fbx") continue;
            if (CinematicActionNumber(PathToUtf8(file.path().stem())) > 0) ++f.actions;
            else ++f.links;
        }
        if (f.number > 0) folders_.push_back(f);
    }
    std::sort(folders_.begin(), folders_.end(), [](const FolderInfo& a, const FolderInfo& b) { return a.number < b.number; });
}

void CinematicEditor::OpenMenu(AppState& state) {
    if (stage_ != Stage::Closed || state.playMode) return;
    state.CancelTransform();
    ScanFolders();
    choosingFolder_ = false;
    message_.clear();
    messageTime_ = 0.0f;
    stage_ = Stage::Menu;
}

void CinematicEditor::EnterEditing(AppState& state) {
    state.CancelTransform();
    state.ClearMaterialAssignMode();
    savedObjects_ = state.scene.objects;
    savedTimeline_ = state.scene.timeline;
    savedView_ = CameraKeyFromView(state.camera, 1.0f);
    savedOrtho_ = state.camera.IsOrthographic();
    savedOrthoAuto_ = state.orthoIsAuto;
    savedSimulation_ = state.scene.pegoGlobal.simulationActive;
    savedMaterialEditor_ = state.materialEditorOpen;
    savedSelected_ = state.selectedObjectId;
    state.uvEditMode = false;
    state.grassPaintObjectId = 0;
    state.materialEditorOpen = false;
    state.selectedObjectId = 0;
    state.camTweenActive = state.camTweenToOrtho = false;
    state.camera.SetOrthographic(false);
    state.scene.timeline.isPlaying = false;
    state.scene.pegoGlobal.simulationActive = false; // The set stays still while working

    undo_.clear();
    nav_.Clear();
    frame_ = 1.0f;
    playing_ = placing_ = timing_ = scrubbing_ = draggingKey_ = false;
    lookThrough_ = true;
    selectedAction_ = -1;
    grab_ = Grab::None;
    selectedBone_ = -1;
    selTrack_ = Track::None;
    selKey_ = -1;
    barScroll_ = 0;
    soundsRunning_ = false;
    const SceneObject* player = FindPlayer(state.scene);
    characterId_ = player ? player->id : 0;
    pose_.clear();
    if (const CharacterAsset* ch = CharacterOf(state, characterId_)) {
        posePos_ = player->position;
        const glm::vec3 f = player->rotation * glm::vec3(0.0f, -1.0f, 0.0f);
        poseYaw_ = std::atan2(f.x, -f.y);
        pose_.resize(ch->bones.size());
        for (size_t i = 0; i < pose_.size(); ++i) pose_[i] = {ch->bones[i].restLocalPos, ch->bones[i].restLocalRot};
        // A natural standing pose is an easier start than the T-pose
        for (const auto& c : ch->animations) {
            if (c.role != CharacterAnimRole::Idle) continue;
            AlsAnimator().SamplePose(*ch, c, 0.0f, true, pose_);
            break;
        }
    }
    stage_ = Stage::Editing;
}

void CinematicEditor::RestoreScene(AppState& state) {
    state.scene.objects = std::move(savedObjects_);
    savedObjects_.clear();
    state.scene.timeline = savedTimeline_;
    state.scene.pegoGlobal.simulationActive = savedSimulation_;
    state.materialEditorOpen = savedMaterialEditor_;
    state.selectedObjectId = savedSelected_;
    ApplyCinematicCamera(savedView_, state.camera);
    state.camera.SetOrthographic(savedOrtho_);
    state.orthoIsAuto = savedOrthoAuto_;
    state.camTweenActive = state.camTweenToOrtho = false;
    EvaluateSceneAtFrame(state.scene, state.scene.timeline.currentFrame);
    undo_.clear();
    nav_.Clear();
    grab_ = Grab::None;
    playing_ = timing_ = false;
    stage_ = Stage::Closed;
}

void CinematicEditor::BeginManual(AppState& state, int32_t number) {
    draft_ = Cinematic{};
    folderNumber_ = 0;
    replaces_ = false;
    const Cinematic* existing = state.scene.FindCinematic(number);
    if (existing && existing->mode == CinematicMode::Manual) {
        draft_ = *existing;
    } else {
        draft_.number = number;
        draft_.mode = CinematicMode::Manual;
        draft_.fps = std::max(state.scene.timeline.fps, 1.0f);
        draft_.lengthFrames = std::round(draft_.fps * 5.0f);
    }
    saveNumber_ = number;
    EnterEditing(state);
    GoToFrame(state, 1.0f);
    Say("Encuadra la cámara y pulsa I. Avanza en la línea de tiempo, muévela y pulsa I otra vez.");
}

void CinematicEditor::BeginSemiAuto(AppState& state, int32_t number, std::shared_ptr<const CinematicClipSet> clips) {
    Cinematic old;
    const Cinematic* existing = state.scene.FindCinematic(number);
    if (existing && existing->mode == CinematicMode::SemiAuto) old = *existing;
    draft_ = old;
    draft_.number = number;
    draft_.mode = CinematicMode::SemiAuto;
    if (!old.clipSet) draft_.fps = std::max(state.scene.timeline.fps, 1.0f);
    draft_.clipSet = clips;
    draft_.actions.clear();
    folderNumber_ = saveNumber_ = number;
    EnterEditing(state);

    auto clipName = [](const Cinematic& c, int32_t i) {
        return (c.clipSet && i >= 0 && static_cast<size_t>(i) < c.clipSet->clips.size()) ? c.clipSet->clips[static_cast<size_t>(i)].name : std::string();
    };
    const auto& list = clips->clips;
    std::vector<size_t> order;
    for (size_t i = 0; i < list.size(); ++i) {
        if (CinematicActionNumber(list[i].name) > 0) order.push_back(i);
    }
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        const int ka = CinematicActionNumber(list[a].name), kb = CinematicActionNumber(list[b].name);
        return ka != kb ? ka < kb : list[a].name < list[b].name;
    });
    introduced_ = 0;
    bool timedSoFar = true, kept = false;
    for (size_t i : order) {
        CinematicAction a;
        a.clip = static_cast<int32_t>(i);
        a.position = posePos_;
        a.yaw = poseYaw_;
        // Work done before is kept, also when animations were added to the folder
        for (const auto& prev : old.actions) {
            if (clipName(old, prev.clip) != list[i].name) continue;
            a.position = prev.position;
            a.yaw = prev.yaw;
            a.durationFrames = prev.durationFrames;
            kept = true;
            const std::string travel = clipName(old, prev.travelClip);
            for (size_t k = 0; k < list.size(); ++k) {
                if (!travel.empty() && list[k].name == travel) a.travelClip = static_cast<int32_t>(k);
            }
            break;
        }
        timedSoFar = timedSoFar && a.durationFrames > 0.0f;
        if (timedSoFar) ++introduced_;
        else a.durationFrames = 0.0f;
        draft_.actions.push_back(a);
    }
    replaces_ = existing && !kept;
    if (!kept) { // Nothing in common with the saved one: a new cinematic
        draft_.cameraKeys.clear();
        draft_.meshAnims.clear();
    }
    Replan(state);
    if (introduced_ < static_cast<int>(draft_.actions.size())) SelectAction(state, introduced_);
    else GoToFrame(state, 1.0f);
}

void CinematicEditor::StartLoading(AppState& state, const FolderInfo& folder) {
    const SceneObject* player = FindPlayer(state.scene);
    const CharacterAsset* ch = player ? state.scene.FindCharacterAsset(player->characterAssetId) : nullptr;
    if (!ch) {
        Say("Primero importa tu personaje en la pestaña Personaje.", true);
        return;
    }
    if (job_.running) return;
    if (job_.worker.joinable()) job_.worker.join();
    CharacterAsset rig;
    rig.bones = ch->bones;
    rig.sourcePath = ch->sourcePath;
    job_.done = false;
    job_.running = true;
    job_.error.clear();
    job_.result.reset();
    job_.number = folder.number;
    stage_ = Stage::Loading;
    job_.worker = std::thread([this, rig = std::move(rig), path = folder.path]() mutable {
        int count = 0;
        if (ImportMixamoAnimationsFolder(path, rig, count, &job_.error) && count > 0) {
            auto set = std::make_shared<CinematicClipSet>();
            for (const auto& b : rig.bones) {
                set->boneNames.push_back(b.name);
                set->boneParents.push_back(b.parentIndex);
            }
            set->clips = std::move(rig.animations);
            job_.result = std::move(set);
        } else if (job_.error.empty()) {
            job_.error = "No se pudo leer ninguna animación de la carpeta.";
        }
        job_.done = true;
    });
}

void CinematicEditor::Edit(AppState& state, int32_t number) {
    const Cinematic* c = state.scene.FindCinematic(number);
    if (!c || state.playMode || Editing() || stage_ == Stage::Loading) return;
    if (c->mode == CinematicMode::Manual) {
        BeginManual(state, number);
        return;
    }
    // Reload the folder (its animations may have changed); without it, use the ones saved in the project
    ScanFolders();
    for (const auto& f : folders_) {
        if (f.number != number || f.actions == 0) continue;
        // The folder may belong to another project that uses the same number: it must hold this cinematic's actions
        bool same = true;
        for (const auto& a : c->actions) {
            if (!c->clipSet || a.clip < 0 || static_cast<size_t>(a.clip) >= c->clipSet->clips.size()) continue;
            const std::string file = f.path + "/" + c->clipSet->clips[static_cast<size_t>(a.clip)].name + ".fbx";
            std::error_code ec;
            same = same && std::filesystem::exists(std::filesystem::path(std::u8string(file.begin(), file.end())), ec);
        }
        if (same) {
            StartLoading(state, f);
            return;
        }
    }
    if (c->clipSet) BeginSemiAuto(state, number, c->clipSet);
}

void CinematicEditor::Discard(AppState& state) {
    if (!Editing()) return;
    RestoreScene(state);
    state.statusMessage = "Cinemática cerrada sin guardar";
    state.statusIsError = false;
}

void CinematicEditor::SaveAndClose(AppState& state, int32_t number) {
    if (!Editing()) return;
    if (grab_ != Grab::None) EndGrab(state, true);
    Cinematic done = draft_;
    done.number = number;
    done.lengthFrames = ContentEnd(state);
    static uint64_t savedRevisions = 1u << 20; // Unique, so undo always notices a replaced cinematic
    done.revision = ++savedRevisions;
    RestoreScene(state);
    state.PushCurrentUndoSnapshot("Crear Cinemática", false);
    if (Cinematic* c = state.scene.FindCinematic(number)) {
        *c = std::move(done);
    } else {
        state.scene.cinematics.push_back(std::move(done));
        std::sort(state.scene.cinematics.begin(), state.scene.cinematics.end(),
                  [](const Cinematic& a, const Cinematic& b) { return a.number < b.number; });
    }
    state.statusMessage = "Cinemática " + std::to_string(number) + " guardada: la tienes en la pestaña Cinemáticas. Guarda el proyecto con Ctrl+S";
    state.statusIsError = false;
}

// ------------------------------------------------------------------------------------------------
// Editing
// ------------------------------------------------------------------------------------------------
void CinematicEditor::PushUndo() {
    undo_.push_back(draft_);
    if (undo_.size() > 60) undo_.erase(undo_.begin());
}

void CinematicEditor::Undo(AppState& state) {
    if (undo_.empty()) {
        Say("No hay nada más que deshacer en esta cinemática");
        return;
    }
    draft_ = std::move(undo_.back());
    undo_.pop_back();
    selKey_ = -1;
    selTrack_ = Track::None;
    int timed = 0;
    const int total = static_cast<int>(draft_.actions.size());
    while (timed < total && draft_.actions[static_cast<size_t>(timed)].durationFrames > 0.0f) ++timed;
    if (draft_.mode == CinematicMode::SemiAuto && timed < total) {
        introduced_ = timed + 1;
        SelectAction(state, timed);
    } else if (placing_ && selectedAction_ >= 0) {
        SelectAction(state, selectedAction_);
    } else {
        GoToFrame(state, std::min(frame_, ContentEnd(state)), false);
    }
    Say("Deshecho");
}

float CinematicEditor::KeysEnd() const {
    float end = draft_.lengthFrames;
    for (const auto& k : draft_.cameraKeys) end = std::max(end, k.frame);
    for (const auto& k : draft_.poseKeys) end = std::max(end, k.frame);
    return end;
}

float CinematicEditor::ContentEnd(AppState& state) const {
    float end = KeysEnd();
    for (const auto& m : draft_.meshAnims) {
        float a = 0.0f, b = 0.0f;
        const SceneObject* o = FindCinematicObject(state.scene, m.objectId, m.objectName);
        if (o && ObjectAnimationSpan(*o, a, b)) end = std::max(end, b + m.shiftFrames);
    }
    return end;
}

void CinematicEditor::Replan(AppState& state) {
    if (draft_.mode == CinematicMode::SemiAuto) {
        draft_.lengthFrames = 2.0f;
        if (const CharacterAsset* ch = CharacterOf(state, characterId_)) PlanCinematic(draft_, state.scene, *ch, nav_);
    }
    draft_.lengthFrames = KeysEnd();
    ++draft_.revision;
}

void CinematicEditor::SelectAction(AppState& state, int index) {
    if (index < 0 || index >= static_cast<int>(draft_.actions.size())) return;
    CinematicAction& a = draft_.actions[static_cast<size_t>(index)];
    if (index >= introduced_) {
        if (index > 0) {
            // Appears one step in front of the previous action, ready to be moved
            const CinematicAction& p = draft_.actions[static_cast<size_t>(index) - 1];
            a.position = p.position + glm::vec3(std::sin(p.yaw), -std::cos(p.yaw), 0.0f) * 1.5f;
            a.yaw = p.yaw;
            float z = 0.0f;
            if (FloorBelow(state, a.position + glm::vec3(0.0f, 0.0f, 1.0f), 3.0f, z)) a.position.z = z;
        }
        introduced_ = index + 1;
    }
    selectedAction_ = index;
    placing_ = true;
    playing_ = false;
    frame_ = (a.durationFrames > 0.0f) ? a.startFrame : KeysEnd();
    ShowPlacement(state, 0.0f);
}

void CinematicEditor::SetActionDuration(AppState& state, float frames) {
    if (selectedAction_ < 0) return;
    PushUndo();
    const size_t done = static_cast<size_t>(selectedAction_);
    draft_.actions[done].durationFrames = std::max(std::round(frames), 6.0f);
    Replan(state);
    int next = 0;
    const int total = static_cast<int>(draft_.actions.size());
    while (next < total && draft_.actions[static_cast<size_t>(next)].durationFrames > 0.0f) ++next;
    const bool blocked = draft_.actions[done].travelBlocked;
    if (next < total) SelectAction(state, next);
    else GoToFrame(state, 1.0f);
    if (blocked) Say("No encontré un camino hasta esa acción: irá en línea recta. Prueba a moverla de sitio.", true);
    else Say(next < total ? "Ahora coloca la siguiente acción: G para mover, R para girar" : "¡Listo! Pulsa Espacio para ver la cinemática");
}

void CinematicEditor::ShowPlacement(AppState& state, float clipSeconds) {
    SceneObject* obj = nullptr;
    const CharacterAsset* ch = CharacterOf(state, characterId_, &obj);
    if (!ch || selectedAction_ < 0) return;
    const CinematicAction& a = draft_.actions[static_cast<size_t>(selectedAction_)];
    CinematicPose pose;
    SampleCinematicClip(draft_, *ch, a.clip, clipSeconds, pose);
    ApplyCinematicPose(*obj, *ch, a.position, a.yaw, pose);
}

void CinematicEditor::ShowFrame(AppState& state) {
    for (auto& o : state.scene.objects) o.triggerAnim = ObjectTriggerAnimRuntime{};
    ApplyCinematicMeshAnims(draft_, state.scene, frame_);
    // Animations outside the cinematic keep playing in a loop, as in the game
    const float first = savedTimeline_.frameStart, span = std::max(savedTimeline_.frameEnd - first, 1.0f);
    state.scene.timeline.currentFrame = first + std::fmod(std::max(frame_ - 1.0f, 0.0f), span);
    EvaluateSceneAtFrame(state.scene, state.scene.timeline.currentFrame);
    SceneObject* obj = nullptr;
    const CharacterAsset* ch = CharacterOf(state, characterId_, &obj);
    if (!ch) return;
    glm::vec3 pos(0.0f);
    float yaw = 0.0f;
    CinematicPose pose;
    if (EvaluateCinematicCharacter(draft_, *ch, frame_, pos, yaw, pose)) {
        posePos_ = pos;
        poseYaw_ = yaw;
        pose_ = std::move(pose);
    }
    if (pose_.size() == ch->bones.size()) ApplyCinematicPose(*obj, *ch, posePos_, poseYaw_, pose_);
}

void CinematicEditor::GoToFrame(AppState& state, float frame, bool moveCamera) {
    frame_ = std::max(frame, 1.0f);
    placing_ = false;
    CinematicCameraKey k;
    // An orthographic view is for working: only playing leaves it
    if (moveCamera && lookThrough_ && (playing_ || !state.camera.IsOrthographic()) && EvaluateCinematicCamera(draft_, frame_, k)) LookThrough(state, k);
    ShowFrame(state);
}

void CinematicEditor::LookThrough(AppState& state, const CinematicCameraKey& key) {
    state.camTweenActive = state.camTweenToOrtho = false;
    state.camera.SetOrthographic(false); // The game always uses the perspective camera
    state.orthoIsAuto = false;
    ApplyCinematicCamera(key, state.camera);
}

void CinematicEditor::SyncSounds(AppState& state) {
    if (playing_) {
        if (!soundsRunning_) soundTrack_.Restart();
        soundTrack_.Step(draft_, state.scene, &state.audio, frame_);
    } else {
        // As in the game: the sounds of a cinematic are only heard when it starts them
        for (auto& o : state.scene.objects) o.audio.cinematic = AudioCinematicState::None;
        for (const auto& c : state.scene.cinematics) {
            if (c.number != draft_.number) CinematicSoundTrack::Wait(c, state.scene);
        }
        CinematicSoundTrack::Wait(draft_, state.scene);
    }
    soundsRunning_ = playing_;
}

void CinematicEditor::InsertKeys(AppState& state) {
    PushUndo();
    const float f = std::round(frame_);
    const bool manual = draft_.mode == CinematicMode::Manual;
    // While posing a bone the view is only being used to look at it: it must not become a camera keyframe
    const KeyTarget target = selectedBone_ >= 0 ? KeyTarget::Character : keyTarget_;
    const bool character = manual && target != KeyTarget::Camera && !pose_.empty();
    // Same with an orthographic view, unless only the camera is being animated
    const bool onlyLooking = character && state.camera.IsOrthographic();
    const bool camera = !manual || !character || (target != KeyTarget::Character && !onlyLooking);
    if (character) {
        CinematicPoseKey k;
        k.frame = f;
        k.position = posePos_;
        k.yaw = poseYaw_;
        for (const auto& b : pose_) {
            k.bonePos.push_back(b.pos);
            k.boneRot.push_back(b.rot);
        }
        selKey_ = UpsertKey(draft_.poseKeys, std::move(k));
        selTrack_ = Track::Pose;
    }
    if (camera) {
        const CinematicCameraKey k = CameraKeyFromView(state.camera, f);
        selKey_ = UpsertKey(draft_.cameraKeys, k);
        selTrack_ = Track::Camera;
        LookThrough(state, k);
    }
    draft_.lengthFrames = KeysEnd();
    ++draft_.revision;
    Say(std::string("Keyframe de ") + (camera && character ? "cámara y personaje" : (camera ? "cámara" : "personaje")) +
        " en el fotograma " + std::to_string(static_cast<int>(f)));
}

void CinematicEditor::InsertStaticCamera(AppState& state) {
    PushUndo();
    CinematicCameraKey k = CameraKeyFromView(state.camera, std::round(frame_));
    k.still = k.cut = true;
    for (const auto& old : draft_.cameraKeys) {
        if (std::abs(old.frame - k.frame) < 0.5f) k.cut = old.cut; // A movement that ends here is kept
    }
    selKey_ = UpsertKey(draft_.cameraKeys, k);
    selTrack_ = Track::Camera;
    draft_.lengthFrames = KeysEnd();
    ++draft_.revision;
    LookThrough(state, k);
    Say("Cámara estática desde el fotograma " + std::to_string(static_cast<int>(k.frame)) + " hasta el siguiente keyframe de cámara");
}

void CinematicEditor::DeleteSelectedKey(AppState& state) {
    if (selKey_ < 0 || selTrack_ == Track::None) return;
    PushUndo();
    if (selTrack_ == Track::Camera && selKey_ < static_cast<int>(draft_.cameraKeys.size())) {
        draft_.cameraKeys.erase(draft_.cameraKeys.begin() + selKey_);
    } else if (selTrack_ == Track::Pose && selKey_ < static_cast<int>(draft_.poseKeys.size())) {
        draft_.poseKeys.erase(draft_.poseKeys.begin() + selKey_);
    } else if (selTrack_ == Track::Mesh && selKey_ < static_cast<int>(draft_.meshAnims.size())) {
        draft_.meshAnims.erase(draft_.meshAnims.begin() + selKey_);
    } else if (selTrack_ == Track::Sound && selKey_ < static_cast<int>(draft_.sounds.size())) {
        draft_.sounds.erase(draft_.sounds.begin() + selKey_);
    }
    ++draft_.revision;
    selKey_ = -1;
    selTrack_ = Track::None;
    if (draft_.mode == CinematicMode::SemiAuto) Replan(state);
    if (!placing_) GoToFrame(state, frame_, false);
}

bool CinematicEditor::EndPlacement(AppState& state, glm::vec3& pos, float& yaw) {
    const CharacterAsset* ch = CharacterOf(state, characterId_);
    if (!ch) return false;
    CinematicPose pose;
    if (!EvaluateCinematicCharacter(draft_, *ch, ContentEnd(state), pos, yaw, pose)) {
        pos = posePos_;
        yaw = poseYaw_;
    }
    if (draft_.mode == CinematicMode::SemiAuto && placing_ && selectedAction_ + 1 >= introduced_) {
        // The last action so far is where the cinematic ends, even before it is timed
        pos = draft_.actions[static_cast<size_t>(selectedAction_)].position;
        yaw = draft_.actions[static_cast<size_t>(selectedAction_)].yaw;
    }
    return true;
}

bool CinematicEditor::Reference(AppState& state, CinematicCameraKey& out) {
    glm::vec3 pos(0.0f);
    float yaw = 0.0f;
    return EndPlacement(state, pos, yaw) &&
           GameplayCameraPose(state.scene, state.physics, characterId_, pos, CameraYawBehindCharacter(yaw), state.scene.thirdPersonCamera.pitch, out);
}

void CinematicEditor::CameraToReference(AppState& state) {
    CinematicCameraKey k;
    if (!Reference(state, k)) {
        Say("No hay cámara en tercera persona: créala en la pestaña Personaje", true);
        return;
    }
    LookThrough(state, k);
    Say("Cámara en su posición de juego. Pulsa I para guardarla aquí");
}

// ------------------------------------------------------------------------------------------------
// Moving the character
// ------------------------------------------------------------------------------------------------
bool CinematicEditor::FloorBelow(const AppState& state, const glm::vec3& from, float maxDrop, float& outZ) const {
    float best = maxDrop;
    bool hit = false;
    for (const auto& obj : state.scene.objects) {
        if (!CanStandOn(obj)) continue;
        float dist = 0.0f;
        if (IntersectRaySceneObject(from, glm::vec3(0, 0, -1), state.scene, obj, dist) && dist <= best) {
            best = dist;
            hit = true;
        }
    }
    if (state.scene.terrainWorld) {
        const float drop = from.z - state.scene.terrainWorld->HeightAt(glm::vec2(from));
        if (drop >= 0.0f && drop <= best) {
            best = drop;
            hit = true;
        }
    }
    outZ = from.z - best;
    return hit;
}

bool CinematicEditor::SurfaceUnderMouse(AppState& state, glm::vec3& outPoint) const {
    if (!state.window) return false;
    double mx = 0.0, my = 0.0;
    int w = 1, h = 1;
    glfwGetCursorPos(state.window, &mx, &my);
    glfwGetWindowSize(state.window, &w, &h);
    glm::vec3 o(0.0f), d(0.0f);
    state.camera.ScreenToRay(static_cast<float>(mx), static_cast<float>(my), static_cast<float>(w), static_cast<float>(h), o, d);
    float best = std::numeric_limits<float>::max();
    for (const auto& obj : state.scene.objects) {
        if (!CanStandOn(obj)) continue;
        float dist = 0.0f;
        if (IntersectRaySceneObject(o, d, state.scene, obj, dist) && dist < best && dist > 0.05f) best = dist;
    }
    if (state.scene.terrainWorld) {
        float dist = 0.0f;
        if (state.scene.terrainWorld->Raycast(o, d, 1000.0f, dist) && dist < best) best = dist;
    }
    if (best < (state.camera.IsOrthographic() ? 1000.0f : 200.0f)) { // Orthographic rays start far behind the view
        outPoint = o + d * best;
        float z = 0.0f;
        if (FloorBelow(state, outPoint + glm::vec3(0, 0, 0.25f), 0.6f, z)) {
            outPoint.z = z;
            return true;
        }
        // Pointing at a wall places the character at its foot, a body's width away
        const glm::vec3 back = outPoint - glm::vec3(d.x, d.y, 0.0f) * 0.30f;
        if (FloorBelow(state, back + glm::vec3(0, 0, 0.1f), 30.0f, z)) outPoint = glm::vec3(back.x, back.y, z);
        return true;
    }
    if (std::abs(d.z) < 1e-4f) return false;
    const float t = (grabPos_.z - o.z) / d.z; // Empty space: slide at the current height
    if (t <= 0.0f || t > 200.0f) return false;
    outPoint = o + d * t;
    return true;
}

void CinematicEditor::CurrentPlacement(glm::vec3*& pos, float*& yaw) {
    if (draft_.mode == CinematicMode::SemiAuto && selectedAction_ >= 0) {
        pos = &draft_.actions[static_cast<size_t>(selectedAction_)].position;
        yaw = &draft_.actions[static_cast<size_t>(selectedAction_)].yaw;
    } else {
        pos = &posePos_;
        yaw = &poseYaw_;
    }
}

void CinematicEditor::StartGrab(AppState& state, Grab mode) {
    if (characterId_ == 0 || !state.window) return;
    if (draft_.mode == CinematicMode::SemiAuto && !placing_) {
        if (selectedAction_ < 0) {
            Say("Elige primero una acción en la lista de la izquierda");
            return;
        }
        SelectAction(state, selectedAction_);
    }
    playing_ = false;
    glm::vec3* pos = nullptr;
    float* yaw = nullptr;
    CurrentPlacement(pos, yaw);
    grab_ = mode;
    grabAxis_ = -1;
    grabPos_ = *pos;
    grabYaw_ = *yaw;
    grabPose_ = pose_;
    glfwGetCursorPos(state.window, &grabMouseX_, &grabMouseY_);
    glm::vec3 p(0.0f);
    grabOffset_ = SurfaceUnderMouse(state, p) ? *pos - p : glm::vec3(0.0f);
    grabOffset_.z = 0.0f;
    if (glm::length(grabOffset_) > 1.5f) grabOffset_ = glm::vec3(0.0f); // Far from the character: it comes to the mouse
}

void CinematicEditor::UpdateGrab(AppState& state) {
    SceneObject* obj = nullptr;
    const CharacterAsset* ch = CharacterOf(state, characterId_, &obj);
    if (!ch) return;
    glm::vec3* pos = nullptr;
    float* yaw = nullptr;
    CurrentPlacement(pos, yaw);
    double mx = 0.0, my = 0.0;
    glfwGetCursorPos(state.window, &mx, &my);
    const float dx = static_cast<float>(mx - grabMouseX_), dy = static_cast<float>(my - grabMouseY_);
    float speed = glm::length(state.camera.Position() - grabPos_) * 0.0016f;
    const bool ortho = state.camera.IsOrthographic();
    if (ortho) {
        int w = 1, h = 1;
        glfwGetWindowSize(state.window, &w, &h);
        speed = 2.0f * state.camera.OrthoHalfHeight() / static_cast<float>(std::max(h, 1));
    }
    const size_t bone = static_cast<size_t>(std::max(selectedBone_, 0));
    if (grab_ == Grab::Turn) {
        *yaw = WrapPi(grabYaw_ + dx * 0.012f);
    } else if (grab_ == Grab::Move) {
        glm::vec3 p(0.0f);
        if (grabAxis_ == 2) {
            *pos = grabPos_ - glm::vec3(0.0f, 0.0f, dy * speed);
        } else if (ortho && std::abs(state.camera.Forward().z) < 0.2f) {
            // Front / side views: slides across the view, standing on the floor below the mouse
            glm::vec3 move = state.camera.Right() * (dx * speed);
            if (grabAxis_ >= 0) move[1 - grabAxis_] = 0.0f;
            *pos = grabPos_ + move;
            float z = 0.0f;
            if (FloorBelow(state, *pos + glm::vec3(0.0f, 0.0f, 0.5f - dy * speed), 30.0f, z)) pos->z = z;
        } else if (SurfaceUnderMouse(state, p)) {
            p += grabOffset_;
            *pos = p;
            if (grabAxis_ >= 0) {
                *pos = grabPos_;
                (*pos)[grabAxis_] = p[grabAxis_];
            }
        }
    } else if (bone < grabPose_.size()) {
        std::vector<glm::mat4> mats;
        AlsAnimator::PoseBoneMatrices(*ch, grabPose_, mats);
        const glm::quat toChar = glm::angleAxis(-poseYaw_, glm::vec3(0.0f, 0.0f, 1.0f));
        const int32_t parent = ch->bones[bone].parentIndex;
        const glm::quat parentRot = parent >= 0 ? glm::normalize(glm::quat_cast(glm::mat3(mats[static_cast<size_t>(parent)])))
                                                : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        if (grab_ == Grab::BoneTurn) {
            glm::vec3 axis = glm::normalize(state.camera.Target() - state.camera.Position());
            if (grabAxis_ >= 0) {
                axis = glm::vec3(0.0f);
                axis[grabAxis_] = 1.0f;
            }
            const glm::quat turn = glm::angleAxis((dx - dy) * 0.010f, toChar * axis);
            pose_[bone].rot = glm::normalize(glm::inverse(parentRot) * turn * parentRot * grabPose_[bone].rot);
        } else {
            glm::vec3 move = state.camera.Right() * (dx * speed) - state.camera.Up() * (dy * speed);
            if (grabAxis_ >= 0) {
                glm::vec3 only(0.0f);
                only[grabAxis_] = move[grabAxis_];
                move = only;
            }
            pose_[bone].pos = grabPose_[bone].pos + glm::inverse(parentRot) * (toChar * move);
        }
    }
    if (placing_) ShowPlacement(state, 0.0f);
    else ApplyCinematicPose(*obj, *ch, posePos_, poseYaw_, pose_);
}

void CinematicEditor::EndGrab(AppState& state, bool keep) {
    const Grab was = grab_;
    grab_ = Grab::None;
    glm::vec3* pos = nullptr;
    float* yaw = nullptr;
    CurrentPlacement(pos, yaw);
    const glm::vec3 newPos = *pos;
    const float newYaw = *yaw;
    const CinematicPose newPose = pose_;
    *pos = grabPos_;
    *yaw = grabYaw_;
    pose_ = grabPose_;
    if (keep) {
        const bool semiMove = draft_.mode == CinematicMode::SemiAuto && (was == Grab::Move || was == Grab::Turn);
        if (semiMove) PushUndo(); // With the placement before the move
        *pos = newPos;
        *yaw = newYaw;
        pose_ = newPose;
        if (semiMove && draft_.actions[static_cast<size_t>(selectedAction_)].durationFrames > 0.0f) {
            Replan(state);
            frame_ = draft_.actions[static_cast<size_t>(selectedAction_)].startFrame;
            for (const auto& a : draft_.actions) {
                if (a.travelBlocked) Say("No encontré un camino hasta una de las acciones: irá en línea recta. Prueba a moverla.", true);
            }
        } else if (draft_.mode == CinematicMode::Manual) {
            Say("Pulsa I para guardar esta pose en el fotograma " + std::to_string(static_cast<int>(std::round(frame_))));
        }
    }
    SceneObject* obj = nullptr;
    const CharacterAsset* ch = CharacterOf(state, characterId_, &obj);
    if (placing_) ShowPlacement(state, 0.0f);
    else if (ch) ApplyCinematicPose(*obj, *ch, posePos_, poseYaw_, pose_);
}

int CinematicEditor::PickBone(AppState& state) const {
    const CharacterAsset* ch = CharacterOf(state, characterId_);
    if (!ch || pose_.size() != ch->bones.size()) return -1;
    double mx = 0.0, my = 0.0;
    int w = 1, h = 1;
    glfwGetCursorPos(state.window, &mx, &my);
    glfwGetWindowSize(state.window, &w, &h);
    const glm::mat4 vp = state.camera.ProjectionMatrix(static_cast<float>(w) / static_cast<float>(std::max(h, 1))) * state.camera.ViewMatrix();
    std::vector<glm::mat4> mats;
    AlsAnimator::PoseBoneMatrices(*ch, pose_, mats);
    const glm::quat body = glm::angleAxis(poseYaw_, glm::vec3(0.0f, 0.0f, 1.0f));
    int best = -1;
    float bestD = 16.0f;
    for (size_t i = 0; i < mats.size(); ++i) {
        const glm::vec4 c = vp * glm::vec4(posePos_ + body * glm::vec3(mats[i][3]), 1.0f);
        if (c.w <= 0.05f) continue;
        const glm::vec2 s((c.x / c.w * 0.5f + 0.5f) * static_cast<float>(w), (0.5f - c.y / c.w * 0.5f) * static_cast<float>(h));
        const float d = glm::length(s - glm::vec2(static_cast<float>(mx), static_cast<float>(my)));
        if (d < bestD) {
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

// ------------------------------------------------------------------------------------------------
// Input
// ------------------------------------------------------------------------------------------------
void CinematicEditor::OnKey(AppState& state, int key, int mods) {
    const bool shift = (mods & GLFW_MOD_SHIFT) != 0, ctrl = (mods & GLFW_MOD_CONTROL) != 0;
    if (stage_ == Stage::Menu || stage_ == Stage::SavePrompt) {
        if (key == GLFW_KEY_ESCAPE || key == GLFW_KEY_C) stage_ = (stage_ == Stage::Menu) ? Stage::Closed : Stage::Editing;
        return;
    }
    if (stage_ != Stage::Editing || timing_) return;
    if (grab_ != Grab::None) {
        if (key >= GLFW_KEY_X && key <= GLFW_KEY_Z) {
            const int axis = key - GLFW_KEY_X;
            grabAxis_ = (grabAxis_ == axis) ? -1 : axis;
        } else if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) {
            EndGrab(state, true);
        } else if (key == GLFW_KEY_ESCAPE) {
            EndGrab(state, false);
        }
        return;
    }
    if (ApplyViewKey(state, key, mods)) {
        playing_ = false;
        return;
    }
    const bool boneSelected = draft_.mode == CinematicMode::Manual && selectedBone_ >= 0;
    switch (key) {
    case GLFW_KEY_B:
        if (ctrl) InsertStaticCamera(state);
        break;
    case GLFW_KEY_C:
        if (ctrl) break;
        playing_ = false;
        stage_ = Stage::SavePrompt;
        break;
    case GLFW_KEY_I:
        if (!ctrl) InsertKeys(state);
        break;
    case GLFW_KEY_S:
        if (shift) CameraToReference(state);
        else if (ctrl) Say("Pulsa C para terminar la cinemática y después guarda el proyecto con Ctrl+S");
        break;
    case GLFW_KEY_Z:
        if (ctrl) Undo(state);
        break;
    case GLFW_KEY_SPACE:
        if (!playing_ && frame_ >= ContentEnd(state) - 0.5f) frame_ = 1.0f;
        playing_ = !playing_;
        placing_ = false;
        break;
    case GLFW_KEY_G: {
        // Only the root bone (hips) can be moved; the others turn
        const CharacterAsset* ch = CharacterOf(state, characterId_);
        if (boneSelected && ch) StartGrab(state, ch->bones[static_cast<size_t>(selectedBone_)].parentIndex < 0 ? Grab::BoneMove : Grab::BoneTurn);
        else StartGrab(state, Grab::Move);
        break;
    }
    case GLFW_KEY_R:
        StartGrab(state, boneSelected ? Grab::BoneTurn : Grab::Turn);
        break;
    case GLFW_KEY_DELETE:
        DeleteSelectedKey(state);
        break;
    case GLFW_KEY_ESCAPE:
        if (playing_) playing_ = false;
        else if (boneSelected) selectedBone_ = -1;
        else Say("Pulsa C para salir de la cinemática");
        break;
    case GLFW_KEY_RIGHT:
    case GLFW_KEY_LEFT:
        if (!shift) {
            playing_ = false;
            GoToFrame(state, std::round(frame_) + (key == GLFW_KEY_RIGHT ? 1.0f : -1.0f));
        }
        break;
    default:
        break;
    }
}

bool CinematicEditor::OnMouseButton(AppState& state, int button, bool pressed) {
    if (button == GLFW_MOUSE_BUTTON_MIDDLE) return !Editing(); // Keeps orbiting the view
    if (!pressed || stage_ != Stage::Editing) return true;
    if (grab_ != Grab::None) {
        EndGrab(state, button == GLFW_MOUSE_BUTTON_LEFT);
        return true;
    }
    if (button == GLFW_MOUSE_BUTTON_LEFT && !state.ui.WantCaptureMouse() && draft_.mode == CinematicMode::Manual && !playing_) {
        selectedBone_ = PickBone(state);
    }
    return true;
}

void CinematicEditor::Update(AppState& state, float dt) {
    if (messageTime_ > 0.0f) messageTime_ -= dt;
    if (stage_ == Stage::Loading && job_.done) {
        if (job_.worker.joinable()) job_.worker.join();
        job_.running = false;
        bool hasActions = false;
        if (job_.result) {
            for (const auto& c : job_.result->clips) hasActions = hasActions || CinematicActionNumber(c.name) > 0;
        }
        if (hasActions) {
            BeginSemiAuto(state, job_.number, job_.result);
        } else {
            stage_ = Stage::Menu;
            Say(job_.result ? "La carpeta no tiene animaciones numeradas (por ejemplo 1_Leaning.fbx)" : job_.error, true);
        }
    }
    if (Editing()) SyncSounds(state);
    if (stage_ != Stage::Editing) return;
    if (grab_ != Grab::None) {
        UpdateGrab(state);
        return;
    }

    // Shift + Right arrow: the selected action plays in a loop and grows while both keys are held
    if (draft_.mode == CinematicMode::SemiAuto) {
        const bool shift = KeyDown(state, GLFW_KEY_LEFT_SHIFT, GLFW_KEY_RIGHT_SHIFT), right = KeyDown(state, GLFW_KEY_RIGHT);
        if (!timing_ && shift && right && selectedAction_ >= 0 && !state.ui.WantCaptureKeyboard()) {
            if (!placing_) SelectAction(state, selectedAction_);
            timing_ = true;
            timedFrames_ = 0.0f;
        }
        if (timing_) {
            if (shift && right) {
                timedFrames_ += dt * draft_.fps; // Real time: what you see is how long it lasts
                ShowPlacement(state, timedFrames_ / draft_.fps);
            } else if (!shift && !right) {
                timing_ = false;
                SetActionDuration(state, timedFrames_);
            }
            return;
        }
    }
    if (playing_) {
        const float end = ContentEnd(state);
        const float next = frame_ + dt * draft_.fps;
        GoToFrame(state, std::min(next, end));
        if (next >= end) playing_ = false;
    }
}

} // namespace oge_editor
