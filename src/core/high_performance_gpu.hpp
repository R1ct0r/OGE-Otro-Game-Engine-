#pragma once

// Asks laptop drivers to run this executable on the dedicated GPU (NVIDIA Optimus / AMD
// switchable graphics) instead of the integrated one. Without it, Windows usually starts
// OpenGL apps on the integrated GPU, which is several times slower.
// Include this header in exactly ONE source file of each executable (the one with main()).

#ifdef _WIN32
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif
