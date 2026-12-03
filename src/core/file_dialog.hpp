#pragma once

#include <string>
#include <vector>

struct GLFWwindow;

namespace oge {

/// Initializes OLE/COM as STA (Single-Threaded Apartment) on the GUI main thread before audio/dialogs.
bool EnsureMainThreadStaCom();

/// Uninitializes OLE/COM if EnsureMainThreadStaCom succeeded.
void ShutdownMainThreadStaCom(bool didInit);

/// Opens the native Windows file explorer to browse for an exclusive .oge scene file.
bool OpenOgeFileDialog(GLFWwindow* window, std::string& outFilePath);

/// Opens the native Windows file explorer to save an exclusive .oge scene file.
bool SaveOgeFileDialog(GLFWwindow* window, const std::string& suggestedFilename, std::string& outFilePath);

/// Opens the native Windows file explorer to browse for a Blender .blend scene file.
bool OpenBlendFileDialog(GLFWwindow* window, std::string& outFilePath);

/// Opens the native Windows file explorer with multi-select enabled to import 1 or more textures (images or videos).
bool OpenImageFilesDialog(GLFWwindow* window, std::vector<std::string>& outFilePaths);

/// Opens the native Windows file explorer to choose a video file (.mp4/.mov/.avi/.wmv/.mkv/.webm/.gif) for a Base material.
bool OpenVideoFileDialog(GLFWwindow* window, std::string& outFilePath);

/// Opens the native Windows file explorer to load an .hdr, .exr, or LDR (.png/.jpg) environment image.
bool OpenEnvironmentImageDialog(GLFWwindow* window, std::string& outFilePath);

/// Opens the native Windows file explorer to choose destination folder and .exe name for exporting a game.
bool SaveExportedGameDialog(GLFWwindow* window, const std::string& suggestedName, std::string& outExePath);

/// Opens the native Windows file explorer to load a WAV/MP3/OGG/FLAC audio file.
bool OpenAudioFileDialog(GLFWwindow* window, std::string& outFilePath);

/// Opens the native Windows file explorer to import a rigged FBX character file.
bool OpenCharacterFbxDialog(GLFWwindow* window, std::string& outFilePath, const std::string& initialDir = "");

/// Opens the native Windows folder picker to select a directory (e.g., Mixamo FBX animations folder).
bool OpenFolderDialog(GLFWwindow* window, const std::string& title, std::string& outFolderPath, const std::string& initialDir = "");

/// Self-test: opens OpenFolderDialog with owner window and auto-closes it within ~600ms, returning true if the native dialog opened visibly without hanging.
bool VerifyOpenFolderDialogNonBlocking(GLFWwindow* window);

} // namespace oge
