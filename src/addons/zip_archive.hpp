#pragma once

// Minimal, dependency-free ZIP support for OGE addons.
// Reading: stored (0) and deflate (8) entries, CRC-checked, ZIP64 rejected, size-limited.
// Writing: stored entries only (used by the self-tests and tooling).

#include <cstdint>
#include <string>
#include <vector>

namespace oge {

struct ZipEntry {
    std::string name;            // As stored in the archive ('/' separators)
    uint16_t method = 0;         // 0 = stored, 8 = deflate
    uint32_t crc32 = 0;
    uint32_t compressedSize = 0;
    uint32_t uncompressedSize = 0;
    uint32_t localHeaderOffset = 0;
    bool isDirectory = false;
};

class ZipArchive {
public:
    // Loads the whole archive into memory and reads its central directory.
    bool Open(const std::string& pathUtf8, std::string* outError = nullptr);
    bool OpenMemory(std::vector<uint8_t> bytes, std::string* outError = nullptr);

    const std::vector<ZipEntry>& Entries() const { return entries_; }
    const ZipEntry* Find(const std::string& name) const;
    // Decompresses one entry and verifies its CRC.
    bool Extract(const ZipEntry& entry, std::vector<uint8_t>& out, std::string* outError = nullptr) const;

private:
    std::vector<uint8_t> data_;
    std::vector<ZipEntry> entries_;
};

uint32_t Crc32(const uint8_t* data, size_t size, uint32_t crc = 0);

struct ZipWriteItem {
    std::string name;
    std::vector<uint8_t> bytes;
};
// Builds a ZIP (stored, no compression) in memory.
std::vector<uint8_t> BuildStoredZip(const std::vector<ZipWriteItem>& items);

// True for a relative, normalized entry name that cannot escape the extraction folder.
bool IsSafeZipEntryName(const std::string& name);

} // namespace oge
