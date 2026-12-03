#include "export/game_exporter.hpp"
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

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <vector>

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

std::filesystem::path GetCurrentExeDir() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return std::filesystem::path(buf).parent_path();
    }
#endif
    return {};
}

#ifdef _WIN32
std::filesystem::path FindVcVars64() {
    const std::array<const wchar_t*, 6> candidates = {
        L"C:\\Program Files\\Microsoft Visual Studio\\18\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\18\\Professional\\VC\\Auxiliary\\Build\\vcvars64.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\18\\Enterprise\\VC\\Auxiliary\\Build\\vcvars64.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\VC\\Auxiliary\\Build\\vcvars64.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Professional\\VC\\Auxiliary\\Build\\vcvars64.bat",
        L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Enterprise\\VC\\Auxiliary\\Build\\vcvars64.bat"
    };
    std::error_code ec;
    for (const wchar_t* c : candidates) {
        std::filesystem::path p(c);
        if (std::filesystem::exists(p, ec)) return p;
    }
    return {};
}

struct CompileArtifacts {
    std::filesystem::path ogeCoreLib;
    std::filesystem::path blastLib;
    std::filesystem::path glfwLib;
    std::filesystem::path joltLib;
    std::filesystem::path runtimeMainObj;
    bool valid = false;
};

CompileArtifacts LocateCompileArtifacts() {
    std::vector<std::filesystem::path> buildRoots;
    const auto exeDir = GetCurrentExeDir();
    if (!exeDir.empty()) {
        // When exe is in <build>/bin/Release, build root is ../../
        buildRoots.push_back(exeDir.parent_path().parent_path());
    }
    if (!oge::ProjectRoot().empty()) buildRoots.push_back(oge::ProjectRoot() / "build");

    std::error_code ec;
    for (const auto& root : buildRoots) {
        CompileArtifacts a;
        a.ogeCoreLib = root / "Release" / "OGE_Core.lib";
        a.blastLib = root / "Release" / "BlastSDK.lib";
        a.glfwLib = root / "third_party" / "glfw" / "src" / "Release" / "glfw3.lib";
        a.joltLib = root / "third_party" / "joltphysics" / "Build" / "Release" / "Jolt.lib";
        a.runtimeMainObj = root / "OGE_GameRuntime.dir" / "Release" / "runtime_main.obj";
        if (std::filesystem::exists(a.ogeCoreLib, ec) &&
            std::filesystem::exists(a.blastLib, ec) &&
            std::filesystem::exists(a.glfwLib, ec) &&
            std::filesystem::exists(a.joltLib, ec) &&
            std::filesystem::exists(a.runtimeMainObj, ec)) {
            a.valid = true;
            return a;
        }
    }
    return {};
}

std::filesystem::path LocateRuntimeTemplateExe() {
    std::error_code ec;
    const auto exeDir = GetCurrentExeDir();
    const std::array<std::filesystem::path, 2> candidates = {
        exeDir / L"OGE_GameRuntime.exe",
        oge::ProjectPath("build/bin/Release/OGE_GameRuntime.exe")
    };
    for (const auto& c : candidates) {
        if (!c.empty() && std::filesystem::exists(c, ec)) return c;
    }
    return {};
}

std::filesystem::path LocateOgeIconPath() {
    std::error_code ec;
    const auto exeDir = GetCurrentExeDir();
    const std::array<std::filesystem::path, 4> candidates = {
        exeDir.empty() ? std::filesystem::path{} : (exeDir / L"ico" / L"OGE.ico"),
        exeDir.empty() ? std::filesystem::path{} : (exeDir.parent_path().parent_path().parent_path() / L"ico" / L"OGE.ico"),
        std::filesystem::current_path(ec) / L"ico" / L"OGE.ico",
        oge::ProjectPath("ico/OGE.ico")
    };
    for (const auto& c : candidates) {
        if (!c.empty() && std::filesystem::exists(c, ec)) return c;
    }
    return {};
}

bool TryCompileAndLinkStandaloneExe(
    const std::filesystem::path& outputExe,
    const std::string& gameTitle,
    const std::vector<uint8_t>& bundleBytes
) {
    const auto vcvars = FindVcVars64();
    const auto arts = LocateCompileArtifacts();
    if (vcvars.empty() || !arts.valid) {
        return false;
    }

    std::error_code ec;
    const auto workDir = std::filesystem::temp_directory_path(ec) /
        ("oge_export_" + std::to_string(GetCurrentProcessId()));
    std::filesystem::remove_all(workDir, ec);
    std::filesystem::create_directories(workDir, ec);

    const auto packBin = workDir / "game_pack.bin";
    const auto packRc = workDir / "game_pack.rc";
    const auto packRes = workDir / "game_pack.res";
    const auto metaCpp = workDir / "game_meta.cpp";
    const auto metaObj = workDir / "game_meta.obj";
    const auto tempExe = workDir / "game_out.exe";
    const auto buildBat = workDir / "build_game.bat";

    {
        std::ofstream binOut(packBin, std::ios::binary | std::ios::trunc);
        if (!binOut.is_open()) return false;
        binOut.write(reinterpret_cast<const char*>(bundleBytes.data()), static_cast<std::streamsize>(bundleBytes.size()));
        if (!binOut.good()) {
            std::filesystem::remove_all(workDir, ec);
            return false;
        }
    }

    const auto icoSrc = LocateOgeIconPath();
    bool hasIcon = false;
    if (!icoSrc.empty()) {
        hasIcon = std::filesystem::copy_file(
            icoSrc, workDir / "oge_app.ico",
            std::filesystem::copy_options::overwrite_existing, ec
        );
    }

    {
        std::ofstream rcOut(packRc, std::ios::trunc);
        if (!rcOut.is_open()) {
            std::filesystem::remove_all(workDir, ec);
            return false;
        }
        if (hasIcon) {
            rcOut << "1 ICON \"oge_app.ico\"\n";
        }
        rcOut << kGameBundleResourceId << " RCDATA \"game_pack.bin\"\n";
    }

    {
        std::ofstream cppOut(metaCpp, std::ios::trunc);
        if (!cppOut.is_open()) {
            std::filesystem::remove_all(workDir, ec);
            return false;
        }
        std::string safeTitle;
        for (char c : gameTitle) {
            if (c == '"' || c == '\\' || c < 32) continue;
            safeTitle.push_back(c);
        }
        cppOut << "extern \"C\" const char* OgeExportedGameTitle() { return \"" << safeTitle << "\"; }\n";
    }

    {
        std::ofstream batOut(buildBat, std::ios::trunc);
        if (!batOut.is_open()) {
            std::filesystem::remove_all(workDir, ec);
            return false;
        }
        batOut << "@echo off\r\n"
               << "call \"" << vcvars.string() << "\" >nul 2>&1\r\n"
               << "if errorlevel 1 exit /b 1\r\n"
               << "cd /d \"" << workDir.string() << "\"\r\n"
               << "rc /nologo /fo \"" << packRes.string() << "\" \"" << packRc.string() << "\" >nul\r\n"
               << "if errorlevel 1 exit /b 2\r\n"
               << "cl /nologo /c /O2 /MT /Fo\"" << metaObj.string() << "\" \"" << metaCpp.string() << "\" >nul\r\n"
               << "if errorlevel 1 exit /b 3\r\n"
               << "link /nologo /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /OUT:\"" << tempExe.string() << "\" "
               << "\"" << arts.runtimeMainObj.string() << "\" "
               << "\"" << metaObj.string() << "\" "
               << "\"" << packRes.string() << "\" "
               << "\"" << arts.ogeCoreLib.string() << "\" "
               << "\"" << arts.blastLib.string() << "\" "
               << "\"" << arts.glfwLib.string() << "\" "
               << "\"" << arts.joltLib.string() << "\" "
               << "opengl32.lib winmm.lib kernel32.lib user32.lib gdi32.lib shell32.lib advapi32.lib ole32.lib uuid.lib rpcrt4.lib mfplat.lib mfreadwrite.lib mfuuid.lib shlwapi.lib >nul\r\n"
               << "exit /b %ERRORLEVEL%\r\n";
    }

    const std::wstring cmdLine = L"cmd.exe /c \"" + buildBat.wstring() + L"\"";
    std::vector<wchar_t> cmdMut(cmdLine.begin(), cmdLine.end());
    cmdMut.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    bool ok = false;
    if (CreateProcessW(nullptr, cmdMut.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 120000);
        DWORD exitCode = 1;
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (exitCode == 0 && std::filesystem::exists(tempExe, ec)) {
            ok = std::filesystem::copy_file(tempExe, outputExe, std::filesystem::copy_options::overwrite_existing, ec);
        }
    }

    std::filesystem::remove_all(workDir, ec);
    return ok;
}

bool EmbedResourceIntoTemplateExe(
    const std::filesystem::path& outputExe,
    const std::vector<uint8_t>& bundleBytes
) {
    HANDLE hRes = BeginUpdateResourceW(outputExe.c_str(), FALSE);
    if (!hRes) return false;
    const BOOL updated = UpdateResourceW(
        hRes,
        MAKEINTRESOURCEW(10), // RT_RCDATA
        MAKEINTRESOURCEW(kGameBundleResourceId),
        MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL),
        const_cast<uint8_t*>(bundleBytes.data()),
        static_cast<DWORD>(bundleBytes.size())
    );
    if (!updated) {
        EndUpdateResourceW(hRes, TRUE);
        return false;
    }
    return EndUpdateResourceW(hRes, FALSE) != FALSE;
}
#endif

} // namespace

bool ExportGameExecutable(
    const std::string& outputExePathUtf8,
    const GameBundle& bundle,
    bool* outCompiledWithMsvc,
    std::string* outError
) {
    if (outCompiledWithMsvc) *outCompiledWithMsvc = false;

    std::filesystem::path outPath = PathFromUtf8(outputExePathUtf8);
    if (outPath.empty()) {
        if (outError) *outError = "Ruta de destino invalida.";
        return false;
    }

    std::string ext = outPath.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (ext != ".exe") {
        outPath += ".exe";
    }

    if (outPath.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(outPath.parent_path(), ec);
    }

    std::vector<uint8_t> bundleBytes;
    if (!SerializeGameBundle(bundle, bundleBytes, outError)) {
        return false;
    }

#ifdef _WIN32
    // 1. Primary: Compile & link a fresh standalone .exe with MSVC (static /MT CRT + embedded RCDATA)
    if (TryCompileAndLinkStandaloneExe(outPath, bundle.gameTitle, bundleBytes)) {
        if (outCompiledWithMsvc) *outCompiledWithMsvc = true;
        return true;
    }

    // 2. Fallback: Clone static-CRT OGE_GameRuntime.exe and embed game bundle via RCDATA/trailer
    const auto templateExe = LocateRuntimeTemplateExe();
    if (templateExe.empty()) {
        if (outError) *outError = "No se encontro el compilador ni OGE_GameRuntime.exe para exportar el juego.";
        return false;
    }

    std::error_code ec;
    if (!std::filesystem::copy_file(templateExe, outPath, std::filesystem::copy_options::overwrite_existing, ec)) {
        if (outError) *outError = "No se pudo escribir el ejecutable en la carpeta seleccionada.";
        return false;
    }

    if (EmbedResourceIntoTemplateExe(outPath, bundleBytes)) {
        return true;
    }

    return AppendGameBundleTrailerToExe(outPath.string(), bundleBytes, outError);
#else
    if (outError) *outError = "La exportacion a .exe solo esta soportada en Windows.";
    return false;
#endif
}

} // namespace oge
