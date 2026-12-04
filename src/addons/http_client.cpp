#include "addons/http_client.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#endif

namespace oge {

const char* AddonHttpUserAgent() {
    return "OGE-AddonLibrary/1.0 (OGE game engine; asset library addon)";
}

#ifdef _WIN32

namespace {

std::wstring Widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

struct HInternet {
    HINTERNET h = nullptr;
    explicit HInternet(HINTERNET v) : h(v) {}
    ~HInternet() { if (h) WinHttpCloseHandle(h); }
    HInternet(const HInternet&) = delete;
    HInternet& operator=(const HInternet&) = delete;
};

HINTERNET SharedSession() {
    // One session for the whole process (WinHTTP sessions are thread safe).
    static HINTERNET session = [] {
        const std::wstring ua = Widen(AddonHttpUserAgent());
        HINTERNET s = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                  WINHTTP_NO_PROXY_BYPASS, 0);
        if (!s) {
            // Windows 7/8 do not know AUTOMATIC_PROXY
            s = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
        }
        if (s) {
            DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
            protocols |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
            if (!WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
                protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
                WinHttpSetOption(s, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
            }
        }
        return s;
    }();
    return session;
}

std::string NetError(DWORD code) {
    switch (code) {
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
    case ERROR_WINHTTP_CANNOT_CONNECT:
        return "Sin conexion a internet (no se pudo contactar al servidor).";
    case ERROR_WINHTTP_TIMEOUT:
        return "El servidor tardo demasiado en responder.";
    case ERROR_WINHTTP_SECURE_FAILURE:
        return "No se pudo establecer una conexion segura (HTTPS).";
    case ERROR_WINHTTP_OPERATION_CANCELLED:
        return "Descarga cancelada.";
    default:
        return "Error de red (codigo " + std::to_string(code) + ").";
    }
}

} // namespace

HttpResponse HttpGet(const std::string& url, const HttpProgressFn& progress, int timeoutMs, const std::atomic<bool>* cancel) {
    HttpResponse r;
    HINTERNET session = SharedSession();
    if (!session) {
        r.error = "No se pudo iniciar el cliente de red de Windows.";
        return r;
    }

    std::wstring wurl = Widen(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {};
    wchar_t path[4096] = {};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 255;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 4095;
    wchar_t extra[2048] = {}; // Query string ("?t=textures"), appended to the path below
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = 2047;
    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        r.error = "Direccion web invalida.";
        return r;
    }
    const std::wstring fullPath = std::wstring(path) + extra;
    const bool https = (uc.nScheme == INTERNET_SCHEME_HTTPS);

    HInternet connect(WinHttpConnect(session, host, uc.nPort, 0));
    if (!connect.h) {
        r.error = NetError(GetLastError());
        return r;
    }
    HInternet request(WinHttpOpenRequest(connect.h, L"GET", fullPath.c_str(), nullptr, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0));
    if (!request.h) {
        r.error = NetError(GetLastError());
        return r;
    }
    WinHttpSetTimeouts(request.h, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
#ifdef WINHTTP_OPTION_DECOMPRESSION
    DWORD decompress = WINHTTP_DECOMPRESSION_FLAG_ALL;
    WinHttpSetOption(request.h, WINHTTP_OPTION_DECOMPRESSION, &decompress, sizeof(decompress));
#endif

    if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr)) {
        r.error = NetError(GetLastError());
        return r;
    }

    DWORD status = 0;
    DWORD sz = sizeof(status);
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &sz, WINHTTP_NO_HEADER_INDEX);
    r.status = static_cast<int>(status);

    uint64_t total = 0;
    {
        wchar_t lenBuf[32] = {};
        DWORD lenSz = sizeof(lenBuf);
        if (WinHttpQueryHeaders(request.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lenBuf, &lenSz,
                                WINHTTP_NO_HEADER_INDEX)) {
            total = _wcstoui64(lenBuf, nullptr, 10);
        }
    }
    if (total > 0 && total < (512ull << 20)) r.body.reserve(static_cast<size_t>(total));

    std::vector<uint8_t> chunk(64 * 1024);
    while (true) {
        if (cancel && cancel->load()) {
            r.error = "Descarga cancelada.";
            return r;
        }
        DWORD read = 0;
        if (!WinHttpReadData(request.h, chunk.data(), static_cast<DWORD>(chunk.size()), &read)) {
            r.error = NetError(GetLastError());
            return r;
        }
        if (read == 0) break;
        r.body.insert(r.body.end(), chunk.begin(), chunk.begin() + read);
        if (r.body.size() > (1024ull << 20)) {
            r.error = "La descarga es demasiado grande.";
            return r;
        }
        if (progress && !progress(r.body.size(), total)) {
            r.error = "Descarga cancelada.";
            return r;
        }
    }
    if (r.status < 200 || r.status >= 300) {
        r.error = "El servidor respondio con el codigo " + std::to_string(r.status) + ".";
    }
    return r;
}

#else

HttpResponse HttpGet(const std::string&, const HttpProgressFn&, int, const std::atomic<bool>*) {
    HttpResponse r;
    r.error = "Las descargas solo estan disponibles en Windows.";
    return r;
}

#endif

} // namespace oge
