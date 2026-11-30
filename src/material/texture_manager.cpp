#include "material/texture_manager.hpp"

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#define TINYEXR_USE_MINIZ 0
#define TINYEXR_USE_STB_ZLIB 1
#define TINYEXR_IMPLEMENTATION
extern "C" unsigned char* stbi_zlib_compress(unsigned char* /*data*/, int /*data_len*/, int* out_len, int /*quality*/) {
    if (out_len) *out_len = 0;
    return nullptr;
}
#ifdef _MSC_VER
#pragma warning(push, 0)
#endif
#include "tinyexr.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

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
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace oge {

namespace {

// PlayStation 2 Graphics Synthesizer texture limits (4 MB eDRAM budget)
constexpr int kPs2MaxObjectTexDim = 256;
constexpr int kPs2MaxEnvTexW = 512;
constexpr int kPs2MaxEnvTexH = 256;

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

bool ReadFileBytes(const std::string& pathUtf8, std::vector<uint8_t>& outBytes) {
    std::ifstream f(std::filesystem::path(Utf8ToWide(pathUtf8)), std::ios::binary | std::ios::ate);
    if (!f.is_open()) return false;
    const auto sz = f.tellg();
    if (sz <= 0) return false;
    outBytes.resize(static_cast<size_t>(sz));
    f.seekg(0, std::ios::beg);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(outBytes.data()), sz));
}

std::string LowercaseString(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool ContainsAny(const std::string& haystack, std::initializer_list<const char*> needles) {
    for (const char* n : needles) {
        if (haystack.find(n) != std::string::npos) return true;
    }
    return false;
}

int NearestPow2Cap(int srcDim, int maxCap) {
    const int clamped = std::min(std::max(srcDim, 16), maxCap);
    int p = 16;
    while (p * 2 <= clamped) {
        p *= 2;
    }
    if (p < maxCap && (clamped - p) > (p * 2 - clamped)) {
        p *= 2;
    }
    return std::min(p, maxCap);
}

// Area-averaging downsample + PS2 GS 16-bit (RGB555 + Bayer 4x4) compression for LDR textures
std::vector<unsigned char> CompressRgba8ToPs2(
    const unsigned char* src,
    int srcW,
    int srcH,
    bool quantize16Bit,
    int& outW,
    int& outH
) {
    outW = NearestPow2Cap(srcW, kPs2MaxObjectTexDim);
    outH = NearestPow2Cap(srcH, kPs2MaxObjectTexDim);

    std::vector<unsigned char> dst(static_cast<size_t>(outW) * static_cast<size_t>(outH) * 4);
    const float scaleX = static_cast<float>(srcW) / static_cast<float>(outW);
    const float scaleY = static_cast<float>(srcH) / static_cast<float>(outH);

    static constexpr int kBayer[16] = {
         0,  8,  2, 10,
        12,  4, 14,  6,
         3, 11,  1,  9,
        15,  7, 13,  5
    };

    for (int y = 0; y < outH; ++y) {
        const int y0 = std::clamp(static_cast<int>(y * scaleY), 0, srcH - 1);
        const int y1 = std::clamp(static_cast<int>(std::ceil((y + 1) * scaleY)), y0 + 1, srcH);
        for (int x = 0; x < outW; ++x) {
            const int x0 = std::clamp(static_cast<int>(x * scaleX), 0, srcW - 1);
            const int x1 = std::clamp(static_cast<int>(std::ceil((x + 1) * scaleX)), x0 + 1, srcW);

            uint32_t sumR = 0, sumG = 0, sumB = 0, sumA = 0, count = 0;
            for (int sy = y0; sy < y1; ++sy) {
                for (int sx = x0; sx < x1; ++sx) {
                    const size_t si = (static_cast<size_t>(sy) * srcW + sx) * 4;
                    sumR += src[si + 0];
                    sumG += src[si + 1];
                    sumB += src[si + 2];
                    sumA += src[si + 3];
                    ++count;
                }
            }

            float r = static_cast<float>(sumR) / static_cast<float>(count);
            float g = static_cast<float>(sumG) / static_cast<float>(count);
            float b = static_cast<float>(sumB) / static_cast<float>(count);
            float a = static_cast<float>(sumA) / static_cast<float>(count);

            if (quantize16Bit) {
                const float dither = (static_cast<float>(kBayer[(y & 3) * 4 + (x & 3)]) / 16.0f - 0.5f) * 8.0f;
                auto q5 = [&](float v) -> unsigned char {
                    const float c = std::clamp(v + dither, 0.0f, 255.0f);
                    const int lvl = static_cast<int>(std::round((c / 255.0f) * 31.0f));
                    return static_cast<unsigned char>(std::clamp((lvl * 255) / 31, 0, 255));
                };
                r = q5(r);
                g = q5(g);
                b = q5(b);
            }

            const size_t di = (static_cast<size_t>(y) * outW + x) * 4;
            dst[di + 0] = static_cast<unsigned char>(std::clamp(r, 0.0f, 255.0f));
            dst[di + 1] = static_cast<unsigned char>(std::clamp(g, 0.0f, 255.0f));
            dst[di + 2] = static_cast<unsigned char>(std::clamp(b, 0.0f, 255.0f));
            dst[di + 3] = static_cast<unsigned char>(std::clamp(a, 0.0f, 255.0f));
        }
    }
    return dst;
}

std::filesystem::path FindBlenderExeForExr() {
#ifdef _WIN32
    std::vector<std::filesystem::path> candidates;
    auto scanRoot = [&](const std::filesystem::path& root) {
        std::error_code ec;
        if (!std::filesystem::exists(root, ec)) return;
        for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
            if (entry.is_directory(ec)) {
                const auto exe = entry.path() / "blender.exe";
                if (std::filesystem::exists(exe, ec)) candidates.push_back(exe);
            }
        }
    };
    scanRoot("C:\\Program Files\\Blender Foundation");
    wchar_t localAppData[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH) > 0) {
        scanRoot(std::filesystem::path(localAppData) / "Programs" / "Blender Foundation");
    }
    if (!candidates.empty()) {
        std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
            return a.parent_path().filename().wstring() > b.parent_path().filename().wstring();
        });
        return candidates.front();
    }
#endif
    return {};
}

bool DecodeExrViaBlenderFallback(
    const std::string& exrPathUtf8,
    int& outW,
    int& outH,
    std::vector<float>& outRgbaFloat
) {
#ifdef _WIN32
    const auto blenderExe = FindBlenderExeForExr();
    if (blenderExe.empty()) return false;

    std::error_code ec;
    const auto tempRaw = std::filesystem::temp_directory_path(ec) /
        ("oge_exr_" + std::to_string(GetCurrentProcessId()) + ".raw");
    const auto tempPy = std::filesystem::temp_directory_path(ec) /
        ("oge_exr_" + std::to_string(GetCurrentProcessId()) + ".py");

    {
        std::ofstream py(tempPy, std::ios::trunc);
        if (!py.is_open()) return false;
        py << "import bpy, numpy as np, struct, sys\n"
           << "idx = sys.argv.index('--')\n"
           << "src, dst = sys.argv[idx+1], sys.argv[idx+2]\n"
           << "img = bpy.data.images.load(src)\n"
           << "w, h = int(img.size[0]), int(img.size[1])\n"
           << "arr = np.empty(w * h * 4, dtype=np.float32)\n"
           << "img.pixels.foreach_get(arr)\n"
           << "with open(dst, 'wb') as f:\n"
           << "    f.write(struct.pack('<II', w, h))\n"
           << "    f.write(arr.tobytes())\n";
    }

    const std::wstring cmd =
        L"\"" + blenderExe.wstring() + L"\" -b --factory-startup --python \"" + tempPy.wstring() +
        L"\" -- \"" + Utf8ToWide(exrPathUtf8) + L"\" \"" + tempRaw.wstring() + L"\"";
    std::vector<wchar_t> cmdMut(cmd.begin(), cmd.end());
    cmdMut.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmdMut.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        std::filesystem::remove(tempPy, ec);
        return false;
    }
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    std::filesystem::remove(tempPy, ec);

    if (exitCode != 0 || !std::filesystem::exists(tempRaw, ec)) {
        std::filesystem::remove(tempRaw, ec);
        return false;
    }

    std::ifstream in(tempRaw, std::ios::binary);
    uint32_t w = 0, h = 0;
    bool ok = false;
    if (in.read(reinterpret_cast<char*>(&w), 4) && in.read(reinterpret_cast<char*>(&h), 4) && w > 0 && h > 0 && w <= 16384 && h <= 16384) {
        outW = static_cast<int>(w);
        outH = static_cast<int>(h);
        outRgbaFloat.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        ok = static_cast<bool>(in.read(reinterpret_cast<char*>(outRgbaFloat.data()), static_cast<std::streamsize>(outRgbaFloat.size() * sizeof(float))));
    }
    in.close();
    std::filesystem::remove(tempRaw, ec);
    return ok;
#else
    (void)exrPathUtf8; (void)outW; (void)outH; (void)outRgbaFloat;
    return false;
#endif
}

// Area-averaging downsample for HDR/EXR environments capped to PS2 panoramic limits (<= 512x256)
std::vector<float> CompressHdrToPs2(
    const float* src,
    int srcW,
    int srcH,
    bool flipVertical,
    int& outW,
    int& outH
) {
    outW = NearestPow2Cap(srcW, kPs2MaxEnvTexW);
    outH = NearestPow2Cap(srcH, kPs2MaxEnvTexH);

    std::vector<float> dst(static_cast<size_t>(outW) * static_cast<size_t>(outH) * 4);
    const float scaleX = static_cast<float>(srcW) / static_cast<float>(outW);
    const float scaleY = static_cast<float>(srcH) / static_cast<float>(outH);

    for (int y = 0; y < outH; ++y) {
        const int y0 = std::clamp(static_cast<int>(y * scaleY), 0, srcH - 1);
        const int y1 = std::clamp(static_cast<int>(std::ceil((y + 1) * scaleY)), y0 + 1, srcH);
        for (int x = 0; x < outW; ++x) {
            const int x0 = std::clamp(static_cast<int>(x * scaleX), 0, srcW - 1);
            const int x1 = std::clamp(static_cast<int>(std::ceil((x + 1) * scaleX)), x0 + 1, srcW);

            double sr = 0.0, sg = 0.0, sb = 0.0;
            uint32_t count = 0;
            for (int sy = y0; sy < y1; ++sy) {
                const int srcRow = flipVertical ? (srcH - 1 - sy) : sy;
                for (int sx = x0; sx < x1; ++sx) {
                    const size_t si = (static_cast<size_t>(srcRow) * srcW + sx) * 4;
                    const float fr = std::isfinite(src[si + 0]) ? std::max(src[si + 0], 0.0f) : 0.0f;
                    const float fg = std::isfinite(src[si + 1]) ? std::max(src[si + 1], 0.0f) : 0.0f;
                    const float fb = std::isfinite(src[si + 2]) ? std::max(src[si + 2], 0.0f) : 0.0f;
                    sr += fr;
                    sg += fg;
                    sb += fb;
                    ++count;
                }
            }

            const float inv = 1.0f / static_cast<float>(std::max(count, 1u));
            const size_t di = (static_cast<size_t>(y) * outW + x) * 4;
            dst[di + 0] = static_cast<float>(sr) * inv;
            dst[di + 1] = static_cast<float>(sg) * inv;
            dst[di + 2] = static_cast<float>(sb) * inv;
            dst[di + 3] = 1.0f;
        }
    }
    return dst;
}

struct PixelStats {
    bool hasAlphaVariation = false;
    bool looksLikeNormalMap = false;
    bool looksGrayscale = false;
};

PixelStats AnalyzeLdrPixels(const unsigned char* rgba, int w, int h) {
    PixelStats stats{};
    if (!rgba || w <= 0 || h <= 0) return stats;

    const int totalPixels = w * h;
    const int stride = std::max(1, totalPixels / 4096);

    int sampled = 0;
    int normalLike = 0;
    int grayscaleLike = 0;
    int transparentPixels = 0;

    for (int i = 0; i < totalPixels; i += stride) {
        const unsigned char r = rgba[i * 4 + 0];
        const unsigned char g = rgba[i * 4 + 1];
        const unsigned char b = rgba[i * 4 + 2];
        const unsigned char a = rgba[i * 4 + 3];

        ++sampled;
        if (a < 250) {
            ++transparentPixels;
        }
        if (std::abs(static_cast<int>(r) - static_cast<int>(g)) <= 4 &&
            std::abs(static_cast<int>(g) - static_cast<int>(b)) <= 4) {
            ++grayscaleLike;
        }
        if (b >= 175 && r >= 40 && r <= 215 && g >= 40 && g <= 215) {
            ++normalLike;
        }
    }

    if (sampled > 0) {
        stats.hasAlphaVariation = (transparentPixels > sampled / 40);
        stats.looksGrayscale = (grayscaleLike * 100 / sampled) >= 92;
        stats.looksLikeNormalMap = !stats.looksGrayscale && ((normalLike * 100 / sampled) >= 75);
    }
    return stats;
}

GLuint UploadRgba8Texture(const unsigned char* rgba, int w, int h) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

GLuint UploadRgba16fTexture(const float* rgbaFloat, int w, int h) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w, h, 0, GL_RGBA, GL_FLOAT, rgbaFloat);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

} // namespace

TextureManager::~TextureManager() {
    Shutdown();
}

void TextureManager::Shutdown() {
    for (auto& [id, tex] : textures_) {
        if (tex.glTex) {
            glDeleteTextures(1, &tex.glTex);
        }
    }
    textures_.clear();
}

const LoadedTexture* TextureManager::FindTexture(uint32_t id) const {
    auto it = textures_.find(id);
    return (it != textures_.end()) ? &it->second : nullptr;
}

GLuint TextureManager::GetGlTexture(uint32_t id) const {
    const LoadedTexture* t = FindTexture(id);
    return t ? t->glTex : 0;
}

uint32_t TextureManager::InsertPackedTexture(LoadedTexture packed) {
    if (packed.id == 0) {
        packed.id = nextId_++;
    } else {
        nextId_ = std::max(nextId_, packed.id + 1);
    }

    auto existing = textures_.find(packed.id);
    if (existing != textures_.end() && existing->second.glTex != 0) {
        glDeleteTextures(1, &existing->second.glTex);
    }

    if (packed.isHdri && !packed.rgba32fPixels.empty() && packed.width > 0 && packed.height > 0) {
        packed.glTex = UploadRgba16fTexture(packed.rgba32fPixels.data(), packed.width, packed.height);
    } else if (!packed.rgba8Pixels.empty() && packed.width > 0 && packed.height > 0) {
        packed.glTex = UploadRgba8Texture(packed.rgba8Pixels.data(), packed.width, packed.height);
    }

    const uint32_t id = packed.id;
    textures_[id] = std::move(packed);
    return id;
}

std::vector<ClassifiedTextureImport> TextureManager::ImportTexturesSmart(
    const std::vector<std::string>& filePaths,
    std::string* outSummary
) {
    std::vector<ClassifiedTextureImport> results;
    if (filePaths.empty()) return results;

    const bool multiImport = filePaths.size() > 1;
    std::vector<std::string> roleLabels;

    for (const std::string& path : filePaths) {
        std::vector<uint8_t> rawBytes;
        if (!ReadFileBytes(path, rawBytes)) continue;

        int w = 0, h = 0, ch = 0;
        stbi_set_flip_vertically_on_load(1);
        unsigned char* pixels = stbi_load_from_memory(
            rawBytes.data(),
            static_cast<int>(rawBytes.size()),
            &w, &h, &ch, 4
        );
        if (!pixels) continue;

        const PixelStats stats = AnalyzeLdrPixels(pixels, w, h);
        const std::filesystem::path fsPath(Utf8ToWide(path));
        const std::string stemLower = LowercaseString(fsPath.stem().string());

        TextureSlotRole role = TextureSlotRole::Color;
        bool alsoAlpha = false;
        const char* roleName = "Color";

        if (ContainsAny(stemLower, {"normal", "_nrm", "norm", "bump", "nml"}) ||
            (multiImport && stats.looksLikeNormalMap)) {
            role = TextureSlotRole::Normal;
            roleName = "Normal";
        } else if (ContainsAny(stemLower, {"rough", "rugos", "gloss", "spec", "_rgh"})) {
            role = TextureSlotRole::Roughness;
            roleName = "Rugosidad";
        } else if (ContainsAny(stemLower, {"alpha", "opac", "mask", "transp", "cutout"})) {
            role = TextureSlotRole::Alpha;
            roleName = "Alpha";
        } else if (multiImport && stats.looksGrayscale && !ContainsAny(stemLower, {"albedo", "diff", "col", "base"})) {
            role = TextureSlotRole::Roughness;
            roleName = "Rugosidad";
        } else {
            role = TextureSlotRole::Color;
            roleName = "Color";
            if (stats.hasAlphaVariation) {
                alsoAlpha = true;
            }
        }

        // Compress and resize to PlayStation 2 GS texture resolution (<= 256x256, 16-bit RGB555 for color/rough/alpha)
        int ps2W = 0, ps2H = 0;
        const bool quantize16 = (role != TextureSlotRole::Normal);
        std::vector<unsigned char> ps2Pixels = CompressRgba8ToPs2(pixels, w, h, quantize16, ps2W, ps2H);
        stbi_image_free(pixels);

        const GLuint glTex = UploadRgba8Texture(ps2Pixels.data(), ps2W, ps2H);

        LoadedTexture entry;
        entry.id = nextId_++;
        entry.glTex = glTex;
        entry.width = ps2W;
        entry.height = ps2H;
        entry.isHdri = false;
        entry.hasAlphaTransparency = stats.hasAlphaVariation;
        entry.sourcePath = path;
        entry.displayName = fsPath.filename().string();
        entry.rgba8Pixels = std::move(ps2Pixels);
        textures_[entry.id] = std::move(entry);

        const uint32_t addedTexId = nextId_ - 1;
        ClassifiedTextureImport item;
        item.textureId = addedTexId;
        item.primaryRole = role;
        item.alsoConnectAlpha = alsoAlpha;
        item.summaryLabel = std::string(roleName) + (alsoAlpha ? "+Alpha" : "") +
                            " (" + std::to_string(ps2W) + "x" + std::to_string(ps2H) + " PS2)";
        results.push_back(item);
        roleLabels.push_back(item.summaryLabel);
    }

    if (outSummary && !results.empty()) {
        if (results.size() == 1 && results[0].primaryRole == TextureSlotRole::Color) {
            *outSummary = results[0].alsoConnectAlpha
                ? "Textura comun + Alpha (" + std::to_string(textures_[results[0].textureId].width) + "x" + std::to_string(textures_[results[0].textureId].height) + " PS2)"
                : "Textura comun -> Color (" + std::to_string(textures_[results[0].textureId].width) + "x" + std::to_string(textures_[results[0].textureId].height) + " PS2)";
        } else {
            std::string joined;
            for (size_t i = 0; i < roleLabels.size(); ++i) {
                if (i > 0) joined += ", ";
                joined += roleLabels[i];
            }
            *outSummary = "Texturas PS2: " + joined;
        }
    }
    return results;
}

uint32_t TextureManager::LoadEnvironmentHdri(
    const std::string& filePath,
    float similHdriBoost,
    bool* outWasConvertedLdr,
    std::string* outError
) {
    std::vector<uint8_t> rawBytes;
    if (!ReadFileBytes(filePath, rawBytes)) {
        if (outError) *outError = "No se pudo leer la imagen de entorno.";
        return 0;
    }

    const std::filesystem::path fsPath(Utf8ToWide(filePath));
    const std::string ext = LowercaseString(fsPath.extension().string());
    const bool isExr = (ext == ".exr");
    const bool isNativeHdr = (ext == ".hdr") ||
        (stbi_is_hdr_from_memory(rawBytes.data(), static_cast<int>(rawBytes.size())) != 0);

    stbi_set_flip_vertically_on_load(1);

    int w = 0, h = 0, ch = 0;
    int ps2W = 0, ps2H = 0;
    GLuint glTex = 0;
    bool convertedLdr = false;
    std::vector<float> packedHdrPixels;

    if (isExr) {
        float* exrPixels = nullptr;
        const char* errMsg = nullptr;
        const int ret = LoadEXRFromMemory(&exrPixels, &w, &h, rawBytes.data(), rawBytes.size(), &errMsg);
        if (ret == TINYEXR_SUCCESS && exrPixels) {
            packedHdrPixels = CompressHdrToPs2(exrPixels, w, h, true, ps2W, ps2H);
            free(exrPixels);
            glTex = UploadRgba16fTexture(packedHdrPixels.data(), ps2W, ps2H);
        } else {
            if (errMsg) FreeEXRErrorMessage(errMsg);
            std::vector<float> blenderExr;
            if (DecodeExrViaBlenderFallback(filePath, w, h, blenderExr)) {
                packedHdrPixels = CompressHdrToPs2(blenderExr.data(), w, h, false, ps2W, ps2H);
                glTex = UploadRgba16fTexture(packedHdrPixels.data(), ps2W, ps2H);
            } else {
                if (outError) *outError = "No se pudo decodificar el archivo .exr.";
                return 0;
            }
        }
    } else if (isNativeHdr) {
        float* hdrPixels = stbi_loadf_from_memory(
            rawBytes.data(),
            static_cast<int>(rawBytes.size()),
            &w, &h, &ch, 4
        );
        if (!hdrPixels) {
            if (outError) *outError = "No se pudo decodificar la imagen HDRI.";
            return 0;
        }
        packedHdrPixels = CompressHdrToPs2(hdrPixels, w, h, false, ps2W, ps2H);
        stbi_image_free(hdrPixels);
        glTex = UploadRgba16fTexture(packedHdrPixels.data(), ps2W, ps2H);
    } else {
        // Simil-HDRI Algorithm + PS2 panorama compression
        unsigned char* ldr = stbi_load_from_memory(
            rawBytes.data(),
            static_cast<int>(rawBytes.size()),
            &w, &h, &ch, 4
        );
        if (!ldr) {
            if (outError) *outError = "Formato de imagen de entorno no soportado.";
            return 0;
        }

        const size_t pixelCount = static_cast<size_t>(w) * static_cast<size_t>(h);
        std::vector<float> similHdr(pixelCount * 4);
        const float boost = std::clamp(similHdriBoost, 1.0f, 12.0f);

        for (size_t i = 0; i < pixelCount; ++i) {
            const float sr = static_cast<float>(ldr[i * 4 + 0]) / 255.0f;
            const float sg = static_cast<float>(ldr[i * 4 + 1]) / 255.0f;
            const float sb = static_cast<float>(ldr[i * 4 + 2]) / 255.0f;

            const float rLin = std::pow(sr, 2.2f);
            const float gLin = std::pow(sg, 2.2f);
            const float bLin = std::pow(sb, 2.2f);

            const float luma = 0.2126f * rLin + 0.7152f * gLin + 0.0722f * bLin;
            const float invReinhard = luma / std::max(1.0f - luma * 0.82f, 0.08f);
            const float t = std::clamp((luma - 0.45f) / 0.55f, 0.0f, 1.0f);
            const float smooth = t * t * (3.0f - 2.0f * t);
            const float hdrGain = (luma > 1e-4f)
                ? ((invReinhard / luma) * (1.0f + boost * std::pow(smooth, 2.2f)))
                : 1.0f;

            similHdr[i * 4 + 0] = rLin * hdrGain;
            similHdr[i * 4 + 1] = gLin * hdrGain;
            similHdr[i * 4 + 2] = bLin * hdrGain;
            similHdr[i * 4 + 3] = 1.0f;
        }
        stbi_image_free(ldr);

        packedHdrPixels = CompressHdrToPs2(similHdr.data(), w, h, false, ps2W, ps2H);
        glTex = UploadRgba16fTexture(packedHdrPixels.data(), ps2W, ps2H);
        convertedLdr = true;
    }

    if (outWasConvertedLdr) *outWasConvertedLdr = convertedLdr;

    LoadedTexture entry;
    entry.id = nextId_++;
    entry.glTex = glTex;
    entry.width = ps2W;
    entry.height = ps2H;
    entry.isHdri = true;
    entry.sourcePath = filePath;
    entry.displayName = fsPath.filename().string();
    entry.rgba32fPixels = std::move(packedHdrPixels);
    const uint32_t id = entry.id;
    textures_[id] = std::move(entry);
    return id;
}

} // namespace oge
