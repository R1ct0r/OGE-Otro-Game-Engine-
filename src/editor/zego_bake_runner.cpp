// ZEGO bake runner: launches the bundled ZOZO Python as a hidden background process inside a Windows job
// object (so cancelling also stops the GPU solver it spawns) and follows its progress file.

#include "editor/zego_bake_runner.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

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

#ifdef _WIN32
std::wstring Widen(const std::string& s) {
    if (s.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(std::max(len, 0)), L'\0');
    if (len > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), w.data(), len);
    return w;
}

std::string Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(std::max(len, 0)), '\0');
    if (len > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), len, nullptr, nullptr);
    return s;
}

struct CaseInsensitiveLess {
    bool operator()(const std::wstring& a, const std::wstring& b) const {
        return _wcsicmp(a.c_str(), b.c_str()) < 0;
    }
};

// Current environment + the variables headless.bat of the ZOZO bundle sets.
std::wstring BuildSolverEnvironment(const std::filesystem::path& dist) {
    std::map<std::wstring, std::wstring, CaseInsensitiveLess> env;
    if (wchar_t* block = GetEnvironmentStringsW()) {
        for (const wchar_t* p = block; *p; p += wcslen(p) + 1) {
            const std::wstring entry(p);
            const size_t eq = entry.find(L'=', 1); // Entries like "=C:=C:\\" start with '='
            if (eq == std::wstring::npos) continue;
            env[entry.substr(0, eq)] = entry.substr(eq + 1);
        }
        FreeEnvironmentStringsW(block);
    }
    const std::wstring d = dist.wstring();
    const std::wstring oldPath = env.count(L"PATH") ? env[L"PATH"] : L"";
    env[L"PATH"] = d + L"\\python;" + d + L"\\python\\Scripts;" + d + L"\\bin;" + d + L"\\mingit\\cmd;" + oldPath;
    env[L"PYTHONPATH"] = d;
    env[L"PYTHONIOENCODING"] = L"utf-8";
    env[L"PYTHONUTF8"] = L"1";
    env.erase(L"PYTHONHOME");
    const std::wstring cert = d + L"\\python\\Lib\\site-packages\\certifi\\cacert.pem";
    env[L"SSL_CERT_FILE"] = cert;
    env[L"REQUESTS_CA_BUNDLE"] = cert;
    std::wstring out;
    for (const auto& [k, v] : env) {
        out += k;
        out += L'=';
        out += v;
        out.push_back(L'\0');
    }
    out.push_back(L'\0');
    return out;
}
#endif

std::string ReadTextFile(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Reads a small file that another process may be replacing at the same moment (shared read, no lock).
std::string ReadSharedTextFile(const std::filesystem::path& p) {
#ifdef _WIN32
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    char buf[512];
    DWORD got = 0;
    std::string out;
    if (ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0) out.assign(buf, buf + got);
    CloseHandle(h);
    return out;
#else
    return ReadTextFile(p);
#endif
}

std::string LastLines(const std::string& text, int maxLines) {
    std::vector<std::string> lines;
    std::istringstream is(text);
    std::string line;
    while (std::getline(is, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) lines.push_back(line);
    }
    std::string out;
    const size_t start = lines.size() > static_cast<size_t>(maxLines) ? lines.size() - maxLines : 0;
    for (size_t i = start; i < lines.size(); ++i) {
        if (!out.empty()) out += '\n';
        out += lines[i];
    }
    return out;
}

} // namespace

ZegoBakeRunner::~ZegoBakeRunner() {
    CloseProcess(true);
}

void ZegoBakeRunner::RefreshSolver(const std::string& overridePath, bool force) {
    const auto now = std::chrono::steady_clock::now();
    if (!force && solverChecked_ && overridePath == lastSolverOverride_ &&
        now - lastSolverCheck_ < std::chrono::seconds(3)) {
        return;
    }
    solverChecked_ = true;
    lastSolverOverride_ = overridePath;
    lastSolverCheck_ = now;
    solverDir_ = FindZegoSolverDir(overridePath);
}

float ZegoBakeRunner::ElapsedSeconds() const {
    if (startTime_ == std::chrono::steady_clock::time_point{}) return 0.0f;
    const auto end = running_ ? std::chrono::steady_clock::now() : endTime_;
    return std::chrono::duration<float>(end - startTime_).count();
}

float ZegoBakeRunner::EstimatedRemainingSeconds() const {
    if (!running_ || !simStarted_ || currentFrame_ <= 0 || totalFrames_ <= 0) return -1.0f;
    const float simElapsed = std::chrono::duration<float>(std::chrono::steady_clock::now() - simStartTime_).count();
    return simElapsed / static_cast<float>(currentFrame_) * static_cast<float>(std::max(totalFrames_ - currentFrame_, 0));
}

bool ZegoBakeRunner::Start(const Scene& scene, std::string* outMessage) {
    auto fail = [&](const std::string& why) {
        lastMessage_ = why;
        lastIsError_ = true;
        if (outMessage) *outMessage = why;
        return false;
    };
    if (running_) return fail("Ya hay un horneado de tela en curso.");
    RefreshSolver(scene.zegoGlobal.solverPath, true);
    if (solverDir_.empty()) {
        return fail("No se encontró el motor ZOZO (carpeta 'zego_solver'). Indica su carpeta en 'Motor ZOZO'.");
    }
    std::string err;
    if (!BuildZegoJob(scene, job_, &err)) return fail(err);

#ifdef _WIN32
    std::error_code ec;
    wchar_t tempBuf[MAX_PATH + 1] = {};
    GetTempPathW(MAX_PATH, tempBuf);
    static int counter = 0;
    const std::filesystem::path work = std::filesystem::path(tempBuf) / L"OGE_ZEGO" /
        (L"bake_" + std::to_wstring(GetCurrentProcessId()) + L"_" + std::to_wstring(++counter));
    std::filesystem::remove_all(work, ec);
    std::filesystem::create_directories(work, ec);
    if (ec) return fail("No se pudo crear la carpeta temporal del horneado.");
    workDir_ = Narrow(work.wstring());
    {
        std::ofstream js(work / L"job.json", std::ios::binary);
        js << WriteZegoJobJson(job_);
        std::ofstream py(work / L"oge_zego_bridge.py", std::ios::binary);
        py << ZegoBridgeScriptSource();
        if (!js || !py) return fail("No se pudieron escribir los archivos del horneado.");
    }

    const std::filesystem::path dist(Widen(solverDir_));
    const std::filesystem::path python = dist / L"python" / L"python.exe";
    std::wstring cmd = L"\"" + python.wstring() + L"\" -u \"" + (work / L"oge_zego_bridge.py").wstring() + L"\" \"" +
                       (work / L"job.json").wstring() + L"\" \"" + work.wstring() + L"\"";
    std::wstring envBlock = BuildSolverEnvironment(dist);

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE logFile = CreateFileW((work / L"log.txt").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                                 CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE nulIn = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    if (logFile == INVALID_HANDLE_VALUE || nulIn == INVALID_HANDLE_VALUE) {
        if (logFile != INVALID_HANDLE_VALUE) CloseHandle(logFile);
        if (nulIn != INVALID_HANDLE_VALUE) CloseHandle(nulIn);
        return fail("No se pudo crear el registro del horneado.");
    }

    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info));
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = nulIn;
    si.hStdOutput = logFile;
    si.hStdError = logFile;
    PROCESS_INFORMATION pi{};
    const std::wstring cwd = dist.wstring();
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                                   envBlock.data(), cwd.c_str(), &si, &pi);
    CloseHandle(logFile);
    CloseHandle(nulIn);
    if (!ok) {
        if (job) CloseHandle(job);
        return fail("No se pudo iniciar el Python de ZOZO (" + std::to_string(GetLastError()) + ").");
    }
    if (job) AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    processHandle_ = pi.hProcess;
    jobHandle_ = job;
#else
    return fail("El horneado de telas ZEGO solo está disponible en Windows.");
#endif

    running_ = true;
    resultReady_ = false;
    pendingCaches_.clear();
    startTime_ = std::chrono::steady_clock::now();
    lastProgressRead_ = {};
    simStarted_ = false;
    stage_ = "iniciando";
    currentFrame_ = 0;
    totalFrames_ = job_.frames;
    lastIsError_ = false;
    char summary[256];
    std::snprintf(summary, sizeof(summary), "%zu tela(s), %zu vértices, %zu obstáculo(s) (%zu triángulos), %d frames",
                  job_.cloths.size(), job_.totalClothVertices, job_.colliders.size(), job_.totalColliderTriangles,
                  job_.frames);
    jobSummary_ = summary;
    lastMessage_ = "Horneando con ZOZO: " + jobSummary_;
    if (outMessage) *outMessage = lastMessage_;
    return true;
}

void ZegoBakeRunner::CloseProcess(bool kill) {
#ifdef _WIN32
    if (kill && jobHandle_) TerminateJobObject(static_cast<HANDLE>(jobHandle_), 1);
    if (kill && processHandle_ && !jobHandle_) TerminateProcess(static_cast<HANDLE>(processHandle_), 1);
    if (processHandle_) CloseHandle(static_cast<HANDLE>(processHandle_));
    if (jobHandle_) CloseHandle(static_cast<HANDLE>(jobHandle_)); // KILL_ON_JOB_CLOSE stops leftovers
#else
    (void)kill;
#endif
    processHandle_ = nullptr;
    jobHandle_ = nullptr;
}

void ZegoBakeRunner::Cancel() {
    if (!running_) return;
    CloseProcess(true);
    running_ = false;
    endTime_ = std::chrono::steady_clock::now();
    stage_ = "cancelado";
    lastMessage_ = "Horneado de tela cancelado.";
    lastIsError_ = false;
}

void ZegoBakeRunner::ReadProgress() {
    const std::string text = ReadSharedTextFile(std::filesystem::path(Widen(workDir_)) / L"progress.txt");
    if (text.empty()) return;
    std::istringstream is(text);
    std::string stage;
    int cur = 0, tot = 0;
    if (is >> stage) {
        is >> cur >> tot;
        stage_ = stage;
        if (stage_ == "simulando") {
            if (!simStarted_) {
                simStarted_ = true;
                simStartTime_ = std::chrono::steady_clock::now();
            }
            currentFrame_ = std::clamp(cur, 0, std::max(tot, 0));
            if (tot > 0) totalFrames_ = tot;
        } else if (stage_ == "guardando" || stage_ == "listo") {
            currentFrame_ = totalFrames_;
        }
    }
}

void ZegoBakeRunner::Finish() {
#ifdef _WIN32
    DWORD exitCode = 1;
    GetExitCodeProcess(static_cast<HANDLE>(processHandle_), &exitCode);
    CloseProcess(true);
    running_ = false;
    endTime_ = std::chrono::steady_clock::now();
    const std::filesystem::path work(Widen(workDir_));
    std::error_code ec;
    const std::filesystem::path result = work / L"result.bin";
    if (exitCode == 0 && std::filesystem::exists(result, ec)) {
        std::string err;
        if (ReadZegoResultFile(Narrow(result.wstring()), job_, pendingCaches_, &err)) {
            resultReady_ = true;
            stage_ = "listo";
            return;
        }
        lastMessage_ = "No se pudo leer el resultado: " + err;
        lastIsError_ = true;
        stage_ = "error";
        return;
    }
    std::string detail = LastLines(ReadTextFile(work / L"error.txt"), 4);
    if (detail.empty()) detail = LastLines(ReadTextFile(work / L"log.txt"), 4);
    lastMessage_ = "El solver ZOZO falló." + (detail.empty() ? std::string() : "\n" + detail);
    lastIsError_ = true;
    stage_ = "error";
#endif
}

bool ZegoBakeRunner::Poll() {
    if (resultReady_) return true;
    if (!running_) return false;
#ifdef _WIN32
    const auto now = std::chrono::steady_clock::now();
    if (now - lastProgressRead_ >= std::chrono::milliseconds(250)) {
        lastProgressRead_ = now;
        ReadProgress();
    }
    if (processHandle_ && WaitForSingleObject(static_cast<HANDLE>(processHandle_), 0) == WAIT_OBJECT_0) {
        ReadProgress();
        Finish();
    }
#endif
    return resultReady_;
}

int ZegoBakeRunner::ApplyResult(Scene& scene) {
    if (!resultReady_) return 0;
    resultReady_ = false;
    const int applied = ApplyZegoResultToScene(scene, job_, pendingCaches_);
    pendingCaches_.clear();
    char msg[200];
    std::snprintf(msg, sizeof(msg), "Tela horneada con ZOZO: %d objeto(s), %d frames en %.0f s.", applied,
                  job_.frames, static_cast<double>(ElapsedSeconds()));
    lastMessage_ = msg;
    lastIsError_ = applied == 0;
    if (applied == 0) lastMessage_ = "El horneado terminó, pero las telas cambiaron mientras tanto. Vuelve a hornear.";
    // Remove the temporary folder (results now live in the scene).
#ifdef _WIN32
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path(Widen(workDir_)), ec);
#endif
    return applied;
}

} // namespace oge
