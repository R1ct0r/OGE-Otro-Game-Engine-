#include "core/paths.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <system_error>

namespace oge {

std::filesystem::path ExecutableDir() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return std::filesystem::path(buf).parent_path();
    }
#endif
    std::error_code ec;
    return std::filesystem::current_path(ec);
}

namespace {

bool LooksLikeProjectRoot(const std::filesystem::path& dir) {
    std::error_code ec;
    return std::filesystem::exists(dir / "scripts" / "oge_blend_bridge.py", ec) &&
           std::filesystem::exists(dir / "src", ec);
}

std::filesystem::path FindProjectRootUncached() {
    std::filesystem::path dir = ExecutableDir();
    for (int depth = 0; depth < 8 && !dir.empty(); ++depth) {
        if (LooksLikeProjectRoot(dir)) return dir;
        const auto parent = dir.parent_path();
        if (parent == dir) break;
        dir = parent;
    }
    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);
    if (!ec && LooksLikeProjectRoot(cwd)) return cwd;
    return {};
}

} // namespace

std::filesystem::path ProjectRoot() {
    static const std::filesystem::path root = FindProjectRootUncached();
    return root;
}

std::filesystem::path ProjectPath(const std::string& relativeUtf8) {
    const std::filesystem::path rel(std::u8string(relativeUtf8.begin(), relativeUtf8.end()));
    const auto root = ProjectRoot();
    return (root.empty() ? ExecutableDir() : root) / rel;
}

std::string PathToUtf8(const std::filesystem::path& p) {
    const auto u8 = p.u8string();
    return std::string(u8.begin(), u8.end());
}

std::string ProjectPathUtf8(const std::string& relativeUtf8) {
    return PathToUtf8(ProjectPath(relativeUtf8).lexically_normal());
}

} // namespace oge
