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
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <shlwapi.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace oge {

struct VideoStreamDecoder {
    bool isGif = false;
    bool mfActive = false;
    int srcWidth = 0;
    int srcHeight = 0;
    int ps2Width = 256;
    int ps2Height = 256;
    float fps = 24.0f;
    double durationSec = 0.0;
    double frameAccumSec = 0.0;
    bool pausedAtZero = false;

    struct GifFrame {
        std::vector<unsigned char> rgba8;
        float delaySec = 0.05f;
    };
    std::vector<GifFrame> gifFrames;
    size_t gifIndex = 0;

#ifdef _WIN32
    IStream* memStream = nullptr;
    IMFByteStream* byteStream = nullptr;
    IMFSourceReader* reader = nullptr;
    int32_t defaultStride = 0;
    bool ownsMfRef = false;
#endif

    ~VideoStreamDecoder();
};

namespace {

std::wstring Utf8ToWide(const std::string& s);
std::vector<unsigned char> CompressRgba8ToPs2(
    const unsigned char* src,
    int srcW,
    int srcH,
    bool quantize16Bit,
    int& outW,
    int& outH
);

bool IsVideoExtension(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".mp4" || ext == ".mov" || ext == ".avi" || ext == ".wmv" ||
           ext == ".mkv" || ext == ".webm" || ext == ".m4v" || ext == ".gif";
}

#ifdef _WIN32
void AcquireMediaFoundation() {
    MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET);
}

void ReleaseMediaFoundation() {
    MFShutdown();
}

bool DecodeNextMfFrame(
    VideoStreamDecoder& dec,
    std::vector<unsigned char>& outPs2Rgba,
    bool allowLoopWrap
) {
    if (!dec.reader || dec.srcWidth <= 0 || dec.srcHeight <= 0) return false;

    for (int attempt = 0; attempt < 4; ++attempt) {
        DWORD streamIdx = 0;
        DWORD flags = 0;
        LONGLONG ts = 0;
        IMFSample* sample = nullptr;
        HRESULT hr = dec.reader->ReadSample(
            static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
            0,
            &streamIdx,
            &flags,
            &ts,
            &sample
        );
        if (FAILED(hr)) {
            if (sample) sample->Release();
            return false;
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) {
            if (sample) sample->Release();
            if (!allowLoopWrap) return false;
            PROPVARIANT pos;
            PropVariantInit(&pos);
            pos.vt = VT_I8;
            pos.hVal.QuadPart = 0;
            dec.reader->SetCurrentPosition(GUID_NULL, pos);
            PropVariantClear(&pos);
            continue;
        }
        if (!sample) continue;

        IMFMediaBuffer* buf = nullptr;
        hr = sample->ConvertToContiguousBuffer(&buf);
        if (SUCCEEDED(hr) && buf) {
            BYTE* pData = nullptr;
            DWORD cbLen = 0;
            if (SUCCEEDED(buf->Lock(&pData, nullptr, &cbLen)) && pData) {
                const int w = dec.srcWidth;
                const int h = dec.srcHeight;
                const int32_t rawStride = (dec.defaultStride != 0) ? dec.defaultStride : (w * 4);
                const size_t absStride = static_cast<size_t>(std::abs(rawStride));
                const bool topDown = (rawStride >= 0);

                std::vector<unsigned char> rgba(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 255u);
                if (cbLen >= absStride * static_cast<size_t>(h)) {
                    for (int y = 0; y < h; ++y) {
                        // OpenGL expects bottom-up rows
                        const int srcY = topDown ? (h - 1 - y) : y;
                        const BYTE* srcRow = pData + static_cast<size_t>(srcY) * absStride;
                        unsigned char* dstRow = rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4u;
                        for (int x = 0; x < w; ++x) {
                            dstRow[x * 4 + 0] = srcRow[x * 4 + 2]; // R
                            dstRow[x * 4 + 1] = srcRow[x * 4 + 1]; // G
                            dstRow[x * 4 + 2] = srcRow[x * 4 + 0]; // B
                            dstRow[x * 4 + 3] = 255;
                        }
                    }
                    int pw = 0, ph = 0;
                    outPs2Rgba = CompressRgba8ToPs2(rgba.data(), w, h, true, pw, ph);
                    dec.ps2Width = pw;
                    dec.ps2Height = ph;
                }
                buf->Unlock();
            }
            buf->Release();
        }
        sample->Release();
        if (!outPs2Rgba.empty()) return true;
    }
    return false;
}
#endif

std::shared_ptr<VideoStreamDecoder> CreateVideoDecoderFromBytes(
    const std::vector<uint8_t>& bytes,
    const std::string& displayName,
    std::vector<unsigned char>& outFirstFrameRgba,
    std::string* outError
) {
    if (bytes.empty()) {
        if (outError) *outError = "Archivo de video vacio.";
        return nullptr;
    }

    auto dec = std::make_shared<VideoStreamDecoder>();
    const std::filesystem::path fp(Utf8ToWide(displayName));
    std::string ext = fp.extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (ext == ".gif") {
        int* delays = nullptr;
        int w = 0, h = 0, z = 0, comp = 0;
        unsigned char* gifRgba = stbi_load_gif_from_memory(
            bytes.data(), static_cast<int>(bytes.size()), &delays, &w, &h, &z, &comp, 4
        );
        if (gifRgba && w > 0 && h > 0 && z > 0) {
            dec->isGif = true;
            dec->srcWidth = w;
            dec->srcHeight = h;
            const size_t srcFrameBytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
            std::vector<unsigned char> flipped(srcFrameBytes);
            double totalDur = 0.0;
            for (int fi = 0; fi < z; ++fi) {
                const unsigned char* srcF = gifRgba + static_cast<size_t>(fi) * srcFrameBytes;
                for (int y = 0; y < h; ++y) {
                    const int sy = h - 1 - y;
                    std::memcpy(flipped.data() + static_cast<size_t>(y) * w * 4u,
                                srcF + static_cast<size_t>(sy) * w * 4u,
                                static_cast<size_t>(w) * 4u);
                }
                int pw = 0, ph = 0;
                VideoStreamDecoder::GifFrame gf;
                gf.rgba8 = CompressRgba8ToPs2(flipped.data(), w, h, true, pw, ph);
                gf.delaySec = delays ? std::max(static_cast<float>(delays[fi]) * 0.001f, 0.03f) : 0.05f;
                totalDur += gf.delaySec;
                dec->ps2Width = pw;
                dec->ps2Height = ph;
                dec->gifFrames.push_back(std::move(gf));
            }
            if (delays) STBI_FREE(delays);
            stbi_image_free(gifRgba);
            dec->durationSec = totalDur;
            dec->fps = static_cast<float>(std::clamp(static_cast<double>(z) / std::max(totalDur, 0.1), 4.0, 60.0));
            if (!dec->gifFrames.empty()) {
                outFirstFrameRgba = dec->gifFrames.front().rgba8;
                return dec;
            }
        }
        if (delays) STBI_FREE(delays);
        if (gifRgba) stbi_image_free(gifRgba);
    }

#ifdef _WIN32
    AcquireMediaFoundation();
    dec->ownsMfRef = true;
    dec->memStream = SHCreateMemStream(bytes.data(), static_cast<UINT>(bytes.size()));
    if (!dec->memStream) {
        if (outError) *outError = "No se pudo crear stream en memoria para el video.";
        return nullptr;
    }
    if (FAILED(MFCreateMFByteStreamOnStream(dec->memStream, &dec->byteStream)) || !dec->byteStream) {
        if (outError) *outError = "No se pudo inicializar IMFByteStream.";
        return nullptr;
    }

    IMFAttributes* attrs = nullptr;
    MFCreateAttributes(&attrs, 1);
    if (attrs) {
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    }
    HRESULT hr = MFCreateSourceReaderFromByteStream(dec->byteStream, attrs, &dec->reader);
    if (attrs) attrs->Release();
    if (FAILED(hr) || !dec->reader) {
        if (outError) *outError = "Formato de video no soportado por Media Foundation (.mp4 H.264 / .wmv / .mov / .avi).";
        return nullptr;
    }

    IMFMediaType* outType = nullptr;
    MFCreateMediaType(&outType);
    if (!outType) return nullptr;
    outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    hr = dec->reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, outType);
    outType->Release();
    if (FAILED(hr)) {
        if (outError) *outError = "No se pudo configurar decodificador RGB32 para el video.";
        return nullptr;
    }

    IMFMediaType* curType = nullptr;
    if (SUCCEEDED(dec->reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &curType)) && curType) {
        UINT32 w = 0, h = 0;
        if (SUCCEEDED(MFGetAttributeSize(curType, MF_MT_FRAME_SIZE, &w, &h))) {
            dec->srcWidth = static_cast<int>(w);
            dec->srcHeight = static_cast<int>(h);
        }
        UINT32 num = 24, den = 1;
        if (SUCCEEDED(MFGetAttributeRatio(curType, MF_MT_FRAME_RATE, &num, &den)) && den > 0 && num > 0) {
            dec->fps = std::clamp(static_cast<float>(num) / static_cast<float>(den), 5.0f, 60.0f);
        }
        UINT32 rawStride = 0;
        if (SUCCEEDED(curType->GetUINT32(MF_MT_DEFAULT_STRIDE, &rawStride))) {
            dec->defaultStride = static_cast<int32_t>(rawStride);
        } else {
            dec->defaultStride = dec->srcWidth * 4;
        }
        curType->Release();
    }

    PROPVARIANT durVar;
    PropVariantInit(&durVar);
    if (SUCCEEDED(dec->reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &durVar))) {
        if (durVar.vt == VT_UI8) {
            dec->durationSec = static_cast<double>(durVar.uhVal.QuadPart) / 10000000.0;
        }
    }
    PropVariantClear(&durVar);

    if (dec->srcWidth <= 0 || dec->srcHeight <= 0 || !DecodeNextMfFrame(*dec, outFirstFrameRgba, true)) {
        if (outError) *outError = "No se pudo decodificar el primer cuadro del video.";
        return nullptr;
    }
    dec->mfActive = true;
    return dec;
#else
    if (outError) *outError = "Decodificacion de video no soportada en esta plataforma.";
    return nullptr;
#endif
}

} // namespace

VideoStreamDecoder::~VideoStreamDecoder() {
#ifdef _WIN32
    if (reader) { reader->Release(); reader = nullptr; }
    if (byteStream) { byteStream->Release(); byteStream = nullptr; }
    if (memStream) { memStream->Release(); memStream = nullptr; }
    if (ownsMfRef) {
        ReleaseMediaFoundation();
        ownsMfRef = false;
    }
#endif
}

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

    // Subtle edge-preserving PS2 unsharp crisp pass for albedo/roughness so <=256x256 GS textures retain punch
    if (quantize16Bit && outW >= 8 && outH >= 8) {
        std::vector<unsigned char> sharp = dst;
        for (int y = 1; y < outH - 1; ++y) {
            for (int x = 1; x < outW - 1; ++x) {
                const size_t ci = (static_cast<size_t>(y) * outW + x) * 4;
                for (int c = 0; c < 3; ++c) {
                    const int center = dst[ci + c];
                    const int cross = (dst[ci - 4 + c] + dst[ci + 4 + c] +
                                       dst[ci - outW * 4 + c] + dst[ci + outW * 4 + c]) / 4;
                    const int delta = center - cross;
                    if (std::abs(delta) > 4) {
                        const int v = center + static_cast<int>(delta * 0.28f);
                        sharp[ci + c] = static_cast<unsigned char>(std::clamp(v, 0, 255));
                    }
                }
            }
        }
        dst.swap(sharp);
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

GLuint UploadRgba8Texture(const unsigned char* rgba, int w, int h, int filterMode = 1) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glGenerateMipmap(GL_TEXTURE_2D);
    if (filterMode == 2) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    } else {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    constexpr GLenum kGlTextureMaxAnisotropy = 0x84FE;
    glTexParameterf(GL_TEXTURE_2D, kGlTextureMaxAnisotropy, (filterMode == 1) ? 4.0f : 1.0f);
    while (glGetError() != GL_NO_ERROR) {}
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
    videoDecoders_.clear();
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
    } else if (packed.isVideo && !packed.encodedVideoBytes.empty()) {
        std::vector<unsigned char> firstRgba;
        std::string err;
        if (auto dec = CreateVideoDecoderFromBytes(packed.encodedVideoBytes, packed.displayName, firstRgba, &err)) {
            packed.width = dec->ps2Width;
            packed.height = dec->ps2Height;
            packed.videoFps = dec->fps;
            packed.videoDurationSec = dec->durationSec;
            packed.rgba8Pixels = std::move(firstRgba);
            packed.glTex = UploadRgba8Texture(packed.rgba8Pixels.data(), packed.width, packed.height, activeFilterMode_);
            videoDecoders_[packed.id] = std::move(dec);
        } else if (!packed.rgba8Pixels.empty() && packed.width > 0 && packed.height > 0) {
            packed.glTex = UploadRgba8Texture(packed.rgba8Pixels.data(), packed.width, packed.height, activeFilterMode_);
        }
    } else if (!packed.rgba8Pixels.empty() && packed.width > 0 && packed.height > 0) {
        packed.glTex = UploadRgba8Texture(packed.rgba8Pixels.data(), packed.width, packed.height, activeFilterMode_);
    }

    const uint32_t id = packed.id;
    textures_[id] = std::move(packed);
    return id;
}

uint32_t TextureManager::ImportVideoFile(const std::string& filePath, std::string* outError) {
    std::vector<uint8_t> rawBytes;
    if (!ReadFileBytes(filePath, rawBytes)) {
        if (outError) *outError = "No se pudo leer el archivo de video.";
        return 0;
    }

    const std::filesystem::path fsPath(Utf8ToWide(filePath));
    const std::string disp = fsPath.filename().string();
    std::vector<unsigned char> firstRgba;
    auto dec = CreateVideoDecoderFromBytes(rawBytes, disp, firstRgba, outError);
    if (!dec || firstRgba.empty()) {
        return 0;
    }

    const GLuint glTex = UploadRgba8Texture(firstRgba.data(), dec->ps2Width, dec->ps2Height, activeFilterMode_);
    LoadedTexture entry;
    entry.id = nextId_++;
    entry.glTex = glTex;
    entry.width = dec->ps2Width;
    entry.height = dec->ps2Height;
    entry.isHdri = false;
    entry.isVideo = true;
    entry.videoFps = dec->fps;
    entry.videoDurationSec = dec->durationSec;
    entry.sourcePath = filePath;
    entry.displayName = disp;
    entry.rgba8Pixels = std::move(firstRgba);
    entry.encodedVideoBytes = std::move(rawBytes);

    const uint32_t id = entry.id;
    textures_[id] = std::move(entry);
    videoDecoders_[id] = std::move(dec);
    return id;
}

bool ExtractAudioWavFromVideoFile(const std::string& filePath, std::vector<uint8_t>& outWavBytes) {
    outWavBytes.clear();
#ifdef _WIN32
    const std::filesystem::path fsPath(Utf8ToWide(filePath));
    std::string ext = fsPath.extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".gif") return false;

    std::vector<uint8_t> rawBytes;
    if (!ReadFileBytes(filePath, rawBytes) || rawBytes.empty()) return false;

    AcquireMediaFoundation();
    IStream* memStream = SHCreateMemStream(rawBytes.data(), static_cast<UINT>(rawBytes.size()));
    IMFByteStream* byteStream = nullptr;
    IMFSourceReader* reader = nullptr;
    bool ok = false;

    if (memStream && SUCCEEDED(MFCreateMFByteStreamOnStream(memStream, &byteStream)) && byteStream &&
        SUCCEEDED(MFCreateSourceReaderFromByteStream(byteStream, nullptr, &reader)) && reader) {
        IMFMediaType* reqType = nullptr;
        if (SUCCEEDED(MFCreateMediaType(&reqType)) && reqType) {
            reqType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            reqType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
            reqType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
            reqType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 44100);
            reqType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            reqType->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
            reqType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 44100 * 4);
            const HRESULT hrSet = reader->SetCurrentMediaType(
                static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, reqType
            );
            reqType->Release();

            if (SUCCEEDED(hrSet)) {
                uint32_t channels = 2;
                uint32_t sampleRate = 44100;
                uint32_t bitsPerSample = 16;
                IMFMediaType* curType = nullptr;
                if (SUCCEEDED(reader->GetCurrentMediaType(
                        static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), &curType)) && curType) {
                    UINT32 val = 0;
                    if (SUCCEEDED(curType->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &val)) && val > 0) channels = val;
                    if (SUCCEEDED(curType->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &val)) && val > 0) sampleRate = val;
                    if (SUCCEEDED(curType->GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &val)) && val > 0) bitsPerSample = val;
                    curType->Release();
                }

                std::vector<uint8_t> pcmBytes;
                constexpr size_t kMaxPcmBytes = 48u * 1024u * 1024u;
                while (pcmBytes.size() < kMaxPcmBytes) {
                    DWORD streamIdx = 0;
                    DWORD flags = 0;
                    LONGLONG ts = 0;
                    IMFSample* sample = nullptr;
                    const HRESULT hrRead = reader->ReadSample(
                        static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM),
                        0, &streamIdx, &flags, &ts, &sample
                    );
                    if (FAILED(hrRead) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
                        if (sample) sample->Release();
                        break;
                    }
                    if (!sample) continue;

                    IMFMediaBuffer* buf = nullptr;
                    if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) && buf) {
                        BYTE* pData = nullptr;
                        DWORD cbLen = 0;
                        if (SUCCEEDED(buf->Lock(&pData, nullptr, &cbLen)) && pData && cbLen > 0) {
                            const size_t take = std::min(static_cast<size_t>(cbLen), kMaxPcmBytes - pcmBytes.size());
                            pcmBytes.insert(pcmBytes.end(), pData, pData + take);
                            buf->Unlock();
                        }
                        buf->Release();
                    }
                    sample->Release();
                }

                if (!pcmBytes.empty()) {
                    const uint32_t dataSize = static_cast<uint32_t>(pcmBytes.size());
                    const uint32_t riffSize = 36u + dataSize;
                    const uint16_t blockAlign = static_cast<uint16_t>(channels * (bitsPerSample / 8u));
                    const uint32_t byteRate = sampleRate * blockAlign;
                    const uint16_t audioFmt = 1; // PCM
                    const uint32_t fmtChunkSz = 16;

                    outWavBytes.reserve(44u + pcmBytes.size());
                    auto pushStr = [&](const char* s) { outWavBytes.insert(outWavBytes.end(), s, s + 4); };
                    auto pushU32 = [&](uint32_t v) {
                        const uint8_t b[4] = {
                            static_cast<uint8_t>(v & 0xFFu),
                            static_cast<uint8_t>((v >> 8) & 0xFFu),
                            static_cast<uint8_t>((v >> 16) & 0xFFu),
                            static_cast<uint8_t>((v >> 24) & 0xFFu)
                        };
                        outWavBytes.insert(outWavBytes.end(), b, b + 4);
                    };
                    auto pushU16 = [&](uint16_t v) {
                        const uint8_t b[2] = {
                            static_cast<uint8_t>(v & 0xFFu),
                            static_cast<uint8_t>((v >> 8) & 0xFFu)
                        };
                        outWavBytes.insert(outWavBytes.end(), b, b + 2);
                    };

                    pushStr("RIFF");
                    pushU32(riffSize);
                    pushStr("WAVE");
                    pushStr("fmt ");
                    pushU32(fmtChunkSz);
                    pushU16(audioFmt);
                    pushU16(static_cast<uint16_t>(channels));
                    pushU32(sampleRate);
                    pushU32(byteRate);
                    pushU16(blockAlign);
                    pushU16(static_cast<uint16_t>(bitsPerSample));
                    pushStr("data");
                    pushU32(dataSize);
                    outWavBytes.insert(outWavBytes.end(), pcmBytes.begin(), pcmBytes.end());
                    ok = true;
                }
            }
        }
    }

    if (reader) reader->Release();
    if (byteStream) byteStream->Release();
    if (memStream) memStream->Release();
    ReleaseMediaFoundation();
    return ok;
#else
    (void)filePath;
    return false;
#endif
}

void TextureManager::ResetAllVideosToStart() {
    for (auto& [texId, decPtr] : videoDecoders_) {
        if (!decPtr) continue;
        VideoStreamDecoder& dec = *decPtr;
        dec.frameAccumSec = 0.0;
        dec.pausedAtZero = true;
        auto texIt = textures_.find(texId);
        if (texIt == textures_.end() || texIt->second.glTex == 0) continue;

        if (dec.isGif && !dec.gifFrames.empty()) {
            dec.gifIndex = 0;
            const auto& px = dec.gifFrames[0].rgba8;
            glBindTexture(GL_TEXTURE_2D, texIt->second.glTex);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, dec.ps2Width, dec.ps2Height, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            glGenerateMipmap(GL_TEXTURE_2D);
        }
#ifdef _WIN32
        else if (dec.mfActive && dec.reader) {
            PROPVARIANT pos;
            PropVariantInit(&pos);
            pos.vt = VT_I8;
            pos.hVal.QuadPart = 0;
            dec.reader->SetCurrentPosition(GUID_NULL, pos);
            PropVariantClear(&pos);
            std::vector<unsigned char> firstRgba;
            if (DecodeNextMfFrame(dec, firstRgba, true) && !firstRgba.empty()) {
                glBindTexture(GL_TEXTURE_2D, texIt->second.glTex);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, dec.ps2Width, dec.ps2Height, GL_RGBA, GL_UNSIGNED_BYTE, firstRgba.data());
                glGenerateMipmap(GL_TEXTURE_2D);
            }
        }
#endif
    }
    glBindTexture(GL_TEXTURE_2D, 0);
}

void TextureManager::StepVideos(
    float dt,
    bool playMode,
    const std::unordered_map<uint32_t, bool>& triggerControlledVideoActiveMap
) {
    if (videoDecoders_.empty()) return;
    const double clampedDt = std::clamp(static_cast<double>(dt), 0.0, 0.1);

    for (auto& [texId, decPtr] : videoDecoders_) {
        if (!decPtr) continue;
        VideoStreamDecoder& dec = *decPtr;
        auto texIt = textures_.find(texId);
        if (texIt == textures_.end() || texIt->second.glTex == 0) continue;

        const auto ctrlIt = triggerControlledVideoActiveMap.find(texId);
        if (playMode && ctrlIt != triggerControlledVideoActiveMap.end() && !ctrlIt->second) {
            // Trigger-controlled video starts paused at frame 0 until player interacts (F)
            if (!dec.pausedAtZero) {
                dec.pausedAtZero = true;
                dec.frameAccumSec = 0.0;
                if (dec.isGif && !dec.gifFrames.empty()) {
                    dec.gifIndex = 0;
                    const auto& px = dec.gifFrames[0].rgba8;
                    glBindTexture(GL_TEXTURE_2D, texIt->second.glTex);
                    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, dec.ps2Width, dec.ps2Height, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
                    glGenerateMipmap(GL_TEXTURE_2D);
                }
#ifdef _WIN32
                else if (dec.mfActive && dec.reader) {
                    PROPVARIANT pos;
                    PropVariantInit(&pos);
                    pos.vt = VT_I8;
                    pos.hVal.QuadPart = 0;
                    dec.reader->SetCurrentPosition(GUID_NULL, pos);
                    PropVariantClear(&pos);
                    std::vector<unsigned char> frameRgba;
                    if (DecodeNextMfFrame(dec, frameRgba, true) && !frameRgba.empty()) {
                        glBindTexture(GL_TEXTURE_2D, texIt->second.glTex);
                        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, dec.ps2Width, dec.ps2Height, GL_RGBA, GL_UNSIGNED_BYTE, frameRgba.data());
                        glGenerateMipmap(GL_TEXTURE_2D);
                    }
                }
#endif
            }
            continue;
        }

        dec.pausedAtZero = false;
        dec.frameAccumSec += clampedDt;

        if (dec.isGif && !dec.gifFrames.empty()) {
            bool updated = false;
            int guard = 0;
            while (guard < 4 && dec.frameAccumSec >= dec.gifFrames[dec.gifIndex].delaySec) {
                dec.frameAccumSec -= dec.gifFrames[dec.gifIndex].delaySec;
                dec.gifIndex = (dec.gifIndex + 1) % dec.gifFrames.size();
                updated = true;
                ++guard;
            }
            if (updated) {
                const auto& px = dec.gifFrames[dec.gifIndex].rgba8;
                glBindTexture(GL_TEXTURE_2D, texIt->second.glTex);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, dec.ps2Width, dec.ps2Height, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
                glGenerateMipmap(GL_TEXTURE_2D);
            }
        }
#ifdef _WIN32
        else if (dec.mfActive && dec.reader) {
            const double framePeriod = 1.0 / std::max(static_cast<double>(dec.fps), 5.0);
            if (dec.frameAccumSec >= framePeriod) {
                // Keep advance smooth (at most 2 frames catch-up)
                dec.frameAccumSec = std::fmod(dec.frameAccumSec, framePeriod);
                std::vector<unsigned char> frameRgba;
                if (DecodeNextMfFrame(dec, frameRgba, true) && !frameRgba.empty()) {
                    glBindTexture(GL_TEXTURE_2D, texIt->second.glTex);
                    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, dec.ps2Width, dec.ps2Height, GL_RGBA, GL_UNSIGNED_BYTE, frameRgba.data());
                    glGenerateMipmap(GL_TEXTURE_2D);
                }
            }
        }
#endif
    }
    glBindTexture(GL_TEXTURE_2D, 0);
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
        const std::filesystem::path fsPath(Utf8ToWide(path));
        if (IsVideoExtension(fsPath)) {
            std::string vidErr;
            const uint32_t vidId = ImportVideoFile(path, &vidErr);
            if (vidId != 0) {
                const LoadedTexture* vt = FindTexture(vidId);
                ClassifiedTextureImport item;
                item.textureId = vidId;
                item.primaryRole = TextureSlotRole::Color;
                item.alsoConnectAlpha = false;
                item.isVideo = true;
                item.summaryLabel = "Video Base (" + std::to_string(vt ? vt->width : 256) + "x" +
                                    std::to_string(vt ? vt->height : 256) + " PS2)";
                results.push_back(item);
                roleLabels.push_back(item.summaryLabel);
            }
            continue;
        }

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

        const GLuint glTex = UploadRgba8Texture(ps2Pixels.data(), ps2W, ps2H, activeFilterMode_);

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

uint32_t TextureManager::ImportTextureWithRole(
    const std::string& filePath,
    TextureSlotRole role,
    const std::string& displayName
) {
    std::vector<uint8_t> rawBytes;
    if (!ReadFileBytes(filePath, rawBytes) || rawBytes.empty()) return 0;

    int w = 0, h = 0, ch = 0;
    stbi_set_flip_vertically_on_load(1);
    unsigned char* pixels = stbi_load_from_memory(rawBytes.data(), static_cast<int>(rawBytes.size()), &w, &h, &ch, 4);
    if (!pixels) return 0;

    const PixelStats stats = AnalyzeLdrPixels(pixels, w, h);
    int ps2W = 0, ps2H = 0;
    const bool quantize16 = (role != TextureSlotRole::Normal);
    std::vector<unsigned char> ps2Pixels = CompressRgba8ToPs2(pixels, w, h, quantize16, ps2W, ps2H);
    stbi_image_free(pixels);

    LoadedTexture entry;
    entry.id = nextId_++;
    entry.glTex = UploadRgba8Texture(ps2Pixels.data(), ps2W, ps2H, activeFilterMode_);
    entry.width = ps2W;
    entry.height = ps2H;
    entry.isHdri = false;
    entry.hasAlphaTransparency = (role == TextureSlotRole::Color) && stats.hasAlphaVariation;
    entry.sourcePath = filePath;
    entry.displayName = displayName.empty()
        ? std::filesystem::path(Utf8ToWide(filePath)).filename().string()
        : displayName;
    entry.rgba8Pixels = std::move(ps2Pixels);
    const uint32_t id = entry.id;
    textures_[id] = std::move(entry);
    return id;
}

void TextureManager::SetTextureSourcePath(uint32_t id, const std::string& sourcePath) {
    auto it = textures_.find(id);
    if (it != textures_.end()) it->second.sourcePath = sourcePath;
}

bool TextureManager::LoadHdriCpu(const std::string& filePath, LoadedTexture& outTexture, std::string* outError) {
    std::vector<uint8_t> rawBytes;
    if (!ReadFileBytes(filePath, rawBytes)) {
        if (outError) *outError = "No se pudo leer la imagen de entorno.";
        return false;
    }
    const std::filesystem::path fsPath(Utf8ToWide(filePath));
    const std::string ext = LowercaseString(fsPath.extension().string());
    int w = 0, h = 0, ps2W = 0, ps2H = 0;
    std::vector<float> packed;
    if (ext == ".exr") {
        float* exrPixels = nullptr;
        const char* errMsg = nullptr;
        const int ret = LoadEXRFromMemory(&exrPixels, &w, &h, rawBytes.data(), rawBytes.size(), &errMsg);
        if (ret != TINYEXR_SUCCESS || !exrPixels) {
            if (errMsg) FreeEXRErrorMessage(errMsg);
            if (outError) *outError = "No se pudo decodificar el archivo .exr.";
            return false;
        }
        packed = CompressHdrToPs2(exrPixels, w, h, true, ps2W, ps2H);
        free(exrPixels);
    } else {
        stbi_set_flip_vertically_on_load(1);
        int ch = 0;
        float* hdrPixels = stbi_loadf_from_memory(rawBytes.data(), static_cast<int>(rawBytes.size()), &w, &h, &ch, 4);
        if (!hdrPixels) {
            if (outError) *outError = "No se pudo decodificar la imagen HDRI.";
            return false;
        }
        packed = CompressHdrToPs2(hdrPixels, w, h, false, ps2W, ps2H);
        stbi_image_free(hdrPixels);
    }
    outTexture = LoadedTexture{};
    outTexture.width = ps2W;
    outTexture.height = ps2H;
    outTexture.isHdri = true;
    outTexture.sourcePath = filePath;
    outTexture.displayName = fsPath.filename().string();
    outTexture.rgba32fPixels = std::move(packed);
    return !outTexture.rgba32fPixels.empty();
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

void TextureManager::ApplyGsTextureSettings(int filterMode, bool clutQuantize, int clutLevels) {
    const int clampedFilter = std::clamp(filterMode, 0, 2);
    const int clampedLevels = std::clamp(clutLevels, 8, 128);
    const bool pixelsChanged = (clutQuantize != activeClutQuantize_) ||
                               (clutQuantize && clampedLevels != activeClutLevels_);
    activeFilterMode_ = clampedFilter;
    activeClutQuantize_ = clutQuantize;
    activeClutLevels_ = clampedLevels;

    constexpr GLenum kGlTextureMaxAnisotropy = 0x84FE;
    std::vector<unsigned char> scratchClut;

    for (const auto& [id, tex] : textures_) {
        if (tex.isHdri || tex.glTex == 0) continue;
        glBindTexture(GL_TEXTURE_2D, tex.glTex);

        if (pixelsChanged && !tex.rgba8Pixels.empty() && tex.width > 0 && tex.height > 0) {
            if (clutQuantize) {
                scratchClut.resize(tex.rgba8Pixels.size());
                const float denom = static_cast<float>(clampedLevels - 1);
                for (size_t i = 0; i + 3 < tex.rgba8Pixels.size(); i += 4) {
                    for (int c = 0; c < 3; ++c) {
                        const float q = std::round((static_cast<float>(tex.rgba8Pixels[i + c]) / 255.0f) * denom) / denom;
                        scratchClut[i + c] = static_cast<unsigned char>(std::clamp(q * 255.0f, 0.0f, 255.0f));
                    }
                    scratchClut[i + 3] = tex.rgba8Pixels[i + 3];
                }
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tex.width, tex.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, scratchClut.data());
            } else {
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tex.width, tex.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, tex.rgba8Pixels.data());
            }
            glGenerateMipmap(GL_TEXTURE_2D);
        }

        if (clampedFilter == 2) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        } else {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        }
        glTexParameterf(GL_TEXTURE_2D, kGlTextureMaxAnisotropy, (clampedFilter == 1) ? 4.0f : 1.0f);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    while (glGetError() != GL_NO_ERROR) {}
}

size_t TextureManager::GetTotalVramBytes() const {
    size_t total = 0;
    for (const auto& [id, tex] : textures_) {
        const size_t px = static_cast<size_t>(std::max(tex.width, 0)) *
                          static_cast<size_t>(std::max(tex.height, 0));
        if (tex.isHdri) {
            total += px * 8; // RGBA16F environment
        } else {
            // PS2 16-bit RGBA5551 (2 bytes/px) or 8-bit CLUT (1 byte/px) + 1/3 mipmap overhead
            const size_t bpp = activeClutQuantize_ ? 1 : 2;
            total += (px * bpp * 4) / 3;
        }
    }
    return total;
}

bool TextureManager::LoadImageRgba8Cpu(
    const std::string& filePath,
    int& outW,
    int& outH,
    std::vector<uint8_t>& outRgba,
    bool flipVertically
) {
    outW = 0;
    outH = 0;
    outRgba.clear();
    std::vector<uint8_t> rawBytes;
    if (!ReadFileBytes(filePath, rawBytes) || rawBytes.empty()) {
        return false;
    }
    stbi_set_flip_vertically_on_load(flipVertically ? 1 : 0);
    int w = 0, h = 0, ch = 0;
    unsigned char* px = stbi_load_from_memory(rawBytes.data(), static_cast<int>(rawBytes.size()), &w, &h, &ch, 4);
    if (!px || w <= 0 || h <= 0) {
        if (px) stbi_image_free(px);
        return false;
    }
    outW = w;
    outH = h;
    outRgba.assign(px, px + static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
    stbi_image_free(px);
    return true;
}

bool TextureManager::SaveRgba8AsTga(
    const std::string& filePath,
    int w,
    int h,
    const std::vector<uint8_t>& topDownRgba
) {
    if (w <= 0 || h <= 0 || topDownRgba.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 4u) {
        return false;
    }
    const std::filesystem::path fsPath(Utf8ToWide(filePath));
    std::ofstream out(fsPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    uint8_t hdr[18] = {};
    hdr[2] = 2; // Uncompressed true-color
    hdr[12] = static_cast<uint8_t>(w & 0xFF);
    hdr[13] = static_cast<uint8_t>((w >> 8) & 0xFF);
    hdr[14] = static_cast<uint8_t>(h & 0xFF);
    hdr[15] = static_cast<uint8_t>((h >> 8) & 0xFF);
    hdr[16] = 32;   // 32-bit BGRA
    hdr[17] = 0x28; // Top-left origin + 8 alpha bits
    out.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));

    std::vector<uint8_t> bgra(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
    for (size_t i = 0; i + 3 < bgra.size(); i += 4) {
        bgra[i + 0] = topDownRgba[i + 2];
        bgra[i + 1] = topDownRgba[i + 1];
        bgra[i + 2] = topDownRgba[i + 0];
        bgra[i + 3] = topDownRgba[i + 3];
    }
    out.write(reinterpret_cast<const char*>(bgra.data()), static_cast<std::streamsize>(bgra.size()));
    return out.good();
}

uint32_t TextureManager::CreateOrUpdateDynamicRgbaTexture(
    uint32_t& inOutTexId,
    int w,
    int h,
    const std::vector<uint8_t>& topDownRgba,
    const std::string& displayName
) {
    if (w <= 0 || h <= 0 || topDownRgba.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 4u) {
        return 0;
    }
    // Flip vertically for OpenGL UV (0,0) = bottom-left
    std::vector<uint8_t> glRgba(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
    const size_t rowBytes = static_cast<size_t>(w) * 4u;
    for (int y = 0; y < h; ++y) {
        const size_t srcRow = static_cast<size_t>(h - 1 - y) * rowBytes;
        const size_t dstRow = static_cast<size_t>(y) * rowBytes;
        std::memcpy(glRgba.data() + dstRow, topDownRgba.data() + srcRow, rowBytes);
    }

    auto existing = (inOutTexId != 0) ? textures_.find(inOutTexId) : textures_.end();
    if (existing != textures_.end() && existing->second.glTex != 0 &&
        existing->second.width == w && existing->second.height == h) {
        glBindTexture(GL_TEXTURE_2D, existing->second.glTex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, glRgba.data());
        glGenerateMipmap(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, 0);
        existing->second.rgba8Pixels = std::move(glRgba);
        return existing->second.id;
    }

    LoadedTexture entry;
    entry.id = (inOutTexId != 0) ? inOutTexId : (nextId_++);
    entry.width = w;
    entry.height = h;
    entry.isHdri = false;
    entry.hasAlphaTransparency = false;
    entry.displayName = displayName;
    entry.rgba8Pixels = std::move(glRgba);
    return InsertPackedTexture(std::move(entry));
}

} // namespace oge
