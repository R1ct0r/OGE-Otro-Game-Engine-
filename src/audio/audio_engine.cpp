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
    auto it = impl_->voices.find(objectId);
    if (it != impl_->voices.end()) {
        it->second.playing = true;
        it->second.cursorFrame = 0.0;
    }
}

void AudioEngine::Update(Scene& scene, const Camera& listenerCamera, float dt) {
    if (!impl_) return;

    const glm::vec3 listenerPos = listenerCamera.Position();
    const glm::vec3 forward = glm::normalize(listenerCamera.Target() - listenerPos);
    const glm::vec3 right = glm::normalize(glm::cross(forward, Camera::WorldUp));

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
        const bool shouldEmit = obj.audio.playOnTriggerOnly ? voicePlaying : obj.audio.playing;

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
        if (inserted && obj.audio.playOnTriggerOnly) {
            v.playing = false;
        }
        const bool assetChanged = (v.audioAssetId != obj.audio.audioAssetId);
        v.objectId = obj.id;
        v.audioAssetId = obj.audio.audioAssetId;
        v.mode = obj.audio.spatialMode;
        v.loop = obj.audio.loop;
        if (assetChanged) {
            v.cursorFrame = 0.0;
        }
        if (!obj.audio.playOnTriggerOnly) {
            v.playing = obj.audio.playing;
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

} // namespace oge
