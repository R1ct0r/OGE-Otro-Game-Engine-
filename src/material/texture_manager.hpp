#pragma once

#include "core/gl_loader.hpp"
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace oge {

struct VideoStreamDecoder;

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
    bool isVideo = false;
    float videoFps = 24.0f;
    double videoDurationSec = 0.0;
    std::string sourcePath;
    std::string displayName;
    std::vector<uint8_t> rgba8Pixels;
    std::vector<float> rgba32fPixels;
    std::vector<uint8_t> encodedVideoBytes;
};

struct ClassifiedTextureImport {
    uint32_t textureId = 0;
    TextureSlotRole primaryRole = TextureSlotRole::Color;
    bool alsoConnectAlpha = false;
    bool isVideo = false;
    std::string summaryLabel;
};

/// Extracts an audio track from a video file as 44.1 kHz 16-bit stereo WAV bytes (returns false if silent/no audio).
bool ExtractAudioWavFromVideoFile(const std::string& filePath, std::vector<uint8_t>& outWavBytes);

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

    /// Imports one image whose role is already known (asset libraries: Color/Alpha/Roughness/Normal maps).
    /// Same PS2 GS compression as ImportTexturesSmart. Returns 0 on failure.
    uint32_t ImportTextureWithRole(
        const std::string& filePath,
        TextureSlotRole role,
        const std::string& displayName = std::string()
    );

    /// Updates where a loaded texture came from (e.g. after copying it into the project folder).
    void SetTextureSourcePath(uint32_t id, const std::string& sourcePath);

    /// Loads an .hdr file directly as float16/32 HDRI, or runs the Simil-HDRI expansion
    /// algorithm on .png/.jpg/.jpeg/.tga/.bmp images.
    uint32_t LoadEnvironmentHdri(
        const std::string& filePath,
        float similHdriBoost,
        bool* outWasConvertedLdr = nullptr,
        std::string* outError = nullptr
    );

    /// Loads a video (.mp4/.mov/.avi/.wmv/.mkv/.webm/.gif) as a looping PS2 GS texture stream.
    uint32_t ImportVideoFile(const std::string& filePath, std::string* outError = nullptr);

    /// Advances active video streams, keeping trigger-controlled videos paused until interacted (F) in Play Mode.
    void StepVideos(
        float dt,
        bool playMode,
        const std::unordered_map<uint32_t, bool>& triggerControlledVideoActiveMap
    );

    /// Resets all active video streams to frame 0.
    void ResetAllVideosToStart();

    const LoadedTexture* FindTexture(uint32_t id) const;
    GLuint GetGlTexture(uint32_t id) const;
    const std::unordered_map<uint32_t, LoadedTexture>& Textures() const { return textures_; }
    uint32_t InsertPackedTexture(LoadedTexture packed);

    /// Loads an image file into CPU RGBA8 pixels (top-to-bottom by default).
    static bool LoadImageRgba8Cpu(
        const std::string& filePath,
        int& outW,
        int& outH,
        std::vector<uint8_t>& outRgba,
        bool flipVertically = false
    );

    /// Decodes an .exr/.hdr panorama on the CPU (no GPU upload) into a PS2-compressed HDRI texture entry.
    static bool LoadHdriCpu(const std::string& filePath, LoadedTexture& outTexture, std::string* outError = nullptr);

    /// Saves top-to-bottom RGBA8 pixels to an uncompressed 32-bit TGA file cleanly.
    static bool SaveRgba8AsTga(
        const std::string& filePath,
        int w,
        int h,
        const std::vector<uint8_t>& topDownRgba
    );

    /// Creates or updates a GPU texture in-place from top-to-bottom RGBA8 pixels (flips for OpenGL UV origin).
    uint32_t CreateOrUpdateDynamicRgbaTexture(
        uint32_t& inOutTexId,
        int w,
        int h,
        const std::vector<uint8_t>& topDownRgba,
        const std::string& displayName
    );

    /// Applies PS2 GS filtering mode (0=BilinearMip, 1=CrispAniso, 2=NearestRetro) and
    /// non-destructive CLUT palette quantization across loaded textures.
    void ApplyGsTextureSettings(int filterMode, bool clutQuantize, int clutLevels);

    /// Computes estimated PS2 GS eDRAM texture footprint in bytes (budget: 4 MB).
    size_t GetTotalVramBytes() const;

private:
    uint32_t nextId_ = 1;
    std::unordered_map<uint32_t, LoadedTexture> textures_;
    std::unordered_map<uint32_t, std::shared_ptr<VideoStreamDecoder>> videoDecoders_;
    int activeFilterMode_ = 1;
    bool activeClutQuantize_ = false;
    int activeClutLevels_ = 32;
};

} // namespace oge
