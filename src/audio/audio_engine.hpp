#pragma once

#include "scene/camera.hpp"
#include "scene/scene.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace oge {

struct AudioAsset {
    uint32_t id = 0;
    std::string displayName;
    std::vector<uint8_t> encodedBytes; // Original WAV/MP3/OGG/FLAC bytes for standalone .exe packing
};

struct AcousticSceneAnalysis {
    std::string environmentClass = "Exterior";
    float enclosureRatio = 0.0f;
    float medianWallDistanceMeters = 40.0f;
    int obstacleHitsTowardListener = 0;
    int nearbyLocalizedSources = 0;
    std::string summary;
};

/// Evaluates surrounding 3D scene geometry around `audioObj` and configures optimal localized acoustic properties.
AcousticSceneAnalysis EvaluateSceneAcousticsForLocalizedSound(
    const Scene& scene,
    SceneObject& audioObj,
    uint32_t ignoreOwnerObjId = 0
);

/// Builds a tiny silent stereo 16-bit WAV clip (used when a video file has no audio track).
std::vector<uint8_t> BuildSilentWavBytes(float durationSec = 0.5f);

/// Real-time stereo mixer supporting General (global unattenuated) and
/// Localized (3D distance attenuation, stereo pan, and mesh raycast occlusion) audio.
class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool Initialize();
    void Shutdown();

    /// Loads WAV, MP3, OGG, or FLAC audio from disk and stores encoded bytes + stereo float PCM.
    uint32_t LoadAudioFile(const std::string& filePath, std::string* outError = nullptr);

    /// Restores a packed AudioAsset (used when loading an exported standalone .exe game).
    uint32_t InsertPackedAsset(AudioAsset asset);

    /// Triggers/restarts playback on a specific Audio SceneObject (e.g., from a Trigger Volume).
    void TriggerObjectPlayback(uint32_t objectId);

    /// Triggers only `playOnTriggerOnly` Audio objects linked to `triggerObjectId` (respecting `playOncePerTrigger`),
    /// leaving ambient (`!playOnTriggerOnly`) audio untouched without restarting it.
    void TriggerByTriggerBox(Scene& scene, uint32_t triggerObjectId, uint32_t legacyTargetAudioId = 0);

    /// Pauses any active trigger-only Audio objects linked to `triggerObjectId` (used when F toggles a video off).
    void StopByTriggerBox(Scene& scene, uint32_t triggerObjectId);

    /// Resets per-session trigger state (`hasTriggeredOnce`) and stops pending trigger-only voices on Play start/stop.
    void ResetPlaySessionAudio(Scene& scene);

    /// Starts a sound from a cinematic, `offsetSec` into it. One that already continues in the game is left untouched.
    void StartCinematicSound(SceneObject& audioObj, bool continuesInGame, float offsetSec);
    /// Length of a sound source (its file or the built-in tone).
    float SoundDurationSeconds(const AudioSourceData& audio) const;

    /// Returns current playback frame & playing flag for diagnostics/tests.
    double GetVoiceCursorFrame(uint32_t objectId, bool* outPlaying = nullptr) const;

    /// Updates spatial gain, stereo pan, and raycast obstacle occlusion for every Audio object in `scene`.
    void Update(Scene& scene, const Camera& listenerCamera, float dt);

    /// Mixes `frameCount` stereo frames exactly like the sound card callback does (offline, for tests).
    void RenderMixForTest(float* outInterleavedStereo, uint32_t frameCount);

    const std::unordered_map<uint32_t, AudioAsset>& Assets() const { return assets_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    uint32_t nextAssetId_ = 1;
    std::unordered_map<uint32_t, AudioAsset> assets_;
};

} // namespace oge
