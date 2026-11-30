#pragma once

#include "audio/audio_engine.hpp"
#include "material/light_baker.hpp"
#include "material/ogre_material.hpp"
#include "material/texture_manager.hpp"
#include "render/renderer.hpp"
#include "scene/scene.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace oge {

/// Complete self-contained snapshot of a playable OGE game (scene + materials + PS2 textures + baked lights + audio).
struct GameBundle {
    std::string gameTitle = "MiJuego";
    Scene scene;
    RenderMode renderMode = RenderMode::Normal;
    float ogreBloomIntensity = 0.45f;
    float ogreBlurIntensity = 0.18f;
    OgreMaterialLibrary materials;
    std::vector<LoadedTexture> packedTextures;
    std::vector<AudioAsset> packedAudioAssets;
    std::unordered_map<uint32_t, std::vector<BakedFrameData>> animatedBakedLights;
};

/// Win32 RCDATA resource ID used when embedding the game bundle into a standalone .exe.
constexpr int kGameBundleResourceId = 101;

/// Appends the game bundle as a CRC-verified PE trailer or loads from PE resources/trailer.
bool SerializeGameBundle(const GameBundle& bundle, std::vector<uint8_t>& outBytes, std::string* outError = nullptr);
bool DeserializeGameBundle(const uint8_t* data, size_t size, GameBundle& outBundle, std::string* outError = nullptr);

/// Reads an embedded GameBundle from the current executable (Win32 RT_RCDATA first, then appended trailer).
bool LoadEmbeddedGameBundle(std::vector<uint8_t>& outBytes, std::string* outError = nullptr);

/// Appends serialized GameBundle bytes as a verified binary trailer onto an existing .exe file.
bool AppendGameBundleTrailerToExe(
    const std::string& exePath,
    const std::vector<uint8_t>& bundleBytes,
    std::string* outError = nullptr
);

/// Saves a complete OGE project (.oge v5: scene, PEGO, OGRE materials/textures, baked lights, audio).
bool SaveOgeProject(const std::string& filePath, const GameBundle& project, std::string* outError = nullptr);

/// Loads any OGE project (.oge v1..v5), restoring materials/textures/audio/OGRE state when present.
bool LoadOgeProject(const std::string& filePath, GameBundle& outProject, std::string* outError = nullptr);

/// Helper to build a GameBundle from live engine state.
GameBundle BuildGameBundleFromState(
    const std::string& gameTitle,
    const Scene& scene,
    RenderMode renderMode,
    float bloomIntensity,
    float blurIntensity,
    const OgreMaterialLibrary& materials,
    const TextureManager& textures,
    const AudioEngine& audio,
    const std::unordered_map<uint32_t, std::vector<BakedFrameData>>& bakedLights
);

} // namespace oge
