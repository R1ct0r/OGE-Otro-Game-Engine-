// ZEGO: cloth physics through the ZOZO ppf-contact-solver (offline bake + timeline playback).

#include "physics/zego_cloth.hpp"
#include "procgen/terrain_world.hpp"
#include <map>

#include "animation/scene_evaluator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/gtc/quaternion.hpp>
#include <sstream>
#include <unordered_map>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace oge {

namespace {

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

std::string PathToUtf8(const std::filesystem::path& p) {
#ifdef _WIN32
    const std::wstring& w = p.native();
    if (w.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
#else
    return p.string();
#endif
}

constexpr std::array<ZegoPresetValues, kZegoPresetCount> kPresetValues{{
    // density  stiffness poisson bend   strain friction thickness(mm)
    {0.15f, 1000.0f, 0.35f, 5.0f, 0.05f, 0.50f, 2.0f},   // Algodon
    {0.06f, 300.0f, 0.35f, 0.5f, 0.03f, 0.20f, 1.0f},    // Seda
    {0.40f, 4000.0f, 0.35f, 40.0f, 0.02f, 0.60f, 3.0f},  // Mezclilla
    {0.80f, 8000.0f, 0.35f, 120.0f, 0.02f, 0.70f, 3.0f}, // Cuero
    {0.60f, 500.0f, 0.45f, 10.0f, 0.0f, 0.90f, 2.0f},    // Goma / Latex
    {0.12f, 1500.0f, 0.35f, 2.0f, 0.03f, 0.30f, 1.5f},   // Bandera
    {0.30f, 1000.0f, 0.35f, 8.0f, 0.05f, 0.50f, 2.0f},   // Cortina
    {0.15f, 1000.0f, 0.35f, 5.0f, 0.05f, 0.50f, 2.0f},   // Personalizado (punto de partida)
}};

uint64_t HashBytes(uint64_t h, const void* data, size_t n) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

template <typename T>
uint64_t HashPod(uint64_t h, const T& v) {
    return HashBytes(h, &v, sizeof(T));
}

struct QuantKey {
    int64_t x, y, z;
    bool operator==(const QuantKey& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct QuantKeyHash {
    size_t operator()(const QuantKey& k) const {
        uint64_t h = 1469598103934665603ull;
        h = HashPod(h, k.x);
        h = HashPod(h, k.y);
        h = HashPod(h, k.z);
        return static_cast<size_t>(h);
    }
};

glm::vec3 TransformPoint(const glm::vec3& pos, const glm::quat& rot, const glm::vec3& scale, const glm::vec3& local) {
    return pos + rot * (scale * local);
}

bool IsColliderShape(ShapeType s) {
    return s == ShapeType::Box || s == ShapeType::Sphere || s == ShapeType::Capsule ||
           s == ShapeType::Cylinder || s == ShapeType::Mesh;
}

// Closed capsule-like mesh along Z: hemispheres of radius r centered at +-hh (hh = 0 gives a sphere).
void AppendRoundedShape(float r, float hh, int slices, int halfStacks,
                        std::vector<glm::vec3>& v, std::vector<glm::uvec3>& f) {
    const uint32_t base = static_cast<uint32_t>(v.size());
    v.push_back(glm::vec3(0.0f, 0.0f, -hh - r));
    std::vector<std::pair<float, float>> rings; // (z, radius)
    for (int i = 1; i <= halfStacks; ++i) {
        const float a = -0.5f * 3.14159265f + 0.5f * 3.14159265f * static_cast<float>(i) / static_cast<float>(halfStacks);
        rings.push_back({-hh + r * std::sin(a), r * std::cos(a)});
    }
    for (int i = (hh > 1e-6f ? 0 : 1); i < halfStacks; ++i) {
        const float a = 0.5f * 3.14159265f * static_cast<float>(i) / static_cast<float>(halfStacks);
        rings.push_back({hh + r * std::sin(a), r * std::cos(a)});
    }
    for (const auto& [z, rr] : rings) {
        for (int s = 0; s < slices; ++s) {
            const float t = 2.0f * 3.14159265f * static_cast<float>(s) / static_cast<float>(slices);
            v.push_back(glm::vec3(rr * std::cos(t), rr * std::sin(t), z));
        }
    }
    const uint32_t top = static_cast<uint32_t>(v.size());
    v.push_back(glm::vec3(0.0f, 0.0f, hh + r));
    const uint32_t ringCount = static_cast<uint32_t>(rings.size());
    const uint32_t sl = static_cast<uint32_t>(slices);
    auto ringVert = [&](uint32_t ring, uint32_t s) { return base + 1 + ring * sl + (s % sl); };
    for (uint32_t s = 0; s < sl; ++s) {
        f.push_back(glm::uvec3(base, ringVert(0, s + 1), ringVert(0, s)));
    }
    for (uint32_t ring = 0; ring + 1 < ringCount; ++ring) {
        for (uint32_t s = 0; s < sl; ++s) {
            const uint32_t a = ringVert(ring, s), b = ringVert(ring, s + 1);
            const uint32_t c = ringVert(ring + 1, s + 1), d = ringVert(ring + 1, s);
            f.push_back(glm::uvec3(a, b, c));
            f.push_back(glm::uvec3(a, c, d));
        }
    }
    for (uint32_t s = 0; s < sl; ++s) {
        f.push_back(glm::uvec3(top, ringVert(ringCount - 1, s), ringVert(ringCount - 1, s + 1)));
    }
}

void AppendCylinder(float r, float hh, int slices, std::vector<glm::vec3>& v, std::vector<glm::uvec3>& f) {
    const uint32_t base = static_cast<uint32_t>(v.size());
    const uint32_t sl = static_cast<uint32_t>(slices);
    for (int ring = 0; ring < 2; ++ring) {
        const float z = ring == 0 ? -hh : hh;
        for (int s = 0; s < slices; ++s) {
            const float t = 2.0f * 3.14159265f * static_cast<float>(s) / static_cast<float>(slices);
            v.push_back(glm::vec3(r * std::cos(t), r * std::sin(t), z));
        }
    }
    const uint32_t cb = static_cast<uint32_t>(v.size());
    v.push_back(glm::vec3(0.0f, 0.0f, -hh));
    v.push_back(glm::vec3(0.0f, 0.0f, hh));
    for (uint32_t s = 0; s < sl; ++s) {
        const uint32_t s1 = (s + 1) % sl;
        f.push_back(glm::uvec3(base + s, base + s1, base + sl + s1));
        f.push_back(glm::uvec3(base + s, base + sl + s1, base + sl + s));
        f.push_back(glm::uvec3(cb, base + s1, base + s));
        f.push_back(glm::uvec3(cb + 1, base + sl + s, base + sl + s1));
    }
}

// Local geometry of an obstacle, dimensions included but without the object's own scale.
bool BuildColliderLocalGeometry(const Scene& scene, const SceneObject& obj,
                                std::vector<glm::vec3>& v, std::vector<glm::uvec3>& f) {
    v.clear();
    f.clear();
    const glm::vec3 he = glm::abs(obj.halfExtents);
    switch (obj.shape) {
    case ShapeType::Box: {
        for (int i = 0; i < 8; ++i) {
            v.push_back(glm::vec3((i & 1) ? he.x : -he.x, (i & 2) ? he.y : -he.y, (i & 4) ? he.z : -he.z));
        }
        const uint32_t faces[12][3] = {{0, 2, 3}, {0, 3, 1}, {4, 5, 7}, {4, 7, 6}, {0, 1, 5}, {0, 5, 4},
                                       {2, 6, 7}, {2, 7, 3}, {0, 4, 6}, {0, 6, 2}, {1, 3, 7}, {1, 7, 5}};
        for (const auto& t : faces) f.push_back(glm::uvec3(t[0], t[1], t[2]));
        return true;
    }
    case ShapeType::Sphere:
        AppendRoundedShape(std::max(he.x, 1e-3f), 0.0f, 20, 6, v, f);
        return true;
    case ShapeType::Capsule:
        AppendRoundedShape(std::max(he.x, 1e-3f), he.z, 20, 5, v, f);
        return true;
    case ShapeType::Cylinder:
        AppendCylinder(std::max(he.x, 1e-3f), std::max(he.z, 1e-3f), 24, v, f);
        return true;
    case ShapeType::Mesh: {
        uint32_t assetId = obj.meshAssetId;
        if (const MeshFrame* mf = obj.FindMeshFrame(obj.evaluatedFrame)) assetId = mf->meshAssetId;
        const MeshAsset* asset = scene.FindMeshAsset(assetId);
        if (!asset || asset->vertices.size() < 3) return false;
        ZegoWeldedMesh welded;
        if (!BuildZegoWeldedMesh(*asset, welded)) return false;
        v = std::move(welded.positions);
        f = std::move(welded.faces);
        return !f.empty();
    }
    default:
        return false;
    }
}

bool ObjectMayBeAnimated(const SceneObject& obj) {
    return !obj.animationChannels.empty() || !obj.drivers.empty() || !obj.constraints.empty() || obj.parentId != 0;
}

void AppendFloat(std::ostringstream& os, float v) {
    if (!std::isfinite(v)) v = 0.0f;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.6g", static_cast<double>(v));
    os << buf;
}

void AppendVec3List(std::ostringstream& os, const std::vector<glm::vec3>& pts, bool toSolver) {
    os << '[';
    for (size_t i = 0; i < pts.size(); ++i) {
        const glm::vec3 p = toSolver ? ZegoToSolver(pts[i]) : pts[i];
        if (i) os << ',';
        AppendFloat(os, p.x);
        os << ',';
        AppendFloat(os, p.y);
        os << ',';
        AppendFloat(os, p.z);
    }
    os << ']';
}

void AppendFaceList(std::ostringstream& os, const std::vector<glm::uvec3>& faces) {
    os << '[';
    for (size_t i = 0; i < faces.size(); ++i) {
        if (i) os << ',';
        os << faces[i].x << ',' << faces[i].y << ',' << faces[i].z;
    }
    os << ']';
}

} // namespace

const char* ZegoPresetLabel(ZegoClothPreset preset) {
    switch (preset) {
    case ZegoClothPreset::Cotton: return "Algodón (camiseta, sábana)";
    case ZegoClothPreset::Silk: return "Seda (muy ligera y suelta)";
    case ZegoClothPreset::Denim: return "Mezclilla (gruesa, rígida)";
    case ZegoClothPreset::Leather: return "Cuero (pesado, poco pliegue)";
    case ZegoClothPreset::Rubber: return "Goma / Látex (elástica)";
    case ZegoClothPreset::Flag: return "Bandera (ligera, al viento)";
    case ZegoClothPreset::Curtain: return "Cortina (cae con peso)";
    case ZegoClothPreset::Custom: return "Personalizado";
    }
    return "Personalizado";
}

const char* ZegoPresetHint(ZegoClothPreset preset) {
    switch (preset) {
    case ZegoClothPreset::Cotton: return "Tela de uso diario: cae con pliegues suaves y casi no se estira.";
    case ZegoClothPreset::Silk: return "Muy liviana: forma muchos pliegues finos y resbala sobre los objetos.";
    case ZegoClothPreset::Denim: return "Tela gruesa: pliegues grandes y redondeados, se dobla con dificultad.";
    case ZegoClothPreset::Leather: return "Pesada y rígida: mantiene la forma y cae en bloques.";
    case ZegoClothPreset::Rubber: return "Se estira mucho y rebota (sin límite de estiramiento).";
    case ZegoClothPreset::Flag: return "Ligera: ideal con viento y fijada por un borde lateral.";
    case ZegoClothPreset::Curtain: return "Cuelga con peso: ideal fijada por el borde superior.";
    case ZegoClothPreset::Custom: return "Ajusta tú mismo cada valor.";
    }
    return "";
}

ZegoPresetValues ZegoPresetDefaults(ZegoClothPreset preset) {
    const size_t idx = std::min<size_t>(static_cast<size_t>(preset), kPresetValues.size() - 1);
    return kPresetValues[idx];
}

void ApplyZegoPreset(ZegoClothData& cloth, ZegoClothPreset preset) {
    cloth.preset = preset;
    const ZegoPresetValues v = ZegoPresetDefaults(preset);
    cloth.densityKgM2 = v.densityKgM2;
    cloth.stiffness = v.stiffness;
    cloth.poissonRatio = v.poissonRatio;
    cloth.bendStiffness = v.bendStiffness;
    cloth.strainLimit = v.strainLimit;
    cloth.friction = v.friction;
    cloth.thicknessMm = v.thicknessMm;
}

const char* ZegoPinModeLabel(ZegoPinMode mode) {
    switch (mode) {
    case ZegoPinMode::None: return "Libre (cae y se acomoda)";
    case ZegoPinMode::TopEdge: return "Fija por el borde superior";
    case ZegoPinMode::TopCorners: return "Fija por las 2 esquinas superiores";
    case ZegoPinMode::FourCorners: return "Fija por las 4 esquinas";
    case ZegoPinMode::SideEdge: return "Fija por un borde lateral (mástil)";
    }
    return "Libre";
}

const char* ZegoQualityLabel(int quality) {
    switch (quality) {
    case 0: return "Rápida (vista previa)";
    case 2: return "Alta (más lenta, más precisa)";
    default: return "Equilibrada (recomendada)";
    }
}

void ZegoQualityParams(int quality, float& outDt, int& outMinNewtonSteps) {
    switch (quality) {
    case 0: outDt = 0.01f; outMinNewtonSteps = 0; break;
    case 2: outDt = 0.005f; outMinNewtonSteps = 16; break;
    default: outDt = 0.01f; outMinNewtonSteps = 8; break;
    }
}

bool IsZegoClothEligible(const Scene& scene, const SceneObject& obj, std::string* outReason) {
    auto fail = [&](const char* why) {
        if (outReason) *outReason = why;
        return false;
    };
    if (obj.shape != ShapeType::Mesh) {
        return fail("Solo las mallas 3D pueden ser tela. Usa 'Crear tela nueva' para un paño listo.");
    }
    if (!obj.instanceFrames.empty() || !obj.meshFrames.empty()) {
        return fail("Las mallas animadas por fotogramas no pueden ser tela.");
    }
    const MeshAsset* asset = scene.FindMeshAsset(obj.meshAssetId);
    if (!asset || asset->vertices.size() < 3) return fail("La malla no tiene triángulos.");
    if (asset->vertices.size() > 600000) return fail("La malla es demasiado grande para simularse como tela.");
    if (outReason) outReason->clear();
    return true;
}

std::string EnableZegoCloth(Scene& scene, SceneObject& obj) {
    (void)scene;
    std::string note;
    auto addNote = [&](const char* what) {
        if (!note.empty()) note += ", ";
        note += what;
    };
    if (obj.pegoType != PegoPhysicsType::None || obj.physicsEnabled) addNote("física PEGO");
    if (obj.boge.enabled) addNote("destructible BOGE");
    if (obj.interactsWithFluid) addNote("interacción FEGO");
    if (obj.grass.enabled) addNote("pasto");
    obj.pegoType = PegoPhysicsType::None;
    obj.SyncMotionFromPegoType();
    obj.boge.enabled = false;
    obj.boge.runtimeFractured = false;
    obj.boge.renderChunks.clear();
    obj.interactsWithFluid = false;
    obj.grass.enabled = false;
    obj.grass.clusters.clear();
    obj.softBodyDeformedVertices.clear();
    if (!obj.zego.enabled) {
        obj.zego = ZegoClothData{};
        ApplyZegoPreset(obj.zego, ZegoClothPreset::Cotton);
    }
    obj.zego.enabled = true;
    return note;
}

void DisableZegoCloth(SceneObject& obj) {
    obj.zego.enabled = false;
    obj.zego.bake.reset();
    obj.softBodyDeformedVertices.clear();
}

uint32_t CreateZegoClothSheet(Scene& scene, const glm::vec3& center, float sideMeters, int res, bool vertical) {
    res = std::clamp(res, 4, 128);
    sideMeters = std::clamp(sideMeters, 0.1f, 50.0f);
    MeshAsset asset;
    for (const auto& a : scene.meshAssets) asset.id = std::max(asset.id, a.id);
    asset.id += 1;
    const float h = 0.5f * sideMeters;
    const float step = sideMeters / static_cast<float>(res);
    auto pt = [&](int i, int j) {
        const float u = -h + step * static_cast<float>(i);
        const float w = -h + step * static_cast<float>(j);
        return vertical ? glm::vec3(u, 0.0f, w) : glm::vec3(u, w, 0.0f);
    };
    const glm::vec3 n = vertical ? glm::vec3(0.0f, -1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
    for (int j = 0; j < res; ++j) {
        for (int i = 0; i < res; ++i) {
            const glm::vec3 a = pt(i, j), b = pt(i + 1, j), c = pt(i + 1, j + 1), d = pt(i, j + 1);
            const glm::vec2 ua(static_cast<float>(i) / res, static_cast<float>(j) / res);
            const glm::vec2 ub(static_cast<float>(i + 1) / res, static_cast<float>(j) / res);
            const glm::vec2 uc(static_cast<float>(i + 1) / res, static_cast<float>(j + 1) / res);
            const glm::vec2 ud(static_cast<float>(i) / res, static_cast<float>(j + 1) / res);
            // Alternate the diagonal so the cloth folds evenly in every direction.
            if (((i + j) & 1) == 0) {
                for (const auto& [p, uv] : {std::pair{a, ua}, {b, ub}, {c, uc}, {a, ua}, {c, uc}, {d, ud}}) {
                    asset.vertices.push_back({p, vertical ? -n : n});
                    asset.uvs.push_back(uv);
                }
            } else {
                for (const auto& [p, uv] : {std::pair{a, ua}, {b, ub}, {d, ud}, {b, ub}, {c, uc}, {d, ud}}) {
                    asset.vertices.push_back({p, vertical ? -n : n});
                    asset.uvs.push_back(uv);
                }
            }
        }
    }
    // Consistent winding: fix normals from the actual triangle orientation.
    for (size_t t = 0; t + 2 < asset.vertices.size(); t += 3) {
        const glm::vec3 fn = glm::normalize(glm::cross(asset.vertices[t + 1].position - asset.vertices[t].position,
                                                       asset.vertices[t + 2].position - asset.vertices[t].position));
        for (size_t k = 0; k < 3; ++k) asset.vertices[t + k].normal = fn;
    }
    asset.boundsMin = vertical ? glm::vec3(-h, -0.001f, -h) : glm::vec3(-h, -h, -0.001f);
    asset.boundsMax = vertical ? glm::vec3(h, 0.001f, h) : glm::vec3(h, h, 0.001f);
    const uint32_t assetId = asset.id;
    scene.meshAssets.push_back(std::move(asset));

    SceneObject obj;
    obj.id = scene.NextObjectId();
    obj.name = "Tela ZEGO " + std::to_string(obj.id);
    obj.shape = ShapeType::Mesh;
    obj.meshAssetId = assetId;
    obj.pegoType = PegoPhysicsType::None;
    obj.SyncMotionFromPegoType();
    obj.halfExtents = glm::vec3(h, vertical ? 0.01f : h, vertical ? h : 0.01f);
    obj.localPosition = obj.initialPosition = obj.position = center;
    obj.color = obj.initialColor = glm::vec3(0.78f, 0.30f, 0.30f);
    scene.objects.push_back(obj);
    SceneObject& stored = scene.objects.back();
    EnableZegoCloth(scene, stored);
    if (vertical) {
        ApplyZegoPreset(stored.zego, ZegoClothPreset::Curtain);
        stored.zego.pinMode = ZegoPinMode::TopEdge;
    }
    return stored.id;
}

bool BuildZegoWeldedMesh(const MeshAsset& asset, ZegoWeldedMesh& out) {
    out.positions.clear();
    out.faces.clear();
    out.weldIndex.assign(asset.vertices.size(), 0u);
    if (asset.vertices.size() < 3) return false;
    std::unordered_map<QuantKey, uint32_t, QuantKeyHash> lookup;
    lookup.reserve(asset.vertices.size());
    constexpr double kQuant = 1e5; // 0.01 mm
    for (size_t i = 0; i < asset.vertices.size(); ++i) {
        const glm::vec3& p = asset.vertices[i].position;
        const QuantKey key{static_cast<int64_t>(std::llround(p.x * kQuant)),
                           static_cast<int64_t>(std::llround(p.y * kQuant)),
                           static_cast<int64_t>(std::llround(p.z * kQuant))};
        auto it = lookup.find(key);
        if (it == lookup.end()) {
            const uint32_t idx = static_cast<uint32_t>(out.positions.size());
            lookup.emplace(key, idx);
            out.positions.push_back(p);
            out.weldIndex[i] = idx;
        } else {
            out.weldIndex[i] = it->second;
        }
    }
    for (size_t t = 0; t + 2 < asset.vertices.size(); t += 3) {
        const uint32_t a = out.weldIndex[t], b = out.weldIndex[t + 1], c = out.weldIndex[t + 2];
        if (a == b || b == c || a == c) continue;
        out.faces.push_back(glm::uvec3(a, b, c));
    }
    return !out.faces.empty();
}

std::vector<uint32_t> ComputeZegoPinnedVertices(const std::vector<glm::vec3>& world, ZegoPinMode mode) {
    std::vector<uint32_t> pins;
    if (world.empty() || mode == ZegoPinMode::None) return pins;
    glm::vec3 mn(1e30f), mx(-1e30f);
    for (const auto& p : world) {
        mn = glm::min(mn, p);
        mx = glm::max(mx, p);
    }
    const glm::vec3 ext = glm::max(mx - mn, glm::vec3(1e-6f));
    const float maxExt = std::max({ext.x, ext.y, ext.z});
    const bool vertical = ext.z >= 0.25f * std::max(ext.x, ext.y);
    const int up = vertical ? 2 : 1;                         // "Arriba": +Z (vertical) o +Y (horizontal)
    const int side = vertical ? (ext.x >= ext.y ? 0 : 1) : 0; // Eje lateral dentro del plano de la tela
    const float tol = std::max(0.015f * maxExt, 1e-3f);

    auto addCorner = [&](float su, float ss) {
        float best = -1e30f;
        uint32_t bestIdx = 0;
        for (uint32_t i = 0; i < world.size(); ++i) {
            const float u = (world[i][up] - mn[up]) / ext[up];
            const float s = (world[i][side] - mn[side]) / ext[side];
            const float score = su * u + ss * s;
            if (score > best) {
                best = score;
                bestIdx = i;
            }
        }
        pins.push_back(bestIdx);
    };

    switch (mode) {
    case ZegoPinMode::TopEdge:
        for (uint32_t i = 0; i < world.size(); ++i) {
            if (world[i][up] >= mx[up] - tol) pins.push_back(i);
        }
        break;
    case ZegoPinMode::SideEdge:
        for (uint32_t i = 0; i < world.size(); ++i) {
            if (world[i][side] <= mn[side] + tol) pins.push_back(i);
        }
        break;
    case ZegoPinMode::TopCorners:
        addCorner(1.0f, -1.0f);
        addCorner(1.0f, 1.0f);
        break;
    case ZegoPinMode::FourCorners:
        addCorner(1.0f, -1.0f);
        addCorner(1.0f, 1.0f);
        addCorner(-1.0f, -1.0f);
        addCorner(-1.0f, 1.0f);
        break;
    case ZegoPinMode::None:
        break;
    }
    std::sort(pins.begin(), pins.end());
    pins.erase(std::unique(pins.begin(), pins.end()), pins.end());
    return pins;
}

uint64_t ComputeZegoSignature(const Scene& scene, const SceneObject& obj) {
    uint64_t h = 1469598103934665603ull;
    h = HashPod(h, obj.meshAssetId);
    if (const MeshAsset* asset = scene.FindMeshAsset(obj.meshAssetId)) {
        h = HashPod(h, static_cast<uint64_t>(asset->vertices.size()));
        h = HashPod(h, asset->boundsMin);
        h = HashPod(h, asset->boundsMax);
    }
    h = HashPod(h, obj.parentId);
    h = HashPod(h, obj.localPosition);
    h = HashPod(h, obj.localEulerXYZ);
    h = HashPod(h, obj.localRotation);
    h = HashPod(h, obj.localScale);
    const ZegoClothData& z = obj.zego;
    h = HashPod(h, z.densityKgM2);
    h = HashPod(h, z.stiffness);
    h = HashPod(h, z.poissonRatio);
    h = HashPod(h, z.bendStiffness);
    h = HashPod(h, z.strainLimit);
    h = HashPod(h, z.friction);
    h = HashPod(h, z.thicknessMm);
    h = HashPod(h, z.pinMode);
    const ZegoGlobalSettings& g = scene.zegoGlobal;
    h = HashPod(h, g.quality);
    h = HashPod(h, g.windSpeed);
    h = HashPod(h, g.windAngleDeg);
    h = HashPod(h, g.airDensity);
    h = HashPod(h, g.sceneColliders);
    h = HashPod(h, g.invisibleFloor);
    h = HashPod(h, g.floorAuto);
    h = HashPod(h, g.floorZ);
    h = HashPod(h, scene.pegoGlobal.gravityZ);
    h = HashPod(h, scene.timeline.frameStart);
    h = HashPod(h, scene.timeline.frameEnd);
    h = HashPod(h, scene.timeline.fps);
    return h;
}

bool ZegoBakeIsStale(const Scene& scene, const SceneObject& obj) {
    if (!obj.zego.enabled || !obj.zego.bake) return false;
    return obj.zego.bake->signature != ComputeZegoSignature(scene, obj);
}

bool SceneHasZegoBake(const Scene& scene) {
    for (const auto& obj : scene.objects) {
        if (obj.zego.enabled && obj.zego.bake && obj.zego.bake->frameCount > 0) return true;
    }
    return false;
}

int CountZegoCloths(const Scene& scene) {
    int n = 0;
    for (const auto& obj : scene.objects) {
        if (obj.zego.enabled) ++n;
    }
    return n;
}

bool ApplyZegoBakeAtFrame(const Scene& scene, SceneObject& obj, float frame) {
    if (!obj.zego.enabled || !obj.zego.bake) return false;
    const ZegoBakeCache& bake = *obj.zego.bake;
    if (bake.frameCount == 0 || bake.vertexCount == 0 ||
        bake.positions.size() != static_cast<size_t>(bake.frameCount) * bake.vertexCount) {
        return false;
    }
    const MeshAsset* asset = scene.FindMeshAsset(obj.meshAssetId);
    if (!asset || asset->vertices.size() != bake.weldIndex.size()) return false;

    const float local = std::clamp((frame - bake.frameStart), 0.0f, static_cast<float>(bake.frameCount - 1));
    const uint32_t f0 = static_cast<uint32_t>(std::floor(local));
    const uint32_t f1 = std::min(f0 + 1, bake.frameCount - 1);
    const float t = local - static_cast<float>(f0);
    const glm::vec3* p0 = bake.positions.data() + static_cast<size_t>(f0) * bake.vertexCount;
    const glm::vec3* p1 = bake.positions.data() + static_cast<size_t>(f1) * bake.vertexCount;

    thread_local std::vector<glm::vec3> pos;
    thread_local std::vector<glm::vec3> nrm;
    pos.resize(bake.vertexCount);
    nrm.assign(bake.vertexCount, glm::vec3(0.0f));
    for (uint32_t i = 0; i < bake.vertexCount; ++i) {
        pos[i] = p0[i] + (p1[i] - p0[i]) * t;
    }
    const size_t corners = bake.weldIndex.size();
    for (size_t c = 0; c + 2 < corners; c += 3) {
        const uint32_t a = bake.weldIndex[c], b = bake.weldIndex[c + 1], d = bake.weldIndex[c + 2];
        if (a >= bake.vertexCount || b >= bake.vertexCount || d >= bake.vertexCount) continue;
        const glm::vec3 fn = glm::cross(pos[b] - pos[a], pos[d] - pos[a]); // Area weighted
        nrm[a] += fn;
        nrm[b] += fn;
        nrm[d] += fn;
    }
    obj.softBodyDeformedVertices.resize(corners);
    for (size_t c = 0; c < corners; ++c) {
        const uint32_t w = std::min(bake.weldIndex[c], bake.vertexCount - 1);
        const float len = glm::length(nrm[w]);
        const glm::vec3 n = len > 1e-12f ? nrm[w] / len : asset->vertices[c].normal;
        obj.softBodyDeformedVertices[c] = {pos[w] - bake.origin, n};
    }
    return true;
}

void ApplyZegoBakesAtFrame(Scene& scene, float frame) {
    for (auto& obj : scene.objects) {
        if (obj.zego.enabled && obj.zego.bake) {
            ApplyZegoBakeAtFrame(scene, obj, frame);
        }
    }
}

bool BuildZegoJob(const Scene& scene, ZegoJob& job, std::string* outError) {
    job = ZegoJob{};
    auto fail = [&](const std::string& why) {
        if (outError) *outError = why;
        return false;
    };
    const auto& tl = scene.timeline;
    job.frameStart = tl.frameStart;
    job.fps = std::max(tl.fps, 1.0f);
    job.frames = std::max(1, static_cast<int>(std::lround(tl.frameEnd - tl.frameStart)));
    if (job.frames > 3000) return fail("La línea de tiempo es demasiado larga para hornear tela (máx. 3000 frames).");
    ZegoQualityParams(scene.zegoGlobal.quality, job.dt, job.minNewtonSteps);
    job.gravityZ = scene.pegoGlobal.gravityZ;
    const float windRad = glm::radians(scene.zegoGlobal.windAngleDeg);
    job.wind = glm::vec3(std::cos(windRad), std::sin(windRad), 0.0f) * std::max(scene.zegoGlobal.windSpeed, 0.0f);
    job.airDensity = std::max(scene.zegoGlobal.airDensity, 0.0f);

    // A copy of the scene evaluated at the first frame (and later frames for moving obstacles).
    bool anyAnimated = false;
    for (const auto& obj : scene.objects) {
        if (ObjectMayBeAnimated(obj)) {
            anyAnimated = true;
            break;
        }
    }
    Scene evalScene;
    const Scene* first = &scene;
    if (anyAnimated) {
        evalScene = scene;
        for (auto& o : evalScene.objects) o.zego.bake.reset();
        EvaluateSceneAtFrame(evalScene, tl.frameStart);
        first = &evalScene;
    }

    glm::vec3 clothMin(1e30f), clothMax(-1e30f);
    for (const auto& obj : first->objects) {
        if (!obj.zego.enabled) continue;
        std::string reason;
        if (!IsZegoClothEligible(scene, obj, &reason)) return fail(obj.name + ": " + reason);
        const MeshAsset* asset = scene.FindMeshAsset(obj.meshAssetId);
        ZegoWeldedMesh welded;
        if (!BuildZegoWeldedMesh(*asset, welded)) return fail(obj.name + ": la malla no tiene triángulos válidos.");
        if (welded.positions.size() > 150000) return fail(obj.name + ": la tela tiene demasiados vértices (máx. 150 000).");
        ZegoJobCloth cloth;
        cloth.objectId = obj.id;
        cloth.name = obj.name;
        cloth.origin = obj.position;
        cloth.worldPositions.reserve(welded.positions.size());
        for (const auto& p : welded.positions) {
            const glm::vec3 w = TransformPoint(obj.position, glm::normalize(obj.rotation), obj.scale, p);
            cloth.worldPositions.push_back(w);
            clothMin = glm::min(clothMin, w);
            clothMax = glm::max(clothMax, w);
        }
        cloth.faces = std::move(welded.faces);
        cloth.weldIndex = std::move(welded.weldIndex);
        cloth.pinned = ComputeZegoPinnedVertices(cloth.worldPositions, obj.zego.pinMode);
        if (cloth.pinned.size() >= cloth.worldPositions.size()) {
            return fail(obj.name + ": todos los vértices quedaron fijos; elige otro modo de sujeción.");
        }
        cloth.params = obj.zego;
        cloth.params.bake.reset();
        // Signature from the real (unevaluated) object so it matches ZegoBakeIsStale().
        if (const SceneObject* src = scene.FindById(obj.id)) cloth.signature = ComputeZegoSignature(scene, *src);
        job.totalClothVertices += cloth.worldPositions.size();
        job.cloths.push_back(std::move(cloth));
    }
    if (job.cloths.empty()) return fail("No hay telas ZEGO en la escena. Convierte una malla o crea una tela nueva.");

    // Obstacles: region the cloth can reach (horizontal margin = cloth size, everything below it).
    const glm::vec3 clothExt = clothMax - clothMin;
    const float margin = std::max(1.0f, glm::length(clothExt));
    const glm::vec3 regionMin(clothMin.x - margin, clothMin.y - margin, -1e30f);
    const glm::vec3 regionMax(clothMax.x + margin, clothMax.y + margin, clothMax.z + margin);
    float lowestObstacleZ = 1e30f;

    if (scene.zegoGlobal.sceneColliders) {
        // Sample transforms over the bake range to detect moving obstacles.
        const int keyStep = std::max(1, static_cast<int>(std::ceil(static_cast<float>(job.frames) / 150.0f)));
        std::vector<float> sampleFrames;
        for (int f = 0; f < job.frames; f += keyStep) sampleFrames.push_back(tl.frameStart + static_cast<float>(f));
        sampleFrames.push_back(tl.frameStart + static_cast<float>(job.frames));
        struct Pose { glm::vec3 p; glm::quat r; glm::vec3 s; };
        std::unordered_map<uint32_t, std::vector<Pose>> poses;
        if (anyAnimated) {
            for (float f : sampleFrames) {
                EvaluateSceneAtFrame(evalScene, f);
                for (const auto& o : evalScene.objects) {
                    if (o.zego.enabled || !IsColliderShape(o.shape) || !ObjectMayBeAnimated(o)) continue;
                    poses[o.id].push_back({o.position, glm::normalize(o.rotation), o.scale});
                }
            }
        }

        for (const auto& obj : first->objects) {
            if (obj.zego.enabled || !IsColliderShape(obj.shape)) continue;
            if (obj.pegoType == PegoPhysicsType::WaterVolume) continue;
            std::vector<glm::vec3> lv;
            std::vector<glm::uvec3> lf;
            if (!BuildColliderLocalGeometry(scene, obj, lv, lf)) continue;

            bool moving = false;
            auto pit = poses.find(obj.id);
            if (pit != poses.end() && pit->second.size() > 1) {
                const Pose& p0 = pit->second.front();
                for (const Pose& p : pit->second) {
                    if (glm::length(p.p - p0.p) > 1e-4f || glm::length(p.s - p0.s) > 1e-4f ||
                        std::abs(glm::dot(p.r, p0.r)) < 0.99999f) {
                        moving = true;
                        break;
                    }
                }
            }

            ZegoJobCollider col;
            col.objectId = obj.id;
            col.name = obj.name;
            col.friction = std::clamp(obj.material.friction, 0.0f, 2.0f);
            const glm::quat rot = glm::normalize(obj.rotation);
            if (moving) {
                col.animated = true;
                col.positions = std::move(lv);
                col.faces = std::move(lf);
                for (size_t k = 0; k < pit->second.size(); ++k) {
                    const Pose& p = pit->second[k];
                    col.keyTimes.push_back((sampleFrames[k] - tl.frameStart) / job.fps);
                    col.keyTranslations.push_back(p.p);
                    col.keyRotations.push_back(p.r);
                    col.keyScales.push_back(p.s);
                    for (const auto& v : col.positions) {
                        lowestObstacleZ = std::min(lowestObstacleZ, TransformPoint(p.p, p.r, p.s, v).z);
                    }
                }
            } else {
                std::vector<glm::vec3> wv(lv.size());
                for (size_t i = 0; i < lv.size(); ++i) wv[i] = TransformPoint(obj.position, rot, obj.scale, lv[i]);
                // Keep only the triangles near the cloth (large terrains stay light).
                std::vector<uint32_t> remap(wv.size(), UINT32_MAX);
                for (const auto& t : lf) {
                    const glm::vec3 tmn = glm::min(glm::min(wv[t.x], wv[t.y]), wv[t.z]);
                    const glm::vec3 tmx = glm::max(glm::max(wv[t.x], wv[t.y]), wv[t.z]);
                    if (tmx.x < regionMin.x || tmn.x > regionMax.x || tmx.y < regionMin.y || tmn.y > regionMax.y ||
                        tmn.z > regionMax.z) {
                        continue;
                    }
                    glm::uvec3 nt;
                    for (int k = 0; k < 3; ++k) {
                        uint32_t& r = remap[t[k]];
                        if (r == UINT32_MAX) {
                            r = static_cast<uint32_t>(col.positions.size());
                            col.positions.push_back(wv[t[k]]);
                        }
                        nt[k] = r;
                    }
                    col.faces.push_back(nt);
                    lowestObstacleZ = std::min(lowestObstacleZ, tmn.z);
                }
                if (col.faces.empty()) continue;
            }
            job.totalColliderTriangles += col.faces.size();
            job.colliders.push_back(std::move(col));
        }
        if (scene.terrainWorld) {
            std::vector<glm::vec3> g;
            scene.terrainWorld->CollectTriangles(glm::vec2(regionMin), glm::vec2(regionMax), g);
            ZegoJobCollider col;
            col.name = "Terreno";
            col.friction = 0.8f;
            std::map<std::pair<float, float>, uint32_t> ids; // Shared corners
            for (size_t i = 0; i + 2 < g.size(); i += 3) {
                glm::uvec3 f;
                for (int k = 0; k < 3; ++k) {
                    const glm::vec3& p = g[i + static_cast<size_t>(k)];
                    const auto it = ids.emplace(std::make_pair(p.x, p.y), static_cast<uint32_t>(col.positions.size()));
                    if (it.second) col.positions.push_back(p);
                    f[k] = it.first->second;
                    lowestObstacleZ = std::min(lowestObstacleZ, p.z);
                }
                col.faces.push_back(f);
            }
            job.totalColliderTriangles += col.faces.size();
            if (!col.faces.empty()) job.colliders.push_back(std::move(col));
        }
    }

    if (scene.zegoGlobal.invisibleFloor) {
        job.hasFloor = true;
        if (!scene.zegoGlobal.floorAuto) {
            job.floorZ = scene.zegoGlobal.floorZ;
        } else if (lowestObstacleZ < 1e29f) {
            job.floorZ = lowestObstacleZ;
        } else {
            job.floorZ = clothMin.z > 0.05f ? 0.0f : clothMin.z - 1.0f;
        }
        if (job.floorZ > clothMin.z - 0.002f) {
            if (!scene.zegoGlobal.floorAuto) {
                return fail("El piso invisible está por encima de la tela; bájalo o desactívalo.");
            }
            job.floorZ = clothMin.z - 0.01f;
        }
    }
    if (outError) outError->clear();
    return true;
}

std::string WriteZegoJobJson(const ZegoJob& job) {
    std::ostringstream os;
    os << "{\"app_name\":\"oge_zego\",\"cloths\":[";
    for (size_t i = 0; i < job.cloths.size(); ++i) {
        const ZegoJobCloth& c = job.cloths[i];
        if (i) os << ',';
        os << "{\"id\":" << c.objectId << ",\"v\":";
        AppendVec3List(os, c.worldPositions, true);
        os << ",\"f\":";
        AppendFaceList(os, c.faces);
        os << ",\"pins\":[";
        for (size_t k = 0; k < c.pinned.size(); ++k) {
            if (k) os << ',';
            os << c.pinned[k];
        }
        os << "],\"density\":";
        AppendFloat(os, std::max(c.params.densityKgM2, 1e-4f));
        os << ",\"young\":";
        AppendFloat(os, std::max(c.params.stiffness, 1.0f));
        os << ",\"poisson\":";
        AppendFloat(os, std::clamp(c.params.poissonRatio, 0.01f, 0.49f));
        os << ",\"bend\":";
        AppendFloat(os, std::max(c.params.bendStiffness, 0.0f));
        os << ",\"strain\":";
        AppendFloat(os, std::clamp(c.params.strainLimit, 0.0f, 1.0f));
        os << ",\"friction\":";
        AppendFloat(os, std::clamp(c.params.friction, 0.0f, 2.0f));
        os << ",\"gap\":";
        AppendFloat(os, std::clamp(c.params.thicknessMm, 0.2f, 50.0f) * 0.001f);
        os << '}';
    }
    os << "],\"colliders\":[";
    for (size_t i = 0; i < job.colliders.size(); ++i) {
        const ZegoJobCollider& c = job.colliders[i];
        if (i) os << ',';
        os << "{\"v\":";
        AppendVec3List(os, c.positions, true);
        os << ",\"f\":";
        AppendFaceList(os, c.faces);
        os << ",\"friction\":";
        AppendFloat(os, c.friction);
        if (c.animated) {
            os << ",\"keys\":{\"t\":[";
            for (size_t k = 0; k < c.keyTimes.size(); ++k) {
                if (k) os << ',';
                AppendFloat(os, c.keyTimes[k]);
            }
            os << "],\"T\":";
            AppendVec3List(os, c.keyTranslations, true);
            os << ",\"Q\":[";
            for (size_t k = 0; k < c.keyRotations.size(); ++k) {
                const glm::quat& q = c.keyRotations[k];
                const glm::vec3 v = ZegoToSolver(glm::vec3(q.x, q.y, q.z));
                if (k) os << ',';
                AppendFloat(os, q.w);
                os << ',';
                AppendFloat(os, v.x);
                os << ',';
                AppendFloat(os, v.y);
                os << ',';
                AppendFloat(os, v.z);
            }
            os << "],\"S\":[";
            for (size_t k = 0; k < c.keyScales.size(); ++k) {
                const glm::vec3& s = c.keyScales[k];
                if (k) os << ',';
                AppendFloat(os, s.x);
                os << ',';
                AppendFloat(os, s.z);
                os << ',';
                AppendFloat(os, s.y);
            }
            os << "]}";
        }
        os << '}';
    }
    os << "],\"floor\":";
    if (job.hasFloor) {
        AppendFloat(os, job.floorZ);
    } else {
        os << "null";
    }
    const glm::vec3 wind = ZegoToSolver(job.wind);
    os << ",\"session\":{\"frames\":" << job.frames << ",\"fps\":";
    AppendFloat(os, job.fps);
    os << ",\"dt\":";
    AppendFloat(os, job.dt);
    os << ",\"min_newton\":" << job.minNewtonSteps << ",\"gravity\":[0,";
    AppendFloat(os, job.gravityZ);
    os << ",0],\"wind\":[";
    AppendFloat(os, wind.x);
    os << ',';
    AppendFloat(os, wind.y);
    os << ',';
    AppendFloat(os, wind.z);
    os << "],\"air_density\":";
    AppendFloat(os, job.airDensity);
    os << "}}";
    return os.str();
}

const char* ZegoBridgeScriptSource() {
    return R"PY(# OGE ZEGO bridge: runs one cloth bake with the ZOZO ppf-contact-solver.
# Usage: python oge_zego_bridge.py <job.json> <output folder>
import json, os, struct, sys, time, traceback

OUT = sys.argv[2]
PROG = os.path.join(OUT, "progress.txt")

def status(stage, cur=0, tot=0):
    # Progress is informative only: never let a busy file (OGE reading it) stop the bake.
    tmp = PROG + ".tmp"
    for _ in range(20):
        try:
            with open(tmp, "w", encoding="utf-8") as f:
                f.write("%s %d %d\n" % (stage, cur, tot))
            os.replace(tmp, PROG)
            return
        except OSError:
            time.sleep(0.02)

def main():
    status("cargando")
    import numpy as np
    from frontend import App
    with open(sys.argv[1], encoding="utf-8") as f:
        job = json.load(f)
    app = App.create(job.get("app_name", "oge_zego"))
    try:
        app.asset.clear()
    except Exception:
        pass
    scene = app.scene.create()
    cloth_inits = []
    for i, c in enumerate(job["cloths"]):
        V = np.asarray(c["v"], dtype=np.float64).reshape(-1, 3)
        F = np.asarray(c["f"], dtype=np.int32).reshape(-1, 3)
        name = "oge_cloth_%d" % i
        app.asset.add.tri(name, V, F)
        o = scene.add(name)
        (o.param.set("density", c["density"]).set("young-mod", c["young"])
          .set("poiss-rat", c["poisson"]).set("bend", c["bend"])
          .set("strain-limit", c["strain"]).set("friction", c["friction"])
          .set("contact-gap", c["gap"]).set("allow-existing-intersection", 1.0))
        if c["pins"]:
            o.pin([int(k) for k in c["pins"]])
        cloth_inits.append(V)
    for j, k in enumerate(job["colliders"]):
        V = np.asarray(k["v"], dtype=np.float64).reshape(-1, 3)
        F = np.asarray(k["f"], dtype=np.int32).reshape(-1, 3)
        name = "oge_obstacle_%d" % j
        app.asset.add.tri(name, V, F)
        o = scene.add(name)
        o.param.set("friction", k["friction"])
        pin = o.pin()
        keys = k.get("keys")
        if keys:
            n = len(keys["t"])
            T = np.asarray(keys["T"], dtype=np.float64).reshape(-1, 3)
            Q = np.asarray(keys["Q"], dtype=np.float64).reshape(-1, 4)
            S = np.asarray(keys["S"], dtype=np.float64).reshape(-1, 3)
            pin.transform_keyframes(
                local_vert=V, times=[float(t) for t in keys["t"]], translations=list(T),
                quaternions=list(Q), scales=list(S),
                segments=[{"interpolation": "LINEAR"}] * (n - 1),
                rest_translation=np.zeros(3))
    if job.get("floor") is not None:
        scene.add.invisible.wall([0, float(job["floor"]), 0], [0, 1, 0])
    status("preparando")
    fixed = scene.build(quiet=True)
    sp = job["session"]
    session = app.session.create(fixed)
    (session.param.set("frames", int(sp["frames"])).set("fps", float(sp["fps"]))
       .set("dt", float(sp["dt"])).set("min-newton-steps", int(sp["min_newton"]))
       .set("gravity", sp["gravity"]).set("wind", sp["wind"])
       .set("air-density", float(sp["air_density"])))
    session = session.build()
    total = int(sp["frames"])
    status("simulando", 0, total)
    session.start(force=True, blocking=False)
    time.sleep(1.0)
    while session.is_running():
        try:
            cur = int(session.get.latest_frame())
        except Exception:
            cur = 0
        status("simulando", max(cur, 0), total)
        time.sleep(0.4)
    if not session.finished():
        raise RuntimeError("El solver ZOZO se detuvo antes de terminar (revisa el registro).")
    status("guardando", total, total)

    first = session.get.vertex(0)
    if first is None:
        raise RuntimeError("El solver no produjo fotogramas.")
    allv = first[0]
    counts = [len(v) for v in cloth_inits]
    offsets = []
    off = 0
    for i, V in enumerate(cloth_inits):
        n = counts[i]
        ok = off + n <= len(allv) and np.allclose(allv[off:off + n], V, atol=2e-3)
        if not ok:
            found = -1
            for cand in range(0, len(allv) - n + 1):
                if np.allclose(allv[cand:cand + n], V, atol=2e-3):
                    found = cand
                    break
            if found < 0:
                raise RuntimeError("No se pudo ubicar la tela %d en el resultado." % i)
            off = found
        offsets.append(off)
        off += n

    frames = total + 1
    tmp = os.path.join(OUT, "result.bin.tmp")
    with open(tmp, "wb") as f:
        f.write(b"ZEGR")
        f.write(struct.pack("<III", 1, len(cloth_inits), frames))
        for n in counts:
            f.write(struct.pack("<I", n))
        last = allv
        for fr in range(frames):
            got = session.get.vertex(fr)
            if got is not None:
                last = got[0]
            for i, n in enumerate(counts):
                f.write(np.ascontiguousarray(last[offsets[i]:offsets[i] + n], dtype="<f4").tobytes())
            if fr % 10 == 0:
                status("guardando", fr, frames)
    os.replace(tmp, os.path.join(OUT, "result.bin"))
    status("listo", total, total)

try:
    main()
except BaseException:
    with open(os.path.join(OUT, "error.txt"), "w", encoding="utf-8") as f:
        f.write(traceback.format_exc())
    sys.exit(2)
)PY";
}

bool ReadZegoResultFile(
    const std::string& path,
    const ZegoJob& job,
    std::vector<std::shared_ptr<ZegoBakeCache>>& outCaches,
    std::string* outError
) {
    outCaches.clear();
    auto fail = [&](const std::string& why) {
        if (outError) *outError = why;
        return false;
    };
    std::ifstream in(PathFromUtf8(path), std::ios::binary);
    if (!in) return fail("No se encontró el resultado del solver.");
    char magic[4] = {};
    uint32_t version = 0, clothCount = 0, frameCount = 0;
    in.read(magic, 4);
    in.read(reinterpret_cast<char*>(&version), 4);
    in.read(reinterpret_cast<char*>(&clothCount), 4);
    in.read(reinterpret_cast<char*>(&frameCount), 4);
    if (!in || std::memcmp(magic, "ZEGR", 4) != 0 || version != 1) return fail("Resultado del solver inválido.");
    if (clothCount != job.cloths.size()) return fail("El resultado no coincide con las telas enviadas.");
    if (frameCount == 0 || frameCount > 100000) return fail("Resultado del solver sin fotogramas.");
    std::vector<uint32_t> counts(clothCount);
    for (uint32_t i = 0; i < clothCount; ++i) {
        in.read(reinterpret_cast<char*>(&counts[i]), 4);
        if (!in || counts[i] != job.cloths[i].worldPositions.size()) {
            return fail("El número de vértices del resultado no coincide.");
        }
    }
    for (uint32_t i = 0; i < clothCount; ++i) {
        auto cache = std::make_shared<ZegoBakeCache>();
        cache->vertexCount = counts[i];
        cache->frameCount = frameCount;
        cache->frameStart = job.frameStart;
        cache->fps = job.fps;
        cache->signature = job.cloths[i].signature;
        cache->origin = job.cloths[i].origin;
        cache->weldIndex = job.cloths[i].weldIndex;
        cache->positions.resize(static_cast<size_t>(frameCount) * counts[i]);
        outCaches.push_back(std::move(cache));
    }
    std::vector<float> buf;
    for (uint32_t f = 0; f < frameCount; ++f) {
        for (uint32_t i = 0; i < clothCount; ++i) {
            buf.resize(static_cast<size_t>(counts[i]) * 3);
            in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size() * sizeof(float)));
            if (!in) return fail("El resultado del solver está incompleto.");
            glm::vec3* dst = outCaches[i]->positions.data() + static_cast<size_t>(f) * counts[i];
            for (uint32_t v = 0; v < counts[i]; ++v) {
                glm::vec3 p = ZegoFromSolver(glm::vec3(buf[v * 3], buf[v * 3 + 1], buf[v * 3 + 2]));
                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
                    p = f > 0 ? dst[v - static_cast<size_t>(counts[i])] : job.cloths[i].worldPositions[v];
                }
                dst[v] = p;
            }
        }
    }
    if (outError) outError->clear();
    return true;
}

int ApplyZegoResultToScene(Scene& scene, const ZegoJob& job, const std::vector<std::shared_ptr<ZegoBakeCache>>& caches) {
    int applied = 0;
    for (size_t i = 0; i < job.cloths.size() && i < caches.size(); ++i) {
        SceneObject* obj = scene.FindById(job.cloths[i].objectId);
        if (!obj || !obj->zego.enabled) continue;
        const MeshAsset* asset = scene.FindMeshAsset(obj->meshAssetId);
        if (!asset || asset->vertices.size() != caches[i]->weldIndex.size()) continue;
        obj->zego.bake = caches[i];
        ++applied;
    }
    ApplyZegoBakesAtFrame(scene, scene.timeline.currentFrame);
    return applied;
}

bool IsZegoSolverDir(const std::string& dir) {
    if (dir.empty()) return false;
    std::error_code ec;
    const std::filesystem::path p = PathFromUtf8(dir);
    return std::filesystem::exists(p / "python" / "python.exe", ec) &&
           std::filesystem::exists(p / "frontend", ec);
}

std::string FindZegoSolverDir(const std::string& overridePath) {
    if (IsZegoSolverDir(overridePath)) return overridePath;
#ifdef _WIN32
    {
        wchar_t envBuf[1024] = {};
        const DWORD envLen = GetEnvironmentVariableW(L"OGE_ZEGO_DIR", envBuf, static_cast<DWORD>(std::size(envBuf)));
        if (envLen > 0 && envLen < std::size(envBuf)) {
            const std::string envDir = PathToUtf8(std::filesystem::path(envBuf));
            if (IsZegoSolverDir(envDir)) return envDir;
        }
    }
    wchar_t exeBuf[MAX_PATH * 4] = {};
    const DWORD n = GetModuleFileNameW(nullptr, exeBuf, static_cast<DWORD>(std::size(exeBuf)));
    if (n > 0) {
        std::filesystem::path dir = std::filesystem::path(exeBuf).parent_path();
        for (int i = 0; i < 6 && !dir.empty(); ++i) {
            const std::filesystem::path cand = dir / "zego_solver";
            if (IsZegoSolverDir(PathToUtf8(cand))) return PathToUtf8(cand);
            const std::filesystem::path parent = dir.parent_path();
            if (parent == dir) break;
            dir = parent;
        }
    }
#endif
    std::error_code ec;
    const std::filesystem::path cwd = std::filesystem::current_path(ec) / "zego_solver";
    if (!ec && IsZegoSolverDir(PathToUtf8(cwd))) return PathToUtf8(cwd);
    return {};
}

} // namespace oge
