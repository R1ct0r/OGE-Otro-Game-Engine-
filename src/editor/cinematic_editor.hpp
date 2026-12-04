#pragma once

// Cinematics creation mode (C key): Manual and Semi-Automatic. While it is open it takes over the viewport,
// the keyboard and the panels; leaving it restores the scene exactly as it was.

#include "cinematics/cinematic_eval.hpp"
#include "cinematics/cinematic_planner.hpp"
#include "cinematics/cinematic_player.hpp"
#include <atomic>
#include <string>
#include <thread>
#include <vector>

struct GLFWwindow;

namespace oge_editor {

struct AppState;

class CinematicEditor {
public:
    ~CinematicEditor();

    /// Centred menu with the two creation modes.
    void OpenMenu(AppState& state);
    /// Opens an existing cinematic directly.
    void Edit(AppState& state, int32_t number);

    bool Editing() const { return stage_ == Stage::Editing || stage_ == Stage::SavePrompt; }
    bool Open() const { return stage_ != Stage::Closed; }

    void OnKey(AppState& state, int key, int mods);
    /// Left / right click in the 3D view. True when the click was used.
    bool OnMouseButton(AppState& state, int button, bool pressed);
    /// Once per frame, before rendering.
    void Update(AppState& state, float dt);
    void DrawUi(AppState& state, const std::string& message, bool isError);

    // Used by the self-test
    void BeginManual(AppState& state, int32_t number);
    void BeginSemiAuto(AppState& state, int32_t number, std::shared_ptr<const oge::CinematicClipSet> clips);
    void SetActionDuration(AppState& state, float frames);
    void SaveAndClose(AppState& state, int32_t number);
    void Discard(AppState& state);
    const oge::Cinematic& Draft() const { return draft_; }
    int SelectedAction() const { return selectedAction_; }

private:
    enum class Stage { Closed, Menu, Loading, Editing, SavePrompt };
    enum class Grab { None, Move, Turn, BoneTurn, BoneMove };
    enum class KeyTarget { Both, Camera, Character };
    enum class Track { None, Camera, Pose, Mesh, Sound };
    struct FolderInfo {
        int32_t number = 0;
        std::string path;
        int actions = 0;
        int links = 0;
    };
    struct LoadJob {
        std::thread worker;
        std::atomic<bool> done{false};
        bool running = false;
        std::string error;
        std::shared_ptr<oge::CinematicClipSet> result;
        int32_t number = 0;
    };

    void ScanFolders();
    void StartLoading(AppState& state, const FolderInfo& folder);
    void EnterEditing(AppState& state);
    void RestoreScene(AppState& state);
    void PushUndo();
    void Undo(AppState& state);
    void Replan(AppState& state);
    void SelectAction(AppState& state, int index);
    void InsertKeys(AppState& state);
    /// Ctrl+B: the camera stays where it is until the next camera keyframe.
    void InsertStaticCamera(AppState& state);
    void LookThrough(AppState& state, const oge::CinematicCameraKey& key);
    void SyncSounds(AppState& state);
    void CameraToReference(AppState& state);
    void DeleteSelectedKey(AppState& state);
    void GoToFrame(AppState& state, float frame, bool moveCamera = true);
    void ShowFrame(AppState& state);
    void ShowPlacement(AppState& state, float clipSeconds);
    bool EndPlacement(AppState& state, glm::vec3& pos, float& yaw);
    bool Reference(AppState& state, oge::CinematicCameraKey& out);
    void StartGrab(AppState& state, Grab mode);
    void UpdateGrab(AppState& state);
    void EndGrab(AppState& state, bool keep);
    bool SurfaceUnderMouse(AppState& state, glm::vec3& outPoint) const;
    bool FloorBelow(const AppState& state, const glm::vec3& from, float maxDrop, float& outZ) const;
    void CurrentPlacement(glm::vec3*& pos, float*& yaw);
    int PickBone(AppState& state) const;
    float KeysEnd() const;
    /// Where the cinematic ends: its keyframes and the animations it includes.
    float ContentEnd(AppState& state) const;
    void Say(const std::string& text, bool error = false);

    void DrawMenu(AppState& state);
    void DrawSavePrompt(AppState& state);
    void DrawHelpBar(AppState& state);
    void DrawActionsPanel(AppState& state);
    void DrawManualPanel(AppState& state);
    void DrawMeshPanel(AppState& state);
    void DrawSoundPanel(AppState& state);
    float TimelineHeight() const;
    void DrawTimeline(AppState& state);
    void DrawOverlay(AppState& state);

    Stage stage_ = Stage::Closed;
    std::vector<FolderInfo> folders_;
    bool choosingFolder_ = false;
    LoadJob job_;

    oge::Cinematic draft_;
    std::vector<oge::Cinematic> undo_;
    oge::CinematicNavMap nav_;
    uint32_t characterId_ = 0;

    float frame_ = 1.0f;
    bool playing_ = false;
    bool lookThrough_ = true;   // The view follows the camera keyframes when playing or scrubbing
    bool placing_ = false;      // Semi-Auto: showing the selected action frozen where it is placed
    int selectedAction_ = -1;
    int introduced_ = 0;        // Actions already shown to the user (the next ones appear near the previous one)
    bool timing_ = false;       // Shift + Right is (or was) held
    float timedFrames_ = 0.0f;

    Grab grab_ = Grab::None;
    int grabAxis_ = -1;
    glm::vec3 grabPos_{0.0f};
    float grabYaw_ = 0.0f;
    glm::vec3 grabOffset_{0.0f};
    double grabMouseX_ = 0.0, grabMouseY_ = 0.0;
    oge::CinematicPose grabPose_;

    // Manual mode: pose being edited
    glm::vec3 posePos_{0.0f};
    float poseYaw_ = 0.0f;
    oge::CinematicPose pose_;
    int selectedBone_ = -1;
    KeyTarget keyTarget_ = KeyTarget::Both;

    Track selTrack_ = Track::None;
    int selKey_ = -1;
    int barScroll_ = 0;          // First animation / sound row shown in the timeline
    float meshPanelHeight_ = 60.0f;
    oge::CinematicSoundTrack soundTrack_;
    bool soundsRunning_ = false;
    bool draggingKey_ = false;
    float dragStartFrame_ = 0.0f;
    float dragOrigFrame_ = 0.0f;
    bool scrubbing_ = false;

    int saveNumber_ = 1;
    int32_t folderNumber_ = 0;
    bool replaces_ = false; // Saving drops a different cinematic that has this number
    std::string message_;
    bool messageError_ = false;
    float messageTime_ = 0.0f;

    // Scene as it was before opening the mode
    std::vector<oge::SceneObject> savedObjects_;
    oge::TimelineState savedTimeline_;
    oge::CinematicCameraKey savedView_;
    bool savedOrtho_ = false;
    bool savedOrthoAuto_ = false;
    bool savedSimulation_ = true;
    bool savedMaterialEditor_ = false;
    uint32_t savedSelected_ = 0;
};

} // namespace oge_editor
