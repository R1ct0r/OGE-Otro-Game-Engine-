#include "import/blend_importer.hpp"

#include "animation/scene_evaluator.hpp"
#include "core/paths.hpp"
#include "core/units.hpp"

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
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <vector>

namespace oge {

namespace {

void SetErr(std::string* out, const std::string& msg) {
    if (out) *out = msg;
}

std::wstring Utf8ToWide(const std::string& s) {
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

std::filesystem::path FindBlenderExecutable() {
#ifdef _WIN32
    std::vector<std::filesystem::path> candidates;

    auto scanRoot = [&](const std::filesystem::path& root) {
        std::error_code ec;
        if (!std::filesystem::exists(root, ec)) return;
        for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
            if (entry.is_directory(ec)) {
                const auto exe = entry.path() / "blender.exe";
                if (std::filesystem::exists(exe, ec)) {
                    candidates.push_back(exe);
                }
            }
        }
    };

    scanRoot("C:\\Program Files\\Blender Foundation");
    wchar_t localAppData[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH) > 0) {
        scanRoot(std::filesystem::path(localAppData) / "Programs" / "Blender Foundation");
    }

    if (!candidates.empty()) {
        std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
            return a.parent_path().filename().wstring() > b.parent_path().filename().wstring();
        });
        return candidates.front();
    }

    wchar_t pathFound[MAX_PATH] = {};
    if (SearchPathW(nullptr, L"blender.exe", nullptr, MAX_PATH, pathFound, nullptr) > 0) {
        return std::filesystem::path(pathFound);
    }
#endif
    return {};
}

std::filesystem::path FindBridgeScript(const std::string& name = "oge_blend_bridge.py") {
    std::error_code ec;
#ifdef _WIN32
    wchar_t exePath[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
        const auto exeDir = std::filesystem::path(exePath).parent_path();
        for (const auto& p : {
            exeDir / "scripts" / name,
            exeDir / name
        }) {
            if (std::filesystem::exists(p, ec)) return p;
        }
    }
#endif
    const std::filesystem::path fallback = oge::ProjectPath("scripts/" + name);
    if (std::filesystem::exists(fallback, ec)) return fallback;
    return {};
}

bool RunBlenderBridgeProcess(
    const std::filesystem::path& blenderExe,
    const std::filesystem::path& blendFile,
    const std::filesystem::path& bridgeScript,
    const std::filesystem::path& outOgeb,
    std::string* outError
) {
#ifdef _WIN32
    const std::wstring cmd =
        L"\"" + blenderExe.wstring() + L"\" -b --factory-startup \"" + blendFile.wstring() +
        L"\" --python \"" + bridgeScript.wstring() + L"\" -- \"" + outOgeb.wstring() + L"\"";

    std::vector<wchar_t> cmdMutable(cmd.begin(), cmd.end());
    cmdMutable.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    if (!CreateProcessW(
        nullptr,
        cmdMutable.data(),
        nullptr,
        nullptr,
        FALSE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi
    )) {
        SetErr(outError, "No se pudo iniciar Blender para convertir el archivo .blend.");
        return false;
    }

    const DWORD waitRes = WaitForSingleObject(pi.hProcess, 120000);
    DWORD exitCode = 1;
    if (waitRes == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        SetErr(outError, "Tiempo de espera agotado al convertir la escena .blend.");
        return false;
    }

    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    std::error_code ec;
    if (exitCode != 0 || !std::filesystem::exists(outOgeb, ec)) {
        SetErr(outError, "Blender no pudo procesar el archivo .blend seleccionado.");
        return false;
    }
    return true;
#else
    (void)blenderExe; (void)blendFile; (void)bridgeScript; (void)outOgeb;
    SetErr(outError, "Importacion .blend soportada unicamente en Windows.");
    return false;
#endif
}

class OgebReader {
public:
    OgebReader(const uint8_t* data, size_t size) : data_(data), size_(size) {}

    bool ReadBytes(void* dst, size_t len) {
        if (offset_ + len > size_) return false;
        std::memcpy(dst, data_ + offset_, len);
        offset_ += len;
        return true;
    }

    template <typename T>
    bool ReadPod(T& out) { return ReadBytes(&out, sizeof(T)); }

    bool ReadVec3(glm::vec3& v) { return ReadPod(v.x) && ReadPod(v.y) && ReadPod(v.z); }
    bool ReadQuat(glm::quat& q) { return ReadPod(q.w) && ReadPod(q.x) && ReadPod(q.y) && ReadPod(q.z); }

    bool ReadMat4(glm::mat4& m) {
        return ReadBytes(&m[0][0], 16 * sizeof(float));
    }

    bool ReadString(std::string& s) {
        uint32_t len = 0;
        if (!ReadPod(len) || len > 65536) return false;
        s.resize(len);
        if (len > 0 && !ReadBytes(s.data(), len)) return false;
        return true;
    }

    size_t Remaining() const { return size_ - offset_; }

private:
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    size_t offset_ = 0;
};

struct RawObjectLinks {
    std::string parentName;
    std::vector<std::string> constraintTargetNames;
};

} // namespace

bool RunBlenderScript(const std::string& script, const std::filesystem::path& blend, const std::vector<std::filesystem::path>& args, int timeoutSeconds, std::string* outError, const std::atomic<bool>* cancel) {
#ifdef _WIN32
    const auto exe = FindBlenderExecutable();
    if (exe.empty()) {
        SetErr(outError, "No se encontro Blender instalado en este equipo.");
        return false;
    }
    const auto py = FindBridgeScript(script);
    if (py.empty()) {
        SetErr(outError, "Falta el archivo scripts/" + script);
        return false;
    }
    std::wstring cmd = L"\"" + exe.wstring() + L"\" -b --factory-startup";
    if (!blend.empty()) cmd += L" \"" + blend.wstring() + L"\"";
    cmd += L" --python \"" + py.wstring() + L"\" --";
    for (const auto& a : args) cmd += L" \"" + a.wstring() + L"\"";
    cmd.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, nullptr, nullptr, &si, &pi)) {
        SetErr(outError, "No se pudo iniciar Blender.");
        return false;
    }
    bool done = false;
    for (int i = 0; !done && i < timeoutSeconds * 10 && !(cancel && *cancel); ++i) done = WaitForSingleObject(pi.hProcess, 100) != WAIT_TIMEOUT;
    DWORD code = 1;
    if (done) GetExitCodeProcess(pi.hProcess, &code);
    else TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (done && code == 0) return true;
    SetErr(outError, done ? "Blender no pudo procesar el archivo." : "Blender tardo demasiado con el archivo.");
    return false;
#else
    (void)script; (void)blend; (void)args; (void)timeoutSeconds; (void)cancel;
    SetErr(outError, "Blender solo se usa en Windows.");
    return false;
#endif
}

bool OpenInBlender(const std::filesystem::path& blend) {
#ifdef _WIN32
    const auto exe = FindBlenderExecutable();
    if (exe.empty()) return false;
    std::wstring cmd = L"\"" + exe.wstring() + L"\" \"" + blend.wstring() + L"\"";
    cmd.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#else
    (void)blend;
    return false;
#endif
}

bool ImportBlendScene(const std::string& blendFilePath, Scene& outScene, std::string* outError) {
    const std::filesystem::path blendPath(Utf8ToWide(blendFilePath));
    std::string ext = blendPath.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext != ".blend") {
        SetErr(outError, "Selecciona un archivo de Blender con extension .blend.");
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::exists(blendPath, ec)) {
        SetErr(outError, "El archivo .blend seleccionado no existe.");
        return false;
    }

    const auto blenderExe = FindBlenderExecutable();
    if (blenderExe.empty()) {
        SetErr(outError, "No se encontro Blender instalado para convertir la escena .blend.");
        return false;
    }

    const auto bridgeScript = FindBridgeScript();
    if (bridgeScript.empty()) {
        SetErr(outError, "Falta el script puente scripts/oge_blend_bridge.py.");
        return false;
    }

    const auto tempOgeb = std::filesystem::temp_directory_path(ec) /
        ("oge_import_" + std::to_string(GetCurrentProcessId()) + ".ogeb");
    std::filesystem::remove(tempOgeb, ec);

    if (!RunBlenderBridgeProcess(blenderExe, blendPath, bridgeScript, tempOgeb, outError)) {
        std::filesystem::remove(tempOgeb, ec);
        return false;
    }

    std::ifstream file(tempOgeb, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        std::filesystem::remove(tempOgeb, ec);
        SetErr(outError, "No se pudo leer el archivo intermedio convertido de Blender.");
        return false;
    }

    const size_t fileSize = static_cast<size_t>(file.tellg());
    file.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(fileSize);
    if (fileSize > 0) {
        file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(fileSize));
    }
    file.close();
    std::filesystem::remove(tempOgeb, ec);

    OgebReader reader(bytes.data(), bytes.size());
    char magic[4]{};
    uint32_t version = 0;
    if (!reader.ReadBytes(magic, 4) || std::memcmp(magic, "OGEB", 4) != 0 || !reader.ReadPod(version) || version != 2) {
        SetErr(outError, "Datos de conversion .blend invalidos o version incompatible.");
        return false;
    }

    Scene parsed;
    parsed.sourcePath = blendFilePath;
    parsed.linkedBlendPath = blendFilePath;
    {
        std::error_code mEc;
        const auto mt = std::filesystem::last_write_time(blendPath, mEc);
        if (!mEc) {
            parsed.linkedBlendMtimeTicks = static_cast<int64_t>(mt.time_since_epoch().count());
        }
    }
    uint32_t assetCount = 0;
    if (!reader.ReadString(parsed.name) ||
        !reader.ReadPod(parsed.timeline.frameStart) ||
        !reader.ReadPod(parsed.timeline.frameEnd) ||
        !reader.ReadPod(parsed.timeline.currentFrame) ||
        !reader.ReadPod(parsed.timeline.fps) ||
        !reader.ReadPod(assetCount)) {
        SetErr(outError, "Cabecera de escena .blend truncada.");
        return false;
    }

    if (parsed.timeline.fps <= 0.0f) parsed.timeline.fps = 24.0f;
    if (parsed.timeline.frameEnd < parsed.timeline.frameStart) {
        parsed.timeline.frameEnd = parsed.timeline.frameStart + 100.0f;
    }
    parsed.timeline.currentFrame = std::clamp(
        parsed.timeline.currentFrame,
        parsed.timeline.frameStart,
        parsed.timeline.frameEnd
    );
    parsed.timeline.isPlaying = false;

    parsed.meshAssets.reserve(assetCount);
    for (uint32_t a = 0; a < assetCount; ++a) {
        MeshAsset asset;
        asset.id = a + 1;

        uint32_t triVertCount = 0;
        uint32_t curveSegCount = 0;
        uint32_t curvePathCount = 0;
        uint8_t curveClosedRaw = 0;

        if (!reader.ReadPod(triVertCount)) return false;
        asset.vertices.resize(triVertCount);
        if (triVertCount > 0 && !reader.ReadBytes(asset.vertices.data(), triVertCount * sizeof(MeshVertex))) {
            return false;
        }

        if (!reader.ReadPod(curveSegCount)) return false;
        asset.curveSegments.resize(curveSegCount);
        if (curveSegCount > 0 && !reader.ReadBytes(asset.curveSegments.data(), curveSegCount * sizeof(glm::vec3))) {
            return false;
        }

        if (!reader.ReadPod(curvePathCount) || !reader.ReadPod(curveClosedRaw)) return false;
        asset.curveClosed = (curveClosedRaw != 0);
        asset.curvePath.resize(curvePathCount);
        if (curvePathCount > 0 && !reader.ReadBytes(asset.curvePath.data(), curvePathCount * sizeof(glm::vec3))) {
            return false;
        }

        glm::vec3 bMin(1e9f);
        glm::vec3 bMax(-1e9f);
        for (const auto& v : asset.vertices) {
            bMin = glm::min(bMin, v.position);
            bMax = glm::max(bMax, v.position);
        }
        for (const auto& p : asset.curveSegments) {
            bMin = glm::min(bMin, p);
            bMax = glm::max(bMax, p);
        }
        for (const auto& p : asset.curvePath) {
            bMin = glm::min(bMin, p);
            bMax = glm::max(bMax, p);
        }
        if (bMin.x <= bMax.x) {
            asset.boundsMin = bMin;
            asset.boundsMax = bMax;
        }

        parsed.meshAssets.push_back(std::move(asset));
    }

    uint32_t objCount = 0;
    if (!reader.ReadPod(objCount)) {
        SetErr(outError, "Falta el conteo de objetos .blend.");
        return false;
    }

    std::unordered_map<std::string, uint32_t> nameToId;
    std::vector<RawObjectLinks> rawLinks;
    rawLinks.reserve(objCount);
    parsed.objects.reserve(objCount);

    uint32_t nextObjId = 1;
    for (uint32_t i = 0; i < objCount; ++i) {
        SceneObject obj;
        obj.id = nextObjId++;

        RawObjectLinks links;
        uint8_t shapeRaw = 0;
        uint8_t motionRaw = 0;
        uint8_t physRaw = 0;
        uint8_t hasQuatRaw = 0;

        if (!reader.ReadString(obj.name) ||
            !reader.ReadString(links.parentName) ||
            !reader.ReadPod(shapeRaw) ||
            !reader.ReadPod(motionRaw) ||
            !reader.ReadPod(physRaw) ||
            !reader.ReadPod(obj.meshAssetId) ||
            !reader.ReadMat4(obj.parentInverse) ||
            !reader.ReadVec3(obj.localPosition) ||
            !reader.ReadVec3(obj.localEulerXYZ) ||
            !reader.ReadQuat(obj.localRotation) ||
            !reader.ReadVec3(obj.localScale) ||
            !reader.ReadPod(hasQuatRaw) ||
            !reader.ReadVec3(obj.initialColor) ||
            !reader.ReadPod(obj.pathDuration) ||
            !reader.ReadPod(obj.initialPathEvalTime) ||
            !reader.ReadPod(obj.material.massKg) ||
            !reader.ReadPod(obj.material.friction) ||
            !reader.ReadPod(obj.material.restitution) ||
            !reader.ReadPod(obj.material.linearDamping) ||
            !reader.ReadPod(obj.material.angularDamping)) {
            SetErr(outError, "Error al leer objeto de escena .blend.");
            return false;
        }

        obj.shape = static_cast<ShapeType>(shapeRaw);
        obj.motion = static_cast<MotionType>(motionRaw);
        // Per OGE specification, imported Blender objects start without physics enabled by default
        // until the user chooses a physics mode in the PEGO panel.
        obj.physicsEnabled = false;
        obj.pegoType = PegoPhysicsType::None;
        obj.collisionShape = PegoCollisionShape::Auto;
        (void)physRaw;
        obj.hasQuaternionChannels = (hasQuatRaw != 0);
        obj.color = obj.initialColor;
        obj.pathEvalTime = obj.initialPathEvalTime;
        obj.material.massKg = metric::SanitizeMassKg(obj.material.massKg);
        obj.material.friction = metric::SanitizeFriction(obj.material.friction);
        obj.material.restitution = metric::SanitizeRestitution(obj.material.restitution);

        // Instance frames
        uint32_t instFrameCount = 0;
        if (!reader.ReadPod(instFrameCount)) return false;
        obj.instanceFrames.resize(instFrameCount);
        for (uint32_t f = 0; f < instFrameCount; ++f) {
            auto& iframe = obj.instanceFrames[f];
            uint32_t matCount = 0;
            if (!reader.ReadPod(iframe.frame) ||
                !reader.ReadPod(iframe.prototypeAssetId) ||
                !reader.ReadPod(matCount)) {
                return false;
            }
            iframe.transforms.resize(matCount);
            if (matCount > 0 && !reader.ReadBytes(iframe.transforms.data(), matCount * sizeof(glm::mat4))) {
                return false;
            }
        }

        // Deforming mesh frames
        uint32_t meshFrameCount = 0;
        if (!reader.ReadPod(meshFrameCount)) return false;
        obj.meshFrames.resize(meshFrameCount);
        for (uint32_t f = 0; f < meshFrameCount; ++f) {
            if (!reader.ReadPod(obj.meshFrames[f].frame) || !reader.ReadPod(obj.meshFrames[f].meshAssetId)) {
                return false;
            }
        }

        // Keyframe channels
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
        links.constraintTargetNames.resize(conCount);
        for (uint32_t c = 0; c < conCount; ++c) {
            auto& con = obj.constraints[c];
            uint8_t ctypeRaw = 0;
            uint8_t useAx[3]{}, invAx[3]{}, useOff = 0, trkAx = 0, upAx = 0;
            uint8_t uMin[3]{}, uMax[3]{}, fixedLoc = 0, followOri = 0;

            if (!reader.ReadPod(ctypeRaw) ||
                !reader.ReadString(links.constraintTargetNames[c]) ||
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

        nameToId[obj.name] = obj.id;
        parsed.objects.push_back(std::move(obj));
        rawLinks.push_back(std::move(links));
    }

    // Optional trailing "UVS1" block (bridge >= OGE v22): per-asset UVs aligned with triangle vertices.
    if (reader.Remaining() >= 8) {
        char uvTag[4]{};
        uint32_t uvAssetCount = 0;
        if (reader.ReadBytes(uvTag, 4) && std::memcmp(uvTag, "UVS1", 4) == 0 && reader.ReadPod(uvAssetCount)) {
            for (uint32_t a = 0; a < uvAssetCount; ++a) {
                uint32_t uvCount = 0;
                if (!reader.ReadPod(uvCount)) break;
                std::vector<glm::vec2> uvs(uvCount);
                if (uvCount > 0 && !reader.ReadBytes(uvs.data(), uvCount * sizeof(glm::vec2))) break;
                if (a < parsed.meshAssets.size() && uvCount == parsed.meshAssets[a].vertices.size()) {
                    parsed.meshAssets[a].uvs = std::move(uvs);
                }
            }
        }
    }

    for (size_t i = 0; i < parsed.objects.size(); ++i) {
        const auto& links = rawLinks[i];
        if (!links.parentName.empty()) {
            auto it = nameToId.find(links.parentName);
            if (it != nameToId.end()) {
                parsed.objects[i].parentId = it->second;
            }
        }
        for (size_t c = 0; c < parsed.objects[i].constraints.size(); ++c) {
            const auto& tgtName = links.constraintTargetNames[c];
            if (!tgtName.empty()) {
                auto it = nameToId.find(tgtName);
                if (it != nameToId.end()) {
                    parsed.objects[i].constraints[c].targetId = it->second;
                }
            }
        }
    }

    parsed.cameraTarget = glm::vec3(0.0f, 0.0f, 0.8f);
    parsed.cameraDistance = 18.0f;
    parsed.cameraYaw = -0.95f;
    parsed.cameraPitch = 0.45f;

    // Evaluate rest/initial world pose (resolving parenting, modifiers, drivers, and constraints)
    // so initialPosition/initialRotation always reflect the true 3D scene placement, not (0,0,0).
    EvaluateSceneAtFrame(parsed, parsed.timeline.currentFrame);
    for (auto& obj : parsed.objects) {
        obj.initialPosition = obj.position;
        obj.initialRotation = glm::normalize(obj.rotation);
        obj.materialId = (obj.id > 0) ? obj.id : 1;
        obj.fromBlendSource = true;
    }

    outScene = std::move(parsed);
    return true;
}

} // namespace oge
