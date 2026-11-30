#pragma once

#include "scene/scene.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace oge {

/// Serializes a Scene into OGE's binary .oge byte buffer (metric units + CRC32 integrity).
bool SerializeSceneToBytes(const Scene& scene, std::vector<uint8_t>& outBytes, std::string* outError = nullptr);

/// Deserializes and validates an OGE-exclusive binary .oge byte buffer.
bool DeserializeSceneFromBytes(
    const uint8_t* data,
    size_t size,
    const std::string& sourceLabel,
    Scene& outScene,
    std::string* outError = nullptr
);

/// Writes any payload into an OGE-exclusive .oge file envelope with header + CRC32.
bool WriteOgeEnvelopeFile(
    const std::string& filePath,
    uint32_t formatVersion,
    float gravityZ,
    uint32_t objectCount,
    const std::vector<uint8_t>& payload,
    std::string* outError = nullptr
);

/// Reads and validates an OGE-exclusive .oge file envelope, returning its version and payload.
bool ReadOgeEnvelopeFile(
    const std::string& filePath,
    uint32_t& outFormatVersion,
    std::vector<uint8_t>& outPayload,
    std::string* outError = nullptr
);

/// Saves a Scene into OGE's exclusive binary .oge format (metric units + CRC32 integrity).
bool SaveOgeScene(const std::string& filePath, const Scene& scene, std::string* outError = nullptr);

/// Loads and validates an OGE-exclusive .oge file. Rejects incompatible or corrupted files.
bool LoadOgeScene(const std::string& filePath, Scene& outScene, std::string* outError = nullptr);

} // namespace oge
