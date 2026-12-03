#pragma once

// Small reporting helpers for OGE self-tests.
// A check whose input files are missing is reported as OMITIDA (skipped) instead of
// silently counting as passed, so "all OK" really means everything was exercised.

#include <iostream>
#include <string>
#include <vector>

namespace oge::test {

inline std::vector<std::string>& SkippedChecks() {
    static std::vector<std::string> skipped;
    return skipped;
}

inline void Skip(const std::string& check, const std::string& reason) {
    SkippedChecks().push_back(check + " (" + reason + ")");
    std::cout << "[OGE][OMITIDA] " << check << " -> " << reason << "\n";
}

inline void PrintSkipSummary() {
    const auto& skipped = SkippedChecks();
    if (skipped.empty()) {
        std::cout << "[OGE] Pruebas omitidas: 0\n";
        return;
    }
    std::cout << "[OGE] Pruebas omitidas: " << skipped.size()
              << " (no cuentan como aprobadas; faltan archivos de prueba)\n";
    for (const auto& s : skipped) std::cout << "  - " << s << "\n";
}

} // namespace oge::test
