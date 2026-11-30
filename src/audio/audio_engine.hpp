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

    /// Updates spatial gain, stereo pan, and raycast obstacle occlusion for every Audio object in `scene`.
    void Update(Scene& scene, const Camera& listenerCamera, float dt);

    const std::unordered_map<uint32_t, AudioAsset>& Assets() const { return assets_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    uint32_t nextAssetId_ = 1;
    std::unordered_map<uint32_t, AudioAsset> assets_;
};

} // namespace oge
