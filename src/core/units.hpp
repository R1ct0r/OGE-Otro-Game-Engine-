#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>

namespace oge::metric {

// OGE operates strictly in the International Metric System (SI):
// 1.0 world unit = 1.0 meter (m), time = seconds (s), mass = kilograms (kg).
inline constexpr uint32_t kMetricUnitSystemId = 1;
inline constexpr float kMetersPerUnit = 1.0f;
inline constexpr float kStandardGravityMps2 = 9.81f;

// Safe JoltPhysics solver bounds in meters to prevent tunneling or degenerate colliders.
inline constexpr float kMinBodyExtentMeters = 0.05f;
inline constexpr float kMaxBodyExtentMeters = 500.0f;
inline constexpr float kDefaultConvexRadiusMeters = 0.02f;
inline constexpr float kMinMassKg = 0.05f;
inline constexpr float kMaxMassKg = 100000.0f;

constexpr float MillimetersToMeters(float mm) { return mm * 0.001f; }
constexpr float CentimetersToMeters(float cm) { return cm * 0.01f; }
constexpr float KilometersToMeters(float km) { return km * 1000.0f; }
constexpr float MetersToCentimeters(float m) { return m * 100.0f; }

inline float ClampExtentMeters(float extent) {
    if (!std::isfinite(extent)) {
        return kMinBodyExtentMeters;
    }
    return std::clamp(extent, kMinBodyExtentMeters, kMaxBodyExtentMeters);
}

inline glm::vec3 SanitizeBoxHalfExtents(const glm::vec3& halfExtents) {
    return glm::vec3(
        ClampExtentMeters(halfExtents.x),
        ClampExtentMeters(halfExtents.y),
        ClampExtentMeters(halfExtents.z)
    );
}

inline float SanitizeRadius(float radius) {
    return ClampExtentMeters(radius);
}

inline float SanitizeMassKg(float massKg) {
    if (!std::isfinite(massKg)) {
        return 1.0f;
    }
    return std::clamp(massKg, kMinMassKg, kMaxMassKg);
}

inline float SanitizeFriction(float friction) {
    if (!std::isfinite(friction)) {
        return 0.5f;
    }
    return std::clamp(friction, 0.0f, 2.0f);
}

inline float SanitizeRestitution(float restitution) {
    if (!std::isfinite(restitution)) {
        return 0.0f;
    }
    return std::clamp(restitution, 0.0f, 1.0f);
}

} // namespace oge::metric
