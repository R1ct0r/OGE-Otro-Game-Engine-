#include "runtime/game_pack.hpp"

#include "scene/oge_format.hpp"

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
#include <array>
#include <cstring>
#include <fstream>

namespace oge {

namespace {

constexpr std::array<char, 8> kPackMagic = {'O', 'G', 'E', 'P', 'A', 'C', 'K', '1'};
constexpr std::array<char, 8> kTrailerMagic = {'O', 'G', 'E', 'G', 'P', 'K', 'F', 'T'};
constexpr uint32_t kPackVersion = 4;
constexpr uint32_t kMaxBytes = 512u * 1024u * 1024u;

#pragma pack(push, 1)
struct PackHeader {
    char magic[8];
    uint32_t version;
    uint32_t payloadCrc32;
    uint64_t payloadSize;
};

struct PackTrailer {
    uint64_t bundleSize;
    char magic[8];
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

class PackWriter {
public:
    void WriteBytes(const void* data, size_t size) {
        if (size == 0) return;
        const auto* p = static_cast<const uint8_t*>(data);
        buf_.insert(buf_.end(), p, p + size);
    }

    template <typename T>
    void WritePod(const T& v) {
        WriteBytes(&v, sizeof(T));
    }

    void WriteString(const std::string& s) {
        const uint32_t len = static_cast<uint32_t>(std::min<size_t>(s.size(), 65536u));
        WritePod(len);
        if (len > 0) WriteBytes(s.data(), len);
    }

    void WriteBlob(const std::vector<uint8_t>& b) {
        const uint32_t len = static_cast<uint32_t>(b.size());
        WritePod(len);
        if (len > 0) WriteBytes(b.data(), len);
    }

    const std::vector<uint8_t>& Data() const { return buf_; }

private:
    std::vector<uint8_t> buf_;
};

class PackReader {
public:
    PackReader(const uint8_t* data, size_t size) : data_(data), size_(size) {}

    bool ReadBytes(void* out, size_t size) {
        if (offset_ + size > size_) return false;
        if (size > 0) std::memcpy(out, data_ + offset_, size);
        offset_ += size;
        return true;
    }

    template <typename T>
    bool ReadPod(T& out) {
        return ReadBytes(&out, sizeof(T));
    }

    bool ReadString(std::string& out) {
        uint32_t len = 0;
        if (!ReadPod(len) || len > 65536u) return false;
        out.resize(len);
        return len == 0 || ReadBytes(out.data(), len);
    }

    bool ReadBlob(std::vector<uint8_t>& out) {
        uint32_t len = 0;
        if (!ReadPod(len) || len > kMaxBytes) return false;
        out.resize(len);
        return len == 0 || ReadBytes(out.data(), len);
    }

    bool AtEnd() const { return offset_ == size_; }

private:
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    size_t offset_ = 0;
};

void WriteMaterialGraph(PackWriter& w, const OgreMaterialGraph& g) {
    w.WritePod(g.id);
    w.WriteString(g.name);
    w.WritePod(g.nextNodeId);
    w.WritePod(g.nextLinkId);
    w.WritePod(g.selectedNodeId);
    w.WritePod(g.panOffset);
    w.WritePod(g.zoom);

    w.WritePod(static_cast<uint32_t>(g.nodes.size()));
    for (const auto& n : g.nodes) {
        w.WritePod(n.id);
        w.WritePod(static_cast<uint8_t>(n.type));
        w.WriteString(n.title);
        w.WritePod(n.canvasPos);

        w.WritePod(n.baseColor);
        w.WritePod(n.alpha);
        w.WritePod(static_cast<uint8_t>(n.gsAlphaMode));
        w.WritePod(n.alphaCutoff);
        w.WritePod(n.roughness);
        w.WritePod(n.gsSpecular);
        w.WritePod(n.normalStrength);

        w.WritePod(n.metallic);
        w.WritePod(n.envReflection);
        w.WritePod(n.anisotropy);

        w.WritePod(n.glassOpacity);
        w.WritePod(n.glassFresnel);
        w.WritePod(n.glassIor);

        w.WritePod(n.waterDeepColor);
        w.WritePod(n.waterShallowColor);
        w.WritePod(n.waveSpeed);
        w.WritePod(n.waveScale);
        w.WritePod(n.waveAmplitude);

        w.WritePod(n.emissiveColor);
        w.WritePod(n.emissiveIntensity);
        w.WritePod(n.emissivePulseHz);

        w.WritePod(n.furRootColor);
        w.WritePod(n.furTipColor);
        w.WritePod(n.furLengthMeters);
        w.WritePod(n.furDensity);
        w.WritePod(n.furShellCount);
        w.WritePod(n.furGravityDroop);

        w.WritePod(n.volumeColor);
        w.WritePod(n.volumeDensity);
        w.WritePod(n.volumeSoftness);
        w.WritePod(n.volumeTurbulence);

        w.WritePod(n.envTextureId);
        w.WriteString(n.envImageName);
        w.WritePod(static_cast<uint8_t>(n.envIsSimilHdri ? 1 : 0));
        w.WritePod(n.envExposure);
        w.WritePod(n.envSimilBoost);
        w.WritePod(n.envRotationDeg);

        w.WritePod(n.textureId);
        w.WriteString(n.textureName);

        w.WritePod(static_cast<uint8_t>(n.bakedReady ? 1 : 0));
        w.WritePod(n.bakedVertexCount);
        w.WritePod(n.bakedLightCount);
        w.WritePod(static_cast<uint8_t>(n.autoBakeDirty ? 1 : 0));

        // v3: PS2 enhanced surface attributes
        w.WritePod(n.clearCoat);
        w.WritePod(n.rimBoost);
        w.WritePod(n.wrapDiffuse);
        w.WritePod(n.detailGrit);

        // v4: Base material video flag
        w.WritePod(static_cast<uint8_t>(n.isVideo ? 1 : 0));
    }

    w.WritePod(static_cast<uint32_t>(g.links.size()));
    for (const auto& l : g.links) {
        w.WritePod(l.id);
        w.WritePod(l.fromNodeId);
        w.WritePod(l.fromSocket);
        w.WritePod(l.toNodeId);
        w.WritePod(l.toSocket);
    }
}

bool ReadMaterialGraph(PackReader& r, OgreMaterialGraph& g, uint32_t packVersion) {
    if (!r.ReadPod(g.id) ||
        !r.ReadString(g.name) ||
        !r.ReadPod(g.nextNodeId) ||
        !r.ReadPod(g.nextLinkId) ||
        !r.ReadPod(g.selectedNodeId) ||
        !r.ReadPod(g.panOffset) ||
        !r.ReadPod(g.zoom)) {
        return false;
    }

    uint32_t nodeCount = 0;
    if (!r.ReadPod(nodeCount) || nodeCount > 4096) return false;
    g.nodes.resize(nodeCount);
    for (uint32_t i = 0; i < nodeCount; ++i) {
        OgreNode& n = g.nodes[i];
        uint8_t typeRaw = 0, gsModeRaw = 0, similRaw = 0, bakedRaw = 0, dirtyRaw = 0;
        if (!r.ReadPod(n.id) || !r.ReadPod(typeRaw) || !r.ReadString(n.title) || !r.ReadPod(n.canvasPos)) return false;
        n.type = static_cast<OgreNodeType>(typeRaw);

        if (!r.ReadPod(n.baseColor) || !r.ReadPod(n.alpha) || !r.ReadPod(gsModeRaw) ||
            !r.ReadPod(n.alphaCutoff) || !r.ReadPod(n.roughness) || !r.ReadPod(n.gsSpecular) ||
            !r.ReadPod(n.normalStrength)) {
            return false;
        }
        n.gsAlphaMode = static_cast<GsAlphaMode>(gsModeRaw);

        if (!r.ReadPod(n.metallic) || !r.ReadPod(n.envReflection) || !r.ReadPod(n.anisotropy) ||
            !r.ReadPod(n.glassOpacity) || !r.ReadPod(n.glassFresnel) || !r.ReadPod(n.glassIor) ||
            !r.ReadPod(n.waterDeepColor) || !r.ReadPod(n.waterShallowColor) ||
            !r.ReadPod(n.waveSpeed) || !r.ReadPod(n.waveScale) || !r.ReadPod(n.waveAmplitude) ||
            !r.ReadPod(n.emissiveColor) || !r.ReadPod(n.emissiveIntensity) || !r.ReadPod(n.emissivePulseHz) ||
            !r.ReadPod(n.furRootColor) || !r.ReadPod(n.furTipColor) || !r.ReadPod(n.furLengthMeters) ||
            !r.ReadPod(n.furDensity) || !r.ReadPod(n.furShellCount) || !r.ReadPod(n.furGravityDroop) ||
            !r.ReadPod(n.volumeColor) || !r.ReadPod(n.volumeDensity) || !r.ReadPod(n.volumeSoftness) ||
            !r.ReadPod(n.volumeTurbulence) ||
            !r.ReadPod(n.envTextureId) || !r.ReadString(n.envImageName) || !r.ReadPod(similRaw) ||
            !r.ReadPod(n.envExposure) || !r.ReadPod(n.envSimilBoost) || !r.ReadPod(n.envRotationDeg) ||
            !r.ReadPod(n.textureId) || !r.ReadString(n.textureName) ||
            !r.ReadPod(bakedRaw) || !r.ReadPod(n.bakedVertexCount) || !r.ReadPod(n.bakedLightCount) ||
            !r.ReadPod(dirtyRaw)) {
            return false;
        }
        n.envIsSimilHdri = (similRaw != 0);
        n.bakedReady = (bakedRaw != 0);
        n.autoBakeDirty = (dirtyRaw != 0);
        if (packVersion >= 3) {
            if (!r.ReadPod(n.clearCoat) || !r.ReadPod(n.rimBoost) ||
                !r.ReadPod(n.wrapDiffuse) || !r.ReadPod(n.detailGrit)) {
                return false;
            }
        }
        if (packVersion >= 4) {
            uint8_t vidRaw = 0;
            if (!r.ReadPod(vidRaw)) return false;
            n.isVideo = (vidRaw != 0);
        }
    }

    uint32_t linkCount = 0;
    if (!r.ReadPod(linkCount) || linkCount > 8192) return false;
    g.links.resize(linkCount);
    for (uint32_t i = 0; i < linkCount; ++i) {
        OgreNodeLink& l = g.links[i];
        if (!r.ReadPod(l.id) || !r.ReadPod(l.fromNodeId) || !r.ReadPod(l.fromSocket) ||
            !r.ReadPod(l.toNodeId) || !r.ReadPod(l.toSocket)) {
            return false;
        }
    }
    return true;
}

} // namespace

bool SerializeGameBundle(const GameBundle& bundle, std::vector<uint8_t>& outBytes, std::string* outError) {
    std::vector<uint8_t> sceneBytes;
    if (!SerializeSceneToBytes(bundle.scene, sceneBytes, outError)) {
        return false;
    }

    PackWriter w;
    w.WriteString(bundle.gameTitle);
    w.WriteBlob(sceneBytes);
    w.WritePod(static_cast<uint8_t>(bundle.renderMode));
    w.WritePod(bundle.ogreBloomIntensity);
    w.WritePod(bundle.ogreBlurIntensity);

    // Materials library (environment + per-object graphs)
    WriteMaterialGraph(w, bundle.materials.GetEnvironmentGraph());
    const auto& graphs = bundle.materials.Graphs();
    w.WritePod(static_cast<uint32_t>(graphs.size()));
    for (const auto& [matId, g] : graphs) {
        w.WritePod(matId);
        WriteMaterialGraph(w, g);
    }

    // PS2-compressed textures
    w.WritePod(static_cast<uint32_t>(bundle.packedTextures.size()));
    for (const auto& t : bundle.packedTextures) {
        w.WritePod(t.id);
        w.WritePod(t.width);
        w.WritePod(t.height);
        w.WritePod(static_cast<uint8_t>(t.isHdri ? 1 : 0));
        w.WritePod(static_cast<uint8_t>(t.hasAlphaTransparency ? 1 : 0));
        w.WriteString(t.displayName);
        w.WriteBlob(t.rgba8Pixels);
        const uint32_t floatCount = static_cast<uint32_t>(t.rgba32fPixels.size());
        w.WritePod(floatCount);
        if (floatCount > 0) {
            w.WriteBytes(t.rgba32fPixels.data(), static_cast<size_t>(floatCount) * sizeof(float));
        }

        // v4: Video texture stream bytes
        w.WritePod(static_cast<uint8_t>(t.isVideo ? 1 : 0));
        w.WritePod(t.videoFps);
        w.WritePod(t.videoDurationSec);
        w.WriteBlob(t.encodedVideoBytes);
    }

    // Pre-baked animated light frames
    w.WritePod(static_cast<uint32_t>(bundle.animatedBakedLights.size()));
    for (const auto& [objId, frames] : bundle.animatedBakedLights) {
        w.WritePod(objId);
        w.WritePod(static_cast<uint32_t>(frames.size()));
        for (const auto& f : frames) {
            w.WritePod(f.frame);
            const uint32_t colCount = static_cast<uint32_t>(f.colors.size());
            w.WritePod(colCount);
            if (colCount > 0) {
                w.WriteBytes(f.colors.data(), static_cast<size_t>(colCount) * sizeof(glm::vec3));
            }
        }
    }

    // Packed audio assets (v2)
    w.WritePod(static_cast<uint32_t>(bundle.packedAudioAssets.size()));
    for (const auto& a : bundle.packedAudioAssets) {
        w.WritePod(a.id);
        w.WriteString(a.displayName);
        w.WriteBlob(a.encodedBytes);
    }

    const auto& payload = w.Data();
    PackHeader header{};
    std::memcpy(header.magic, kPackMagic.data(), kPackMagic.size());
    header.version = kPackVersion;
    header.payloadCrc32 = ComputeCrc32(payload.data(), payload.size());
    header.payloadSize = static_cast<uint64_t>(payload.size());

    outBytes.resize(sizeof(header) + payload.size());
    std::memcpy(outBytes.data(), &header, sizeof(header));
    if (!payload.empty()) {
        std::memcpy(outBytes.data() + sizeof(header), payload.data(), payload.size());
    }
    return true;
}

bool DeserializeGameBundle(const uint8_t* data, size_t size, GameBundle& outBundle, std::string* outError) {
    if (!data || size < sizeof(PackHeader)) {
        if (outError) *outError = "Paquete de juego OGE invalido o vacio.";
        return false;
    }

    PackHeader header{};
    std::memcpy(&header, data, sizeof(header));
    if (std::memcmp(header.magic, kPackMagic.data(), kPackMagic.size()) != 0 ||
        header.version < 2 || header.version > kPackVersion) {
        if (outError) *outError = "Cabecera de paquete OGE no reconocida.";
        return false;
    }
    if (header.payloadSize > kMaxBytes || sizeof(PackHeader) + header.payloadSize != size) {
        if (outError) *outError = "Tamano de paquete OGE inconsistente.";
        return false;
    }

    const uint8_t* payloadPtr = data + sizeof(PackHeader);
    const size_t payloadSize = static_cast<size_t>(header.payloadSize);
    if (ComputeCrc32(payloadPtr, payloadSize) != header.payloadCrc32) {
        if (outError) *outError = "Integridad del paquete OGE comprometida (CRC32).";
        return false;
    }

    PackReader r(payloadPtr, payloadSize);
    GameBundle parsed;
    std::vector<uint8_t> sceneBytes;
    uint8_t renderModeRaw = 0;

    if (!r.ReadString(parsed.gameTitle) ||
        !r.ReadBlob(sceneBytes) ||
        !r.ReadPod(renderModeRaw) ||
        !r.ReadPod(parsed.ogreBloomIntensity) ||
        !r.ReadPod(parsed.ogreBlurIntensity)) {
        if (outError) *outError = "Metadatos del paquete OGE invalidos.";
        return false;
    }
    parsed.renderMode = renderModeRaw == static_cast<uint8_t>(RenderMode::OGRE)   ? RenderMode::OGRE
                        : renderModeRaw == static_cast<uint8_t>(RenderMode::NOGE) ? RenderMode::NOGE
                                                                                  : RenderMode::Normal;

    if (!DeserializeSceneFromBytes(sceneBytes.data(), sceneBytes.size(), parsed.gameTitle, parsed.scene, outError)) {
        return false;
    }

    parsed.materials.Clear();
    OgreMaterialGraph envGraph;
    if (!ReadMaterialGraph(r, envGraph, header.version)) {
        if (outError) *outError = "Grafo de entorno OGRE invalido en el paquete.";
        return false;
    }
    parsed.materials.SetEnvironmentGraph(std::move(envGraph));

    uint32_t graphCount = 0;
    if (!r.ReadPod(graphCount) || graphCount > 8192) {
        if (outError) *outError = "Cantidad de materiales invalida en el paquete.";
        return false;
    }
    for (uint32_t i = 0; i < graphCount; ++i) {
        uint32_t matId = 0;
        OgreMaterialGraph g;
        if (!r.ReadPod(matId) || !ReadMaterialGraph(r, g, header.version)) {
            if (outError) *outError = "Material OGRE corrupto en el paquete.";
            return false;
        }
        parsed.materials.SetGraph(matId, std::move(g));
    }

    uint32_t texCount = 0;
    if (!r.ReadPod(texCount) || texCount > 4096) {
        if (outError) *outError = "Cantidad de texturas invalida en el paquete.";
        return false;
    }
    parsed.packedTextures.resize(texCount);
    for (uint32_t i = 0; i < texCount; ++i) {
        LoadedTexture& t = parsed.packedTextures[i];
        uint8_t isHdriRaw = 0, hasAlphaRaw = 0;
        uint32_t floatCount = 0;
        if (!r.ReadPod(t.id) || !r.ReadPod(t.width) || !r.ReadPod(t.height) ||
            !r.ReadPod(isHdriRaw) || !r.ReadPod(hasAlphaRaw) ||
            !r.ReadString(t.displayName) || !r.ReadBlob(t.rgba8Pixels) || !r.ReadPod(floatCount)) {
            if (outError) *outError = "Textura corrupta en el paquete.";
            return false;
        }
        if (floatCount > 4u * 1024u * 1024u) {
            if (outError) *outError = "Textura HDRI excede limite permitido.";
            return false;
        }
        t.isHdri = (isHdriRaw != 0);
        t.hasAlphaTransparency = (hasAlphaRaw != 0);
        t.rgba32fPixels.resize(floatCount);
        if (floatCount > 0 && !r.ReadBytes(t.rgba32fPixels.data(), static_cast<size_t>(floatCount) * sizeof(float))) {
            if (outError) *outError = "Datos HDRI truncados en el paquete.";
            return false;
        }
        if (header.version >= 4) {
            uint8_t vidRaw = 0;
            if (!r.ReadPod(vidRaw) || !r.ReadPod(t.videoFps) || !r.ReadPod(t.videoDurationSec) ||
                !r.ReadBlob(t.encodedVideoBytes)) {
                if (outError) *outError = "Datos de video v4 truncados en el paquete.";
                return false;
            }
            t.isVideo = (vidRaw != 0);
        }
    }

    uint32_t bakedObjCount = 0;
    if (!r.ReadPod(bakedObjCount) || bakedObjCount > 8192) {
        if (outError) *outError = "Cantidad de lightmaps horneados invalida.";
        return false;
    }
    for (uint32_t i = 0; i < bakedObjCount; ++i) {
        uint32_t objId = 0, frameCount = 0;
        if (!r.ReadPod(objId) || !r.ReadPod(frameCount) || frameCount > 10000) {
            if (outError) *outError = "Datos de iluminacion horneada invalidos.";
            return false;
        }
        std::vector<BakedFrameData> frames(frameCount);
        for (uint32_t f = 0; f < frameCount; ++f) {
            uint32_t colCount = 0;
            if (!r.ReadPod(frames[f].frame) || !r.ReadPod(colCount) || colCount > 2000000) {
                if (outError) *outError = "Frame horneado invalido.";
                return false;
            }
            frames[f].colors.resize(colCount);
            if (colCount > 0 && !r.ReadBytes(frames[f].colors.data(), static_cast<size_t>(colCount) * sizeof(glm::vec3))) {
                if (outError) *outError = "Colores horneados truncados.";
                return false;
            }
        }
        parsed.animatedBakedLights[objId] = std::move(frames);
    }

    uint32_t audioCount = 0;
    if (!r.ReadPod(audioCount) || audioCount > 2048) {
        if (outError) *outError = "Cantidad de audios invalida en el paquete.";
        return false;
    }
    parsed.packedAudioAssets.resize(audioCount);
    for (uint32_t i = 0; i < audioCount; ++i) {
        AudioAsset& a = parsed.packedAudioAssets[i];
        if (!r.ReadPod(a.id) || !r.ReadString(a.displayName) || !r.ReadBlob(a.encodedBytes)) {
            if (outError) *outError = "Recurso de audio corrupto en el paquete.";
            return false;
        }
    }

    if (!r.AtEnd()) {
        if (outError) *outError = "Datos residuales en paquete de juego OGE.";
        return false;
    }

    outBundle = std::move(parsed);
    return true;
}

bool LoadEmbeddedGameBundle(std::vector<uint8_t>& outBytes, std::string* outError) {
#ifdef _WIN32
    // 1. Check Win32 RT_RCDATA (10) resource embedded during compile/resource packaging
    if (HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(kGameBundleResourceId), MAKEINTRESOURCEW(10))) {
        if (HGLOBAL hData = LoadResource(nullptr, res)) {
            const DWORD sz = SizeofResource(nullptr, res);
            const void* ptr = LockResource(hData);
            if (ptr && sz > 0) {
                outBytes.resize(sz);
                std::memcpy(outBytes.data(), ptr, sz);
                return true;
            }
        }
    }

    // 2. Check appended PE binary trailer fallback
    wchar_t exePath[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        std::ifstream f(exePath, std::ios::binary | std::ios::ate);
        if (f.is_open()) {
            const auto fileSize = static_cast<uint64_t>(f.tellg());
            if (fileSize > sizeof(PackTrailer)) {
                PackTrailer trailer{};
                f.seekg(static_cast<std::streamoff>(fileSize - sizeof(PackTrailer)), std::ios::beg);
                if (f.read(reinterpret_cast<char*>(&trailer), sizeof(trailer)) &&
                    std::memcmp(trailer.magic, kTrailerMagic.data(), kTrailerMagic.size()) == 0 &&
                    trailer.bundleSize > 0 &&
                    trailer.bundleSize <= fileSize - sizeof(PackTrailer)) {
                    outBytes.resize(static_cast<size_t>(trailer.bundleSize));
                    f.seekg(static_cast<std::streamoff>(fileSize - sizeof(PackTrailer) - trailer.bundleSize), std::ios::beg);
                    if (f.read(reinterpret_cast<char*>(outBytes.data()), static_cast<std::streamsize>(trailer.bundleSize))) {
                        return true;
                    }
                }
            }
        }
    }
#endif
    if (outError) *outError = "No se encontro ningun juego empaquetado dentro del ejecutable.";
    return false;
}

bool AppendGameBundleTrailerToExe(
    const std::string& exePath,
    const std::vector<uint8_t>& bundleBytes,
    std::string* outError
) {
    if (bundleBytes.empty()) {
        if (outError) *outError = "El paquete de juego esta vacio.";
        return false;
    }
#ifdef _WIN32
    const int wlen = MultiByteToWideChar(CP_UTF8, 0, exePath.c_str(), static_cast<int>(exePath.size()), nullptr, 0);
    std::wstring wpath(static_cast<size_t>(std::max(wlen, 0)), L'\0');
    if (wlen > 0) MultiByteToWideChar(CP_UTF8, 0, exePath.c_str(), static_cast<int>(exePath.size()), wpath.data(), wlen);
    std::ofstream out(wpath, std::ios::binary | std::ios::app);
#else
    std::ofstream out(exePath, std::ios::binary | std::ios::app);
#endif
    if (!out.is_open()) {
        if (outError) *outError = "No se pudo abrir el ejecutable destino para empaquetar datos.";
        return false;
    }

    PackTrailer trailer{};
    trailer.bundleSize = static_cast<uint64_t>(bundleBytes.size());
    std::memcpy(trailer.magic, kTrailerMagic.data(), kTrailerMagic.size());

    out.write(reinterpret_cast<const char*>(bundleBytes.data()), static_cast<std::streamsize>(bundleBytes.size()));
    out.write(reinterpret_cast<const char*>(&trailer), sizeof(trailer));
    if (!out.good()) {
        if (outError) *outError = "Error al escribir el paquete del juego en el ejecutable.";
        return false;
    }
    return true;
}

bool SaveOgeProject(const std::string& filePath, const GameBundle& project, std::string* outError) {
    std::vector<uint8_t> bundleBytes;
    if (!SerializeGameBundle(project, bundleBytes, outError)) {
        return false;
    }
    return WriteOgeEnvelopeFile(
        filePath,
        5,
        project.scene.pegoGlobal.gravityZ,
        static_cast<uint32_t>(project.scene.objects.size()),
        bundleBytes,
        outError
    );
}

bool LoadOgeProject(const std::string& filePath, GameBundle& outProject, std::string* outError) {
    uint32_t version = 0;
    std::vector<uint8_t> payload;
    if (!ReadOgeEnvelopeFile(filePath, version, payload, outError)) {
        return false;
    }

    if (version == 5) {
        if (!DeserializeGameBundle(payload.data(), payload.size(), outProject, outError)) {
            return false;
        }
        outProject.scene.sourcePath = filePath;
        return true;
    }

    GameBundle legacy;
    if (!LoadOgeScene(filePath, legacy.scene, outError)) {
        return false;
    }
    legacy.gameTitle = legacy.scene.name;
    legacy.renderMode = RenderMode::Normal;
    legacy.materials.Clear();
    outProject = std::move(legacy);
    return true;
}

GameBundle BuildGameBundleFromState(
    const std::string& gameTitle,
    const Scene& scene,
    RenderMode renderMode,
    float bloomIntensity,
    float blurIntensity,
    const OgreMaterialLibrary& materials,
    const TextureManager& textures,
    const AudioEngine& audio,
    const std::unordered_map<uint32_t, std::vector<BakedFrameData>>& bakedLights
) {
    GameBundle b;
    b.gameTitle = gameTitle.empty() ? scene.name : gameTitle;
    b.scene = scene;
    b.renderMode = renderMode;
    b.ogreBloomIntensity = bloomIntensity;
    b.ogreBlurIntensity = blurIntensity;
    b.materials = materials;
    for (const auto& [id, tex] : textures.Textures()) {
        (void)id;
        LoadedTexture copy = tex;
        copy.glTex = 0;
        b.packedTextures.push_back(std::move(copy));
    }
    for (const auto& [id, asset] : audio.Assets()) {
        (void)id;
        b.packedAudioAssets.push_back(asset);
    }
    b.animatedBakedLights = bakedLights;
    return b;
}

} // namespace oge
