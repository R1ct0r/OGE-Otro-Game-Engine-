#pragma once

#include <filesystem>
#include <string>

namespace oge {

// Directory that contains the running executable (OGE.exe, OGE_Tests.exe, exported game).
std::filesystem::path ExecutableDir();

// Root folder of the OGE project (the folder that holds src/, scripts/, demo_scenes/ ...).
// Found by walking up from the executable directory, so OGE works wherever the
// repository is cloned (not only in C:\OGE). Returns an empty path when not found
// (for example inside an exported standalone game).
std::filesystem::path ProjectRoot();

// ProjectRoot() / relative. Falls back to ExecutableDir() / relative when the project
// root cannot be found. `relativeUtf8` uses forward slashes, e.g. "demo_scenes/x.oge".
std::filesystem::path ProjectPath(const std::string& relativeUtf8);

// Same as ProjectPath() but returned as a UTF-8 string, convenient for APIs taking std::string.
std::string ProjectPathUtf8(const std::string& relativeUtf8);

// Converts a filesystem path to UTF-8 (safe with accents / ñ in folder names).
std::string PathToUtf8(const std::filesystem::path& p);

} // namespace oge
