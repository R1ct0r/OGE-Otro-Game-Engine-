#pragma once

#include "core/gl_loader.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace oge {

enum class TextureSlotRole : uint8_t {
    Color = 0,
    Alpha = 1,
    Roughness = 2,
    Normal = 3
};

struct LoadedTexture {
    uint32_t id = 0;
    GLuint glTex = 0;
    int width = 0;
    int height = 0;
    bool isHdri = false;
    bool hasAlphaTransparency = false;
    std::string sourcePath;
    std::string displayName;
    std::vector<uint8_t> rgba8Pixels;
    std::vector<float> rgba32fPixels;
};

struct ClassifiedTextureImport {
    uint32_t textureId = 0;
    TextureSlotRole primaryRole = TextureSlotRole::Color;
    bool alsoConnectAlpha = false;
    std::string summaryLabel;
};

/// Manages GPU textures, smart multi-texture classification (Color/Alpha/Roughness/Normal),
/// and LDR -> Simil-HDRI conversion for the OGRE Environment node.
class TextureManager {
public:
    TextureManager() = default;
    ~TextureManager();

    TextureManager(const TextureManager&) = delete;
    TextureManager& operator=(const TextureManager&) = delete;

    void Shutdown();

    /// Imports 1 or more textures, classifying whether they are common Color maps or
    /// specialized Alpha, Roughness, or Normal maps via filename + pixel analysis.
    std::vector<ClassifiedTextureImport> ImportTexturesSmart(
        const std::vector<std::string>& filePaths,
        std::string* outSummary = nullptr
    );

    /// Loads an .hdr file directly as float16/32 HDRI, or runs the Simil-HDRI expansion
    /// algorithm on .png/.jpg/.jpeg/.tga/.bmp images.
    uint32_t LoadEnvironmentHdri(
        const std::string& filePath,
        float similHdriBoost,
        bool* outWasConvertedLdr = nullptr,
        std::string* outError = nullptr
    );

    const LoadedTexture* FindTexture(uint32_t id) const;
    GLuint GetGlTexture(uint32_t id) const;
    const std::unordered_map<uint32_t, LoadedTexture>& Textures() const { return textures_; }
    uint32_t InsertPackedTexture(LoadedTexture packed);

private:
    uint32_t nextId_ = 1;
    std::unordered_map<uint32_t, LoadedTexture> textures_;
};

} // namespace oge
