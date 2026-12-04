#pragma once

// ZEGO: cloth physics for OGE using the ZOZO ppf-contact-solver (https://github.com/st-tech/ppf-contact-solver).
//
// ZOZO is an offline GPU solver driven from Python, so ZEGO works like the other "bake" features of OGE:
//   1. BuildZegoJob() collects the cloth objects, their pins/material and the scene obstacles.
//   2. The editor runs the bundled ZOZO Python with ZegoBridgeScriptSource() on that job (zego_bake_runner).
//   3. ReadZegoResultFile() turns the solver output into a ZegoBakeCache per cloth object.
//   4. ApplyZegoBakesAtFrame() plays the cache back in sync with the timeline (editor, P mode, exported games).
//
// OGE is Z-up and ZOZO is Y-up: positions convert with (x, y, z) -> (x, z, -y), a proper rotation.

#include "scene/scene.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace oge {

struct ZegoPresetValues {
    float densityKgM2;
    float stiffness;
    float poissonRatio;
    float bendStiffness;
    float strainLimit;
    float friction;
    float thicknessMm;
};

constexpr int kZegoPresetCount = 8;
const char* ZegoPresetLabel(ZegoClothPreset preset);
const char* ZegoPresetHint(ZegoClothPreset preset);
ZegoPresetValues ZegoPresetDefaults(ZegoClothPreset preset);
void ApplyZegoPreset(ZegoClothData& cloth, ZegoClothPreset preset);

constexpr int kZegoPinModeCount = 5;
const char* ZegoPinModeLabel(ZegoPinMode mode);

constexpr int kZegoQualityCount = 3;
const char* ZegoQualityLabel(int quality);
void ZegoQualityParams(int quality, float& outDt, int& outMinNewtonSteps);

// Cloth eligibility: Mesh objects with triangles. Returns false and a reason in Spanish otherwise.
bool IsZegoClothEligible(const Scene& scene, const SceneObject& obj, std::string* outReason = nullptr);

// Turns an object into a ZEGO cloth and switches off what would fight with it on the same object
// (PEGO body, BOGE destructible, FEGO interaction, grass). Returns a Spanish note of what was switched off.
std::string EnableZegoCloth(Scene& scene, SceneObject& obj);
void DisableZegoCloth(SceneObject& obj);

// Creates a subdivided square cloth mesh (side x side meters, res x res quads) as a new object.
// Returns the new object's id (0 on failure).
uint32_t CreateZegoClothSheet(Scene& scene, const glm::vec3& center, float sideMeters, int res, bool vertical);

// Welded (indexed) version of a triangle-soup mesh asset.
struct ZegoWeldedMesh {
    std::vector<glm::vec3> positions;  // Unique positions (asset local space)
    std::vector<glm::uvec3> faces;     // Non-degenerate triangles
    std::vector<uint32_t> weldIndex;   // Asset vertex -> welded index
};
bool BuildZegoWeldedMesh(const MeshAsset& asset, ZegoWeldedMesh& out);

// Pinned welded vertices for a cloth placed in the world (OGE Z-up).
std::vector<uint32_t> ComputeZegoPinnedVertices(const std::vector<glm::vec3>& worldPositions, ZegoPinMode mode);

uint64_t ComputeZegoSignature(const Scene& scene, const SceneObject& obj);
bool ZegoBakeIsStale(const Scene& scene, const SceneObject& obj);
bool SceneHasZegoBake(const Scene& scene);
int CountZegoCloths(const Scene& scene);

// Playback: fills obj.softBodyDeformedVertices (relative to obj.position) from the bake at a timeline frame.
bool ApplyZegoBakeAtFrame(const Scene& scene, SceneObject& obj, float frame);
void ApplyZegoBakesAtFrame(Scene& scene, float frame);

// ---- Bake job (scene -> solver) ----
struct ZegoJobCloth {
    uint32_t objectId = 0;
    std::string name;
    std::vector<glm::vec3> worldPositions; // OGE world space at the first frame
    std::vector<glm::uvec3> faces;
    std::vector<uint32_t> weldIndex;
    std::vector<uint32_t> pinned;
    ZegoClothData params;
    uint64_t signature = 0;
    glm::vec3 origin{0.0f};               // Object position at the first frame
};

struct ZegoJobCollider {
    uint32_t objectId = 0;
    std::string name;
    std::vector<glm::vec3> positions;      // World space (static) or object-local incl. dimensions (animated)
    std::vector<glm::uvec3> faces;
    float friction = 0.5f;
    bool animated = false;
    std::vector<float> keyTimes;           // Seconds from the bake start
    std::vector<glm::vec3> keyTranslations;// OGE world
    std::vector<glm::quat> keyRotations;
    std::vector<glm::vec3> keyScales;
};

struct ZegoJob {
    std::vector<ZegoJobCloth> cloths;
    std::vector<ZegoJobCollider> colliders;
    bool hasFloor = false;
    float floorZ = 0.0f;
    float frameStart = 1.0f;
    float fps = 24.0f;
    int frames = 0;           // Simulated frame intervals (stored frames = frames + 1)
    float dt = 0.01f;
    int minNewtonSteps = 8;
    float gravityZ = -9.81f;
    glm::vec3 wind{0.0f};     // OGE world, m/s
    float airDensity = 0.005f;
    size_t totalClothVertices = 0;
    size_t totalColliderTriangles = 0;
};

bool BuildZegoJob(const Scene& scene, ZegoJob& outJob, std::string* outError);
std::string WriteZegoJobJson(const ZegoJob& job);  // Converted to ZOZO Y-up coordinates
const char* ZegoBridgeScriptSource();

// Reads the binary result written by the bridge script and builds one cache per job cloth.
bool ReadZegoResultFile(
    const std::string& path,
    const ZegoJob& job,
    std::vector<std::shared_ptr<ZegoBakeCache>>& outCaches,
    std::string* outError
);
// Stores caches on the matching objects. Returns how many cloths received a bake.
int ApplyZegoResultToScene(Scene& scene, const ZegoJob& job, const std::vector<std::shared_ptr<ZegoBakeCache>>& caches);

// Coordinate helpers (exposed for tests).
inline glm::vec3 ZegoToSolver(const glm::vec3& p) { return glm::vec3(p.x, p.z, -p.y); }
inline glm::vec3 ZegoFromSolver(const glm::vec3& p) { return glm::vec3(p.x, -p.z, p.y); }

// Solver discovery: explicit path, OGE_ZEGO_DIR, then "zego_solver" next to / above the executable.
std::string FindZegoSolverDir(const std::string& overridePath);
bool IsZegoSolverDir(const std::string& dir);

} // namespace oge
