#include "addons/zip_archive.hpp"

#include <stb_image.h>

#include <array>
#include <filesystem>
#include <fstream>

namespace oge {

namespace {

constexpr uint32_t kSigLocal = 0x04034b50;
constexpr uint32_t kSigCentral = 0x02014b50;
constexpr uint32_t kSigEnd = 0x06054b50;
constexpr uint64_t kMaxEntryBytes = 512ull * 1024ull * 1024ull; // Zip-bomb guard

uint16_t Rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t Rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
void Wr16(std::vector<uint8_t>& o, uint16_t v) { o.push_back(static_cast<uint8_t>(v)); o.push_back(static_cast<uint8_t>(v >> 8)); }
void Wr32(std::vector<uint8_t>& o, uint32_t v) {
    for (int i = 0; i < 4; ++i) o.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

bool Fail(std::string* err, const char* msg) {
    if (err) *err = msg;
    return false;
}

const std::array<uint32_t, 256>& CrcTable() {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            t[i] = c;
        }
        return t;
    }();
    return table;
}

} // namespace

uint32_t Crc32(const uint8_t* data, size_t size, uint32_t crc) {
    const auto& t = CrcTable();
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) crc = t[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return ~crc;
}

bool IsSafeZipEntryName(const std::string& name) {
    if (name.empty() || name.size() > 512) return false;
    if (name[0] == '/' || name[0] == '\\') return false;
    if (name.find(':') != std::string::npos) return false; // Drive letters / ADS
    if (name.find('\\') != std::string::npos) return false;
    size_t start = 0;
    while (start <= name.size()) {
        const size_t slash = name.find('/', start);
        const std::string part = name.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (part == "..") return false;
        if (part == "." ) return false;
        if (slash == std::string::npos) break;
        start = slash + 1;
    }
    for (unsigned char c : name) {
        if (c < 0x20) return false;
    }
    return true;
}

bool ZipArchive::Open(const std::string& pathUtf8, std::string* outError) {
    const std::filesystem::path p(std::u8string(pathUtf8.begin(), pathUtf8.end()));
    std::ifstream in(p, std::ios::binary | std::ios::ate);
    if (!in) return Fail(outError, "No se pudo abrir el archivo .zip.");
    const std::streamoff size = in.tellg();
    if (size <= 0 || size > static_cast<std::streamoff>(1024ll * 1024ll * 1024ll)) {
        return Fail(outError, "El archivo .zip esta vacio o es demasiado grande.");
    }
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(bytes.data()), size);
    if (!in) return Fail(outError, "No se pudo leer el archivo .zip.");
    return OpenMemory(std::move(bytes), outError);
}

bool ZipArchive::OpenMemory(std::vector<uint8_t> bytes, std::string* outError) {
    data_ = std::move(bytes);
    entries_.clear();
    const size_t n = data_.size();
    if (n < 22) return Fail(outError, "No es un archivo .zip valido.");

    // End of central directory: last 22 bytes + up to 64 KB of comment
    size_t eocd = std::string::npos;
    const size_t lowest = (n > 22 + 65535) ? n - 22 - 65535 : 0;
    for (size_t i = n - 22 + 1; i-- > lowest;) {
        if (Rd32(&data_[i]) == kSigEnd) { eocd = i; break; }
    }
    if (eocd == std::string::npos) return Fail(outError, "No es un archivo .zip valido.");

    const uint16_t count = Rd16(&data_[eocd + 10]);
    const uint32_t cdSize = Rd32(&data_[eocd + 12]);
    const uint32_t cdOffset = Rd32(&data_[eocd + 16]);
    if (count == 0xFFFF || cdOffset == 0xFFFFFFFFu) return Fail(outError, "Los .zip de formato ZIP64 no estan soportados.");
    if (static_cast<uint64_t>(cdOffset) + cdSize > eocd) return Fail(outError, "El .zip esta danado (directorio central).");

    size_t pos = cdOffset;
    for (uint16_t i = 0; i < count; ++i) {
        if (pos + 46 > n || Rd32(&data_[pos]) != kSigCentral) return Fail(outError, "El .zip esta danado (entrada).");
        ZipEntry e;
        const uint16_t flags = Rd16(&data_[pos + 8]);
        e.method = Rd16(&data_[pos + 10]);
        e.crc32 = Rd32(&data_[pos + 16]);
        e.compressedSize = Rd32(&data_[pos + 20]);
        e.uncompressedSize = Rd32(&data_[pos + 24]);
        const uint16_t nameLen = Rd16(&data_[pos + 28]);
        const uint16_t extraLen = Rd16(&data_[pos + 30]);
        const uint16_t commentLen = Rd16(&data_[pos + 32]);
        e.localHeaderOffset = Rd32(&data_[pos + 42]);
        if (pos + 46 + nameLen > n) return Fail(outError, "El .zip esta danado (nombre).");
        e.name.assign(reinterpret_cast<const char*>(&data_[pos + 46]), nameLen);
        for (char& c : e.name) {
            if (c == '\\') c = '/'; // Some Windows tools store backslashes
        }
        e.isDirectory = !e.name.empty() && e.name.back() == '/';
        if (flags & 0x1u) return Fail(outError, "Los .zip con contrasena no estan soportados.");
        if (e.compressedSize == 0xFFFFFFFFu || e.uncompressedSize == 0xFFFFFFFFu) {
            return Fail(outError, "Los .zip de formato ZIP64 no estan soportados.");
        }
        entries_.push_back(std::move(e));
        pos += 46ull + nameLen + extraLen + commentLen;
    }
    return true;
}

const ZipEntry* ZipArchive::Find(const std::string& name) const {
    for (const auto& e : entries_) {
        if (e.name == name) return &e;
    }
    return nullptr;
}

bool ZipArchive::Extract(const ZipEntry& e, std::vector<uint8_t>& out, std::string* outError) const {
    out.clear();
    if (e.isDirectory) return true;
    if (e.uncompressedSize > kMaxEntryBytes) return Fail(outError, "Un archivo dentro del .zip es demasiado grande.");
    const size_t n = data_.size();
    const size_t lh = e.localHeaderOffset;
    if (lh + 30 > n || Rd32(&data_[lh]) != kSigLocal) return Fail(outError, "El .zip esta danado (cabecera local).");
    const size_t dataPos = lh + 30 + Rd16(&data_[lh + 26]) + Rd16(&data_[lh + 28]);
    if (dataPos + e.compressedSize > n) return Fail(outError, "El .zip esta danado (datos).");
    const uint8_t* src = data_.data() + dataPos;

    if (e.method == 0) {
        if (e.compressedSize != e.uncompressedSize) return Fail(outError, "El .zip esta danado (tamano).");
        out.assign(src, src + e.compressedSize);
    } else if (e.method == 8) {
        out.resize(e.uncompressedSize);
        if (e.uncompressedSize > 0) {
            const int got = stbi_zlib_decode_noheader_buffer(
                reinterpret_cast<char*>(out.data()), static_cast<int>(out.size()),
                reinterpret_cast<const char*>(src), static_cast<int>(e.compressedSize));
            if (got != static_cast<int>(e.uncompressedSize)) {
                out.clear();
                return Fail(outError, "No se pudo descomprimir un archivo del .zip.");
            }
        }
    } else {
        return Fail(outError, "El .zip usa un metodo de compresion no soportado (usa 'Deflate' o sin compresion).");
    }
    if (Crc32(out.data(), out.size()) != e.crc32) {
        out.clear();
        return Fail(outError, "El .zip esta danado (CRC incorrecto).");
    }
    return true;
}

std::vector<uint8_t> BuildStoredZip(const std::vector<ZipWriteItem>& items) {
    std::vector<uint8_t> out;
    std::vector<uint8_t> central;
    for (const auto& it : items) {
        const uint32_t offset = static_cast<uint32_t>(out.size());
        const uint32_t crc = Crc32(it.bytes.data(), it.bytes.size());
        const uint32_t size = static_cast<uint32_t>(it.bytes.size());
        const uint16_t nameLen = static_cast<uint16_t>(it.name.size());
        Wr32(out, kSigLocal);
        Wr16(out, 20); Wr16(out, 0x0800); Wr16(out, 0); Wr16(out, 0); Wr16(out, 0x21);
        Wr32(out, crc); Wr32(out, size); Wr32(out, size);
        Wr16(out, nameLen); Wr16(out, 0);
        out.insert(out.end(), it.name.begin(), it.name.end());
        out.insert(out.end(), it.bytes.begin(), it.bytes.end());

        Wr32(central, kSigCentral);
        Wr16(central, 20); Wr16(central, 20); Wr16(central, 0x0800); Wr16(central, 0); Wr16(central, 0); Wr16(central, 0x21);
        Wr32(central, crc); Wr32(central, size); Wr32(central, size);
        Wr16(central, nameLen); Wr16(central, 0); Wr16(central, 0); Wr16(central, 0); Wr16(central, 0);
        Wr32(central, 0); Wr32(central, offset);
        central.insert(central.end(), it.name.begin(), it.name.end());
    }
    const uint32_t cdOffset = static_cast<uint32_t>(out.size());
    out.insert(out.end(), central.begin(), central.end());
    Wr32(out, kSigEnd);
    Wr16(out, 0); Wr16(out, 0);
    Wr16(out, static_cast<uint16_t>(items.size())); Wr16(out, static_cast<uint16_t>(items.size()));
    Wr32(out, static_cast<uint32_t>(central.size())); Wr32(out, cdOffset);
    Wr16(out, 0);
    return out;
}

} // namespace oge
