#include "scene/oge_format.hpp"

#include "scene/uv_projection.hpp"

#include "character/fbx_importer.hpp"
#include "core/units.hpp"
#include "procgen/asset_kit.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace oge {

namespace {

constexpr std::array<char, 4> kOgeMagic = {'O', 'G', 'E', '1'};
constexpr std::array<char, 16> kOgeSignature = {
    'O', 'T', 'R', 'O', '_', 'G', 'A', 'M', 'E', '_', 'E', 'N', 'G', 'I', 'N', 'E'
};
constexpr uint32_t kFormatVersionV1 = 1;
constexpr uint32_t kFormatVersionV2 = 2;
constexpr uint32_t kFormatVersionV3 = 3;
constexpr uint32_t kFormatVersionV4 = 4;
constexpr uint32_t kFormatVersionV5 = 5; // Full Project Bundle (Scene v4 + OGRE materials/textures + BakedLights + Audio)
constexpr uint32_t kFormatVersionV6 = 6; // v4 Scene + PEGO Water + Interact Trigger + Character/ALS + 3rd Person Camera
constexpr uint32_t kFormatVersionV7 = 7; // v6 + UV Adjust Transform + Camera Culling Toggle/Margin
constexpr uint32_t kFormatVersionV8 = 8; // v7 + Entorno (PS2 Rain & Painted Grass w/ Object Culling) + FEGO Fluids
constexpr uint32_t kFormatVersionV9 = 9; // v8 + Interact Play/Reverse mode + FEGO Flowmap Bake + Follow Character Effector
constexpr uint32_t kFormatVersionV10 = 10; // v9 + Per-object interactsWithFluid opt-in toggle
constexpr uint32_t kFormatVersionV11 = 11; // v10 + Trigger lockedToObject & lockedLocalOffset
constexpr uint32_t kFormatVersionV12 = 12; // v11 + Audio playOncePerTrigger & linkedTriggerId
constexpr uint32_t kFormatVersionV13 = 13; // v12 + BOGE (NVIDIA Blast) destructible data & action list
constexpr uint32_t kFormatVersionV14 = 14; // v13 + OGRE Render Engine PS2 GS/EE/Bloom/Texture/LightBaker settings
constexpr uint32_t kFormatVersionV15 = 15; // v14 + Live .blend sync metadata (linkedBlendPath + fromBlendSource)
constexpr uint32_t kFormatVersionV16 = 16; // v15 + linkedBlendMtimeTicks for offline Blender change detection on project load
constexpr uint32_t kFormatVersionV17 = 17; // v16 + Interact trigger playVideoOnInteract + Multi-material slots & per-face slots
constexpr uint32_t kFormatVersionV18 = 18; // v17 + BogeDestructibleData prebakedDebrisFadeOut option
constexpr uint32_t kFormatVersionV19 = 19; // v18 + GodRayData + NpcCompanionData + TriggerData::animTriggerLoop
constexpr uint32_t kFormatVersionV20 = 20; // v19 + TriggerData::matchTargetShape
constexpr uint32_t kFormatVersionV21 = 21; // v20 + Character SkinnedVertex::uv + submeshes + sourceTexturePath + morphTargets
constexpr uint32_t kFormatVersionV22 = 22; // v21 + OGRE ambient/fog range/real-time shadows + MeshAsset UVs
constexpr uint32_t kFormatVersionV23 = 23; // v22 + ZEGO cloth (ZOZO solver) settings + baked cloth cache
constexpr uint32_t kFormatVersionV24 = 24; // v23 + TriggerData::audioActivation (enter / F key)
constexpr uint32_t kFormatVersionV25 = 25; // v24 + cinematics + UVs made in OGE
constexpr uint32_t kFormatVersionV26 = 26; // v25 + cinematic sounds + static cameras
constexpr uint32_t kFormatVersionV27 = 27; // v26 + cinematic animations that stay as they end
constexpr uint32_t kFormatVersionV28 = 28; // v27 + procedural terrain
constexpr uint32_t kFormatVersionV29 = 29; // v28 + procedural city
constexpr uint32_t kFormatVersionV30 = 30; // v29 + assets from "Bases de Blender"
constexpr uint32_t kFormatVersionV31 = 31; // v30 + animated extras
constexpr uint32_t kFormatVersionV32 = 32; // v31 + objects moved in OGE over their Blender place
constexpr uint32_t kFormatVersionV33 = 33; // v32 + Blender base of Extras Animados
constexpr uint32_t kFormatVersionV34 = 34; // v33 + NOGE render engine settings
constexpr uint32_t kMaxObjectsInScene = 8192;
constexpr uint32_t kMaxAssetsInScene = 65536;
constexpr uint32_t kMaxStringBytes = 4096;

#pragma pack(push, 1)
struct OgeFileHeader {
    char magic[4];
    char signature[16];
    uint32_t formatVersion;
    uint32_t unitSystem;
    float metersPerUnit;
    float gravityZ;
    uint32_t objectCount;
    uint32_t payloadCrc32;
};
#pragma pack(pop)

uint32_t ComputeCrc32(const uint8_t* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            const uint32_t mask = static_cast<uint32_t>(-(static_cast<int32_t>(crc & 1u)));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

std::filesystem::path PathFromUtf8(const std::string& s) {
#ifdef _WIN32
    if (s.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return std::filesystem::path(s);
    std::wstring w(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), len);
    return std::filesystem::path(w);
#else
    return std::filesystem::path(s);
#endif
}

bool HasOgeExtension(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return ext == ".oge";
}

class BinaryWriter {
public:
    void WriteBytes(const void* data, size_t size) {
        const auto* bytes = static_cast<const uint8_t*>(data);
        buffer_.insert(buffer_.end(), bytes, bytes + size);
    }

    template <typename T>
    void WritePod(const T& value) {
        WriteBytes(&value, sizeof(T));
    }

    void WriteVec3(const glm::vec3& v) {
        WritePod(v.x);
        WritePod(v.y);
        WritePod(v.z);
    }

    void WriteQuat(const glm::quat& q) {
        WritePod(q.w);
        WritePod(q.x);
        WritePod(q.y);
        WritePod(q.z);
    }

    void WriteMat4(const glm::mat4& m) {
        WriteBytes(&m[0][0], 16 * sizeof(float));
    }

    void WriteString(const std::string& s) {
        const uint32_t len = static_cast<uint32_t>(std::min<size_t>(s.size(), kMaxStringBytes));
        WritePod(len);
        if (len > 0) {
            WriteBytes(s.data(), len);
        }
    }

    const std::vector<uint8_t>& Data() const { return buffer_; }

private:
    std::vector<uint8_t> buffer_;
};

class BinaryReader {
public:
    BinaryReader(const uint8_t* data, size_t size) : data_(data), size_(size) {}

    size_t Left() const { return size_ - offset_; }

    bool ReadBytes(void* out, size_t size) {
        if (offset_ + size > size_) {
            return false;
        }
        std::memcpy(out, data_ + offset_, size);
        offset_ += size;
        return true;
    }

    template <typename T>
    bool ReadPod(T& out) {
        return ReadBytes(&out, sizeof(T));
    }

    bool ReadVec3(glm::vec3& out) {
        return ReadPod(out.x) && ReadPod(out.y) && ReadPod(out.z);
    }

    bool ReadQuat(glm::quat& out) {
        return ReadPod(out.w) && ReadPod(out.x) && ReadPod(out.y) && ReadPod(out.z);
    }

    bool ReadMat4(glm::mat4& m) {
        return ReadBytes(&m[0][0], 16 * sizeof(float));
    }

    bool ReadString(std::string& out) {
        uint32_t len = 0;
        if (!ReadPod(len) || len > kMaxStringBytes) {
            return false;
        }
        out.resize(len);
        if (len > 0 && !ReadBytes(out.data(), len)) {
            return false;
        }
        return true;
    }

    bool AtEnd() const { return offset_ == size_; }

private:
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    size_t offset_ = 0;
};

void SetError(std::string* outError, const std::string& msg) {
    if (outError) {
        *outError = msg;
    }
}

bool ParseV1Payload(BinaryReader& reader, uint32_t objectCount, Scene& parsed, std::string* outError) {
    parsed.objects.reserve(objectCount);
    for (uint32_t i = 0; i < objectCount; ++i) {
        SceneObject obj;
        uint8_t shapeRaw = 0;
        uint8_t motionRaw = 0;
        uint8_t kinRaw = 0;

        if (!reader.ReadPod(obj.id) ||
            !reader.ReadString(obj.name) ||
            !reader.ReadPod(shapeRaw) ||
            !reader.ReadPod(motionRaw) ||
            !reader.ReadVec3(obj.halfExtents) ||
            !reader.ReadVec3(obj.initialPosition) ||
            !reader.ReadQuat(obj.initialRotation) ||
            !reader.ReadVec3(obj.initialLinearVelocity) ||
            !reader.ReadVec3(obj.initialAngularVelocity) ||
            !reader.ReadVec3(obj.color) ||
            !reader.ReadPod(obj.material.massKg) ||
            !reader.ReadPod(obj.material.friction) ||
            !reader.ReadPod(obj.material.restitution) ||
            !reader.ReadPod(obj.material.linearDamping) ||
            !reader.ReadPod(obj.material.angularDamping) ||
            !reader.ReadPod(kinRaw) ||
            !reader.ReadPod(obj.kinematicSpeed) ||
            !reader.ReadPod(obj.kinematicAmplitude)) {
            SetError(outError, "Registro de objeto corrupto dentro del archivo .oge.");
            return false;
        }

        if (shapeRaw > static_cast<uint8_t>(ShapeType::Cylinder) ||
            motionRaw > static_cast<uint8_t>(MotionType::Kinematic) ||
            kinRaw > static_cast<uint8_t>(KinematicBehavior::OscillateZ)) {
            SetError(outError, "Tipo de objeto o fisica desconocido en el archivo .oge.");
            return false;
        }

        obj.shape = static_cast<ShapeType>(shapeRaw);
        obj.motion = static_cast<MotionType>(motionRaw);
        obj.kinematicBehavior = static_cast<KinematicBehavior>(kinRaw);
        obj.physicsEnabled = true;

        obj.halfExtents = metric::SanitizeBoxHalfExtents(obj.halfExtents);
        obj.material.massKg = metric::SanitizeMassKg(obj.material.massKg);
        obj.material.friction = metric::SanitizeFriction(obj.material.friction);
        obj.material.restitution = metric::SanitizeRestitution(obj.material.restitution);
        obj.initialRotation = glm::normalize(obj.initialRotation);
        obj.initialColor = obj.color;
        obj.localPosition = obj.initialPosition;
        obj.localRotation = obj.initialRotation;
        obj.position = obj.initialPosition;
        obj.rotation = obj.initialRotation;
        obj.InferPegoTypeFromLegacy();

        parsed.objects.push_back(std::move(obj));
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// v25: UVs made in OGE, cinematic trigger boxes and cinematics
// ---------------------------------------------------------------------------------------------
void WriteCinematicClips(BinaryWriter& w, const CinematicClipSet& set) {
    const uint32_t bones = static_cast<uint32_t>(set.boneNames.size());
    w.WritePod(bones);
    for (uint32_t b = 0; b < bones; ++b) {
        w.WriteString(set.boneNames[b]);
        w.WritePod(b < set.boneParents.size() ? set.boneParents[b] : int32_t{-1});
    }
    w.WritePod(static_cast<uint32_t>(set.clips.size()));
    for (const auto& c : set.clips) {
        w.WriteString(c.name);
        w.WritePod(static_cast<uint8_t>(c.role));
        w.WritePod(c.fps);
        const bool valid = c.frameCount > 0 && c.boneCount == static_cast<int32_t>(bones) &&
                           c.samples.size() == static_cast<size_t>(c.frameCount) * bones;
        const int32_t frames = valid ? c.frameCount : 0;
        w.WritePod(frames);
        if (frames == 0) continue;
        for (uint32_t b = 0; b < bones; ++b) w.WritePod(static_cast<uint8_t>(c.samples[b].hasTrack ? 1 : 0));
        for (size_t i = 0; i < c.samples.size(); ++i) {
            const size_t b = i % bones;
            // Only root bones translate; the rest keep their rest offset, so rotation is enough
            if (b >= set.boneParents.size() || set.boneParents[b] < 0) w.WriteVec3(c.samples[i].localPos);
            const glm::quat q = glm::normalize(c.samples[i].localRot);
            const int16_t packed[4] = {
                static_cast<int16_t>(std::lround(std::clamp(q.w, -1.0f, 1.0f) * 32767.0f)),
                static_cast<int16_t>(std::lround(std::clamp(q.x, -1.0f, 1.0f) * 32767.0f)),
                static_cast<int16_t>(std::lround(std::clamp(q.y, -1.0f, 1.0f) * 32767.0f)),
                static_cast<int16_t>(std::lround(std::clamp(q.z, -1.0f, 1.0f) * 32767.0f))};
            w.WriteBytes(packed, sizeof(packed));
        }
    }
}

bool ReadCinematicClips(BinaryReader& r, CinematicClipSet& set) {
    uint32_t bones = 0, clips = 0;
    if (!r.ReadPod(bones) || bones > 512) return false;
    set.boneNames.resize(bones);
    set.boneParents.resize(bones);
    for (uint32_t b = 0; b < bones; ++b) {
        if (!r.ReadString(set.boneNames[b]) || !r.ReadPod(set.boneParents[b])) return false;
    }
    if (!r.ReadPod(clips) || clips > 512) return false;
    set.clips.resize(clips);
    uint32_t nextId = 1;
    for (auto& c : set.clips) {
        uint8_t role = 0;
        c.id = nextId++;
        if (!r.ReadString(c.name) || !r.ReadPod(role) || !r.ReadPod(c.fps) || !r.ReadPod(c.frameCount) ||
            c.frameCount < 0 || c.frameCount > 200000) {
            return false;
        }
        c.role = static_cast<CharacterAnimRole>(role);
        c.boneCount = static_cast<int32_t>(bones);
        if (c.frameCount == 0) continue;
        std::vector<uint8_t> tracks(bones);
        if (!r.ReadBytes(tracks.data(), tracks.size())) return false;
        const size_t total = static_cast<size_t>(c.frameCount) * bones;
        if (total > 20000000) return false;
        c.samples.resize(total);
        for (size_t i = 0; i < total; ++i) {
            const size_t b = i % bones;
            auto& s = c.samples[i];
            s.hasTrack = tracks[b] != 0;
            if (set.boneParents[b] < 0 && !r.ReadVec3(s.localPos)) return false;
            int16_t packed[4] = {};
            if (!r.ReadBytes(packed, sizeof(packed))) return false;
            const glm::quat q(packed[0] / 32767.0f, packed[1] / 32767.0f, packed[2] / 32767.0f, packed[3] / 32767.0f);
            s.localRot = (glm::dot(q, q) > 1e-6f) ? glm::normalize(q) : glm::quat(1, 0, 0, 0);
        }
    }
    return true;
}

void WriteV25Block(BinaryWriter& w, const Scene& scene) {
    w.WritePod(static_cast<uint32_t>(scene.meshAssets.size()));
    for (const auto& a : scene.meshAssets) w.WritePod(static_cast<uint8_t>(a.cubeProjectedUvs ? 1 : 0));
    for (const auto& o : scene.objects) {
        w.WritePod(o.trigger.cinematicNumber);
        w.WritePod(static_cast<uint8_t>(o.trigger.cinematicOnce ? 1 : 0));
    }
    w.WritePod(scene.startCinematicNumber);
    w.WritePod(static_cast<uint32_t>(scene.cinematics.size()));
    for (const auto& c : scene.cinematics) {
        w.WritePod(c.number);
        w.WritePod(static_cast<uint8_t>(c.mode));
        w.WritePod(c.fps);
        w.WritePod(c.lengthFrames);
        w.WritePod(static_cast<uint32_t>(c.cameraKeys.size()));
        for (const auto& k : c.cameraKeys) {
            w.WritePod(k.frame);
            w.WriteVec3(k.position);
            w.WritePod(k.yaw);
            w.WritePod(k.pitch);
            w.WritePod(k.distance);
        }
        w.WritePod(static_cast<uint32_t>(c.poseKeys.size()));
        for (const auto& k : c.poseKeys) {
            w.WritePod(k.frame);
            w.WriteVec3(k.position);
            w.WritePod(k.yaw);
            const uint32_t n = static_cast<uint32_t>(std::min(k.bonePos.size(), k.boneRot.size()));
            w.WritePod(n);
            for (uint32_t i = 0; i < n; ++i) {
                w.WriteVec3(k.bonePos[i]);
                w.WriteQuat(k.boneRot[i]);
            }
        }
        w.WritePod(static_cast<uint32_t>(c.actions.size()));
        for (const auto& a : c.actions) {
            w.WritePod(a.clip);
            w.WriteVec3(a.position);
            w.WritePod(a.yaw);
            w.WritePod(a.durationFrames);
            w.WritePod(a.travelClip);
            w.WritePod(a.startFrame);
            w.WritePod(a.travelStartFrame);
            w.WriteString(a.travelSummary);
            w.WritePod(static_cast<uint8_t>(a.travelBlocked ? 1 : 0));
        }
        w.WritePod(static_cast<uint32_t>(c.spans.size()));
        for (const auto& s : c.spans) {
            w.WritePod(s.clip);
            w.WritePod(static_cast<uint8_t>(s.timing));
            w.WritePod(s.startFrame);
            w.WritePod(s.endFrame);
            w.WritePod(s.blendFrames);
            w.WritePod(s.metersPerSecond);
            w.WritePod(s.clipIn);
            w.WritePod(s.clipOut);
            w.WritePod(s.distanceOffset);
            w.WritePod(static_cast<uint8_t>(s.stripRootMotion ? 1 : 0));
        }
        w.WritePod(static_cast<uint32_t>(c.rootKeys.size()));
        for (const auto& k : c.rootKeys) {
            w.WritePod(k.frame);
            w.WriteVec3(k.position);
            w.WritePod(k.yaw);
            w.WritePod(k.distance);
        }
        w.WritePod(static_cast<uint32_t>(c.meshAnims.size()));
        for (const auto& m : c.meshAnims) {
            w.WritePod(m.objectId);
            w.WriteString(m.objectName);
            w.WritePod(m.shiftFrames);
        }
        w.WritePod(static_cast<uint8_t>(c.clipSet ? 1 : 0));
        if (c.clipSet) WriteCinematicClips(w, *c.clipSet);
    }
}

bool ReadV25Block(BinaryReader& r, Scene& scene) {
    uint32_t n = 0;
    uint8_t b = 0;
    if (!r.ReadPod(n) || n != scene.meshAssets.size()) return false;
    for (auto& a : scene.meshAssets) {
        if (!r.ReadPod(b)) return false;
        a.cubeProjectedUvs = (b != 0);
    }
    for (auto& o : scene.objects) {
        if (!r.ReadPod(o.trigger.cinematicNumber) || !r.ReadPod(b)) return false;
        o.trigger.cinematicOnce = (b != 0);
    }
    if (!r.ReadPod(scene.startCinematicNumber) || !r.ReadPod(n) || n > 4096) return false;
    scene.cinematics.resize(n);
    auto readCount = [&](uint32_t& out) { return r.ReadPod(out) && out <= 1000000; };
    for (auto& c : scene.cinematics) {
        uint32_t k = 0;
        if (!r.ReadPod(c.number) || !r.ReadPod(b) || !r.ReadPod(c.fps) || !r.ReadPod(c.lengthFrames)) return false;
        c.mode = (b == 1) ? CinematicMode::SemiAuto : CinematicMode::Manual;
        if (!readCount(k)) return false;
        for (uint32_t i = 0; i < k; ++i) {
            CinematicCameraKey key;
            if (!r.ReadPod(key.frame) || !r.ReadVec3(key.position) || !r.ReadPod(key.yaw) || !r.ReadPod(key.pitch) ||
                !r.ReadPod(key.distance)) {
                return false;
            }
            c.cameraKeys.push_back(key);
        }
        if (!readCount(k)) return false;
        for (uint32_t i = 0; i < k; ++i) {
            CinematicPoseKey key;
            uint32_t bones = 0;
            if (!r.ReadPod(key.frame) || !r.ReadVec3(key.position) || !r.ReadPod(key.yaw) || !r.ReadPod(bones) || bones > 512) return false;
            key.bonePos.resize(bones);
            key.boneRot.resize(bones);
            for (uint32_t j = 0; j < bones; ++j) {
                if (!r.ReadVec3(key.bonePos[j]) || !r.ReadQuat(key.boneRot[j])) return false;
            }
            c.poseKeys.push_back(std::move(key));
        }
        if (!readCount(k)) return false;
        for (uint32_t i = 0; i < k; ++i) {
            CinematicAction a;
            if (!r.ReadPod(a.clip) || !r.ReadVec3(a.position) || !r.ReadPod(a.yaw) || !r.ReadPod(a.durationFrames) ||
                !r.ReadPod(a.travelClip) || !r.ReadPod(a.startFrame) || !r.ReadPod(a.travelStartFrame) ||
                !r.ReadString(a.travelSummary) || !r.ReadPod(b)) {
                return false;
            }
            a.travelBlocked = (b != 0);
            c.actions.push_back(std::move(a));
        }
        if (!readCount(k)) return false;
        for (uint32_t i = 0; i < k; ++i) {
            CinematicSpan s;
            uint8_t strip = 1;
            if (!r.ReadPod(s.clip) || !r.ReadPod(b) || !r.ReadPod(s.startFrame) || !r.ReadPod(s.endFrame) ||
                !r.ReadPod(s.blendFrames) || !r.ReadPod(s.metersPerSecond) || !r.ReadPod(s.clipIn) ||
                !r.ReadPod(s.clipOut) || !r.ReadPod(s.distanceOffset) || !r.ReadPod(strip)) {
                return false;
            }
            s.timing = static_cast<CinematicSpanTiming>(std::min<uint8_t>(b, 2));
            s.stripRootMotion = (strip != 0);
            c.spans.push_back(s);
        }
        if (!readCount(k)) return false;
        for (uint32_t i = 0; i < k; ++i) {
            CinematicRootKey key;
            if (!r.ReadPod(key.frame) || !r.ReadVec3(key.position) || !r.ReadPod(key.yaw) || !r.ReadPod(key.distance)) return false;
            c.rootKeys.push_back(key);
        }
        if (!readCount(k)) return false;
        for (uint32_t i = 0; i < k; ++i) {
            CinematicMeshAnim m;
            if (!r.ReadPod(m.objectId) || !r.ReadString(m.objectName) || !r.ReadPod(m.shiftFrames)) return false;
            c.meshAnims.push_back(std::move(m));
        }
        if (!r.ReadPod(b)) return false;
        if (b != 0) {
            auto set = std::make_shared<CinematicClipSet>();
            if (!ReadCinematicClips(r, *set)) return false;
            c.clipSet = std::move(set);
        }
    }
    return true;
}

// v26: cinematic sounds and static cameras
void WriteV26Block(BinaryWriter& w, const Scene& scene) {
    for (const auto& c : scene.cinematics) {
        for (const auto& k : c.cameraKeys) w.WritePod(static_cast<uint8_t>((k.still ? 1 : 0) | (k.cut ? 2 : 0)));
        w.WritePod(static_cast<uint32_t>(c.sounds.size()));
        for (const auto& s : c.sounds) {
            w.WritePod(s.objectId);
            w.WriteString(s.objectName);
            w.WritePod(s.startFrame);
            w.WritePod(static_cast<uint8_t>(s.mode));
        }
    }
}

/// Every parameter in 4 bytes, preceded by how many there are (newer parameters go at the end).
template <typename Visit>
void WriteParameters(BinaryWriter& w, Visit&& visit) {
    uint32_t count = 0;
    visit([&](const auto&) { ++count; });
    w.WritePod(count);
    visit([&](const auto& v) {
        if constexpr (std::is_same_v<std::decay_t<decltype(v)>, float>) w.WritePod(v);
        else w.WritePod(static_cast<int32_t>(v));
    });
}

void WriteV28Block(BinaryWriter& w, const Scene& scene) {
    WriteParameters(w, [&](auto&& f) { VisitTerrainSettings(scene.terrain, f); });
}

void WriteV29Block(BinaryWriter& w, const Scene& scene) {
    WriteParameters(w, [&](auto&& f) { VisitCitySettings(scene.city, f); });
}

template <typename Visit>
bool ReadParameters(BinaryReader& r, Visit&& visit) {
    uint32_t count = 0, i = 0;
    if (!r.ReadPod(count) || count > 1024) return false;
    bool ok = true;
    visit([&](auto& v) {
        if (i++ >= count || !ok) return;
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, float>) {
            ok = r.ReadPod(v);
        } else {
            int32_t raw = 0;
            ok = r.ReadPod(raw);
            if constexpr (std::is_same_v<T, bool>) v = raw != 0;
            else v = raw;
        }
    });
    return ok;
}

bool ReadV28Block(BinaryReader& r, Scene& scene) {
    const bool ok = ReadParameters(r, [&](auto&& f) { VisitTerrainSettings(scene.terrain, f); });
    if (ok) ClampTerrainSettings(scene.terrain);
    return ok;
}

bool ReadV29Block(BinaryReader& r, Scene& scene) {
    const bool ok = ReadParameters(r, [&](auto&& f) { VisitCitySettings(scene.city, f); });
    if (ok) ClampCitySettings(scene.city);
    return ok;
}

void WriteV31Block(BinaryWriter& w, const Scene& scene) {
    w.WritePod(static_cast<uint32_t>(scene.animExtras.size()));
    for (const auto& e : scene.animExtras) {
        w.WritePod(e.assetId);
        w.WritePod(e.clipId);
        w.WriteString(e.clipName);
        WriteParameters(w, [&](auto&& f) { VisitExtraSettings(e.s, f); });
    }
}

bool ReadV31Block(BinaryReader& r, Scene& scene) {
    uint32_t n = 0;
    if (!r.ReadPod(n) || n > kMaxObjectsInScene) return false;
    for (uint32_t i = 0; i < n; ++i) {
        AnimExtra e;
        if (!r.ReadPod(e.assetId) || !r.ReadPod(e.clipId) || !r.ReadString(e.clipName) ||
            !ReadParameters(r, [&](auto&& f) { VisitExtraSettings(e.s, f); })) return false;
        ClampExtraSettings(e.s);
        scene.animExtras.push_back(std::move(e));
    }
    return true;
}

void WriteV34Block(BinaryWriter& w, const Scene& scene) {
    WriteParameters(w, [&](auto&& f) { VisitNogeSettings(scene.noge, f); });
}

bool ReadV34Block(BinaryReader& r, Scene& scene) {
    if (!ReadParameters(r, [&](auto&& f) { VisitNogeSettings(scene.noge, f); })) return false;
    ClampNogeSettings(scene.noge);
    return true;
}

void WriteV33Block(BinaryWriter& w, const Scene& scene) {
    const auto& b = scene.extrasBase;
    w.WritePod(static_cast<uint8_t>(b ? 1 : 0));
    if (!b) return;
    w.WritePod(b->stamp);
    w.WritePod(static_cast<uint32_t>(b->bytes.size()));
    w.WriteBytes(b->bytes.data(), b->bytes.size());
    w.WritePod(static_cast<uint32_t>(b->keys.size()));
    for (const auto& k : b->keys) w.WriteString(k);
}

bool ReadV33Block(BinaryReader& r, Scene& scene) {
    uint8_t has = 0;
    if (!r.ReadPod(has)) return false;
    if (!has) return true;
    auto base = std::make_shared<AssetBase>();
    uint32_t n = 0, keys = 0;
    if (!r.ReadPod(base->stamp) || !r.ReadPod(n) || n > r.Left()) return false;
    base->bytes.resize(n);
    if (!r.ReadBytes(base->bytes.data(), n) || !r.ReadPod(keys) || keys > 4096) return false;
    for (uint32_t i = 0; i < keys; ++i) {
        std::string k;
        if (!r.ReadString(k)) return false;
        base->keys.push_back(std::move(k));
    }
    scene.extrasBase = base;
    return true;
}

void WriteV32Block(BinaryWriter& w, const Scene& scene) {
    uint32_t n = 0;
    for (const auto& o : scene.objects) n += o.ogeMoved ? 1u : 0u;
    w.WritePod(n);
    for (const auto& o : scene.objects) {
        if (!o.ogeMoved) continue;
        w.WritePod(o.id);
        w.WritePod(o.ogeMovePos);
        w.WritePod(o.ogeMoveRot);
        w.WritePod(o.ogeMoveScale);
        w.WritePod(static_cast<uint8_t>(o.ogeMoveBaked ? 1 : 0));
    }
}

bool ReadV32Block(BinaryReader& r, Scene& scene) {
    uint32_t n = 0;
    if (!r.ReadPod(n) || n > kMaxObjectsInScene) return false;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t id = 0;
        glm::vec3 p(0.0f), s(1.0f);
        glm::quat q(1.0f, 0.0f, 0.0f, 0.0f);
        uint8_t baked = 0;
        if (!r.ReadPod(id) || !r.ReadPod(p) || !r.ReadPod(q) || !r.ReadPod(s) || !r.ReadPod(baked)) return false;
        if (SceneObject* o = scene.FindById(id)) {
            const bool sane = std::isfinite(p.x + p.y + p.z + q.w + q.x + q.y + q.z + s.x + s.y + s.z) && glm::length(q) > 0.5f;
            if (!sane) continue;
            o->ogeMoved = true;
            o->ogeMoveBaked = baked != 0;
            o->ogeMovePos = p;
            o->ogeMoveRot = glm::normalize(q);
            o->ogeMoveScale = glm::clamp(s, glm::vec3(0.001f), glm::vec3(1000.0f));
        }
    }
    return true;
}

bool ReadV26Block(BinaryReader& r, Scene& scene) {
    for (auto& c : scene.cinematics) {
        uint8_t b = 0;
        for (auto& k : c.cameraKeys) {
            if (!r.ReadPod(b)) return false;
            k.still = (b & 1) != 0;
            k.cut = (b & 2) != 0;
        }
        uint32_t n = 0;
        if (!r.ReadPod(n) || n > kMaxObjectsInScene) return false;
        for (uint32_t i = 0; i < n; ++i) {
            CinematicSound s;
            if (!r.ReadPod(s.objectId) || !r.ReadString(s.objectName) || !r.ReadPod(s.startFrame) || !r.ReadPod(b)) return false;
            s.mode = (b == 1) ? CinematicSoundMode::InGame : CinematicSoundMode::Once;
            c.sounds.push_back(std::move(s));
        }
    }
    return true;
}

bool ParseV2OrV3Payload(
    BinaryReader& reader,
    uint32_t objectCount,
    uint32_t version,
    Scene& parsed,
    std::string* outError
) {
    if (!reader.ReadPod(parsed.timeline.frameStart) ||
        !reader.ReadPod(parsed.timeline.frameEnd) ||
        !reader.ReadPod(parsed.timeline.currentFrame) ||
        !reader.ReadPod(parsed.timeline.fps)) {
        SetError(outError, "Datos de linea de tiempo .oge invalidos.");
        return false;
    }

    if (version >= kFormatVersionV4) {
        uint8_t simActiveRaw = 1;
        if (!reader.ReadPod(parsed.pegoGlobal.gravityZ) ||
            !reader.ReadPod(simActiveRaw) ||
            !reader.ReadPod(parsed.pegoGlobal.solverSubsteps)) {
            SetError(outError, "Datos globales PEGO .oge v4 invalidos.");
            return false;
        }
        parsed.pegoGlobal.simulationActive = (simActiveRaw != 0);
        parsed.pegoGlobal.solverSubsteps = std::clamp(parsed.pegoGlobal.solverSubsteps, 1, 8);
    }

    uint32_t assetCount = 0;
    if (!reader.ReadPod(assetCount) || assetCount > kMaxAssetsInScene) {
        SetError(outError, "Tabla de mallas .oge invalida.");
        return false;
    }

    parsed.meshAssets.resize(assetCount);
    for (uint32_t a = 0; a < assetCount; ++a) {
        auto& asset = parsed.meshAssets[a];
        uint32_t vertCount = 0;
        uint32_t segCount = 0;
        uint32_t pathCount = 0;
        uint8_t closedRaw = 0;
        if (!reader.ReadPod(asset.id) ||
            !reader.ReadPod(vertCount) ||
            !reader.ReadPod(segCount) ||
            !reader.ReadPod(pathCount) ||
            !reader.ReadPod(closedRaw) ||
            !reader.ReadVec3(asset.boundsMin) ||
            !reader.ReadVec3(asset.boundsMax)) {
            SetError(outError, "Cabecera de malla .oge invalida.");
            return false;
        }
        asset.curveClosed = (closedRaw != 0);
        asset.vertices.resize(vertCount);
        if (vertCount > 0 && !reader.ReadBytes(asset.vertices.data(), vertCount * sizeof(MeshVertex))) {
            return false;
        }
        asset.curveSegments.resize(segCount);
        if (segCount > 0 && !reader.ReadBytes(asset.curveSegments.data(), segCount * sizeof(glm::vec3))) {
            return false;
        }
        asset.curvePath.resize(pathCount);
        if (pathCount > 0 && !reader.ReadBytes(asset.curvePath.data(), pathCount * sizeof(glm::vec3))) {
            return false;
        }
    }

    parsed.objects.reserve(objectCount);
    for (uint32_t i = 0; i < objectCount; ++i) {
        SceneObject obj;
        uint8_t shapeRaw = 0;
        uint8_t motionRaw = 0;
        uint8_t physRaw = 0;
        uint8_t hasQuatRaw = 0;
        uint8_t kinRaw = 0;

        if (!reader.ReadPod(obj.id) ||
            !reader.ReadPod(obj.parentId) ||
            !reader.ReadString(obj.name) ||
            !reader.ReadPod(shapeRaw) ||
            !reader.ReadPod(motionRaw) ||
            !reader.ReadPod(physRaw) ||
            !reader.ReadVec3(obj.halfExtents) ||
            !reader.ReadPod(obj.meshAssetId) ||
            !reader.ReadMat4(obj.parentInverse) ||
            !reader.ReadVec3(obj.localPosition) ||
            !reader.ReadVec3(obj.localEulerXYZ) ||
            !reader.ReadQuat(obj.localRotation) ||
            !reader.ReadVec3(obj.localScale) ||
            !reader.ReadPod(hasQuatRaw) ||
            !reader.ReadVec3(obj.initialPosition) ||
            !reader.ReadQuat(obj.initialRotation) ||
            !reader.ReadVec3(obj.initialLinearVelocity) ||
            !reader.ReadVec3(obj.initialAngularVelocity) ||
            !reader.ReadVec3(obj.scale) ||
            !reader.ReadVec3(obj.initialColor) ||
            !reader.ReadPod(obj.pathDuration) ||
            !reader.ReadPod(obj.initialPathEvalTime) ||
            !reader.ReadPod(obj.material.massKg) ||
            !reader.ReadPod(obj.material.friction) ||
            !reader.ReadPod(obj.material.restitution) ||
            !reader.ReadPod(obj.material.linearDamping) ||
            !reader.ReadPod(obj.material.angularDamping) ||
            !reader.ReadPod(kinRaw) ||
            !reader.ReadPod(obj.kinematicSpeed) ||
            !reader.ReadPod(obj.kinematicAmplitude)) {
            SetError(outError, "Registro de objeto .oge v2 corrupto.");
            return false;
        }

        if (shapeRaw > static_cast<uint8_t>(ShapeType::Npc) ||
            motionRaw > static_cast<uint8_t>(MotionType::Kinematic) ||
            kinRaw > static_cast<uint8_t>(KinematicBehavior::OscillateZ)) {
            SetError(outError, "Tipo de objeto desconocido en el archivo .oge.");
            return false;
        }

        obj.shape = static_cast<ShapeType>(shapeRaw);
        obj.motion = static_cast<MotionType>(motionRaw);
        obj.physicsEnabled = (physRaw != 0);
        obj.hasQuaternionChannels = (hasQuatRaw != 0);
        obj.kinematicBehavior = static_cast<KinematicBehavior>(kinRaw);
        obj.color = obj.initialColor;
        obj.pathEvalTime = obj.initialPathEvalTime;
        obj.position = obj.initialPosition;
        obj.rotation = glm::normalize(obj.initialRotation);
        obj.materialId = (obj.id > 0) ? obj.id : 1;

        if (obj.shape <= ShapeType::Cylinder) {
            obj.halfExtents = metric::SanitizeBoxHalfExtents(obj.halfExtents);
        }
        obj.material.massKg = metric::SanitizeMassKg(obj.material.massKg);
        obj.material.friction = metric::SanitizeFriction(obj.material.friction);
        obj.material.restitution = metric::SanitizeRestitution(obj.material.restitution);

        // Instance frames
        uint32_t iframeCount = 0;
        if (!reader.ReadPod(iframeCount)) return false;
        obj.instanceFrames.resize(iframeCount);
        for (uint32_t f = 0; f < iframeCount; ++f) {
            uint32_t matCount = 0;
            if (!reader.ReadPod(obj.instanceFrames[f].frame) ||
                !reader.ReadPod(obj.instanceFrames[f].prototypeAssetId) ||
                !reader.ReadPod(matCount)) {
                return false;
            }
            obj.instanceFrames[f].transforms.resize(matCount);
            if (matCount > 0 && !reader.ReadBytes(obj.instanceFrames[f].transforms.data(), matCount * sizeof(glm::mat4))) {
                return false;
            }
        }

        // Mesh frames
        uint32_t mframeCount = 0;
        if (!reader.ReadPod(mframeCount)) return false;
        obj.meshFrames.resize(mframeCount);
        for (uint32_t f = 0; f < mframeCount; ++f) {
            if (!reader.ReadPod(obj.meshFrames[f].frame) || !reader.ReadPod(obj.meshFrames[f].meshAssetId)) {
                return false;
            }
        }

        // Animation channels
        uint32_t animCount = 0;
        if (!reader.ReadPod(animCount)) return false;
        obj.animationChannels.resize(animCount);
        for (uint32_t a = 0; a < animCount; ++a) {
            uint8_t propRaw = 0;
            int32_t arrIdx = 0;
            uint32_t kpCount = 0;
            if (!reader.ReadPod(propRaw) || !reader.ReadPod(arrIdx) || !reader.ReadPod(kpCount)) return false;
            auto& ch = obj.animationChannels[a];
            ch.property = static_cast<AnimTargetProperty>(propRaw);
            ch.arrayIndex = arrIdx;
            ch.keyframes.resize(kpCount);
            for (uint32_t k = 0; k < kpCount; ++k) {
                uint8_t interpRaw = 0;
                auto& kp = ch.keyframes[k];
                if (!reader.ReadPod(kp.frame) ||
                    !reader.ReadPod(kp.value) ||
                    !reader.ReadPod(interpRaw) ||
                    !reader.ReadPod(kp.handleLeft.x) ||
                    !reader.ReadPod(kp.handleLeft.y) ||
                    !reader.ReadPod(kp.handleRight.x) ||
                    !reader.ReadPod(kp.handleRight.y)) {
                    return false;
                }
                kp.interpolation = static_cast<KeyframeInterpolation>(interpRaw);
            }
        }

        // Drivers
        uint32_t drvCount = 0;
        if (!reader.ReadPod(drvCount)) return false;
        obj.drivers.resize(drvCount);
        for (uint32_t d = 0; d < drvCount; ++d) {
            uint8_t propRaw = 0;
            int32_t arrIdx = 0;
            if (!reader.ReadPod(propRaw) || !reader.ReadPod(arrIdx) || !reader.ReadString(obj.drivers[d].expression)) {
                return false;
            }
            obj.drivers[d].property = static_cast<AnimTargetProperty>(propRaw);
            obj.drivers[d].arrayIndex = arrIdx;
        }

        // Constraints
        uint32_t conCount = 0;
        if (!reader.ReadPod(conCount)) return false;
        obj.constraints.resize(conCount);
        for (uint32_t c = 0; c < conCount; ++c) {
            auto& con = obj.constraints[c];
            uint8_t ctypeRaw = 0;
            uint8_t useAx[3]{}, invAx[3]{}, useOff = 0, trkAx = 0, upAx = 0;
            uint8_t uMin[3]{}, uMax[3]{}, fixedLoc = 0, followOri = 0;

            if (!reader.ReadPod(ctypeRaw) ||
                !reader.ReadPod(con.targetId) ||
                !reader.ReadPod(con.influence) ||
                !reader.ReadBytes(useAx, 3) ||
                !reader.ReadBytes(invAx, 3) ||
                !reader.ReadPod(useOff) ||
                !reader.ReadPod(trkAx) ||
                !reader.ReadPod(upAx) ||
                !reader.ReadBytes(uMin, 3) ||
                !reader.ReadBytes(uMax, 3) ||
                !reader.ReadVec3(con.minVal) ||
                !reader.ReadVec3(con.maxVal) ||
                !reader.ReadPod(con.pathOffsetFactor) ||
                !reader.ReadPod(con.pathOffsetFrames) ||
                !reader.ReadPod(fixedLoc) ||
                !reader.ReadPod(followOri) ||
                !reader.ReadMat4(con.childOfInverse)) {
                return false;
            }
            con.type = static_cast<ConstraintType>(ctypeRaw);
            for (int ax = 0; ax < 3; ++ax) {
                con.useAxis[ax] = (useAx[ax] != 0);
                con.invertAxis[ax] = (invAx[ax] != 0);
                con.useMin[ax] = (uMin[ax] != 0);
                con.useMax[ax] = (uMax[ax] != 0);
            }
            con.useOffset = (useOff != 0);
            con.trackAxis = static_cast<AxisDirection>(trkAx);
            con.upAxis = static_cast<AxisDirection>(upAx);
            con.useFixedLocation = (fixedLoc != 0);
            con.followCurveOrientation = (followOri != 0);
        }

        if (version >= kFormatVersionV3) {
            uint8_t lightTypeRaw = 0;
            uint8_t castShadowsRaw = 1;
            if (!reader.ReadPod(obj.materialId) ||
                !reader.ReadPod(lightTypeRaw) ||
                !reader.ReadVec3(obj.light.color) ||
                !reader.ReadPod(obj.light.intensity) ||
                !reader.ReadPod(obj.light.rangeMeters) ||
                !reader.ReadPod(obj.light.spotAngleDeg) ||
                !reader.ReadPod(obj.light.spotBlend) ||
                !reader.ReadPod(obj.light.areaSize) ||
                !reader.ReadPod(castShadowsRaw)) {
                SetError(outError, "Datos de luz .oge v3 corruptos.");
                return false;
            }
            if (lightTypeRaw <= static_cast<uint8_t>(LightType::Area)) {
                obj.light.type = static_cast<LightType>(lightTypeRaw);
            }
            obj.light.castShadows = (castShadowsRaw != 0);
        }

        if (version >= kFormatVersionV4) {
            uint8_t pegoTypeRaw = 0, pegoPresetRaw = 0, colShapeRaw = 0, fixTopRaw = 0;
            uint8_t jTypeRaw = 0, jLimitsRaw = 0, jMotorRaw = 0, trigActRaw = 0;
            uint8_t audModeRaw = 0, audLoopRaw = 1, audPlayRaw = 1, audTrigRaw = 0;
            if (!reader.ReadPod(pegoTypeRaw) ||
                !reader.ReadPod(pegoPresetRaw) ||
                !reader.ReadPod(colShapeRaw) ||
                !reader.ReadPod(obj.material.gravityFactor) ||
                !reader.ReadPod(obj.softBody.pressure) ||
                !reader.ReadPod(obj.softBody.stiffness) ||
                !reader.ReadPod(obj.softBody.damping) ||
                !reader.ReadPod(obj.softBody.friction) ||
                !reader.ReadPod(obj.softBody.vertexRadius) ||
                !reader.ReadPod(obj.softBody.numIterations) ||
                !reader.ReadPod(fixTopRaw) ||
                !reader.ReadPod(jTypeRaw) ||
                !reader.ReadPod(obj.physicsJoint.connectedObjectId) ||
                !reader.ReadPod(obj.physicsJoint.axisIndex) ||
                !reader.ReadVec3(obj.physicsJoint.anchorOffset) ||
                !reader.ReadPod(jLimitsRaw) ||
                !reader.ReadPod(obj.physicsJoint.limitMin) ||
                !reader.ReadPod(obj.physicsJoint.limitMax) ||
                !reader.ReadPod(jMotorRaw) ||
                !reader.ReadPod(obj.physicsJoint.motorTarget) ||
                !reader.ReadPod(obj.physicsJoint.motorMaxForce) ||
                !reader.ReadPod(trigActRaw) ||
                !reader.ReadPod(obj.trigger.strength) ||
                !reader.ReadPod(obj.trigger.targetAudioObjectId) ||
                !reader.ReadPod(audModeRaw) ||
                !reader.ReadString(obj.audio.fileName) ||
                !reader.ReadString(obj.audio.sourcePath) ||
                !reader.ReadPod(obj.audio.audioAssetId) ||
                !reader.ReadPod(obj.audio.volume) ||
                !reader.ReadPod(obj.audio.minDistanceMeters) ||
                !reader.ReadPod(obj.audio.maxDistanceMeters) ||
                !reader.ReadPod(obj.audio.occlusionDamping) ||
                !reader.ReadPod(audLoopRaw) ||
                !reader.ReadPod(audPlayRaw) ||
                !reader.ReadPod(audTrigRaw)) {
                SetError(outError, "Datos PEGO/Audio .oge v4 corruptos.");
                return false;
            }
            obj.pegoType = static_cast<PegoPhysicsType>(pegoTypeRaw);
            obj.pegoPreset = static_cast<PegoPreset>(pegoPresetRaw);
            obj.collisionShape = static_cast<PegoCollisionShape>(colShapeRaw);
            obj.softBody.fixTopEdge = (fixTopRaw != 0);
            obj.physicsJoint.type = static_cast<PhysicsJointType>(jTypeRaw);
            obj.physicsJoint.useLimits = (jLimitsRaw != 0);
            obj.physicsJoint.motorMode = static_cast<JointMotorMode>(jMotorRaw);
            obj.trigger.action = static_cast<TriggerActionType>(trigActRaw);
            obj.audio.spatialMode = static_cast<AudioSpatialMode>(audModeRaw);
            obj.audio.loop = (audLoopRaw != 0);
            obj.audio.playing = (audPlayRaw != 0);
            obj.audio.playOnTriggerOnly = (audTrigRaw != 0);
        } else {
            obj.InferPegoTypeFromLegacy();
        }

        if (version >= kFormatVersionV6) {
            uint8_t togglePlayRaw = 1;
            uint8_t trigInterRaw = 0;
            if (!reader.ReadPod(obj.material.waterBuoyancyScale) ||
                !reader.ReadPod(obj.water.buoyancy) ||
                !reader.ReadPod(obj.water.linearDrag) ||
                !reader.ReadPod(obj.water.angularDrag) ||
                !reader.ReadVec3(obj.water.fluidVelocity) ||
                !reader.ReadPod(obj.trigger.targetObjectId) ||
                !reader.ReadPod(togglePlayRaw) ||
                !reader.ReadPod(trigInterRaw) ||
                !reader.ReadPod(obj.characterAssetId)) {
                SetError(outError, "Datos v6 de Agua/Personaje corruptos en archivo .oge.");
                return false;
            }
            obj.trigger.togglePlayOnInteract = (togglePlayRaw != 0);
            obj.trigger.triggeredByInteract = (trigInterRaw != 0);
        }

        if (version >= kFormatVersionV7) {
            if (!reader.ReadPod(obj.uvOffset) ||
                !reader.ReadPod(obj.uvScale) ||
                !reader.ReadPod(obj.uvRotationRad)) {
                SetError(outError, "Datos v7 de UV corruptos en archivo .oge.");
                return false;
            }
        }

        if (version >= kFormatVersionV8) {
            uint8_t grassEnRaw = 0, grassObjCullRaw = 1;
            uint32_t maskCount = 0;
            if (!reader.ReadPod(grassEnRaw) ||
                !reader.ReadPod(grassObjCullRaw) ||
                !reader.ReadPod(obj.grass.cullingMarginMeters) ||
                !reader.ReadVec3(obj.grass.measuredDimensionsMeters) ||
                !reader.ReadPod(obj.grass.measuredSurfaceAreaSqM) ||
                !reader.ReadPod(obj.grass.suggestedHeightMeters) ||
                !reader.ReadPod(obj.grass.suggestedDensityPerSqM) ||
                !reader.ReadPod(obj.grass.heightMeters) ||
                !reader.ReadPod(obj.grass.bladeWidthMeters) ||
                !reader.ReadPod(obj.grass.densityPerSqM) ||
                !reader.ReadPod(obj.grass.windStrength) ||
                !reader.ReadPod(obj.grass.windSpeed) ||
                !reader.ReadPod(obj.grass.brushRadiusMeters) ||
                !reader.ReadVec3(obj.grass.baseColor) ||
                !reader.ReadVec3(obj.grass.tipColor) ||
                !reader.ReadPod(obj.grass.boundsMinXY) ||
                !reader.ReadPod(obj.grass.boundsMaxXY) ||
                !reader.ReadPod(maskCount) ||
                maskCount > 65536u) {
                SetError(outError, "Datos v8 de Pasto corruptos en archivo .oge.");
                return false;
            }
            obj.grass.enabled = (grassEnRaw != 0);
            obj.grass.objectCullingEnabled = (grassObjCullRaw != 0);
            obj.grass.paintMask.resize(maskCount);
            if (maskCount > 0 && !reader.ReadBytes(obj.grass.paintMask.data(), maskCount * sizeof(float))) {
                SetError(outError, "Mascara de pintado de Pasto v8 corrupta.");
                return false;
            }
            obj.grass.rebuildDirty = true;

            uint8_t roleRaw = 0, presetRaw = 0, fillS = 1, fillB = 1, splashEn = 1;
            if (!reader.ReadPod(roleRaw) ||
                !reader.ReadPod(presetRaw) ||
                !reader.ReadPod(obj.fluid.targetContainerId) ||
                !reader.ReadPod(obj.fluid.sizeX) ||
                !reader.ReadPod(obj.fluid.sizeY) ||
                !reader.ReadPod(obj.fluid.maxDepth) ||
                !reader.ReadPod(obj.fluid.ps2Resolution) ||
                !reader.ReadPod(obj.fluid.timeScale) ||
                !reader.ReadPod(obj.fluid.flowSpeed) ||
                !reader.ReadPod(obj.fluid.damping) ||
                !reader.ReadPod(obj.fluid.velocitySmooth) ||
                !reader.ReadPod(obj.fluid.foamRate) ||
                !reader.ReadPod(obj.fluid.foamDissolveSpeed) ||
                !reader.ReadPod(obj.fluid.waveNoiseAmp) ||
                !reader.ReadPod(fillS) ||
                !reader.ReadPod(fillB) ||
                !reader.ReadVec3(obj.fluid.deepColor) ||
                !reader.ReadVec3(obj.fluid.shallowColor) ||
                !reader.ReadVec3(obj.fluid.foamColor) ||
                !reader.ReadPod(obj.fluid.alpha) ||
                !reader.ReadPod(obj.fluid.emissiveBoost) ||
                !reader.ReadPod(splashEn) ||
                !reader.ReadPod(obj.fluid.splashRate) ||
                !reader.ReadPod(obj.fluid.splashScale) ||
                !reader.ReadPod(obj.fluid.splashVelocityScale) ||
                !reader.ReadPod(obj.fluid.emitRateMetersPerSec) ||
                !reader.ReadVec3(obj.fluid.inflowVelocity) ||
                !reader.ReadPod(obj.fluid.effectorStrength)) {
                SetError(outError, "Datos v8 de FEGO corruptos en archivo .oge.");
                return false;
            }
            obj.fluid.role = static_cast<FegoFluidRole>(roleRaw);
            obj.fluid.preset = static_cast<FegoPs2Preset>(presetRaw);
            obj.fluid.fillSides = (fillS != 0);
            obj.fluid.fillBottom = (fillB != 0);
            obj.fluid.enableSplashes = (splashEn != 0);
        }

        if (version >= kFormatVersionV9) {
            uint8_t interModeRaw = 0, followCharRaw = 0, bakedRaw = 0;
            uint32_t flowCellCount = 0;
            if (!reader.ReadPod(interModeRaw) ||
                !reader.ReadPod(followCharRaw) ||
                !reader.ReadPod(bakedRaw) ||
                !reader.ReadPod(obj.fluid.flowmapNx) ||
                !reader.ReadPod(obj.fluid.flowmapNy) ||
                !reader.ReadPod(obj.fluid.flowmapCellW) ||
                !reader.ReadPod(obj.fluid.flowmapCellH) ||
                !reader.ReadPod(obj.fluid.flowmapBaseZ) ||
                !reader.ReadPod(flowCellCount) ||
                flowCellCount > 65536u) {
                SetError(outError, "Datos v9 de Trigger/FEGO Flowmap corruptos en archivo .oge.");
                return false;
            }
            obj.trigger.interactPlayMode = (interModeRaw == 1)
                ? TriggerInteractPlayMode::PlayAndReverse
                : TriggerInteractPlayMode::PlayOnce;
            obj.fluid.followCharacter = (followCharRaw != 0);
            obj.fluid.bakedFlowmap = (bakedRaw != 0);
            if (flowCellCount > 0) {
                obj.fluid.bakedGroundH.resize(flowCellCount);
                obj.fluid.bakedDepth.resize(flowCellCount);
                obj.fluid.bakedVelocity.resize(flowCellCount);
                obj.fluid.bakedFoam.resize(flowCellCount);
                if (!reader.ReadBytes(obj.fluid.bakedGroundH.data(), flowCellCount * sizeof(float)) ||
                    !reader.ReadBytes(obj.fluid.bakedDepth.data(), flowCellCount * sizeof(float)) ||
                    !reader.ReadBytes(obj.fluid.bakedVelocity.data(), flowCellCount * sizeof(glm::vec2)) ||
                    !reader.ReadBytes(obj.fluid.bakedFoam.data(), flowCellCount * sizeof(float))) {
                    SetError(outError, "Buffers v9 de FEGO Flowmap corruptos en archivo .oge.");
                    return false;
                }
            }
        }

        if (version >= kFormatVersionV10) {
            uint8_t interFluidRaw = 0;
            if (!reader.ReadPod(interFluidRaw)) {
                SetError(outError, "Datos v10 de interaccion con fluidos corruptos en archivo .oge.");
                return false;
            }
            obj.interactsWithFluid = (interFluidRaw != 0);
        }

        if (version >= kFormatVersionV11) {
            uint8_t lockedRaw = 0;
            if (!reader.ReadPod(lockedRaw) ||
                !reader.ReadVec3(obj.trigger.lockedLocalOffset)) {
                SetError(outError, "Datos v11 de Fijar Trigger corruptos en archivo .oge.");
                return false;
            }
            obj.trigger.lockedToObject = (lockedRaw != 0);
        }

        if (version >= kFormatVersionV12) {
            uint8_t onceRaw = 1;
            if (!reader.ReadPod(onceRaw) ||
                !reader.ReadPod(obj.audio.linkedTriggerId)) {
                SetError(outError, "Datos v12 de Audio Trigger corruptos en archivo .oge.");
                return false;
            }
            obj.audio.playOncePerTrigger = (onceRaw != 0);
        }

        if (version >= kFormatVersionV13) {
            uint8_t bogeEnRaw = 0, compRaw = 0, anchRaw = 0;
            uint32_t actCount = 0;
            if (!reader.ReadPod(bogeEnRaw) ||
                !reader.ReadPod(compRaw) ||
                !reader.ReadPod(obj.boge.fragmentCount) ||
                !reader.ReadPod(obj.boge.bondStrength) ||
                !reader.ReadPod(obj.boge.impactThreshold) ||
                !reader.ReadPod(obj.boge.damageRadiusMeters) ||
                !reader.ReadPod(obj.boge.scatterImpulse) ||
                !reader.ReadPod(obj.boge.fragmentMassScale) ||
                !reader.ReadPod(anchRaw) ||
                !reader.ReadVec3(obj.boge.interiorColor) ||
                !reader.ReadPod(obj.boge.randomSeed) ||
                !reader.ReadPod(actCount) ||
                actCount > 256) {
                SetError(outError, "Datos v13 de BOGE Destructible corruptos en archivo .oge.");
                return false;
            }
            obj.boge.enabled = (bogeEnRaw != 0);
            obj.boge.complexity = static_cast<BogeComplexityLevel>(std::min<uint8_t>(compRaw, 3));
            obj.boge.supportAnchoredBase = (anchRaw != 0);
            obj.boge.destroyActions.resize(actCount);
            for (uint32_t ai = 0; ai < actCount; ++ai) {
                uint8_t roleRaw = 0;
                if (!reader.ReadPod(roleRaw) ||
                    !reader.ReadPod(obj.boge.destroyActions[ai].clipId) ||
                    !reader.ReadString(obj.boge.destroyActions[ai].displayName)) {
                    SetError(outError, "Acciones v13 de BOGE Destructible corruptas en archivo .oge.");
                    return false;
                }
                obj.boge.destroyActions[ai].role = static_cast<CharacterAnimRole>(roleRaw);
            }
        }

        parsed.objects.push_back(std::move(obj));
    }

    if (version >= kFormatVersionV6) {
        uint8_t camEnabledRaw = 0;
        if (!reader.ReadPod(camEnabledRaw) ||
            !reader.ReadPod(parsed.thirdPersonCamera.distanceMeters) ||
            !reader.ReadPod(parsed.thirdPersonCamera.heightOffsetMeters) ||
            !reader.ReadPod(parsed.thirdPersonCamera.shoulderOffsetMeters) ||
            !reader.ReadPod(parsed.thirdPersonCamera.yaw) ||
            !reader.ReadPod(parsed.thirdPersonCamera.pitch) ||
            !reader.ReadPod(parsed.thirdPersonCamera.sensitivity) ||
            !reader.ReadPod(parsed.thirdPersonCamera.smoothSpeed) ||
            !reader.ReadPod(parsed.thirdPersonCamera.collisionRadiusMeters)) {
            SetError(outError, "Datos de camara en 3ra persona .oge v6 corruptos.");
            return false;
        }
        parsed.thirdPersonCamera.enabled = (camEnabledRaw != 0);
        parsed.thirdPersonCamera.initialized = false;
        if (version >= kFormatVersionV7) {
            uint8_t cullingRaw = 1;
            if (!reader.ReadPod(cullingRaw) ||
                !reader.ReadPod(parsed.thirdPersonCamera.cullingMarginMeters)) {
                SetError(outError, "Datos v7 de Camera Culling corruptos en archivo .oge.");
                return false;
            }
            parsed.thirdPersonCamera.cameraCullingEnabled = (cullingRaw != 0);
        }

        uint32_t charCount = 0;
        if (!reader.ReadPod(charCount) || charCount > 128) {
            SetError(outError, "Cantidad de personajes .oge v6 invalida.");
            return false;
        }
        parsed.characterAssets.resize(charCount);
        for (uint32_t c = 0; c < charCount; ++c) {
            CharacterAsset& ca = parsed.characterAssets[c];
            uint32_t boneCount = 0, vertCount = 0, animCount = 0;
            uint8_t physAppRaw = 0, footIkRaw = 1, wallIkRaw = 1;
            if (!reader.ReadPod(ca.id) ||
                !reader.ReadString(ca.name) ||
                !reader.ReadString(ca.sourcePath) ||
                !reader.ReadPod(ca.heightMeters) ||
                !reader.ReadPod(ca.radiusMeters) ||
                !reader.ReadVec3(ca.boundsMin) ||
                !reader.ReadVec3(ca.boundsMax) ||
                !reader.ReadPod(ca.nextAnimId) ||
                !reader.ReadPod(physAppRaw) ||
                !reader.ReadPod(ca.walkSpeed) ||
                !reader.ReadPod(ca.runSpeed) ||
                !reader.ReadPod(ca.crouchSpeed) ||
                !reader.ReadPod(ca.swimSpeed) ||
                !reader.ReadPod(ca.jumpSpeed) ||
                !reader.ReadPod(ca.maxSlopeDeg) ||
                !reader.ReadPod(ca.stepUpHeight) ||
                !reader.ReadPod(footIkRaw) ||
                !reader.ReadPod(wallIkRaw) ||
                !reader.ReadPod(boneCount) ||
                !reader.ReadPod(vertCount) ||
                !reader.ReadPod(animCount) ||
                boneCount > 512 || vertCount > 500000 || animCount > 256) {
                SetError(outError, "Cabecera de personaje .oge v6 corrupta.");
                return false;
            }
            ca.characterPhysicsApplied = (physAppRaw != 0);
            ca.enableFootIK = (footIkRaw != 0);
            ca.enableWallHandIK = (wallIkRaw != 0);

            ca.bones.resize(boneCount);
            for (uint32_t b = 0; b < boneCount; ++b) {
                SkeletonBone& sb = ca.bones[b];
                uint8_t regRaw = 0;
                if (!reader.ReadString(sb.name) ||
                    !reader.ReadPod(sb.parentIndex) ||
                    !reader.ReadPod(regRaw) ||
                    !reader.ReadVec3(sb.restLocalPos) ||
                    !reader.ReadQuat(sb.restLocalRot) ||
                    !reader.ReadMat4(sb.invBindMatrix)) {
                    return false;
                }
                sb.region = static_cast<BoneBodyRegion>(regRaw);
            }

            ca.bindVertices.resize(vertCount);
            if (vertCount > 0) {
                if (version < kFormatVersionV21) {
                    struct SkinnedVertexLegacy {
                        glm::vec3 position{0.0f};
                        glm::vec3 normal{0.0f, 0.0f, 1.0f};
                        glm::vec3 color{0.78f, 0.78f, 0.80f};
                        glm::ivec4 boneIds{0, 0, 0, 0};
                        glm::vec4 boneWeights{1.0f, 0.0f, 0.0f, 0.0f};
                    };
                    std::vector<SkinnedVertexLegacy> leg(vertCount);
                    if (!reader.ReadBytes(leg.data(), vertCount * sizeof(SkinnedVertexLegacy))) {
                        return false;
                    }
                    for (uint32_t vi = 0; vi < vertCount; ++vi) {
                        ca.bindVertices[vi].position = leg[vi].position;
                        ca.bindVertices[vi].normal = leg[vi].normal;
                        ca.bindVertices[vi].color = leg[vi].color;
                        ca.bindVertices[vi].uv = glm::vec2(0.0f);
                        ca.bindVertices[vi].boneIds = leg[vi].boneIds;
                        ca.bindVertices[vi].boneWeights = leg[vi].boneWeights;
                    }
                } else {
                    if (!reader.ReadBytes(ca.bindVertices.data(), vertCount * sizeof(SkinnedVertex))) {
                        return false;
                    }
                }
            }

            ca.animations.resize(animCount);
            for (uint32_t a = 0; a < animCount; ++a) {
                CharacterAnimClip& clip = ca.animations[a];
                uint8_t roleRaw = 0, trigRaw = 0, loopRaw = 1, upperRaw = 0, holdRaw = 0;
                uint32_t sampleCount = 0;
                if (!reader.ReadPod(clip.id) ||
                    !reader.ReadString(clip.name) ||
                    !reader.ReadString(clip.sourcePath) ||
                    !reader.ReadPod(roleRaw) ||
                    !reader.ReadPod(trigRaw) ||
                    !reader.ReadPod(clip.binding.primaryKey) ||
                    !reader.ReadPod(clip.binding.modifierMask) ||
                    !reader.ReadString(clip.binding.displayLabel) ||
                    !reader.ReadPod(clip.fps) ||
                    !reader.ReadPod(clip.frameCount) ||
                    !reader.ReadPod(clip.boneCount) ||
                    !reader.ReadPod(loopRaw) ||
                    !reader.ReadPod(upperRaw) ||
                    !reader.ReadPod(holdRaw) ||
                    !reader.ReadPod(clip.holdFrame) ||
                    !reader.ReadPod(clip.releaseEndFrame) ||
                    !reader.ReadPod(clip.speedScale) ||
                    !reader.ReadPod(sampleCount) ||
                    sampleCount > 2000000) {
                    return false;
                }
                clip.role = static_cast<CharacterAnimRole>(roleRaw);
                clip.binding.kind = static_cast<InputTriggerKind>(trigRaw);
                clip.loop = (loopRaw != 0);
                clip.upperBodyOnly = (upperRaw != 0);
                clip.hasHoldPoint = (holdRaw != 0);
                clip.samples.resize(sampleCount);
                for (uint32_t s = 0; s < sampleCount; ++s) {
                    AnimBonePoseSample& sp = clip.samples[s];
                    uint8_t hasRaw = 0;
                    if (!reader.ReadVec3(sp.localPos) ||
                        !reader.ReadQuat(sp.localRot) ||
                        !reader.ReadPod(hasRaw)) {
                        return false;
                    }
                    sp.hasTrack = (hasRaw != 0);
                }
            }
            ResolveSemanticBones(ca);
        }
    }

    if (version >= kFormatVersionV8) {
        uint8_t rainEn = 0, fegoSim = 1;
        if (!reader.ReadPod(rainEn) ||
            !reader.ReadPod(parsed.rain.intensity) ||
            !reader.ReadPod(parsed.rain.fallSpeed) ||
            !reader.ReadPod(parsed.rain.windXY) ||
            !reader.ReadPod(parsed.rain.streakLengthMeters) ||
            !reader.ReadPod(parsed.rain.splashIntensity) ||
            !reader.ReadPod(parsed.rain.fogInfluence) ||
            !reader.ReadPod(parsed.rain.wetnessGloss) ||
            !reader.ReadPod(parsed.rain.alpha) ||
            !reader.ReadVec3(parsed.rain.color) ||
            !reader.ReadPod(fegoSim)) {
            SetError(outError, "Datos v8 de Entorno/Lluvia/FEGO corruptos.");
            return false;
        }
        parsed.rain.enabled = (rainEn != 0);
        parsed.fegoSimulationActive = (fegoSim != 0);
    }

    if (version >= kFormatVersionV14) {
        auto& og = parsed.ogreSettings;
        uint8_t presetRaw = 1, resRaw = 1, texFilterRaw = 1, gs16Raw = 1, clutRaw = 0;
        int32_t clutLevels = 32;
        if (!reader.ReadPod(presetRaw) ||
            !reader.ReadPod(resRaw) ||
            !reader.ReadPod(og.interlaceScanlines) ||
            !reader.ReadPod(og.crtCurvature) ||
            !reader.ReadPod(og.gsDitherStrength) ||
            !reader.ReadPod(gs16Raw) ||
            !reader.ReadPod(og.rcaCompositeChroma) ||
            !reader.ReadPod(og.vertexSnapJitter) ||
            !reader.ReadPod(og.bloomIntensity) ||
            !reader.ReadPod(og.bloomThreshold) ||
            !reader.ReadPod(og.bloomTintWarmth) ||
            !reader.ReadPod(og.defocusBlur) ||
            !reader.ReadPod(og.motionBlurAmount) ||
            !reader.ReadPod(texFilterRaw) ||
            !reader.ReadPod(og.textureMipLodBias) ||
            !reader.ReadPod(og.surfaceMicroGrit) ||
            !reader.ReadPod(clutRaw) ||
            !reader.ReadPod(clutLevels) ||
            !reader.ReadPod(og.exposure) ||
            !reader.ReadPod(og.shadowContrast) ||
            !reader.ReadPod(og.rimLightIntensity) ||
            !reader.ReadPod(og.globalClearCoat) ||
            !reader.ReadPod(og.globalWrapDiffuse) ||
            !reader.ReadPod(og.fogStartMeters) ||
            !reader.ReadPod(og.fogDensity) ||
            !reader.ReadVec3(og.fogColor) ||
            !reader.ReadVec3(og.colorGradeTint) ||
            !reader.ReadPod(og.bakeAoStrength) ||
            !reader.ReadPod(og.bakeBounceIntensity) ||
            !reader.ReadPod(og.bakeSoftness)) {
            SetError(outError, "Datos v14 de OGRE Render Engine corruptos.");
            return false;
        }
        og.preset = static_cast<OgreShowcasePreset>(std::min<uint8_t>(presetRaw, 8));
        og.gsResolution = static_cast<OgreGsResolutionMode>(std::min<uint8_t>(resRaw, 3));
        og.textureFilter = static_cast<OgreTextureFilterMode>(std::min<uint8_t>(texFilterRaw, 2));
        og.gs16BitQuantize = (gs16Raw != 0);
        og.clutPaletteQuantize = (clutRaw != 0);
        og.clutColorLevels = std::clamp(clutLevels, 8, 128);
    }

    if (version >= kFormatVersionV15) {
        uint32_t flagCount = 0;
        if (!reader.ReadString(parsed.linkedBlendPath) || !reader.ReadPod(flagCount)) {
            SetError(outError, "Datos v15 de sincronizacion .blend corruptos.");
            return false;
        }
        const uint32_t count = std::min(flagCount, static_cast<uint32_t>(parsed.objects.size()));
        for (uint32_t i = 0; i < flagCount; ++i) {
            uint8_t fb = 0;
            if (!reader.ReadPod(fb)) {
                SetError(outError, "Flags v15 de objetos .blend corruptos.");
                return false;
            }
            if (i < count) {
                parsed.objects[i].fromBlendSource = (fb != 0);
            }
        }
    }

    if (version >= kFormatVersionV16) {
        if (!reader.ReadPod(parsed.linkedBlendMtimeTicks)) {
            SetError(outError, "Marca de tiempo v16 de sincronizacion .blend corrupta.");
            return false;
        }
    }

    if (version >= kFormatVersionV17) {
        uint32_t objN = 0;
        if (!reader.ReadPod(objN)) {
            SetError(outError, "Datos v17 multi-material/video corruptos.");
            return false;
        }
        for (uint32_t i = 0; i < objN; ++i) {
            uint8_t pvRaw = 1;
            uint32_t slotCount = 0;
            uint32_t faceCount = 0;
            if (!reader.ReadPod(pvRaw) || !reader.ReadPod(slotCount) || slotCount > 32) {
                SetError(outError, "Slots v17 de material invalidos.");
                return false;
            }
            std::vector<uint32_t> slots(slotCount, 0);
            for (uint32_t s = 0; s < slotCount; ++s) {
                if (!reader.ReadPod(slots[s])) return false;
            }
            if (!reader.ReadPod(faceCount) || faceCount > 2000000u) {
                SetError(outError, "Caras multi-material v17 invalidas.");
                return false;
            }
            std::vector<uint8_t> faceSlots(faceCount, 0);
            if (faceCount > 0 && !reader.ReadBytes(faceSlots.data(), faceCount)) {
                return false;
            }
            if (i < parsed.objects.size()) {
                parsed.objects[i].trigger.playVideoOnInteract = (pvRaw != 0);
                parsed.objects[i].materialSlots = std::move(slots);
                parsed.objects[i].faceMaterialSlots = std::move(faceSlots);
                parsed.objects[i].SyncSlotZeroToMaterialId();
            }
        }
    }

    if (version >= kFormatVersionV18) {
        uint32_t objN = 0;
        if (!reader.ReadPod(objN)) {
            SetError(outError, "Datos v18 de BOGE prebakedDebrisFadeOut corruptos.");
            return false;
        }
        for (uint32_t i = 0; i < objN; ++i) {
            uint8_t prebakeRaw = 0;
            if (!reader.ReadPod(prebakeRaw)) {
                SetError(outError, "Datos v18 de objeto BOGE corruptos.");
                return false;
            }
            if (i < parsed.objects.size()) {
                parsed.objects[i].boge.prebakedDebrisFadeOut = (prebakeRaw != 0);
            }
        }
    }

    if (version >= kFormatVersionV19) {
        uint32_t objN = 0;
        if (!reader.ReadPod(objN)) {
            SetError(outError, "Datos v19 de GodRay/NPC/Trigger corruptos.");
            return false;
        }
        for (uint32_t i = 0; i < objN; ++i) {
            uint8_t animLoopRaw = 0;
            glm::vec3 grColor{1.0f, 0.88f, 0.64f};
            float grInt = 0.88f, grDens = 0.65f, grPitch = 32.0f, grYaw = 28.0f, grSoft = 0.42f, grDust = 0.45f;
            uint8_t grAlignSun = 1;
            uint32_t npcAssetId = 0;
            uint8_t npcEnabled = 1;
            float npcFollowDist = 2.45f, npcLeadAhead = 0.50f, npcWalk = 2.25f, npcRun = 4.75f;
            if (!reader.ReadPod(animLoopRaw) ||
                !reader.ReadVec3(grColor) ||
                !reader.ReadPod(grInt) || !reader.ReadPod(grDens) ||
                !reader.ReadPod(grPitch) || !reader.ReadPod(grYaw) ||
                !reader.ReadPod(grSoft) || !reader.ReadPod(grDust) ||
                !reader.ReadPod(grAlignSun) ||
                !reader.ReadPod(npcAssetId) || !reader.ReadPod(npcEnabled) ||
                !reader.ReadPod(npcFollowDist) || !reader.ReadPod(npcLeadAhead) ||
                !reader.ReadPod(npcWalk) || !reader.ReadPod(npcRun)) {
                SetError(outError, "Datos v19 de objeto GodRay/NPC corruptos.");
                return false;
            }
            if (i < parsed.objects.size()) {
                auto& o = parsed.objects[i];
                o.trigger.animTriggerLoop = (animLoopRaw != 0);
                o.godRay.color = grColor;
                o.godRay.intensity = grInt;
                o.godRay.beamDensity = grDens;
                o.godRay.beamPitchDeg = grPitch;
                o.godRay.beamYawDeg = grYaw;
                o.godRay.edgeSoftness = grSoft;
                o.godRay.dustSpeed = grDust;
                o.godRay.alignToSunLight = (grAlignSun != 0);
                o.npc.characterAssetId = npcAssetId;
                o.npc.enabled = (npcEnabled != 0);
                o.npc.followDistanceMeters = npcFollowDist;
                o.npc.leadAheadRatio = npcLeadAhead;
                o.npc.walkSpeed = npcWalk;
                o.npc.runSpeed = npcRun;
            }
        }
    }

    if (version >= kFormatVersionV20) {
        uint32_t objN = 0;
        if (!reader.ReadPod(objN)) {
            SetError(outError, "Datos v20 de Triggers corruptos.");
            return false;
        }
        for (uint32_t i = 0; i < objN; ++i) {
            uint8_t matchRaw = 0;
            if (!reader.ReadPod(matchRaw)) {
                SetError(outError, "Datos v20 de Trigger matchTargetShape corruptos.");
                return false;
            }
            if (i < parsed.objects.size()) {
                parsed.objects[i].trigger.matchTargetShape = (matchRaw != 0);
            }
        }
    }

    if (version >= kFormatVersionV21) {
        uint32_t cN = 0;
        if (!reader.ReadPod(cN) || cN > 512u) {
            SetError(outError, "Datos v21 de CharacterAsset corruptos.");
            return false;
        }
        for (uint32_t c = 0; c < cN; ++c) {
            std::string texPath;
            uint32_t smCount = 0;
            if (!reader.ReadString(texPath) || !reader.ReadPod(smCount) || smCount > 1024u) {
                return false;
            }
            std::vector<CharacterSubmeshRange> sms(smCount);
            for (uint32_t s = 0; s < smCount; ++s) {
                uint8_t visB = 1;
                if (!reader.ReadString(sms[s].name) || !reader.ReadPod(sms[s].vertexStart) ||
                    !reader.ReadPod(sms[s].vertexCount) || !reader.ReadPod(visB)) {
                    return false;
                }
                sms[s].visible = (visB != 0);
            }
            uint32_t mCount = 0;
            if (!reader.ReadPod(mCount) || mCount > 256u) {
                return false;
            }
            std::vector<CharacterMorphTarget> mts(mCount);
            for (uint32_t m = 0; m < mCount; ++m) {
                uint32_t dCount = 0;
                if (!reader.ReadString(mts[m].name) || !reader.ReadPod(dCount) || dCount > 2000000u) {
                    return false;
                }
                mts[m].deltaPositions.resize(dCount);
                if (dCount > 0 && !reader.ReadBytes(mts[m].deltaPositions.data(), dCount * sizeof(glm::vec3))) {
                    return false;
                }
            }
            if (c < parsed.characterAssets.size()) {
                parsed.characterAssets[c].sourceTexturePath = std::move(texPath);
                parsed.characterAssets[c].submeshes = std::move(sms);
                parsed.characterAssets[c].morphTargets = std::move(mts);
            }
        }
    }
    if (version >= kFormatVersionV22) {
        auto& og = parsed.ogreSettings;
        uint8_t shadowsRaw = 1;
        int32_t shadowRes = 512;
        uint32_t uvAssetN = 0;
        if (!reader.ReadVec3(og.ambientSkyColor) ||
            !reader.ReadVec3(og.ambientGroundColor) ||
            !reader.ReadPod(og.fogRangeMeters) ||
            !reader.ReadPod(shadowsRaw) ||
            !reader.ReadPod(shadowRes) ||
            !reader.ReadPod(og.shadowStrength) ||
            !reader.ReadPod(og.shadowSoftness) ||
            !reader.ReadPod(og.shadowDistanceMeters) ||
            !reader.ReadPod(uvAssetN) || uvAssetN > 1000000u) {
            SetError(outError, "Datos v22 de OGRE (ambiente/sombras/UV) corruptos.");
            return false;
        }
        og.realtimeShadows = (shadowsRaw != 0);
        og.shadowMapResolution = std::clamp(static_cast<int>(shadowRes), 256, 2048);
        og.fogRangeMeters = std::max(og.fogRangeMeters, 1.0f);
        for (uint32_t a = 0; a < uvAssetN; ++a) {
            uint32_t uvN = 0;
            if (!reader.ReadPod(uvN) || uvN > 50000000u) {
                SetError(outError, "Datos v22 de UV de malla corruptos.");
                return false;
            }
            std::vector<glm::vec2> uvs(uvN);
            if (uvN > 0 && !reader.ReadBytes(uvs.data(), uvN * sizeof(glm::vec2))) {
                SetError(outError, "Datos v22 de UV de malla truncados.");
                return false;
            }
            if (a < parsed.meshAssets.size() && uvs.size() == parsed.meshAssets[a].vertices.size()) {
                parsed.meshAssets[a].uvs = std::move(uvs);
            }
        }
    }
    if (version >= kFormatVersionV23) {
        auto& zg = parsed.zegoGlobal;
        uint32_t layout = 0;
        int32_t quality = 1;
        uint8_t colB = 1, floorB = 1, floorAutoB = 1;
        uint32_t objN = 0;
        if (!reader.ReadPod(layout) || layout < 1 ||
            !reader.ReadPod(quality) || !reader.ReadPod(zg.windSpeed) || !reader.ReadPod(zg.windAngleDeg) ||
            !reader.ReadPod(zg.airDensity) || !reader.ReadPod(colB) || !reader.ReadPod(floorB) ||
            !reader.ReadPod(floorAutoB) || !reader.ReadPod(zg.floorZ) || !reader.ReadString(zg.solverPath) ||
            !reader.ReadPod(objN)) {
            SetError(outError, "Datos v23 de ZEGO (telas) corruptos.");
            return false;
        }
        zg.quality = std::clamp(static_cast<int>(quality), 0, 2);
        zg.sceneColliders = (colB != 0);
        zg.invisibleFloor = (floorB != 0);
        zg.floorAuto = (floorAutoB != 0);
        for (uint32_t i = 0; i < objN; ++i) {
            uint8_t enabledB = 0;
            if (!reader.ReadPod(enabledB)) {
                SetError(outError, "Datos v23 de tela ZEGO corruptos.");
                return false;
            }
            if (enabledB == 0) continue;
            ZegoClothData z;
            z.enabled = true;
            uint8_t presetRaw = 0, pinRaw = 0, hasBake = 0;
            if (!reader.ReadPod(presetRaw) || !reader.ReadPod(pinRaw) ||
                !reader.ReadPod(z.densityKgM2) || !reader.ReadPod(z.stiffness) || !reader.ReadPod(z.poissonRatio) ||
                !reader.ReadPod(z.bendStiffness) || !reader.ReadPod(z.strainLimit) || !reader.ReadPod(z.friction) ||
                !reader.ReadPod(z.thicknessMm) || !reader.ReadPod(hasBake)) {
                SetError(outError, "Datos v23 de tela ZEGO corruptos.");
                return false;
            }
            z.preset = static_cast<ZegoClothPreset>(std::min<uint8_t>(presetRaw, static_cast<uint8_t>(ZegoClothPreset::Custom)));
            z.pinMode = static_cast<ZegoPinMode>(std::min<uint8_t>(pinRaw, static_cast<uint8_t>(ZegoPinMode::SideEdge)));
            if (hasBake != 0) {
                auto bake = std::make_shared<ZegoBakeCache>();
                uint32_t weldN = 0;
                glm::vec3 bMin(0.0f), bMax(0.0f);
                if (!reader.ReadPod(bake->vertexCount) || !reader.ReadPod(bake->frameCount) ||
                    !reader.ReadPod(bake->frameStart) || !reader.ReadPod(bake->fps) || !reader.ReadPod(bake->signature) || !reader.ReadVec3(bake->origin) ||
                    !reader.ReadPod(weldN) || weldN > 50000000u || bake->vertexCount > 50000000u ||
                    bake->frameCount > 100000u ||
                    static_cast<uint64_t>(bake->vertexCount) * bake->frameCount > 400000000ull) {
                    SetError(outError, "Datos v23 de horneado ZEGO corruptos.");
                    return false;
                }
                bake->weldIndex.resize(weldN);
                if ((weldN > 0 && !reader.ReadBytes(bake->weldIndex.data(), weldN * sizeof(uint32_t))) ||
                    !reader.ReadVec3(bMin) || !reader.ReadVec3(bMax)) {
                    SetError(outError, "Datos v23 de horneado ZEGO truncados.");
                    return false;
                }
                const size_t count = static_cast<size_t>(bake->vertexCount) * bake->frameCount;
                std::vector<uint16_t> q(count * 3);
                if (count > 0 && !reader.ReadBytes(q.data(), q.size() * sizeof(uint16_t))) {
                    SetError(outError, "Datos v23 de horneado ZEGO truncados.");
                    return false;
                }
                const glm::vec3 ext = glm::max(bMax - bMin, glm::vec3(1e-6f));
                bake->positions.resize(count);
                for (size_t k = 0; k < count; ++k) {
                    bake->positions[k] = bMin + ext * glm::vec3(q[k * 3], q[k * 3 + 1], q[k * 3 + 2]) / 65535.0f;
                }
                z.bake = std::move(bake);
            }
            if (i < parsed.objects.size()) {
                parsed.objects[i].zego = std::move(z);
            }
        }
        if (layout >= 2) {
            int32_t lq = 1, lmax = 8;
            uint8_t presB = 1;
            if (!reader.ReadPod(lq) || !reader.ReadPod(lmax) || !reader.ReadPod(zg.liveMaxDistance) || !reader.ReadPod(presB)) {
                SetError(outError, "Datos de ZEGO Vivo corruptos.");
                return false;
            }
            zg.liveQuality = std::clamp(static_cast<int>(lq), 0, 2);
            zg.liveMaxActive = std::clamp(static_cast<int>(lmax), 1, 64);
            zg.liveMaxDistance = std::clamp(zg.liveMaxDistance, 2.0f, 500.0f);
            zg.livePresettle = (presB != 0);
            for (auto& o : parsed.objects) {
                if (!o.zego.enabled) continue;
                uint8_t liveB = 1;
                if (!reader.ReadPod(liveB) || !reader.ReadPod(o.zego.liveFollow)) {
                    SetError(outError, "Datos de ZEGO Vivo corruptos.");
                    return false;
                }
                o.zego.liveInteraction = (liveB != 0);
                o.zego.liveFollow = std::clamp(o.zego.liveFollow, 0.0f, 1.0f);
            }
        }
    }
    if (version >= kFormatVersionV24) {
        for (auto& o : parsed.objects) {
            uint8_t activationRaw = 0;
            if (!reader.ReadPod(activationRaw)) {
                SetError(outError, "Datos v24 de Trigger de sonido corruptos.");
                return false;
            }
            o.trigger.audioActivation = static_cast<TriggerAudioActivation>(
                std::min<uint8_t>(activationRaw, static_cast<uint8_t>(TriggerAudioActivation::EnterOrInteract)));
        }
    }
    if (version >= kFormatVersionV25) {
        if (!ReadV25Block(reader, parsed)) {
            SetError(outError, "Datos v25 de Cinematicas corruptos.");
            return false;
        }
    } else {
        // Older projects did not record which UVs were made in OGE: recognise them by their values
        for (auto& asset : parsed.meshAssets) asset.cubeProjectedUvs = MeshUvsAreCubeProjected(asset);
    }
    if (version >= kFormatVersionV26 && !ReadV26Block(reader, parsed)) {
        SetError(outError, "Datos v26 de Cinematicas corruptos.");
        return false;
    }
    if (version >= kFormatVersionV27) {
        for (auto& c : parsed.cinematics) {
            for (auto& m : c.meshAnims) {
                uint8_t stays = 0;
                if (!reader.ReadPod(stays)) {
                    SetError(outError, "Datos v27 de Cinematicas corruptos.");
                    return false;
                }
                m.staysAfter = (stays != 0);
            }
        }
    }
    if (version >= kFormatVersionV28 && !ReadV28Block(reader, parsed)) {
        SetError(outError, "Datos v28 de Terreno corruptos.");
        return false;
    }
    if (version >= kFormatVersionV29 && !ReadV29Block(reader, parsed)) {
        SetError(outError, "Datos v29 de Ciudad corruptos.");
        return false;
    }
    if (version >= kFormatVersionV30) {
        for (auto* out : {&parsed.landBase, &parsed.cityBase}) {
            auto base = std::make_shared<AssetBase>();
            uint32_t n = 0;
            bool ok = reader.ReadPod(base->stamp) && reader.ReadPod(n) && n <= reader.Left();
            if (ok) {
                base->bytes.resize(n);
                ok = reader.ReadBytes(base->bytes.data(), n);
            }
            if (!ok) {
                SetError(outError, "Datos v30 de Bases de Blender corruptos.");
                return false;
            }
            if (base->stamp != 0 || n > 0) *out = base;
        }
    }
    if (version >= kFormatVersionV31 && !ReadV31Block(reader, parsed)) {
        SetError(outError, "Datos v31 de Extras Animados corruptos.");
        return false;
    }
    if (version >= kFormatVersionV32 && !ReadV32Block(reader, parsed)) {
        SetError(outError, "Datos v32 de objetos movidos en OGE corruptos.");
        return false;
    }
    if (version >= kFormatVersionV33 && !ReadV33Block(reader, parsed)) {
        SetError(outError, "Datos v33 de la base de Extras Animados corruptos.");
        return false;
    }
    if (version >= kFormatVersionV34 && !ReadV34Block(reader, parsed)) {
        SetError(outError, "Datos v34 de NOGE corruptos.");
        return false;
    }
    return true;
}

} // namespace

bool SerializeSceneToBytes(const Scene& scene, std::vector<uint8_t>& outBytes, std::string* /*outError*/) {
    BinaryWriter payload;
    payload.WriteString(scene.name);
    payload.WriteVec3(scene.cameraTarget);
    payload.WritePod(scene.cameraDistance);
    payload.WritePod(scene.cameraYaw);
    payload.WritePod(scene.cameraPitch);

    // v2: timeline + meshAssets + full objects (animations, drivers, constraints, instances)
    payload.WritePod(scene.timeline.frameStart);
    payload.WritePod(scene.timeline.frameEnd);
    payload.WritePod(scene.timeline.currentFrame);
    payload.WritePod(scene.timeline.fps);

    // v4: PEGO global settings
    payload.WritePod(scene.pegoGlobal.gravityZ);
    payload.WritePod(static_cast<uint8_t>(scene.pegoGlobal.simulationActive ? 1 : 0));
    payload.WritePod(scene.pegoGlobal.solverSubsteps);

    payload.WritePod(static_cast<uint32_t>(scene.meshAssets.size()));
    for (const auto& asset : scene.meshAssets) {
        payload.WritePod(asset.id);
        payload.WritePod(static_cast<uint32_t>(asset.vertices.size()));
        payload.WritePod(static_cast<uint32_t>(asset.curveSegments.size()));
        payload.WritePod(static_cast<uint32_t>(asset.curvePath.size()));
        payload.WritePod(static_cast<uint8_t>(asset.curveClosed ? 1 : 0));
        payload.WriteVec3(asset.boundsMin);
        payload.WriteVec3(asset.boundsMax);
        if (!asset.vertices.empty()) {
            payload.WriteBytes(asset.vertices.data(), asset.vertices.size() * sizeof(MeshVertex));
        }
        if (!asset.curveSegments.empty()) {
            payload.WriteBytes(asset.curveSegments.data(), asset.curveSegments.size() * sizeof(glm::vec3));
        }
        if (!asset.curvePath.empty()) {
            payload.WriteBytes(asset.curvePath.data(), asset.curvePath.size() * sizeof(glm::vec3));
        }
    }

    for (const auto& obj : scene.objects) {
        payload.WritePod(obj.id);
        payload.WritePod(obj.parentId);
        payload.WriteString(obj.name);
        payload.WritePod(static_cast<uint8_t>(obj.shape));
        payload.WritePod(static_cast<uint8_t>(obj.motion));
        payload.WritePod(static_cast<uint8_t>(obj.physicsEnabled ? 1 : 0));

        payload.WriteVec3(obj.halfExtents);
        payload.WritePod(obj.meshAssetId);
        payload.WriteMat4(obj.parentInverse);
        payload.WriteVec3(obj.localPosition);
        payload.WriteVec3(obj.localEulerXYZ);
        payload.WriteQuat(glm::normalize(obj.localRotation));
        payload.WriteVec3(obj.localScale);
        payload.WritePod(static_cast<uint8_t>(obj.hasQuaternionChannels ? 1 : 0));

        payload.WriteVec3(obj.initialPosition);
        payload.WriteQuat(glm::normalize(obj.initialRotation));
        payload.WriteVec3(obj.initialLinearVelocity);
        payload.WriteVec3(obj.initialAngularVelocity);
        payload.WriteVec3(obj.scale);
        payload.WriteVec3(obj.initialColor);
        payload.WritePod(obj.pathDuration);
        payload.WritePod(obj.initialPathEvalTime);

        payload.WritePod(obj.material.massKg);
        payload.WritePod(obj.material.friction);
        payload.WritePod(obj.material.restitution);
        payload.WritePod(obj.material.linearDamping);
        payload.WritePod(obj.material.angularDamping);

        payload.WritePod(static_cast<uint8_t>(obj.kinematicBehavior));
        payload.WritePod(obj.kinematicSpeed);
        payload.WritePod(obj.kinematicAmplitude);

        payload.WritePod(static_cast<uint32_t>(obj.instanceFrames.size()));
        for (const auto& iframe : obj.instanceFrames) {
            payload.WritePod(iframe.frame);
            payload.WritePod(iframe.prototypeAssetId);
            payload.WritePod(static_cast<uint32_t>(iframe.transforms.size()));
            if (!iframe.transforms.empty()) {
                payload.WriteBytes(iframe.transforms.data(), iframe.transforms.size() * sizeof(glm::mat4));
            }
        }

        payload.WritePod(static_cast<uint32_t>(obj.meshFrames.size()));
        for (const auto& mframe : obj.meshFrames) {
            payload.WritePod(mframe.frame);
            payload.WritePod(mframe.meshAssetId);
        }

        payload.WritePod(static_cast<uint32_t>(obj.animationChannels.size()));
        for (const auto& ch : obj.animationChannels) {
            payload.WritePod(static_cast<uint8_t>(ch.property));
            payload.WritePod(static_cast<int32_t>(ch.arrayIndex));
            payload.WritePod(static_cast<uint32_t>(ch.keyframes.size()));
            for (const auto& kp : ch.keyframes) {
                payload.WritePod(kp.frame);
                payload.WritePod(kp.value);
                payload.WritePod(static_cast<uint8_t>(kp.interpolation));
                payload.WritePod(kp.handleLeft.x);
                payload.WritePod(kp.handleLeft.y);
                payload.WritePod(kp.handleRight.x);
                payload.WritePod(kp.handleRight.y);
            }
        }

        payload.WritePod(static_cast<uint32_t>(obj.drivers.size()));
        for (const auto& drv : obj.drivers) {
            payload.WritePod(static_cast<uint8_t>(drv.property));
            payload.WritePod(static_cast<int32_t>(drv.arrayIndex));
            payload.WriteString(drv.expression);
        }

        payload.WritePod(static_cast<uint32_t>(obj.constraints.size()));
        for (const auto& con : obj.constraints) {
            payload.WritePod(static_cast<uint8_t>(con.type));
            payload.WritePod(con.targetId);
            payload.WritePod(con.influence);
            for (int ax = 0; ax < 3; ++ax) payload.WritePod(static_cast<uint8_t>(con.useAxis[ax] ? 1 : 0));
            for (int ax = 0; ax < 3; ++ax) payload.WritePod(static_cast<uint8_t>(con.invertAxis[ax] ? 1 : 0));
            payload.WritePod(static_cast<uint8_t>(con.useOffset ? 1 : 0));
            payload.WritePod(static_cast<uint8_t>(con.trackAxis));
            payload.WritePod(static_cast<uint8_t>(con.upAxis));
            for (int ax = 0; ax < 3; ++ax) payload.WritePod(static_cast<uint8_t>(con.useMin[ax] ? 1 : 0));
            for (int ax = 0; ax < 3; ++ax) payload.WritePod(static_cast<uint8_t>(con.useMax[ax] ? 1 : 0));
            payload.WriteVec3(con.minVal);
            payload.WriteVec3(con.maxVal);
            payload.WritePod(con.pathOffsetFactor);
            payload.WritePod(con.pathOffsetFrames);
            payload.WritePod(static_cast<uint8_t>(con.useFixedLocation ? 1 : 0));
            payload.WritePod(static_cast<uint8_t>(con.followCurveOrientation ? 1 : 0));
            payload.WriteMat4(con.childOfInverse);
        }

        // v3: materialId & LightData
        payload.WritePod(obj.materialId);
        payload.WritePod(static_cast<uint8_t>(obj.light.type));
        payload.WriteVec3(obj.light.color);
        payload.WritePod(obj.light.intensity);
        payload.WritePod(obj.light.rangeMeters);
        payload.WritePod(obj.light.spotAngleDeg);
        payload.WritePod(obj.light.spotBlend);
        payload.WritePod(obj.light.areaSize);
        payload.WritePod(static_cast<uint8_t>(obj.light.castShadows ? 1 : 0));

        // v4: PEGO + SoftBody + PhysicsJoint + Trigger + Audio
        payload.WritePod(static_cast<uint8_t>(obj.pegoType));
        payload.WritePod(static_cast<uint8_t>(obj.pegoPreset));
        payload.WritePod(static_cast<uint8_t>(obj.collisionShape));
        payload.WritePod(obj.material.gravityFactor);
        payload.WritePod(obj.softBody.pressure);
        payload.WritePod(obj.softBody.stiffness);
        payload.WritePod(obj.softBody.damping);
        payload.WritePod(obj.softBody.friction);
        payload.WritePod(obj.softBody.vertexRadius);
        payload.WritePod(obj.softBody.numIterations);
        payload.WritePod(static_cast<uint8_t>(obj.softBody.fixTopEdge ? 1 : 0));
        payload.WritePod(static_cast<uint8_t>(obj.physicsJoint.type));
        payload.WritePod(obj.physicsJoint.connectedObjectId);
        payload.WritePod(obj.physicsJoint.axisIndex);
        payload.WriteVec3(obj.physicsJoint.anchorOffset);
        payload.WritePod(static_cast<uint8_t>(obj.physicsJoint.useLimits ? 1 : 0));
        payload.WritePod(obj.physicsJoint.limitMin);
        payload.WritePod(obj.physicsJoint.limitMax);
        payload.WritePod(static_cast<uint8_t>(obj.physicsJoint.motorMode));
        payload.WritePod(obj.physicsJoint.motorTarget);
        payload.WritePod(obj.physicsJoint.motorMaxForce);
        payload.WritePod(static_cast<uint8_t>(obj.trigger.action));
        payload.WritePod(obj.trigger.strength);
        payload.WritePod(obj.trigger.targetAudioObjectId);
        payload.WritePod(static_cast<uint8_t>(obj.audio.spatialMode));
        payload.WriteString(obj.audio.fileName);
        payload.WriteString(obj.audio.sourcePath);
        payload.WritePod(obj.audio.audioAssetId);
        payload.WritePod(obj.audio.volume);
        payload.WritePod(obj.audio.minDistanceMeters);
        payload.WritePod(obj.audio.maxDistanceMeters);
        payload.WritePod(obj.audio.occlusionDamping);
        payload.WritePod(static_cast<uint8_t>(obj.audio.loop ? 1 : 0));
        payload.WritePod(static_cast<uint8_t>(obj.audio.playing ? 1 : 0));
        payload.WritePod(static_cast<uint8_t>(obj.audio.playOnTriggerOnly ? 1 : 0));

        // v6: Water Buoyancy + Interact Trigger + Character Asset Ref
        payload.WritePod(obj.material.waterBuoyancyScale);
        payload.WritePod(obj.water.buoyancy);
        payload.WritePod(obj.water.linearDrag);
        payload.WritePod(obj.water.angularDrag);
        payload.WriteVec3(obj.water.fluidVelocity);
        payload.WritePod(obj.trigger.targetObjectId);
        payload.WritePod(static_cast<uint8_t>(obj.trigger.togglePlayOnInteract ? 1 : 0));
        payload.WritePod(static_cast<uint8_t>(obj.trigger.triggeredByInteract ? 1 : 0));
        payload.WritePod(obj.characterAssetId);

        // v7: UV Adjust transform
        payload.WritePod(obj.uvOffset);
        payload.WritePod(obj.uvScale);
        payload.WritePod(obj.uvRotationRad);

        // v8: Entorno Grass + FEGO Fluid data
        payload.WritePod(static_cast<uint8_t>(obj.grass.enabled ? 1 : 0));
        payload.WritePod(static_cast<uint8_t>(obj.grass.objectCullingEnabled ? 1 : 0));
        payload.WritePod(obj.grass.cullingMarginMeters);
        payload.WriteVec3(obj.grass.measuredDimensionsMeters);
        payload.WritePod(obj.grass.measuredSurfaceAreaSqM);
        payload.WritePod(obj.grass.suggestedHeightMeters);
        payload.WritePod(obj.grass.suggestedDensityPerSqM);
        payload.WritePod(obj.grass.heightMeters);
        payload.WritePod(obj.grass.bladeWidthMeters);
        payload.WritePod(obj.grass.densityPerSqM);
        payload.WritePod(obj.grass.windStrength);
        payload.WritePod(obj.grass.windSpeed);
        payload.WritePod(obj.grass.brushRadiusMeters);
        payload.WriteVec3(obj.grass.baseColor);
        payload.WriteVec3(obj.grass.tipColor);
        payload.WritePod(obj.grass.boundsMinXY);
        payload.WritePod(obj.grass.boundsMaxXY);
        const uint32_t maskCount = static_cast<uint32_t>(obj.grass.paintMask.size());
        payload.WritePod(maskCount);
        if (maskCount > 0) {
            payload.WriteBytes(obj.grass.paintMask.data(), maskCount * sizeof(float));
        }

        payload.WritePod(static_cast<uint8_t>(obj.fluid.role));
        payload.WritePod(static_cast<uint8_t>(obj.fluid.preset));
        payload.WritePod(obj.fluid.targetContainerId);
        payload.WritePod(obj.fluid.sizeX);
        payload.WritePod(obj.fluid.sizeY);
        payload.WritePod(obj.fluid.maxDepth);
        payload.WritePod(obj.fluid.ps2Resolution);
        payload.WritePod(obj.fluid.timeScale);
        payload.WritePod(obj.fluid.flowSpeed);
        payload.WritePod(obj.fluid.damping);
        payload.WritePod(obj.fluid.velocitySmooth);
        payload.WritePod(obj.fluid.foamRate);
        payload.WritePod(obj.fluid.foamDissolveSpeed);
        payload.WritePod(obj.fluid.waveNoiseAmp);
        payload.WritePod(static_cast<uint8_t>(obj.fluid.fillSides ? 1 : 0));
        payload.WritePod(static_cast<uint8_t>(obj.fluid.fillBottom ? 1 : 0));
        payload.WriteVec3(obj.fluid.deepColor);
        payload.WriteVec3(obj.fluid.shallowColor);
        payload.WriteVec3(obj.fluid.foamColor);
        payload.WritePod(obj.fluid.alpha);
        payload.WritePod(obj.fluid.emissiveBoost);
        payload.WritePod(static_cast<uint8_t>(obj.fluid.enableSplashes ? 1 : 0));
        payload.WritePod(obj.fluid.splashRate);
        payload.WritePod(obj.fluid.splashScale);
        payload.WritePod(obj.fluid.splashVelocityScale);
        payload.WritePod(obj.fluid.emitRateMetersPerSec);
        payload.WriteVec3(obj.fluid.inflowVelocity);
        payload.WritePod(obj.fluid.effectorStrength);

        // v9: Interact Play/Reverse mode + FEGO Flowmap Bake + Follow Character Effector
        payload.WritePod(static_cast<uint8_t>(obj.trigger.interactPlayMode));
        payload.WritePod(static_cast<uint8_t>(obj.fluid.followCharacter ? 1 : 0));
        payload.WritePod(static_cast<uint8_t>(obj.fluid.bakedFlowmap ? 1 : 0));
        payload.WritePod(obj.fluid.flowmapNx);
        payload.WritePod(obj.fluid.flowmapNy);
        payload.WritePod(obj.fluid.flowmapCellW);
        payload.WritePod(obj.fluid.flowmapCellH);
        payload.WritePod(obj.fluid.flowmapBaseZ);
        const uint32_t flowCells = obj.fluid.bakedFlowmap
            ? static_cast<uint32_t>(std::min({
                  obj.fluid.bakedGroundH.size(),
                  obj.fluid.bakedDepth.size(),
                  obj.fluid.bakedVelocity.size(),
                  obj.fluid.bakedFoam.size()}))
            : 0u;
        payload.WritePod(flowCells);
        if (flowCells > 0) {
            payload.WriteBytes(obj.fluid.bakedGroundH.data(), flowCells * sizeof(float));
            payload.WriteBytes(obj.fluid.bakedDepth.data(), flowCells * sizeof(float));
            payload.WriteBytes(obj.fluid.bakedVelocity.data(), flowCells * sizeof(glm::vec2));
            payload.WriteBytes(obj.fluid.bakedFoam.data(), flowCells * sizeof(float));
        }

        // v10: Per-object FEGO fluid interaction opt-in
        payload.WritePod(static_cast<uint8_t>(obj.interactsWithFluid ? 1 : 0));

        // v11: Permanent Trigger lock to target object
        payload.WritePod(static_cast<uint8_t>(obj.trigger.lockedToObject ? 1 : 0));
        payload.WriteVec3(obj.trigger.lockedLocalOffset);

        // v12: Audio Trigger Box link & play-once option
        payload.WritePod(static_cast<uint8_t>(obj.audio.playOncePerTrigger ? 1 : 0));
        payload.WritePod(obj.audio.linkedTriggerId);

        // v13: BOGE (NVIDIA Blast) destructible config & triggering character actions
        payload.WritePod(static_cast<uint8_t>(obj.boge.enabled ? 1 : 0));
        payload.WritePod(static_cast<uint8_t>(obj.boge.complexity));
        payload.WritePod(obj.boge.fragmentCount);
        payload.WritePod(obj.boge.bondStrength);
        payload.WritePod(obj.boge.impactThreshold);
        payload.WritePod(obj.boge.damageRadiusMeters);
        payload.WritePod(obj.boge.scatterImpulse);
        payload.WritePod(obj.boge.fragmentMassScale);
        payload.WritePod(static_cast<uint8_t>(obj.boge.supportAnchoredBase ? 1 : 0));
        payload.WriteVec3(obj.boge.interiorColor);
        payload.WritePod(obj.boge.randomSeed);
        const uint32_t actCount = static_cast<uint32_t>(obj.boge.destroyActions.size());
        payload.WritePod(actCount);
        for (const auto& act : obj.boge.destroyActions) {
            payload.WritePod(static_cast<uint8_t>(act.role));
            payload.WritePod(act.clipId);
            payload.WriteString(act.displayName);
        }
    }

    // v6/v7: Third-Person Camera + Camera Culling + Skinned Characters & ALS Animations
    payload.WritePod(static_cast<uint8_t>(scene.thirdPersonCamera.enabled ? 1 : 0));
    payload.WritePod(scene.thirdPersonCamera.distanceMeters);
    payload.WritePod(scene.thirdPersonCamera.heightOffsetMeters);
    payload.WritePod(scene.thirdPersonCamera.shoulderOffsetMeters);
    payload.WritePod(scene.thirdPersonCamera.yaw);
    payload.WritePod(scene.thirdPersonCamera.pitch);
    payload.WritePod(scene.thirdPersonCamera.sensitivity);
    payload.WritePod(scene.thirdPersonCamera.smoothSpeed);
    payload.WritePod(scene.thirdPersonCamera.collisionRadiusMeters);
    payload.WritePod(static_cast<uint8_t>(scene.thirdPersonCamera.cameraCullingEnabled ? 1 : 0));
    payload.WritePod(scene.thirdPersonCamera.cullingMarginMeters);

    payload.WritePod(static_cast<uint32_t>(scene.characterAssets.size()));
    for (const auto& ca : scene.characterAssets) {
        payload.WritePod(ca.id);
        payload.WriteString(ca.name);
        payload.WriteString(ca.sourcePath);
        payload.WritePod(ca.heightMeters);
        payload.WritePod(ca.radiusMeters);
        payload.WriteVec3(ca.boundsMin);
        payload.WriteVec3(ca.boundsMax);
        payload.WritePod(ca.nextAnimId);
        payload.WritePod(static_cast<uint8_t>(ca.characterPhysicsApplied ? 1 : 0));
        payload.WritePod(ca.walkSpeed);
        payload.WritePod(ca.runSpeed);
        payload.WritePod(ca.crouchSpeed);
        payload.WritePod(ca.swimSpeed);
        payload.WritePod(ca.jumpSpeed);
        payload.WritePod(ca.maxSlopeDeg);
        payload.WritePod(ca.stepUpHeight);
        payload.WritePod(static_cast<uint8_t>(ca.enableFootIK ? 1 : 0));
        payload.WritePod(static_cast<uint8_t>(ca.enableWallHandIK ? 1 : 0));
        payload.WritePod(static_cast<uint32_t>(ca.bones.size()));
        payload.WritePod(static_cast<uint32_t>(ca.bindVertices.size()));
        payload.WritePod(static_cast<uint32_t>(ca.animations.size()));

        for (const auto& sb : ca.bones) {
            payload.WriteString(sb.name);
            payload.WritePod(sb.parentIndex);
            payload.WritePod(static_cast<uint8_t>(sb.region));
            payload.WriteVec3(sb.restLocalPos);
            payload.WriteQuat(glm::normalize(sb.restLocalRot));
            payload.WriteMat4(sb.invBindMatrix);
        }
        if (!ca.bindVertices.empty()) {
            payload.WriteBytes(ca.bindVertices.data(), ca.bindVertices.size() * sizeof(SkinnedVertex));
        }
        for (const auto& clip : ca.animations) {
            payload.WritePod(clip.id);
            payload.WriteString(clip.name);
            payload.WriteString(clip.sourcePath);
            payload.WritePod(static_cast<uint8_t>(clip.role));
            payload.WritePod(static_cast<uint8_t>(clip.binding.kind));
            payload.WritePod(clip.binding.primaryKey);
            payload.WritePod(clip.binding.modifierMask);
            payload.WriteString(clip.binding.displayLabel);
            payload.WritePod(clip.fps);
            payload.WritePod(clip.frameCount);
            payload.WritePod(clip.boneCount);
            payload.WritePod(static_cast<uint8_t>(clip.loop ? 1 : 0));
            payload.WritePod(static_cast<uint8_t>(clip.upperBodyOnly ? 1 : 0));
            payload.WritePod(static_cast<uint8_t>(clip.hasHoldPoint ? 1 : 0));
            payload.WritePod(clip.holdFrame);
            payload.WritePod(clip.releaseEndFrame);
            payload.WritePod(clip.speedScale);
            payload.WritePod(static_cast<uint32_t>(clip.samples.size()));
            for (const auto& sp : clip.samples) {
                payload.WriteVec3(sp.localPos);
                payload.WriteQuat(glm::normalize(sp.localRot));
                payload.WritePod(static_cast<uint8_t>(sp.hasTrack ? 1 : 0));
            }
        }
    }

    // v8: Scene Rain (Entorno) + FEGO global simulation flag
    payload.WritePod(static_cast<uint8_t>(scene.rain.enabled ? 1 : 0));
    payload.WritePod(scene.rain.intensity);
    payload.WritePod(scene.rain.fallSpeed);
    payload.WritePod(scene.rain.windXY);
    payload.WritePod(scene.rain.streakLengthMeters);
    payload.WritePod(scene.rain.splashIntensity);
    payload.WritePod(scene.rain.fogInfluence);
    payload.WritePod(scene.rain.wetnessGloss);
    payload.WritePod(scene.rain.alpha);
    payload.WriteVec3(scene.rain.color);
    payload.WritePod(static_cast<uint8_t>(scene.fegoSimulationActive ? 1 : 0));

    // v14: OGRE Render Engine PS2 GS/EE/Bloom/Texture/LightBaker settings
    {
        const auto& og = scene.ogreSettings;
        payload.WritePod(static_cast<uint8_t>(og.preset));
        payload.WritePod(static_cast<uint8_t>(og.gsResolution));
        payload.WritePod(og.interlaceScanlines);
        payload.WritePod(og.crtCurvature);
        payload.WritePod(og.gsDitherStrength);
        payload.WritePod(static_cast<uint8_t>(og.gs16BitQuantize ? 1 : 0));
        payload.WritePod(og.rcaCompositeChroma);
        payload.WritePod(og.vertexSnapJitter);
        payload.WritePod(og.bloomIntensity);
        payload.WritePod(og.bloomThreshold);
        payload.WritePod(og.bloomTintWarmth);
        payload.WritePod(og.defocusBlur);
        payload.WritePod(og.motionBlurAmount);
        payload.WritePod(static_cast<uint8_t>(og.textureFilter));
        payload.WritePod(og.textureMipLodBias);
        payload.WritePod(og.surfaceMicroGrit);
        payload.WritePod(static_cast<uint8_t>(og.clutPaletteQuantize ? 1 : 0));
        payload.WritePod(static_cast<int32_t>(og.clutColorLevels));
        payload.WritePod(og.exposure);
        payload.WritePod(og.shadowContrast);
        payload.WritePod(og.rimLightIntensity);
        payload.WritePod(og.globalClearCoat);
        payload.WritePod(og.globalWrapDiffuse);
        payload.WritePod(og.fogStartMeters);
        payload.WritePod(og.fogDensity);
        payload.WriteVec3(og.fogColor);
        payload.WriteVec3(og.colorGradeTint);
        payload.WritePod(og.bakeAoStrength);
        payload.WritePod(og.bakeBounceIntensity);
        payload.WritePod(og.bakeSoftness);
    }

    // v15/v16: Live .blend sync link, provenance flags & mtime ticks
    payload.WriteString(scene.linkedBlendPath);
    payload.WritePod(static_cast<uint32_t>(scene.objects.size()));
    for (const auto& obj : scene.objects) {
        payload.WritePod(static_cast<uint8_t>(obj.fromBlendSource ? 1 : 0));
    }
    payload.WritePod(scene.linkedBlendMtimeTicks);

    // v17: Trigger playVideoOnInteract + Per-object multi-material slots (1..9) and faceMaterialSlots
    payload.WritePod(static_cast<uint32_t>(scene.objects.size()));
    for (const auto& obj : scene.objects) {
        payload.WritePod(static_cast<uint8_t>(obj.trigger.playVideoOnInteract ? 1 : 0));
        const uint32_t slotCount = static_cast<uint32_t>(std::min<size_t>(obj.materialSlots.size(), 9));
        payload.WritePod(slotCount);
        for (uint32_t s = 0; s < slotCount; ++s) {
            payload.WritePod(obj.materialSlots[s]);
        }
        const uint32_t faceCount = static_cast<uint32_t>(obj.faceMaterialSlots.size());
        payload.WritePod(faceCount);
        if (faceCount > 0) {
            payload.WriteBytes(obj.faceMaterialSlots.data(), faceCount);
        }
    }

    // v18: BOGE optional prebaked collisionless trajectory & smooth fade-out toggle
    payload.WritePod(static_cast<uint32_t>(scene.objects.size()));
    for (const auto& obj : scene.objects) {
        payload.WritePod(static_cast<uint8_t>(obj.boge.prebakedDebrisFadeOut ? 1 : 0));
    }

    // v19: AnimationTrigger loop + GodRayData + NpcCompanionData
    payload.WritePod(static_cast<uint32_t>(scene.objects.size()));
    for (const auto& obj : scene.objects) {
        payload.WritePod(static_cast<uint8_t>(obj.trigger.animTriggerLoop ? 1 : 0));
        payload.WriteVec3(obj.godRay.color);
        payload.WritePod(obj.godRay.intensity);
        payload.WritePod(obj.godRay.beamDensity);
        payload.WritePod(obj.godRay.beamPitchDeg);
        payload.WritePod(obj.godRay.beamYawDeg);
        payload.WritePod(obj.godRay.edgeSoftness);
        payload.WritePod(obj.godRay.dustSpeed);
        payload.WritePod(static_cast<uint8_t>(obj.godRay.alignToSunLight ? 1 : 0));
        payload.WritePod(obj.npc.characterAssetId);
        payload.WritePod(static_cast<uint8_t>(obj.npc.enabled ? 1 : 0));
        payload.WritePod(obj.npc.followDistanceMeters);
        payload.WritePod(obj.npc.leadAheadRatio);
        payload.WritePod(obj.npc.walkSpeed);
        payload.WritePod(obj.npc.runSpeed);
    }

    // v20: TriggerData::matchTargetShape
    payload.WritePod(static_cast<uint32_t>(scene.objects.size()));
    for (const auto& obj : scene.objects) {
        payload.WritePod(static_cast<uint8_t>(obj.trigger.matchTargetShape ? 1 : 0));
    }

    // v21: Character sourceTexturePath + submeshes + morphTargets
    payload.WritePod(static_cast<uint32_t>(scene.characterAssets.size()));
    for (const auto& ca : scene.characterAssets) {
        payload.WriteString(ca.sourceTexturePath);
        payload.WritePod(static_cast<uint32_t>(ca.submeshes.size()));
        for (const auto& sm : ca.submeshes) {
            payload.WriteString(sm.name);
            payload.WritePod(sm.vertexStart);
            payload.WritePod(sm.vertexCount);
            payload.WritePod(static_cast<uint8_t>(sm.visible ? 1 : 0));
        }
        payload.WritePod(static_cast<uint32_t>(ca.morphTargets.size()));
        for (const auto& mt : ca.morphTargets) {
            payload.WriteString(mt.name);
            payload.WritePod(static_cast<uint32_t>(mt.deltaPositions.size()));
            if (!mt.deltaPositions.empty()) {
                payload.WriteBytes(mt.deltaPositions.data(), mt.deltaPositions.size() * sizeof(glm::vec3));
            }
        }
    }

    // v22: OGRE ambient / fog range / real-time shadows + MeshAsset UVs
    {
        const auto& og = scene.ogreSettings;
        payload.WriteVec3(og.ambientSkyColor);
        payload.WriteVec3(og.ambientGroundColor);
        payload.WritePod(og.fogRangeMeters);
        payload.WritePod(static_cast<uint8_t>(og.realtimeShadows ? 1 : 0));
        payload.WritePod(static_cast<int32_t>(og.shadowMapResolution));
        payload.WritePod(og.shadowStrength);
        payload.WritePod(og.shadowSoftness);
        payload.WritePod(og.shadowDistanceMeters);
        payload.WritePod(static_cast<uint32_t>(scene.meshAssets.size()));
        for (const auto& asset : scene.meshAssets) {
            const bool validUv = !asset.uvs.empty() && asset.uvs.size() == asset.vertices.size();
            payload.WritePod(static_cast<uint32_t>(validUv ? asset.uvs.size() : 0));
            if (validUv) {
                payload.WriteBytes(asset.uvs.data(), asset.uvs.size() * sizeof(glm::vec2));
            }
        }
    }

    // v23: ZEGO cloth settings + baked cloth caches (positions quantized to 16 bits inside the bake bounds)
    {
        const auto& zg = scene.zegoGlobal;
        payload.WritePod(static_cast<uint32_t>(2)); // ZEGO block layout (2: + ZEGO Vivo settings)
        payload.WritePod(static_cast<int32_t>(zg.quality));
        payload.WritePod(zg.windSpeed);
        payload.WritePod(zg.windAngleDeg);
        payload.WritePod(zg.airDensity);
        payload.WritePod(static_cast<uint8_t>(zg.sceneColliders ? 1 : 0));
        payload.WritePod(static_cast<uint8_t>(zg.invisibleFloor ? 1 : 0));
        payload.WritePod(static_cast<uint8_t>(zg.floorAuto ? 1 : 0));
        payload.WritePod(zg.floorZ);
        payload.WriteString(zg.solverPath);
        payload.WritePod(static_cast<uint32_t>(scene.objects.size()));
        for (const auto& obj : scene.objects) {
            const auto& z = obj.zego;
            payload.WritePod(static_cast<uint8_t>(z.enabled ? 1 : 0));
            if (!z.enabled) continue;
            payload.WritePod(static_cast<uint8_t>(z.preset));
            payload.WritePod(static_cast<uint8_t>(z.pinMode));
            payload.WritePod(z.densityKgM2);
            payload.WritePod(z.stiffness);
            payload.WritePod(z.poissonRatio);
            payload.WritePod(z.bendStiffness);
            payload.WritePod(z.strainLimit);
            payload.WritePod(z.friction);
            payload.WritePod(z.thicknessMm);
            const ZegoBakeCache* bake = z.bake.get();
            const bool hasBake = bake && bake->frameCount > 0 && bake->vertexCount > 0 &&
                bake->positions.size() == static_cast<size_t>(bake->frameCount) * bake->vertexCount;
            payload.WritePod(static_cast<uint8_t>(hasBake ? 1 : 0));
            if (!hasBake) continue;
            payload.WritePod(bake->vertexCount);
            payload.WritePod(bake->frameCount);
            payload.WritePod(bake->frameStart);
            payload.WritePod(bake->fps);
            payload.WritePod(bake->signature);
            payload.WriteVec3(bake->origin);
            payload.WritePod(static_cast<uint32_t>(bake->weldIndex.size()));
            payload.WriteBytes(bake->weldIndex.data(), bake->weldIndex.size() * sizeof(uint32_t));
            glm::vec3 bMin(std::numeric_limits<float>::max()), bMax(-std::numeric_limits<float>::max());
            for (const auto& p : bake->positions) {
                bMin = glm::min(bMin, p);
                bMax = glm::max(bMax, p);
            }
            payload.WriteVec3(bMin);
            payload.WriteVec3(bMax);
            const glm::vec3 ext = glm::max(bMax - bMin, glm::vec3(1e-6f));
            std::vector<uint16_t> q(bake->positions.size() * 3);
            for (size_t i = 0; i < bake->positions.size(); ++i) {
                const glm::vec3 t = glm::clamp((bake->positions[i] - bMin) / ext, glm::vec3(0.0f), glm::vec3(1.0f));
                q[i * 3 + 0] = static_cast<uint16_t>(std::lround(t.x * 65535.0f));
                q[i * 3 + 1] = static_cast<uint16_t>(std::lround(t.y * 65535.0f));
                q[i * 3 + 2] = static_cast<uint16_t>(std::lround(t.z * 65535.0f));
            }
            payload.WriteBytes(q.data(), q.size() * sizeof(uint16_t));
        }
        // Layout 2: ZEGO Vivo (real-time cloth in game)
        payload.WritePod(static_cast<int32_t>(zg.liveQuality));
        payload.WritePod(static_cast<int32_t>(zg.liveMaxActive));
        payload.WritePod(zg.liveMaxDistance);
        payload.WritePod(static_cast<uint8_t>(zg.livePresettle ? 1 : 0));
        for (const auto& obj : scene.objects) {
            if (!obj.zego.enabled) continue;
            payload.WritePod(static_cast<uint8_t>(obj.zego.liveInteraction ? 1 : 0));
            payload.WritePod(obj.zego.liveFollow);
        }
    }

    // v24: TriggerData::audioActivation
    for (const auto& obj : scene.objects) {
        payload.WritePod(static_cast<uint8_t>(obj.trigger.audioActivation));
    }

    WriteV25Block(payload, scene);
    WriteV26Block(payload, scene);

    // v27: CinematicMeshAnim::staysAfter
    for (const auto& c : scene.cinematics) {
        for (const auto& m : c.meshAnims) payload.WritePod(static_cast<uint8_t>(m.staysAfter ? 1 : 0));
    }

    WriteV28Block(payload, scene);
    WriteV29Block(payload, scene);
    for (const auto& base : {scene.landBase, scene.cityBase}) { // v30
        payload.WritePod(base ? base->stamp : int64_t{0});
        payload.WritePod(static_cast<uint32_t>(base ? base->bytes.size() : 0));
        if (base) payload.WriteBytes(base->bytes.data(), base->bytes.size());
    }
    WriteV31Block(payload, scene);
    WriteV32Block(payload, scene);
    WriteV33Block(payload, scene);
    WriteV34Block(payload, scene);

    const auto& bytes = payload.Data();
    OgeFileHeader header{};
    std::memcpy(header.magic, kOgeMagic.data(), kOgeMagic.size());
    std::memcpy(header.signature, kOgeSignature.data(), kOgeSignature.size());
    header.formatVersion = kFormatVersionV34;
    header.unitSystem = metric::kMetricUnitSystemId;
    header.metersPerUnit = metric::kMetersPerUnit;
    header.gravityZ = scene.pegoGlobal.gravityZ;
    header.objectCount = static_cast<uint32_t>(scene.objects.size());
    header.payloadCrc32 = ComputeCrc32(bytes.data(), bytes.size());

    outBytes.resize(sizeof(header) + bytes.size());
    std::memcpy(outBytes.data(), &header, sizeof(header));
    if (!bytes.empty()) {
        std::memcpy(outBytes.data() + sizeof(header), bytes.data(), bytes.size());
    }
    return true;
}

bool DeserializeSceneFromBytes(
    const uint8_t* data,
    size_t size,
    const std::string& sourceLabel,
    Scene& outScene,
    std::string* outError
) {
    if (!data || size < sizeof(OgeFileHeader)) {
        SetError(outError, "Archivo invalido: no corresponde al formato exclusivo de OGE.");
        return false;
    }

    OgeFileHeader header{};
    std::memcpy(&header, data, sizeof(header));

    if (std::memcmp(header.magic, kOgeMagic.data(), kOgeMagic.size()) != 0 ||
        std::memcmp(header.signature, kOgeSignature.data(), kOgeSignature.size()) != 0) {
        SetError(outError, "Firma invalida: este archivo no pertenece a Otro Game Engine (.oge).");
        return false;
    }

    if (header.formatVersion != kFormatVersionV1 &&
        header.formatVersion != kFormatVersionV2 &&
        header.formatVersion != kFormatVersionV3 &&
        header.formatVersion != kFormatVersionV4 &&
        header.formatVersion != kFormatVersionV6 &&
        header.formatVersion != kFormatVersionV7 &&
        header.formatVersion != kFormatVersionV8 &&
        header.formatVersion != kFormatVersionV9 &&
        header.formatVersion != kFormatVersionV10 &&
        header.formatVersion != kFormatVersionV11 &&
        header.formatVersion != kFormatVersionV12 &&
        header.formatVersion != kFormatVersionV13 &&
        header.formatVersion != kFormatVersionV14 &&
        header.formatVersion != kFormatVersionV15 &&
        header.formatVersion != kFormatVersionV16 &&
        header.formatVersion != kFormatVersionV17 &&
        header.formatVersion != kFormatVersionV18 &&
        header.formatVersion != kFormatVersionV19 &&
        header.formatVersion != kFormatVersionV20 &&
        header.formatVersion != kFormatVersionV21 &&
        header.formatVersion != kFormatVersionV22 &&
        header.formatVersion != kFormatVersionV23 &&
        header.formatVersion != kFormatVersionV24 &&
        header.formatVersion != kFormatVersionV25 &&
        header.formatVersion != kFormatVersionV26 &&
        header.formatVersion != kFormatVersionV27 &&
        header.formatVersion != kFormatVersionV28 &&
        header.formatVersion != kFormatVersionV29 &&
        header.formatVersion != kFormatVersionV30 &&
        header.formatVersion != kFormatVersionV31 &&
        header.formatVersion != kFormatVersionV32 &&
        header.formatVersion != kFormatVersionV33 &&
        header.formatVersion != kFormatVersionV34) {
        SetError(outError, "Version de archivo .oge no soportada por esta version de OGE.");
        return false;
    }

    if (header.unitSystem != metric::kMetricUnitSystemId || header.metersPerUnit <= 0.0f) {
        SetError(outError, "Sistema de medidas incompatible: OGE requiere sistema metrico.");
        return false;
    }

    if (header.objectCount > kMaxObjectsInScene) {
        SetError(outError, "El archivo .oge excede el limite de objetos soportado.");
        return false;
    }

    const size_t payloadSize = size - sizeof(OgeFileHeader);
    const uint8_t* payloadPtr = data + sizeof(OgeFileHeader);
    const uint32_t actualCrc = ComputeCrc32(payloadPtr, payloadSize);
    if (actualCrc != header.payloadCrc32) {
        SetError(outError, "Verificacion de integridad fallida: el archivo .oge esta corrupto o modificado.");
        return false;
    }

    BinaryReader reader(payloadPtr, payloadSize);
    Scene parsed;
    parsed.sourcePath = sourceLabel;

    if (!reader.ReadString(parsed.name) ||
        !reader.ReadVec3(parsed.cameraTarget) ||
        !reader.ReadPod(parsed.cameraDistance) ||
        !reader.ReadPod(parsed.cameraYaw) ||
        !reader.ReadPod(parsed.cameraPitch)) {
        SetError(outError, "Metadatos de escena .oge invalidos.");
        return false;
    }

    const bool ok = (header.formatVersion == kFormatVersionV1)
        ? ParseV1Payload(reader, header.objectCount, parsed, outError)
        : ParseV2OrV3Payload(reader, header.objectCount, header.formatVersion, parsed, outError);

    if (!ok) {
        return false;
    }

    if (!reader.AtEnd()) {
        SetError(outError, "Datos inesperados al final del archivo .oge.");
        return false;
    }

    outScene = std::move(parsed);
    return true;
}

bool WriteOgeEnvelopeFile(
    const std::string& filePath,
    uint32_t formatVersion,
    float gravityZ,
    uint32_t objectCount,
    const std::vector<uint8_t>& payload,
    std::string* outError
) {
    const std::filesystem::path path = PathFromUtf8(filePath);
    if (!HasOgeExtension(path)) {
        SetError(outError, "El archivo debe tener extension .oge.");
        return false;
    }

    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    OgeFileHeader header{};
    std::memcpy(header.magic, kOgeMagic.data(), kOgeMagic.size());
    std::memcpy(header.signature, kOgeSignature.data(), kOgeSignature.size());
    header.formatVersion = formatVersion;
    header.unitSystem = metric::kMetricUnitSystemId;
    header.metersPerUnit = metric::kMetersPerUnit;
    header.gravityZ = gravityZ;
    header.objectCount = objectCount;
    header.payloadCrc32 = ComputeCrc32(payload.data(), payload.size());

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file.is_open()) {
        SetError(outError, "No se pudo crear el archivo .oge.");
        return false;
    }

    file.write(reinterpret_cast<const char*>(&header), sizeof(header));
    if (!payload.empty()) {
        file.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
    }
    if (!file.good()) {
        SetError(outError, "Error al escribir el archivo .oge.");
        return false;
    }
    return true;
}

bool ReadOgeEnvelopeFile(
    const std::string& filePath,
    uint32_t& outFormatVersion,
    std::vector<uint8_t>& outPayload,
    std::string* outError
) {
    const std::filesystem::path path = PathFromUtf8(filePath);
    if (!HasOgeExtension(path)) {
        SetError(outError, "Formato incompatible: OGE solo abre archivos exclusivos .oge.");
        return false;
    }

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        SetError(outError, "No se pudo abrir el archivo .oge seleccionado.");
        return false;
    }

    const std::streampos fileSizePos = file.tellg();
    if (fileSizePos < static_cast<std::streampos>(sizeof(OgeFileHeader))) {
        SetError(outError, "Archivo invalido: no corresponde al formato exclusivo de OGE.");
        return false;
    }
    const size_t totalSize = static_cast<size_t>(fileSizePos);
    file.seekg(0, std::ios::beg);

    OgeFileHeader header{};
    if (!file.read(reinterpret_cast<char*>(&header), sizeof(header))) {
        SetError(outError, "No se pudo leer la cabecera del archivo .oge.");
        return false;
    }

    if (std::memcmp(header.magic, kOgeMagic.data(), kOgeMagic.size()) != 0 ||
        std::memcmp(header.signature, kOgeSignature.data(), kOgeSignature.size()) != 0) {
        SetError(outError, "Firma invalida: este archivo no pertenece a Otro Game Engine (.oge).");
        return false;
    }

    if (header.formatVersion < kFormatVersionV1 || header.formatVersion > kFormatVersionV34) {
        SetError(outError, "Version de archivo .oge no soportada por esta version de OGE.");
        return false;
    }

    if (header.unitSystem != metric::kMetricUnitSystemId || header.metersPerUnit <= 0.0f) {
        SetError(outError, "Sistema de medidas incompatible: OGE requiere sistema metrico.");
        return false;
    }

    if (header.objectCount > kMaxObjectsInScene) {
        SetError(outError, "El archivo .oge excede el limite de objetos soportado.");
        return false;
    }

    const size_t payloadSize = totalSize - sizeof(OgeFileHeader);
    outPayload.resize(payloadSize);
    if (payloadSize > 0 && !file.read(reinterpret_cast<char*>(outPayload.data()), static_cast<std::streamsize>(payloadSize))) {
        SetError(outError, "Archivo .oge truncado o danado.");
        return false;
    }

    if (ComputeCrc32(outPayload.data(), outPayload.size()) != header.payloadCrc32) {
        SetError(outError, "Verificacion de integridad fallida: el archivo .oge esta corrupto o modificado.");
        return false;
    }

    outFormatVersion = header.formatVersion;
    return true;
}

bool SaveOgeScene(const std::string& filePath, const Scene& scene, std::string* outError) {
    const std::filesystem::path path = PathFromUtf8(filePath);
    if (!HasOgeExtension(path)) {
        SetError(outError, "El archivo debe tener extension .oge.");
        return false;
    }

    std::vector<uint8_t> bytes;
    if (!SerializeSceneToBytes(scene, bytes, outError)) {
        return false;
    }

    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file.is_open()) {
        SetError(outError, "No se pudo crear el archivo .oge.");
        return false;
    }

    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file.good()) {
        SetError(outError, "Error al escribir el archivo .oge.");
        return false;
    }
    return true;
}

bool LoadOgeScene(const std::string& filePath, Scene& outScene, std::string* outError) {
    uint32_t version = 0;
    std::vector<uint8_t> payload;
    if (!ReadOgeEnvelopeFile(filePath, version, payload, outError)) {
        return false;
    }

    if (version == kFormatVersionV5) {
        // V5 payload starts with GameBundle PackHeader (24 bytes) + titleLen + title + sceneBlobLen + sceneBlob
        constexpr size_t kPackHeaderSize = 24;
        if (payload.size() <= kPackHeaderSize + 8) {
            SetError(outError, "Proyecto .oge v5 invalido.");
            return false;
        }
        BinaryReader br(payload.data() + kPackHeaderSize, payload.size() - kPackHeaderSize);
        std::string title;
        uint32_t sceneBlobLen = 0;
        if (!br.ReadString(title) || !br.ReadPod(sceneBlobLen) || sceneBlobLen == 0) {
            SetError(outError, "Escena embebida invalida en proyecto .oge v5.");
            return false;
        }
        std::vector<uint8_t> sceneBytes(sceneBlobLen);
        if (!br.ReadBytes(sceneBytes.data(), sceneBlobLen)) {
            SetError(outError, "Escena truncada en proyecto .oge v5.");
            return false;
        }
        return DeserializeSceneFromBytes(sceneBytes.data(), sceneBytes.size(), filePath, outScene, outError);
    }

    const std::filesystem::path path = PathFromUtf8(filePath);
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        SetError(outError, "No se pudo abrir el archivo .oge seleccionado.");
        return false;
    }
    const size_t totalSize = static_cast<size_t>(file.tellg());
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> fileBytes(totalSize);
    if (!file.read(reinterpret_cast<char*>(fileBytes.data()), static_cast<std::streamsize>(totalSize))) {
        SetError(outError, "Archivo .oge truncado o danado.");
        return false;
    }
    return DeserializeSceneFromBytes(fileBytes.data(), fileBytes.size(), filePath, outScene, outError);
}

} // namespace oge
