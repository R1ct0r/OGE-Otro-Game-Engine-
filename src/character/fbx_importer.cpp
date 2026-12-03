#include "character/fbx_importer.hpp"
#include "core/paths.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// Included after <windows.h> so GLFW does not redefine APIENTRY (warning C4005).
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

namespace oge {

namespace {

std::wstring Utf8ToWideFbx(const std::string& s) {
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

std::string WideToUtf8Fbx(const std::wstring& w) {
#ifdef _WIN32
    if (w.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
#else
    return std::string(w.begin(), w.end());
#endif
}

std::string LowercaseStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::filesystem::path FindBlenderExeForFbx() {
#ifdef _WIN32
    std::vector<std::filesystem::path> candidates;
    auto scanRoot = [&](const std::filesystem::path& root) {
        std::error_code ec;
        if (!std::filesystem::exists(root, ec)) return;
        for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
            if (entry.is_directory(ec)) {
                const auto exe = entry.path() / "blender.exe";
                if (std::filesystem::exists(exe, ec)) candidates.push_back(exe);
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
#endif
    return {};
}

std::filesystem::path FindFbxBridgeScript() {
#ifdef _WIN32
    wchar_t exePath[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
        const auto exeDir = std::filesystem::path(exePath).parent_path();
        const std::vector<std::filesystem::path> candidates = {
            exeDir / "scripts" / "oge_fbx_bridge.py",
            exeDir.parent_path().parent_path().parent_path() / "scripts" / "oge_fbx_bridge.py",
            oge::ProjectPath("scripts/oge_fbx_bridge.py")
        };
        std::error_code ec;
        for (const auto& c : candidates) {
            if (std::filesystem::exists(c, ec)) return c;
        }
    }
#endif
    return oge::ProjectPath("scripts/oge_fbx_bridge.py");
}

std::filesystem::path MakeUniqueTempPath(const std::string& prefix, const std::string& ext) {
    static std::atomic<uint64_t> sSeq{1};
    std::error_code ec;
    std::filesystem::path baseDir = std::filesystem::temp_directory_path(ec);
    if (ec || baseDir.empty() || !std::filesystem::exists(baseDir, ec)) {
        baseDir = std::filesystem::current_path(ec);
    }
    const uint64_t n = sSeq.fetch_add(1);
#ifdef _WIN32
    const unsigned long pid = static_cast<unsigned long>(GetCurrentProcessId());
#else
    const unsigned long pid = 0;
#endif
    return baseDir / (prefix + "_" + std::to_string(pid) + "_" + std::to_string(n) + ext);
}

std::string ReadSmallUtf8File(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) return {};
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' ')) {
        text.pop_back();
    }
    return text;
}

bool RunBlenderBridge(const std::wstring& cmdArgs, const std::filesystem::path& errFilePath, std::string* outError) {
#ifdef _WIN32
    std::error_code ec;
    std::filesystem::remove(errFilePath, ec);

    const auto blenderExe = FindBlenderExeForFbx();
    if (blenderExe.empty()) {
        if (outError) *outError = "No se encontro Blender para importar archivos FBX.";
        return false;
    }
    const auto scriptPath = FindFbxBridgeScript();
    if (!std::filesystem::exists(scriptPath, ec)) {
        if (outError) *outError = "Falta scripts/oge_fbx_bridge.py.";
        return false;
    }

    const std::wstring cmdLine =
        L"\"" + blenderExe.wstring() + L"\" -b --factory-startup --python-exit-code 1 --python \"" +
        scriptPath.wstring() + L"\" -- " + cmdArgs;
    std::vector<wchar_t> cmdMut(cmdLine.begin(), cmdLine.end());
    cmdMut.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmdMut.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        if (outError) *outError = "No se pudo ejecutar Blender para procesar el FBX.";
        return false;
    }
    WaitForSingleObject(pi.hProcess, 120000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    const std::string detailErr = ReadSmallUtf8File(errFilePath);
    std::filesystem::remove(errFilePath, ec);

    if (exitCode != 0) {
        if (outError) {
            *outError = !detailErr.empty()
                ? detailErr
                : ("Blender fallo al convertir el archivo FBX (codigo " + std::to_string(exitCode) + ").");
        }
        return false;
    }
    if (!detailErr.empty()) {
        if (outError) *outError = detailErr;
        return false;
    }
    return true;
#else
    (void)cmdArgs; (void)errFilePath;
    if (outError) *outError = "Importacion FBX solo soportada en Windows.";
    return false;
#endif
}

void AssignDefaultRoleAndBinding(CharacterAnimClip& clip, float suggestedHoldFrame) {
    const std::string low = LowercaseStr(clip.name);

    clip.role = CharacterAnimRole::Custom;
    clip.loop = true;
    clip.upperBodyOnly = false;
    clip.hasHoldPoint = false;

    if (low.find("treading") != std::string::npos || low.find("swim") != std::string::npos || low.find("water") != std::string::npos) {
        clip.role = CharacterAnimRole::Swim;
        clip.binding = {InputTriggerKind::AutoSwim, 0, 0, "Auto (Box Nado)"};
        clip.loop = true;
    } else if (low.find("idle") != std::string::npos || low.find("breath") != std::string::npos) {
        clip.role = CharacterAnimRole::Idle;
        clip.binding = {InputTriggerKind::AutoIdle, 0, 0, "Auto (Reposo)"};
        clip.loop = true;
    } else if (low.find("back") != std::string::npos && low.find("walk") != std::string::npos) {
        clip.role = CharacterAnimRole::WalkBack;
        clip.binding = {InputTriggerKind::Key, GLFW_KEY_S, 0, "S"};
        clip.loop = true;
    } else if (low.find("crouch") != std::string::npos && low.find("walk") != std::string::npos) {
        clip.role = CharacterAnimRole::CrouchWalk;
        clip.binding = {InputTriggerKind::Key, GLFW_KEY_LEFT_CONTROL, 2, "Ctrl + Mov"};
        clip.loop = true;
    } else if (low.find("crouch") != std::string::npos) {
        clip.role = CharacterAnimRole::CrouchIdle;
        clip.binding = {InputTriggerKind::Key, GLFW_KEY_LEFT_CONTROL, 0, "Ctrl"};
        clip.loop = false;
    } else if (low.find("run") != std::string::npos || low.find("sprint") != std::string::npos || low.find("jog") != std::string::npos) {
        clip.role = CharacterAnimRole::Run;
        clip.binding = {InputTriggerKind::MovePlusKey, GLFW_KEY_R, 0, "Mov + R"};
        clip.loop = true;
    } else if (low.find("walk") != std::string::npos) {
        clip.role = CharacterAnimRole::Walk;
        clip.binding = {InputTriggerKind::Key, GLFW_KEY_W, 0, "W / A / D"};
        clip.loop = true;
    } else if (low.find("jump") != std::string::npos) {
        clip.role = CharacterAnimRole::Jump;
        clip.binding = {InputTriggerKind::Key, GLFW_KEY_SPACE, 0, "Espacio"};
        clip.loop = false;
    } else if (low.find("shoot") != std::string::npos || low.find("arrow") != std::string::npos || low.find("aim") != std::string::npos) {
        clip.role = CharacterAnimRole::AimShoot;
        clip.binding = {InputTriggerKind::ShiftMouseLeft, 0, 1, "Shift + Click Izq"};
        clip.loop = false;
        clip.upperBodyOnly = true;
        clip.hasHoldPoint = true;
        const float maxF = static_cast<float>(std::max(clip.frameCount - 1, 1));
        clip.holdFrame = (suggestedHoldFrame > 2.0f && suggestedHoldFrame < maxF - 2.0f)
            ? std::min(maxF - 12.0f, suggestedHoldFrame + 5.0f)
            : (maxF * 0.56f);
        clip.releaseEndFrame = std::min(maxF, clip.holdFrame + std::max(10.0f, maxF * 0.16f));
    } else if (low.find("sword") != std::string::npos || low.find("slash") != std::string::npos) {
        clip.role = CharacterAnimRole::AttackPrimary;
        clip.binding = {InputTriggerKind::MouseLeft, 0, 0, "Click Izq"};
        clip.loop = false;
        clip.upperBodyOnly = true;
    } else if (low.find("melee") != std::string::npos || low.find("downward") != std::string::npos ||
               low.find("punch") != std::string::npos || low.find("attack") != std::string::npos) {
        clip.role = CharacterAnimRole::AttackSecondary;
        clip.binding = {InputTriggerKind::MouseRight, 0, 0, "Click Der"};
        clip.loop = false;
        clip.upperBodyOnly = true;
    } else if (low.find("block") != std::string::npos || low.find("rifle") != std::string::npos) {
        clip.role = CharacterAnimRole::Block;
        clip.binding = {InputTriggerKind::Key, GLFW_KEY_F, 0, "F (Interaccion)"};
        clip.loop = false;
        clip.upperBodyOnly = true;
    }
}

class FbxBinReader {
public:
    FbxBinReader(const uint8_t* p, size_t n) : p_(p), n_(n) {}

    bool ReadBytes(void* out, size_t sz) {
        if (off_ + sz > n_) return false;
        if (sz > 0) std::memcpy(out, p_ + off_, sz);
        off_ += sz;
        return true;
    }

    template <typename T>
    bool ReadPod(T& v) { return ReadBytes(&v, sizeof(T)); }

    bool ReadStr(std::string& s) {
        uint32_t len = 0;
        if (!ReadPod(len) || len > 65536u) return false;
        s.resize(len);
        return len == 0 || ReadBytes(s.data(), len);
    }

private:
    const uint8_t* p_ = nullptr;
    size_t n_ = 0;
    size_t off_ = 0;
};

} // namespace

void ResolveSemanticBones(CharacterAsset& character) {
    auto& sb = character.semanticBones;
    sb = CharacterSemanticBones{};

    for (size_t i = 0; i < character.bones.size(); ++i) {
        std::string low = LowercaseStr(character.bones[i].name);
        const size_t colon = low.find(':');
        if (colon != std::string::npos) low = low.substr(colon + 1);
        const int32_t idx = static_cast<int32_t>(i);

        if (low == "hips" || low == "pelvis") sb.hips = idx;
        else if (low == "spine") sb.spine = idx;
        else if (low == "spine2" || low == "chest" || low == "upperchest") sb.spine2 = idx;
        else if (low == "head") sb.head = idx;
        else if (low == "leftarm" || low == "upperarm_l") sb.leftArm = idx;
        else if (low == "leftforearm" || low == "lowerarm_l") sb.leftForeArm = idx;
        else if (low == "lefthand" || low == "hand_l") sb.leftHand = idx;
        else if (low == "rightarm" || low == "upperarm_r") sb.rightArm = idx;
        else if (low == "rightforearm" || low == "lowerarm_r") sb.rightForeArm = idx;
        else if (low == "righthand" || low == "hand_r") sb.rightHand = idx;
        else if (low == "leftupleg" || low == "thigh_l") sb.leftUpLeg = idx;
        else if (low == "leftleg" || low == "calf_l" || low == "shin_l") sb.leftLeg = idx;
        else if (low == "leftfoot" || low == "foot_l") sb.leftFoot = idx;
        else if (low == "rightupleg" || low == "thigh_r") sb.rightUpLeg = idx;
        else if (low == "rightleg" || low == "calf_r" || low == "shin_r") sb.rightLeg = idx;
        else if (low == "rightfoot" || low == "foot_r") sb.rightFoot = idx;
    }
}

bool ImportRiggedCharacterFbx(
    const std::string& fbxPath,
    CharacterAsset& outCharacter,
    std::string* outError
) {
#ifdef _WIN32
    std::error_code ec;
    const auto tempBin = MakeUniqueTempPath("oge_char", ".bin");
    const auto tempErr = std::filesystem::path(tempBin.wstring() + L".err");
    std::filesystem::remove(tempBin, ec);
    std::filesystem::remove(tempErr, ec);

    const std::wstring args = L"--character \"" + Utf8ToWideFbx(fbxPath) + L"\" \"" + tempBin.wstring() + L"\"";
    if (!RunBlenderBridge(args, tempErr, outError)) {
        std::filesystem::remove(tempBin, ec);
        return false;
    }

    std::ifstream in(tempBin, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        if (outError) *outError = "No se genero el archivo binario del personaje.";
        return false;
    }
    const std::streampos szPos = in.tellg();
    if (szPos <= 0) {
        in.close();
        std::filesystem::remove(tempBin, ec);
        if (outError) *outError = "Datos de personaje FBX vacios.";
        return false;
    }
    const size_t sz = static_cast<size_t>(szPos);
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(sz);
    if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) {
        in.close();
        std::filesystem::remove(tempBin, ec);
        if (outError) *outError = "Datos de personaje FBX vacios.";
        return false;
    }
    in.close();
    std::filesystem::remove(tempBin, ec);

    FbxBinReader r(buf.data(), buf.size());
    char magic[4]{};
    uint32_t ver = 0;
    if (!r.ReadBytes(magic, 4) || std::memcmp(magic, "OGEC", 4) != 0 || !r.ReadPod(ver) || (ver != 1 && ver != 2)) {
        if (outError) *outError = "Formato interno de personaje invalido.";
        return false;
    }

    CharacterAsset parsed;
    parsed.sourcePath = fbxPath;
    uint32_t boneCount = 0;
    if (!r.ReadStr(parsed.name) ||
        !r.ReadPod(parsed.boundsMin) ||
        !r.ReadPod(parsed.boundsMax) ||
        !r.ReadPod(boneCount) || boneCount == 0 || boneCount > 512) {
        if (outError) *outError = "Cabecera o esqueleto de personaje invalido.";
        return false;
    }

    parsed.bones.resize(boneCount);
    for (uint32_t i = 0; i < boneCount; ++i) {
        auto& b = parsed.bones[i];
        uint8_t regRaw = 0;
        if (!r.ReadStr(b.name) ||
            !r.ReadPod(b.parentIndex) ||
            !r.ReadPod(regRaw) ||
            !r.ReadPod(b.restLocalPos) ||
            !r.ReadPod(b.restLocalRot.w) ||
            !r.ReadPod(b.restLocalRot.x) ||
            !r.ReadPod(b.restLocalRot.y) ||
            !r.ReadPod(b.restLocalRot.z) ||
            !r.ReadBytes(&b.invBindMatrix[0][0], 16 * sizeof(float))) {
            if (outError) *outError = "Datos de hueso corruptos.";
            return false;
        }
        b.region = static_cast<BoneBodyRegion>(regRaw);
        b.restLocalRot = glm::normalize(b.restLocalRot);
    }

    uint32_t vertCount = 0;
    if (!r.ReadPod(vertCount) || vertCount == 0 || vertCount > 2000000) {
        if (outError) *outError = "Cantidad de vertices invalida en personaje.";
        return false;
    }
    parsed.bindVertices.resize(vertCount);
    for (uint32_t i = 0; i < vertCount; ++i) {
        auto& v = parsed.bindVertices[i];
        if (!r.ReadPod(v.position) ||
            !r.ReadPod(v.normal) ||
            !r.ReadPod(v.color)) {
            if (outError) *outError = "Vertices skinneados corruptos.";
            return false;
        }
        if (ver >= 2 && !r.ReadPod(v.uv)) {
            if (outError) *outError = "UVs skinneados corruptos.";
            return false;
        }
        if (!r.ReadPod(v.boneIds) ||
            !r.ReadPod(v.boneWeights)) {
            if (outError) *outError = "Pesos de hueso corruptos.";
            return false;
        }
    }

    if (ver >= 2) {
        uint32_t subCount = 0;
        if (!r.ReadStr(parsed.sourceTexturePath) || !r.ReadPod(subCount) || subCount > 1024u) {
            if (outError) *outError = "Submallas de personaje v2 corruptas.";
            return false;
        }
        parsed.submeshes.resize(subCount);
        for (uint32_t si = 0; si < subCount; ++si) {
            auto& sm = parsed.submeshes[si];
            uint8_t visByte = 1;
            if (!r.ReadStr(sm.name) || !r.ReadPod(sm.vertexStart) || !r.ReadPod(sm.vertexCount) || !r.ReadPod(visByte)) {
                if (outError) *outError = "Submalla de personaje corrupta.";
                return false;
            }
            sm.visible = (visByte != 0);
        }

        uint32_t morphCount = 0;
        if (!r.ReadPod(morphCount) || morphCount > 256u) {
            if (outError) *outError = "Morph targets de personaje v2 corruptos.";
            return false;
        }
        parsed.morphTargets.resize(morphCount);
        for (uint32_t mi = 0; mi < morphCount; ++mi) {
            auto& mt = parsed.morphTargets[mi];
            if (!r.ReadStr(mt.name)) {
                if (outError) *outError = "Nombre de morph target corrupto.";
                return false;
            }
            mt.deltaPositions.resize(vertCount);
            if (!r.ReadBytes(mt.deltaPositions.data(), vertCount * sizeof(glm::vec3))) {
                if (outError) *outError = "Datos de morph target corruptos.";
                return false;
            }
        }
    }

    parsed.heightMeters = std::clamp(parsed.boundsMax.z - parsed.boundsMin.z, 0.6f, 4.0f);
    const float spanX = (parsed.boundsMax.x - parsed.boundsMin.x) * 0.5f;
    const float spanY = (parsed.boundsMax.y - parsed.boundsMin.y) * 0.5f;
    parsed.radiusMeters = std::clamp(std::min(spanX, spanY) * 0.85f, 0.22f, 0.65f);
    ResolveSemanticBones(parsed);

    outCharacter = std::move(parsed);
    return true;
#else
    (void)fbxPath; (void)outCharacter;
    if (outError) *outError = "Importacion FBX solo soportada en Windows.";
    return false;
#endif
}

bool ImportMixamoAnimationsFolder(
    const std::string& folderPath,
    CharacterAsset& targetCharacter,
    int& outImportedCount,
    std::string* outError
) {
    outImportedCount = 0;
    if (targetCharacter.bones.empty()) {
        if (outError) *outError = "Primero importa un personaje .fbx con rig.";
        return false;
    }

#ifdef _WIN32
try {
    std::error_code ec;
    const std::filesystem::path dir(Utf8ToWideFbx(folderPath));
    if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) {
        if (outError) *outError = "Carpeta de animaciones no valida.";
        return false;
    }

    std::vector<std::filesystem::path> fbxFiles;
    const std::string charFileLower = LowercaseStr(
        WideToUtf8Fbx(std::filesystem::path(Utf8ToWideFbx(targetCharacter.sourcePath)).filename().wstring())
    );

    for (const auto& entry : std::filesystem::directory_iterator(dir, std::filesystem::directory_options::skip_permission_denied, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        const std::string ext = LowercaseStr(WideToUtf8Fbx(entry.path().extension().wstring()));
        if (ext != ".fbx") continue;
        // Skip the base T-pose character mesh file if placed inside the same folder
        const std::string fname = LowercaseStr(WideToUtf8Fbx(entry.path().filename().wstring()));
        if (!charFileLower.empty() && fname == charFileLower) continue;
        fbxFiles.push_back(entry.path());
    }
    std::sort(fbxFiles.begin(), fbxFiles.end());

    if (fbxFiles.empty()) {
        if (outError) *outError = "No se encontraron archivos .fbx de animacion en la carpeta.";
        return false;
    }

    const auto tempReq = MakeUniqueTempPath("oge_anim_req", ".txt");
    const auto tempBin = MakeUniqueTempPath("oge_anim_out", ".bin");
    const auto tempErr = std::filesystem::path(tempBin.wstring() + L".err");
    std::filesystem::remove(tempReq, ec);
    std::filesystem::remove(tempBin, ec);
    std::filesystem::remove(tempErr, ec);

    {
        std::ofstream rf(tempReq, std::ios::binary | std::ios::trunc);
        if (!rf.is_open()) {
            if (outError) *outError = "No se pudo crear archivo temporal de animaciones.";
            return false;
        }
        rf << targetCharacter.bones.size() << "\n";
        for (const auto& b : targetCharacter.bones) {
            rf << b.name << "\n";
        }
        for (const auto& p : fbxFiles) {
            rf << WideToUtf8Fbx(p.wstring()) << "\n";
        }
    }

    const std::wstring args = L"--animations \"" + tempBin.wstring() + L"\" \"" + tempReq.wstring() + L"\"";
    const bool okBridge = RunBlenderBridge(args, tempErr, outError);
    std::filesystem::remove(tempReq, ec);
    if (!okBridge) {
        std::filesystem::remove(tempBin, ec);
        return false;
    }

    std::ifstream in(tempBin, std::ios::binary | std::ios::ate);
    if (!in.is_open()) {
        if (outError) *outError = "No se pudo leer el paquete binario de animaciones FBX.";
        return false;
    }
    const std::streampos szPos = in.tellg();
    if (szPos <= 0) {
        in.close();
        std::filesystem::remove(tempBin, ec);
        if (outError) *outError = "El paquete binario de animaciones FBX esta vacio.";
        return false;
    }
    const size_t sz = static_cast<size_t>(szPos);
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(sz);
    if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) {
        in.close();
        std::filesystem::remove(tempBin, ec);
        if (outError) *outError = "Error leyendo el paquete binario de animaciones FBX.";
        return false;
    }
    in.close();
    std::filesystem::remove(tempBin, ec);

    FbxBinReader r(buf.data(), buf.size());
    char magic[4]{};
    uint32_t ver = 0, clipCount = 0, boneCount = 0;
    if (!r.ReadBytes(magic, 4) || std::memcmp(magic, "OGEA", 4) != 0 ||
        !r.ReadPod(ver) || ver != 1 ||
        !r.ReadPod(clipCount) || !r.ReadPod(boneCount) ||
        boneCount == 0 || boneCount > 512 ||
        boneCount != targetCharacter.bones.size()) {
        if (outError) *outError = "Formato de animaciones FBX incompatible con el rig del personaje.";
        return false;
    }

    for (uint32_t c = 0; c < clipCount; ++c) {
        CharacterAnimClip clip;
        float suggestedHold = -1.0f;
        uint32_t frameCount = 0;
        if (!r.ReadStr(clip.name) ||
            !r.ReadPod(clip.fps) ||
            !r.ReadPod(frameCount) || frameCount == 0 || frameCount > 200000 ||
            !r.ReadPod(suggestedHold)) {
            if (outError) *outError = "Cabecera de clip de animacion FBX corrupta.";
            return false;
        }
        clip.id = targetCharacter.nextAnimId++;
        clip.frameCount = static_cast<int32_t>(frameCount);
        clip.boneCount = static_cast<int32_t>(boneCount);
        clip.samples.resize(static_cast<size_t>(frameCount) * boneCount);

        for (size_t i = 0; i < clip.samples.size(); ++i) {
            auto& s = clip.samples[i];
            uint8_t hasT = 0;
            if (!r.ReadPod(s.localPos) ||
                !r.ReadPod(s.localRot.w) ||
                !r.ReadPod(s.localRot.x) ||
                !r.ReadPod(s.localRot.y) ||
                !r.ReadPod(s.localRot.z) ||
                !r.ReadPod(hasT)) {
                if (outError) *outError = "Samples de animacion FBX truncados.";
                return false;
            }
            s.hasTrack = (hasT != 0);
            s.localRot = glm::normalize(s.localRot);
        }

        // Replace existing clip with same name if re-importing
        for (const auto& f : fbxFiles) {
            if (WideToUtf8Fbx(f.stem().wstring()) == clip.name) {
                clip.sourcePath = WideToUtf8Fbx(f.wstring());
                break;
            }
        }
        AssignDefaultRoleAndBinding(clip, suggestedHold);

        auto it = std::find_if(targetCharacter.animations.begin(), targetCharacter.animations.end(), [&](const CharacterAnimClip& ex) {
            return ex.name == clip.name;
        });
        if (it != targetCharacter.animations.end()) {
            clip.id = it->id;
            *it = std::move(clip);
        } else {
            targetCharacter.animations.push_back(std::move(clip));
        }
        ++outImportedCount;
    }

    if (outImportedCount == 0 && outError) {
        *outError = "Ningun archivo .fbx de la carpeta contenia animaciones compatibles con el rig.";
    }
    return outImportedCount > 0;
} catch (const std::exception& ex) {
    if (outError) *outError = std::string("Error al importar animaciones FBX: ") + ex.what();
    return false;
}
#else
    (void)folderPath; (void)targetCharacter;
    if (outError) *outError = "Importacion FBX solo soportada en Windows.";
    return false;
#endif
}

} // namespace oge
