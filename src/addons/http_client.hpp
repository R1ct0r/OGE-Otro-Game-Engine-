#pragma once

// Tiny HTTPS GET client for addons (WinHTTP on Windows; follows redirects, gzip aware).
// Safe to call from worker threads.

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace oge {

struct HttpResponse {
    int status = 0;                 // HTTP status (0 = network error)
    std::vector<uint8_t> body;
    std::string error;              // Human readable (Spanish) when the request failed
    bool Ok() const { return status >= 200 && status < 300 && error.empty(); }
};

// progress(received, total) — total is 0 when the server does not tell. Return false to cancel.
using HttpProgressFn = std::function<bool(uint64_t received, uint64_t total)>;

HttpResponse HttpGet(
    const std::string& url,
    const HttpProgressFn& progress = {},
    int timeoutMs = 25000,
    const std::atomic<bool>* cancel = nullptr
);

// Generic client name sent to web APIs (no personal data).
const char* AddonHttpUserAgent();

} // namespace oge
