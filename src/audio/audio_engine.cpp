#include "audio/audio_engine.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#define MA_NO_ENCODING
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace oge {

namespace {

constexpr uint32_t kMixerSampleRate = 44100;
constexpr uint32_t kMixerChannels = 2;
constexpr float kTwoPi = 6.28318530718f;

std::wstring Utf8ToWideAudio(const std::string& s) {
#ifdef _WIN32
    if (s.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring w(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), len);
    return w;
#else
    return std::wstring(s.begin(), s.end());
#endif
}

bool DecodeAudioBytesToStereo44k(
    const uint8_t* data,
    size_t size,
    std::vector<float>& outInterleavedStereo
) {
    if (!data || size == 0) return false;

    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, kMixerChannels, kMixerSampleRate);
    ma_decoder dec{};
    if (ma_decoder_init_memory(data, size, &cfg, &dec) != MA_SUCCESS) {
        return false;
    }

    constexpr ma_uint64 kChunkFrames = 4096;
    std::vector<float> chunk(kChunkFrames * kMixerChannels);
    outInterleavedStereo.clear();

    while (true) {
        ma_uint64 readFrames = 0;
        const ma_result r = ma_decoder_read_pcm_frames(&dec, chunk.data(), kChunkFrames, &readFrames);
        if (readFrames > 0) {
            outInterleavedStereo.insert(
                outInterleavedStereo.end(),
                chunk.begin(),
                chunk.begin() + static_cast<size_t>(readFrames * kMixerChannels)
            );
        }
        if (r != MA_SUCCESS || readFrames < kChunkFrames) {
            break;
        }
    }

    ma_decoder_uninit(&dec);
    return !outInterleavedStereo.empty();
}

std::vector<float> GenerateBuiltinToneStereo(bool localizedBeacon) {
    constexpr float durationSec = 2.0f;
    const size_t frames = static_cast<size_t>(kMixerSampleRate * durationSec);
    std::vector<float> pcm(frames * kMixerChannels, 0.0f);

    for (size_t i = 0; i < frames; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kMixerSampleRate);
        float s = 0.0f;
        if (localizedBeacon) {
            // Soft spatial ping twice over 2 seconds (easy to hear distance & wall occlusion)
            const float cycle = std::fmod(t, 1.0f);
            const float env = (cycle < 0.45f) ? std::exp(-cycle * 8.5f) * std::min(cycle * 60.0f, 1.0f) : 0.0f;
            s = (std::sin(kTwoPi * 440.0f * t) * 0.65f + std::sin(kTwoPi * 660.0f * t) * 0.35f) * env * 0.22f;
        } else {
            // Smooth continuous warm ambient drone (A minor pad)
            const float fade = 0.5f - 0.5f * std::cos(kTwoPi * t / durationSec);
            const float base =
                std::sin(kTwoPi * 110.0f * t) * 0.45f +
                std::sin(kTwoPi * 164.81f * t) * 0.30f +
                std::sin(kTwoPi * 220.0f * t) * 0.25f;
            s = base * (0.65f + 0.35f * fade) * 0.14f;
        }
        pcm[i * 2 + 0] = s;
        pcm[i * 2 + 1] = s;
    }
    return pcm;
}

bool IsOccluderObject(const SceneObject& obj) {
    return obj.shape == ShapeType::Box ||
           obj.shape == ShapeType::Sphere ||
           obj.shape == ShapeType::Capsule ||
           obj.shape == ShapeType::Cylinder ||
           obj.shape == ShapeType::Mesh;
}

} // namespace

struct VoiceState {
    uint32_t objectId = 0;
    uint32_t audioAssetId = 0;
    AudioSpatialMode mode = AudioSpatialMode::General;
    bool playing = true;
    bool loop = true;
    float gainL = 0.0f;
    float gainR = 0.0f;
    double cursorFrame = 0.0;
};

struct AudioEngine::Impl {
    ma_device device{};
    bool deviceReady = false;
    std::mutex mutex;
    std::unordered_map<uint32_t, std::vector<float>> decodedPcmByAsset;
    std::vector<float> defaultGeneralPcm;
    std::vector<float> defaultLocalizedPcm;
    std::unordered_map<uint32_t, VoiceState> voices;

    static void DataCallback(ma_device* pDevice, void* pOutput, const void* /*pInput*/, ma_uint32 frameCount) {
        auto* self = static_cast<AudioEngine::Impl*>(pDevice->pUserData);
        auto* out = static_cast<float*>(pOutput);
        std::fill(out, out + static_cast<size_t>(frameCount) * kMixerChannels, 0.0f);
        if (!self) return;

        std::lock_guard<std::mutex> lock(self->mutex);
        for (auto& [objId, v] : self->voices) {
            (void)objId;
            if (!v.playing || (v.gainL < 0.0005f && v.gainR < 0.0005f)) {
                continue;
            }

            const std::vector<float>* src = nullptr;
            if (v.audioAssetId != 0) {
                auto it = self->decodedPcmByAsset.find(v.audioAssetId);
                if (it != self->decodedPcmByAsset.end() && !it->second.empty()) {
                    src = &it->second;
                }
            }
            if (!src) {
                src = (v.mode == AudioSpatialMode::Localized)
                    ? &self->defaultLocalizedPcm
                    : &self->defaultGeneralPcm;
            }
            const size_t totalFrames = src->size() / kMixerChannels;
            if (totalFrames == 0) continue;

            for (ma_uint32 f = 0; f < frameCount; ++f) {
                size_t idx = static_cast<size_t>(v.cursorFrame);
                if (idx >= totalFrames) {
                    if (v.loop) {
                        idx = idx % totalFrames;
                        v.cursorFrame = static_cast<double>(idx);
                    } else {
                        v.playing = false;
                        break;
                    }
                }
                out[f * 2 + 0] += (*src)[idx * 2 + 0] * v.gainL;
                out[f * 2 + 1] += (*src)[idx * 2 + 1] * v.gainR;
                v.cursorFrame += 1.0;
            }
        }

        // Soft limiter to prevent clipping when multiple sounds overlap
        for (size_t i = 0; i < static_cast<size_t>(frameCount) * kMixerChannels; ++i) {
            out[i] = std::tanh(out[i]);
        }
    }
};

AudioEngine::AudioEngine() : impl_(std::make_unique<Impl>()) {
    impl_->defaultGeneralPcm = GenerateBuiltinToneStereo(false);
    impl_->defaultLocalizedPcm = GenerateBuiltinToneStereo(true);
}

AudioEngine::~AudioEngine() {
    Shutdown();
}

bool AudioEngine::Initialize() {
    if (impl_->deviceReady) return true;

    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = kMixerChannels;
    cfg.sampleRate = kMixerSampleRate;
    cfg.dataCallback = &Impl::DataCallback;
    cfg.pUserData = impl_.get();

    if (ma_device_init(nullptr, &cfg, &impl_->device) != MA_SUCCESS) {
        return false;
    }
    if (ma_device_start(&impl_->device) != MA_SUCCESS) {
        ma_device_uninit(&impl_->device);
        return false;
    }
    impl_->deviceReady = true;
    return true;
}

void AudioEngine::Shutdown() {
    if (impl_) {
        if (impl_->deviceReady) {
            ma_device_uninit(&impl_->device);
            impl_->deviceReady = false;
        }
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->voices.clear();
        impl_->decodedPcmByAsset.clear();
    }
    assets_.clear();
}

uint32_t AudioEngine::LoadAudioFile(const std::string& filePath, std::string* outError) {
    std::ifstream in(std::filesystem::path(Utf8ToWideAudio(filePath)), std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        if (outError) *outError = "No se pudo abrir el archivo de audio.";
        return 0;
    }
    const auto sz = in.tellg();
    if (sz <= 0 || sz > 64 * 1024 * 1024) {
        if (outError) *outError = "Archivo de audio vacio o demasiado grande (>64 MB).";
        return 0;
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(sz));
    in.seekg(0, std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), sz)) {
        if (outError) *outError = "Error leyendo el archivo de audio.";
        return 0;
    }

    std::vector<float> pcm;
    if (!DecodeAudioBytesToStereo44k(bytes.data(), bytes.size(), pcm)) {
        if (outError) *outError = "Formato de audio no compatible (usa .wav, .mp3, .ogg o .flac).";
        return 0;
    }

    AudioAsset asset;
    asset.id = nextAssetId_++;
    asset.displayName = std::filesystem::path(Utf8ToWideAudio(filePath)).filename().string();
    asset.encodedBytes = std::move(bytes);

    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->decodedPcmByAsset[asset.id] = std::move(pcm);
    }

    const uint32_t id = asset.id;
    assets_[id] = std::move(asset);
    return id;
}

uint32_t AudioEngine::InsertPackedAsset(AudioAsset asset) {
    if (asset.id == 0) {
        asset.id = nextAssetId_++;
    } else {
        nextAssetId_ = std::max(nextAssetId_, asset.id + 1);
    }

    std::vector<float> pcm;
    if (!asset.encodedBytes.empty() &&
        DecodeAudioBytesToStereo44k(asset.encodedBytes.data(), asset.encodedBytes.size(), pcm)) {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->decodedPcmByAsset[asset.id] = std::move(pcm);
    }

    const uint32_t id = asset.id;
    assets_[id] = std::move(asset);
    return id;
}

void AudioEngine::TriggerObjectPlayback(uint32_t objectId) {
    if (!impl_) return;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    VoiceState& v = impl_->voices[objectId];
    v.objectId = objectId;
    v.playing = true;
    v.cursorFrame = 0.0;
}

void AudioEngine::TriggerByTriggerBox(Scene& scene, uint32_t triggerObjectId, uint32_t legacyTargetAudioId) {
    if (!impl_) return;
    for (auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Audio) continue;
        const bool linkedDirect = (triggerObjectId != 0 && obj.audio.linkedTriggerId == triggerObjectId);
        const bool linkedLegacy = (obj.audio.linkedTriggerId == 0 && legacyTargetAudioId != 0 && obj.id == legacyTargetAudioId);
        if (!linkedDirect && !linkedLegacy) continue;

        // Ambient / independent audio (!playOnTriggerOnly) must NEVER be restarted by a Trigger Volume!
        if (!obj.audio.playOnTriggerOnly) continue;

        if (obj.audio.playOncePerTrigger && obj.audio.hasTriggeredOnce) continue;

        obj.audio.hasTriggeredOnce = true;
        std::lock_guard<std::mutex> lock(impl_->mutex);
        VoiceState& v = impl_->voices[obj.id];
        v.objectId = obj.id;
        v.audioAssetId = obj.audio.audioAssetId;
        v.mode = obj.audio.spatialMode;
        v.loop = obj.audio.loop;
        v.playing = true;
        v.cursorFrame = 0.0;
    }
}

void AudioEngine::StopByTriggerBox(Scene& scene, uint32_t triggerObjectId) {
    if (!impl_ || triggerObjectId == 0) return;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    for (auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Audio || !obj.audio.playOnTriggerOnly) continue;
        if (obj.audio.linkedTriggerId != triggerObjectId) continue;
        obj.audio.hasTriggeredOnce = false;
        auto it = impl_->voices.find(obj.id);
        if (it != impl_->voices.end()) {
            it->second.playing = false;
            it->second.cursorFrame = 0.0;
        }
    }
}

void AudioEngine::ResetPlaySessionAudio(Scene& scene) {
    if (!impl_) return;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    for (auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Audio) continue;
        obj.audio.hasTriggeredOnce = false;
        if (obj.audio.playOnTriggerOnly) {
            auto it = impl_->voices.find(obj.id);
            if (it != impl_->voices.end()) {
                it->second.playing = false;
                it->second.cursorFrame = 0.0;
            }
        }
    }
}

double AudioEngine::GetVoiceCursorFrame(uint32_t objectId, bool* outPlaying) const {
    if (!impl_) {
        if (outPlaying) *outPlaying = false;
        return 0.0;
    }
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto it = impl_->voices.find(objectId);
    if (it == impl_->voices.end()) {
        if (outPlaying) *outPlaying = false;
        return 0.0;
    }
    if (outPlaying) *outPlaying = it->second.playing;
    return it->second.cursorFrame;
}

void AudioEngine::Update(Scene& scene, const Camera& listenerCamera, float dt) {
    if (!impl_) return;

    glm::vec3 listenerPos = listenerCamera.Position();
    if (scene.thirdPersonCamera.enabled && scene.thirdPersonCamera.initialized) {
        for (const auto& chObj : scene.objects) {
            if (chObj.shape == ShapeType::Character && chObj.characterAssetId != 0) {
                const float earHeight = std::clamp(2.0f * chObj.halfExtents.z * std::abs(chObj.scale.z) * 0.84f, 1.15f, 1.85f);
                listenerPos = chObj.position + glm::vec3(0.0f, 0.0f, earHeight);
                break;
            }
        }
    }
    const glm::vec3 camDir = listenerCamera.Target() - listenerCamera.Position();
    const glm::vec3 forward = (glm::length(camDir) > 1e-4f) ? glm::normalize(camDir) : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 camCross = glm::cross(forward, Camera::WorldUp);
    const glm::vec3 right = (glm::length(camCross) > 1e-4f) ? glm::normalize(camCross) : glm::vec3(1.0f, 0.0f, 0.0f);

    std::unordered_map<uint32_t, bool> activeAudioIds;
    const float smoothT = std::clamp(dt * 12.0f, 0.0f, 1.0f);

    for (auto& obj : scene.objects) {
        if (obj.shape != ShapeType::Audio) continue;
        activeAudioIds[obj.id] = true;

        float targetGainL = 0.0f;
        float targetGainR = 0.0f;
        int occludingHits = 0;

        bool voicePlaying = false;
        {
            std::lock_guard<std::mutex> lock(impl_->mutex);
            auto vit = impl_->voices.find(obj.id);
            if (vit != impl_->voices.end()) {
                voicePlaying = vit->second.playing;
            }
        }
        const bool shouldEmit = obj.audio.playOnTriggerOnly
            ? (obj.audio.hasTriggeredOnce && voicePlaying)
            : obj.audio.playing;

        if (shouldEmit) {
            if (obj.audio.spatialMode == AudioSpatialMode::General) {
                // Sonido General: uniform volume, ignores distance and surrounding objects
                const float g = std::clamp(obj.audio.volume, 0.0f, 2.0f);
                targetGainL = g;
                targetGainR = g;
                obj.audio.effectiveGain = g;
                obj.audio.occludingHits = 0;
            } else {
                // Sonido Localizado: 3D distance rolloff + stereo pan + mesh raycast occlusion
                const glm::vec3 toSound = obj.position - listenerPos;
                const float dist = glm::length(toSound);
                const float minD = std::max(obj.audio.minDistanceMeters, 0.1f);
                const float maxD = std::max(obj.audio.maxDistanceMeters, minD + 0.5f);

                float distAtten = 1.0f;
                if (dist >= maxD) {
                    distAtten = 0.0f;
                } else if (dist > minD) {
                    const float u = std::clamp(1.0f - (dist - minD) / (maxD - minD), 0.0f, 1.0f);
                    distAtten = std::pow(u, 1.6f);
                }

                // Line-of-sight occlusion ray from listener to sound source
                if (dist > 0.05f && distAtten > 0.001f) {
                    const glm::vec3 rayDir = toSound / dist;
                    for (const auto& blocker : scene.objects) {
                        if (blocker.id == obj.id || !IsOccluderObject(blocker)) continue;
                        float hitDist = 0.0f;
                        if (IntersectRaySceneObject(listenerPos, rayDir, scene, blocker, hitDist)) {
                            if (hitDist > 0.05f && hitDist < dist - 0.05f) {
                                ++occludingHits;
                            }
                        }
                    }

                    // Also sample immediate enclosure walls around the source
                    constexpr glm::vec3 kDirs[4] = {
                        { 1.0f,  0.0f, 0.0f},
                        {-1.0f,  0.0f, 0.0f},
                        { 0.0f,  1.0f, 0.0f},
                        { 0.0f, -1.0f, 0.0f}
                    };
                    int nearbyWalls = 0;
                    for (const glm::vec3& d : kDirs) {
                        for (const auto& blocker : scene.objects) {
                            if (blocker.id == obj.id || !IsOccluderObject(blocker)) continue;
                            float hitDist = 0.0f;
                            if (IntersectRaySceneObject(obj.position, d, scene, blocker, hitDist) && hitDist < 2.2f) {
                                ++nearbyWalls;
                                break;
                            }
                        }
                    }

                    const float perHitKeep = std::clamp(1.0f - obj.audio.occlusionDamping * 0.65f, 0.10f, 1.0f);
                    const float lineOcc = std::pow(perHitKeep, static_cast<float>(occludingHits));
                    const float wallOcc = 1.0f - (static_cast<float>(nearbyWalls) / 4.0f) * obj.audio.occlusionDamping * 0.25f;
                    distAtten *= lineOcc * wallOcc;
                }

                const float pan = (dist > 1e-4f) ? std::clamp(glm::dot(toSound / dist, right), -1.0f, 1.0f) : 0.0f;
                const float gainTotal = std::clamp(obj.audio.volume * distAtten, 0.0f, 2.0f);
                const float angle = (pan * 0.5f + 0.5f) * 1.5707963f;
                targetGainL = gainTotal * std::cos(angle) * 1.414f;
                targetGainR = gainTotal * std::sin(angle) * 1.414f;
                obj.audio.effectiveGain = gainTotal;
                obj.audio.occludingHits = occludingHits;
            }
        } else {
            obj.audio.effectiveGain = 0.0f;
            obj.audio.occludingHits = 0;
        }

        std::lock_guard<std::mutex> lock(impl_->mutex);
        auto [vit, inserted] = impl_->voices.try_emplace(obj.id);
        VoiceState& v = vit->second;
        if (obj.audio.playOnTriggerOnly) {
            if (inserted || !obj.audio.hasTriggeredOnce) {
                v.playing = false;
                v.cursorFrame = 0.0;
            }
        } else {
            v.playing = obj.audio.playing;
        }
        const bool assetChanged = (v.audioAssetId != obj.audio.audioAssetId);
        v.objectId = obj.id;
        v.audioAssetId = obj.audio.audioAssetId;
        v.mode = obj.audio.spatialMode;
        v.loop = obj.audio.loop;
        if (assetChanged) {
            v.cursorFrame = 0.0;
        }
        v.gainL += (targetGainL - v.gainL) * smoothT;
        v.gainR += (targetGainR - v.gainR) * smoothT;
    }

    // Remove voices for deleted/missing objects
    std::lock_guard<std::mutex> lock(impl_->mutex);
    for (auto it = impl_->voices.begin(); it != impl_->voices.end();) {
        if (activeAudioIds.count(it->first) == 0) {
            it = impl_->voices.erase(it);
        } else {
            ++it;
        }
    }
}

AcousticSceneAnalysis EvaluateSceneAcousticsForLocalizedSound(
    const Scene& scene,
    SceneObject& audioObj,
    uint32_t ignoreOwnerObjId
) {
    AcousticSceneAnalysis res;
    audioObj.audio.spatialMode = AudioSpatialMode::Localized;
    audioObj.audio.loop = true;

    // 1. Estimate radiating visual screen/source physical scale
    float sourceRadius = 1.0f;
    if (ignoreOwnerObjId != 0) {
        if (const SceneObject* owner = scene.FindById(ignoreOwnerObjId)) {
            sourceRadius = std::clamp(glm::length(owner->halfExtents * owner->scale), 0.35f, 12.0f);
        }
    }

    // 2. Cast 14 spherical rays (6 axis + 8 corner directions) to measure enclosure & room size
    static const glm::vec3 kProbeDirs[14] = {
        { 1.0f,  0.0f,  0.0f}, {-1.0f,  0.0f,  0.0f},
        { 0.0f,  1.0f,  0.0f}, { 0.0f, -1.0f,  0.0f},
        { 0.0f,  0.0f,  1.0f}, { 0.0f,  0.0f, -1.0f},
        { 0.577f,  0.577f,  0.577f}, {-0.577f,  0.577f,  0.577f},
        { 0.577f, -0.577f,  0.577f}, {-0.577f, -0.577f,  0.577f},
        { 0.577f,  0.577f, -0.577f}, {-0.577f,  0.577f, -0.577f},
        { 0.577f, -0.577f, -0.577f}, {-0.577f, -0.577f, -0.577f}
    };

    int enclosedRays = 0;
    std::vector<float> hitDistances;
    hitDistances.reserve(14);
    for (const glm::vec3& rawDir : kProbeDirs) {
        const glm::vec3 dir = glm::normalize(rawDir);
        float closest = 60.0f;
        bool anyHit = false;
        for (const auto& blocker : scene.objects) {
            if (blocker.id == audioObj.id || blocker.id == ignoreOwnerObjId || !IsOccluderObject(blocker)) continue;
            float hitD = 0.0f;
            if (IntersectRaySceneObject(audioObj.position, dir, scene, blocker, hitD)) {
                if (hitD > 0.15f && hitD < closest) {
                    closest = hitD;
                    anyHit = true;
                }
            }
        }
        if (anyHit) {
            hitDistances.push_back(closest);
            if (closest <= 14.0f) {
                ++enclosedRays;
            }
        }
    }

    res.enclosureRatio = static_cast<float>(enclosedRays) / 14.0f;
    if (!hitDistances.empty()) {
        std::sort(hitDistances.begin(), hitDistances.end());
        res.medianWallDistanceMeters = hitDistances[hitDistances.size() / 2];
    } else {
        res.medianWallDistanceMeters = 45.0f;
    }

    // 3. Measure obstacles between sound source and Character/Camera listener reference
    glm::vec3 refListener = scene.cameraTarget;
    for (const auto& ch : scene.objects) {
        if (ch.shape == ShapeType::Character) {
            refListener = ch.position + glm::vec3(0.0f, 0.0f, 1.4f);
            break;
        }
    }
    const glm::vec3 toRef = refListener - audioObj.position;
    const float distToRef = glm::length(toRef);
    if (distToRef > 0.25f) {
        const glm::vec3 rDir = toRef / distToRef;
        for (const auto& blocker : scene.objects) {
            if (blocker.id == audioObj.id || blocker.id == ignoreOwnerObjId || !IsOccluderObject(blocker)) continue;
            float hitD = 0.0f;
            if (IntersectRaySceneObject(audioObj.position, rDir, scene, blocker, hitD)) {
                if (hitD > 0.1f && hitD < distToRef - 0.15f) {
                    ++res.obstacleHitsTowardListener;
                }
            }
        }
    }

    // 4. Count neighboring audio sources within 12m to balance mix headroom
    for (const auto& other : scene.objects) {
        if (other.id == audioObj.id || other.shape != ShapeType::Audio) continue;
        if (glm::length(other.position - audioObj.position) < 12.0f) {
            ++res.nearbyLocalizedSources;
        }
    }

    // 5. Apply acoustic calibration derived from measured environment
    if (res.enclosureRatio >= 0.50f) {
        res.environmentClass = "Interior";
        audioObj.audio.minDistanceMeters = std::clamp(sourceRadius * 1.15f, 1.1f, 4.0f);
        audioObj.audio.maxDistanceMeters = std::clamp(res.medianWallDistanceMeters * 1.45f, 8.0f, 26.0f);
        audioObj.audio.occlusionDamping = std::clamp(0.68f + res.enclosureRatio * 0.18f, 0.58f, 0.88f);
        audioObj.audio.volume = std::clamp(0.78f + std::min(res.obstacleHitsTowardListener * 0.06f, 0.16f), 0.65f, 1.05f);
    } else if (res.enclosureRatio >= 0.20f) {
        res.environmentClass = "Semicerrado";
        audioObj.audio.minDistanceMeters = std::clamp(sourceRadius * 1.35f + 0.3f, 1.5f, 5.5f);
        audioObj.audio.maxDistanceMeters = std::clamp(std::max(res.medianWallDistanceMeters * 1.65f, 22.0f), 16.0f, 40.0f);
        audioObj.audio.occlusionDamping = 0.72f;
        audioObj.audio.volume = std::clamp(0.86f + std::min(res.obstacleHitsTowardListener * 0.05f, 0.14f), 0.75f, 1.10f);
    } else {
        res.environmentClass = "Exterior";
        audioObj.audio.minDistanceMeters = std::clamp(sourceRadius * 1.55f + 0.8f, 2.0f, 8.0f);
        audioObj.audio.maxDistanceMeters = std::clamp(32.0f + sourceRadius * 3.0f, 28.0f, 65.0f);
        audioObj.audio.occlusionDamping = 0.56f;
        audioObj.audio.volume = std::clamp(0.95f + std::min(sourceRadius * 0.03f, 0.15f), 0.85f, 1.15f);
    }

    if (res.nearbyLocalizedSources > 0) {
        audioObj.audio.volume *= std::max(0.75f, 1.0f - static_cast<float>(res.nearbyLocalizedSources) * 0.08f);
    }

    char buf[192];
    std::snprintf(
        buf,
        sizeof(buf),
        "%s (encierro %.0f%%) | Rango %.1f-%.1fm | Vol %.2f | Ocl %.2f",
        res.environmentClass.c_str(),
        res.enclosureRatio * 100.0f,
        audioObj.audio.minDistanceMeters,
        audioObj.audio.maxDistanceMeters,
        audioObj.audio.volume,
        audioObj.audio.occlusionDamping
    );
    res.summary = buf;
    return res;
}

std::vector<uint8_t> BuildSilentWavBytes(float durationSec) {
    const uint32_t sampleRate = 44100;
    const uint16_t channels = 2;
    const uint16_t bits = 16;
    const uint32_t frames = static_cast<uint32_t>(std::clamp(durationSec, 0.05f, 2.0f) * sampleRate);
    const uint32_t dataSize = frames * channels * (bits / 8u);
    std::vector<uint8_t> out(44u + dataSize, 0);
    auto wr32 = [&](size_t off, uint32_t v) {
        out[off + 0] = static_cast<uint8_t>(v & 0xFFu);
        out[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        out[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        out[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    };
    auto wr16 = [&](size_t off, uint16_t v) {
        out[off + 0] = static_cast<uint8_t>(v & 0xFFu);
        out[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    };
    std::memcpy(out.data() + 0, "RIFF", 4);
    wr32(4, 36u + dataSize);
    std::memcpy(out.data() + 8, "WAVEfmt ", 8);
    wr32(16, 16u);
    wr16(20, 1u);
    wr16(22, channels);
    wr32(24, sampleRate);
    wr32(28, sampleRate * channels * (bits / 8u));
    wr16(32, static_cast<uint16_t>(channels * (bits / 8u)));
    wr16(34, bits);
    std::memcpy(out.data() + 36, "data", 4);
    wr32(40, dataSize);
    return out;
}

} // namespace oge
