#include "core/file_dialog.hpp"
#include "core/paths.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <ole2.h>
#include <shobjidl.h>
#define GLFW_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>
#endif

#include <atomic>
#include <cstring>
#include <filesystem>
#include <thread>

namespace oge {

namespace {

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

std::string WideToUtf8(const wchar_t* wstr) {
#ifdef _WIN32
    if (!wstr || !*wstr) return {};
    const int utf8Len = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (utf8Len <= 1) return {};
    std::string utf8(static_cast<size_t>(utf8Len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, utf8.data(), utf8Len, nullptr, nullptr);
    return utf8;
#else
    return {};
#endif
}

bool RunOpenDialog(
    GLFWwindow* window,
    const wchar_t* filter,
    const wchar_t* title,
    const wchar_t* initialDir,
    std::string& outFilePath
) {
#ifdef _WIN32
    wchar_t fileBuffer[4096] = {};

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = window ? glfwGetWin32Window(window) : nullptr;
    ofn.lpstrFilter = filter;
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = fileBuffer;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuffer));
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;

    if (initialDir && std::filesystem::exists(initialDir)) {
        ofn.lpstrInitialDir = initialDir;
    }

    if (!GetOpenFileNameW(&ofn)) {
        return false;
    }

    outFilePath = WideToUtf8(fileBuffer);
    return !outFilePath.empty();
#else
    (void)window; (void)filter; (void)title; (void)initialDir; (void)outFilePath;
    return false;
#endif
}

bool RunSaveDialog(
    GLFWwindow* window,
    const wchar_t* filter,
    const wchar_t* defExt,
    const wchar_t* title,
    const wchar_t* initialDir,
    const std::string& suggestedFilename,
    std::string& outFilePath
) {
#ifdef _WIN32
    wchar_t fileBuffer[4096] = {};
    const std::wstring wSuggested = Utf8ToWide(suggestedFilename);
    wcsncpy_s(fileBuffer, std::size(fileBuffer), wSuggested.c_str(), _TRUNCATE);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = window ? glfwGetWin32Window(window) : nullptr;
    ofn.lpstrFilter = filter;
    ofn.nFilterIndex = 1;
    ofn.lpstrDefExt = defExt;
    ofn.lpstrFile = fileBuffer;
    ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuffer));
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_EXPLORER | OFN_NOCHANGEDIR;

    if (initialDir && std::filesystem::exists(initialDir)) {
        ofn.lpstrInitialDir = initialDir;
    }

    if (!GetSaveFileNameW(&ofn)) {
        return false;
    }

    outFilePath = WideToUtf8(fileBuffer);
    return !outFilePath.empty();
#else
    (void)window; (void)filter; (void)defExt; (void)title; (void)initialDir; (void)suggestedFilename; (void)outFilePath;
    return false;
#endif
}

} // namespace

bool OpenOgeFileDialog(GLFWwindow* window, std::string& outFilePath) {
    return RunOpenDialog(
        window,
        L"Escena OGE (*.oge)\0*.oge\0Todos los archivos (*.*)\0*.*\0",
        L"OGE - Abrir Proyecto (.oge)",
        oge::ProjectPath("demo_scenes").wstring().c_str(),
        outFilePath
    );
}

bool SaveOgeFileDialog(GLFWwindow* window, const std::string& suggestedFilename, std::string& outFilePath) {
    return RunSaveDialog(
        window,
        L"Proyecto OGE (*.oge)\0*.oge\0",
        L"oge",
        L"OGE - Guardar Proyecto (.oge)",
        oge::ProjectPath("demo_scenes").wstring().c_str(),
        suggestedFilename.empty() ? "proyecto.oge" : suggestedFilename,
        outFilePath
    );
}

bool OpenBlendFileDialog(GLFWwindow* window, std::string& outFilePath) {
    return RunOpenDialog(
        window,
        L"Escena de Blender (*.blend)\0*.blend\0Todos los archivos (*.*)\0*.*\0",
        L"OGE - Importar escena 3D (.blend)",
        oge::ProjectPath("demo_scenes").wstring().c_str(),
        outFilePath
    );
}

bool OpenImageFilesDialog(GLFWwindow* window, std::vector<std::string>& outFilePaths) {
    outFilePaths.clear();
#ifdef _WIN32
    std::vector<wchar_t> fileBuffer(32768, L'\0');

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = window ? glfwGetWin32Window(window) : nullptr;
    ofn.lpstrFilter = L"Imagenes y Videos (*.png;*.jpg;*.jpeg;*.tga;*.bmp;*.mp4;*.mov;*.avi;*.wmv;*.mkv;*.webm;*.gif)\0*.png;*.jpg;*.jpeg;*.tga;*.bmp;*.mp4;*.mov;*.avi;*.wmv;*.mkv;*.webm;*.gif\0Todos los archivos (*.*)\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = fileBuffer.data();
    ofn.nMaxFile = static_cast<DWORD>(fileBuffer.size());
    ofn.lpstrTitle = L"OGRE - Importar Texturas o Videos (Ctrl+T)";
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_EXPLORER | OFN_ALLOWMULTISELECT | OFN_NOCHANGEDIR;

    if (!GetOpenFileNameW(&ofn)) {
        return false;
    }

    const wchar_t* p = fileBuffer.data();
    const std::wstring first = p;
    p += first.size() + 1;

    if (*p == L'\0') {
        outFilePaths.push_back(WideToUtf8(first.c_str()));
    } else {
        const std::filesystem::path dir(first);
        while (*p != L'\0') {
            const std::wstring name = p;
            outFilePaths.push_back(WideToUtf8((dir / name).c_str()));
            p += name.size() + 1;
        }
    }
    return !outFilePaths.empty();
#else
    (void)window;
    return false;
#endif
}

bool OpenVideoFileDialog(GLFWwindow* window, std::string& outFilePath) {
    return RunOpenDialog(
        window,
        L"Videos (*.mp4;*.mov;*.avi;*.wmv;*.mkv;*.webm;*.gif)\0*.mp4;*.mov;*.avi;*.wmv;*.mkv;*.webm;*.gif\0Todos los archivos (*.*)\0*.*\0",
        L"OGRE - Cargar Video en Material Base",
        nullptr,
        outFilePath
    );
}

bool OpenEnvironmentImageDialog(GLFWwindow* window, std::string& outFilePath) {
    return RunOpenDialog(
        window,
        L"Entorno HDRI / EXR / Imagen (*.hdr;*.exr;*.png;*.jpg;*.jpeg;*.tga;*.bmp)\0*.hdr;*.exr;*.png;*.jpg;*.jpeg;*.tga;*.bmp\0Todos los archivos (*.*)\0*.*\0",
        L"OGRE - Cargar Entorno (.exr / .hdr / Simil-HDRI)",
        nullptr,
        outFilePath
    );
}

bool SaveExportedGameDialog(GLFWwindow* window, const std::string& suggestedName, std::string& outExePath) {
    return RunSaveDialog(
        window,
        L"Ejecutable de Juego (*.exe)\0*.exe\0",
        L"exe",
        L"OGE - Exportar Juego (.exe)",
        nullptr,
        suggestedName.empty() ? "MiJuego.exe" : suggestedName,
        outExePath
    );
}

bool OpenAudioFileDialog(GLFWwindow* window, std::string& outFilePath) {
    return RunOpenDialog(
        window,
        L"Audio (*.wav;*.mp3;*.ogg;*.flac)\0*.wav;*.mp3;*.ogg;*.flac\0Todos los archivos (*.*)\0*.*\0",
        L"OGE - Cargar Sonido (.wav / .mp3 / .ogg / .flac)",
        nullptr,
        outFilePath
    );
}

bool OpenCharacterFbxDialog(GLFWwindow* window, std::string& outFilePath, const std::string& initialDir) {
    const std::wstring customDir = initialDir.empty() ? std::wstring() : Utf8ToWide(initialDir);
    const std::wstring fallbackDir = oge::ProjectPath("character_and_animations").wstring();
    const wchar_t* chosenDir = (!customDir.empty() && std::filesystem::exists(customDir))
        ? customDir.c_str()
        : fallbackDir.c_str();
    return RunOpenDialog(
        window,
        L"Personaje FBX (*.fbx)\0*.fbx\0Todos los archivos (*.*)\0*.*\0",
        L"OGE - Importar Personaje Riggeado (.fbx)",
        chosenDir,
        outFilePath
    );
}

#ifdef _WIN32
namespace {
bool ShowFolderPickerOnStaThread(HWND owner, const std::string& title, const std::string& initialDir, std::string& outFolderPath) {
    outFolderPath.clear();
    IFileOpenDialog* dlg = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&dlg));
    if (SUCCEEDED(hr) && dlg) {
        DWORD opts = 0;
        if (SUCCEEDED(dlg->GetOptions(&opts))) {
            dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_PATHMUSTEXIST | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR);
        }
        const std::wstring wTitle = Utf8ToWide(title.empty() ? "Seleccionar Carpeta" : title);
        dlg->SetTitle(wTitle.c_str());

        std::error_code ec;
        const std::wstring customDir = initialDir.empty() ? std::wstring() : Utf8ToWide(initialDir);
        const std::filesystem::path initPath = (!customDir.empty() && std::filesystem::exists(customDir, ec))
            ? std::filesystem::path(customDir)
            : oge::ProjectPath("character_and_animations");
        if (std::filesystem::exists(initPath, ec)) {
            IShellItem* initItem = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(initPath.c_str(), nullptr, IID_PPV_ARGS(&initItem))) && initItem) {
                dlg->SetDefaultFolder(initItem);
                initItem->Release();
            }
        }

        if (SUCCEEDED(dlg->Show(owner))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path) {
                    outFolderPath = WideToUtf8(path);
                    CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dlg->Release();
    }
    return !outFolderPath.empty();
}
} // namespace
#endif

bool EnsureMainThreadStaCom() {
#ifdef _WIN32
    const HRESULT hr = OleInitialize(nullptr);
    return (hr == S_OK || hr == S_FALSE);
#else
    return false;
#endif
}

void ShutdownMainThreadStaCom(bool didInit) {
#ifdef _WIN32
    if (didInit) {
        OleUninitialize();
    }
#else
    (void)didInit;
#endif
}

bool OpenFolderDialog(GLFWwindow* window, const std::string& title, std::string& outFolderPath, const std::string& initialDir) {
    outFolderPath.clear();
#ifdef _WIN32
    const HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const HWND owner = window ? glfwGetWin32Window(window) : nullptr;

    if (coHr == S_OK || coHr == S_FALSE) {
        ShowFolderPickerOnStaThread(owner, title, initialDir, outFolderPath);
        CoUninitialize();
        return !outFolderPath.empty();
    }

    // Fallback if caller thread was already initialized as MTA: run IFileOpenDialog in a dedicated STA thread
    // while keeping the owner window message queue responsive so Windows never flags AppHang.
    std::atomic<bool> done{false};
    std::string threadOut;
    if (owner) EnableWindow(owner, FALSE);
    std::thread staThread([&]() {
        const HRESULT thrCo = OleInitialize(nullptr);
        ShowFolderPickerOnStaThread(nullptr, title, initialDir, threadOut);
        if (thrCo == S_OK || thrCo == S_FALSE) {
            OleUninitialize();
        }
        done.store(true);
    });
    const HANDLE waitHandle = reinterpret_cast<HANDLE>(staThread.native_handle());
    while (!done.load()) {
        MsgWaitForMultipleObjects(1, &waitHandle, FALSE, 50, QS_ALLINPUT);
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    staThread.join();
    if (owner) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }
    outFolderPath = std::move(threadOut);
    return !outFolderPath.empty();
#else
    (void)window; (void)title;
    return false;
#endif
}

bool VerifyOpenFolderDialogNonBlocking(GLFWwindow* window) {
#ifdef _WIN32
    const DWORD selfPid = GetCurrentProcessId();
    const HWND owner = window ? glfwGetWin32Window(window) : nullptr;
    auto runDlg = [&](auto&& fn) -> bool {
        std::atomic<bool> dialogSeenVisible{false};
        std::atomic<bool> stopCloser{false};
        std::thread closer([&]() {
            for (int i = 0; i < 60 && !stopCloser.load(); ++i) {
                Sleep(50);
                HWND dlg = nullptr;
                while ((dlg = FindWindowExW(nullptr, dlg, L"#32770", nullptr)) != nullptr) {
                    DWORD pid = 0;
                    GetWindowThreadProcessId(dlg, &pid);
                    if (pid == selfPid && IsWindowVisible(dlg)) {
                        dialogSeenVisible.store(true);
                        Sleep(150);
                        PostMessageW(dlg, WM_CLOSE, 0, 0);
                        return;
                    }
                }
            }
            if (!dialogSeenVisible.load() && owner && !stopCloser.load()) {
                PostMessageW(owner, WM_CLOSE, 0, 0);
            }
        });
        fn();
        stopCloser.store(true);
        closer.join();
        return dialogSeenVisible.load();
    };

    std::string fbxPicked;
    const bool fbxDlgOk = runDlg([&]() {
        OpenCharacterFbxDialog(window, fbxPicked);
    });
    std::string folderPicked;
    const bool folderDlgOk = runDlg([&]() {
        OpenFolderDialog(window, "OGE - SelfTest Carpeta", folderPicked);
    });
    return fbxDlgOk && folderDlgOk;
#else
    (void)window;
    return true;
#endif
}

} // namespace oge
