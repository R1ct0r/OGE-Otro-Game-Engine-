#include "addons/addon_manager.hpp"

#include "addons/zip_archive.hpp"
#include "core/paths.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <system_error>

namespace oge {

namespace fs = std::filesystem;

namespace {

fs::path U8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

bool ReadTextFile(const fs::path& p, std::string& out) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

} // namespace

bool AddonManager::IsValidAddonId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return id != "cache" && id[0] != '-' && id[0] != '_';
}

bool AddonManager::IsSupportedKind(const std::string& kind, const std::string& provider) {
    return (kind == "asset_library" && provider == "polyhaven") || (kind == "material_converter" && provider == "blender_nodes");
}

bool AddonManager::ReadManifest(const fs::path& dir, InstalledAddon& out, std::string* err) const {
    std::string text;
    if (!ReadTextFile(dir / kAddonManifestName, text)) {
        if (err) *err = "Falta oge_addon.json.";
        return false;
    }
    JsonValue m;
    if (!ParseJson(text, m, err) || !m.IsObject()) {
        if (err && err->empty()) *err = "oge_addon.json no es un objeto JSON.";
        return false;
    }
    out = InstalledAddon{};
    out.id = m.GetString("id");
    out.name = m.GetString("name", out.id);
    out.version = m.GetString("version", "1.0.0");
    out.kind = m.GetString("kind");
    out.provider = m.GetString("provider");
    out.description = m.GetString("description");
    out.dir = dir;
    out.manifest = std::move(m);
    out.supported = IsSupportedKind(out.kind, out.provider);
    if (!IsValidAddonId(out.id)) {
        if (err) *err = "El 'id' del addon no es valido (usa minusculas, numeros, '_' o '-').";
        return false;
    }
    return true;
}

int AddonManager::Scan() {
    addons_.clear();
    std::error_code ec;
    if (root_.empty() || !fs::is_directory(root_, ec)) {
        ++generation_;
        return 0;
    }
    for (const auto& entry : fs::directory_iterator(root_, ec)) {
        if (!entry.is_directory(ec)) continue;
        const std::string folder = PathToUtf8(entry.path().filename());
        if (folder.empty() || folder[0] == '.' || folder.find(".installing") != std::string::npos) continue;
        InstalledAddon a;
        std::string err;
        if (ReadManifest(entry.path(), a, &err) && a.id == folder) {
            addons_.push_back(std::move(a));
        }
    }
    std::sort(addons_.begin(), addons_.end(), [](const InstalledAddon& a, const InstalledAddon& b) { return a.id < b.id; });
    ++generation_;
    return static_cast<int>(addons_.size());
}

const InstalledAddon* AddonManager::Find(const std::string& id) const {
    for (const auto& a : addons_) {
        if (a.id == id) return &a;
    }
    return nullptr;
}

const InstalledAddon* AddonManager::FindByKind(const std::string& kind, const std::string& provider) const {
    for (const auto& a : addons_) {
        if (a.supported && a.kind == kind && a.provider == provider) return &a;
    }
    return nullptr;
}

AddonInstallResult AddonManager::InstallFromZip(const std::string& zipPathUtf8) {
    AddonInstallResult res;
    const std::string fileName = PathToUtf8(U8(zipPathUtf8).filename());

    ZipArchive zip;
    std::string err;
    if (!zip.Open(zipPathUtf8, &err)) {
        res.message = "Addon '" + fileName + "': " + err;
        return res;
    }

    // Manifest at the root, or inside exactly one top-level folder ("mi_addon/oge_addon.json")
    std::string prefix;
    const ZipEntry* manifestEntry = zip.Find(kAddonManifestName);
    if (!manifestEntry) {
        for (const auto& e : zip.Entries()) {
            const size_t slash = e.name.find('/');
            if (slash != std::string::npos && e.name.substr(slash + 1) == kAddonManifestName) {
                if (manifestEntry) { manifestEntry = nullptr; break; } // ambiguous
                manifestEntry = &e;
                prefix = e.name.substr(0, slash + 1);
            }
        }
    }
    if (!manifestEntry) {
        res.message = "'" + fileName + "' no es un addon de OGE (falta oge_addon.json).";
        return res;
    }

    std::vector<uint8_t> manifestBytes;
    if (!zip.Extract(*manifestEntry, manifestBytes, &err)) {
        res.message = "Addon '" + fileName + "': " + err;
        return res;
    }
    JsonValue manifest;
    if (!ParseJson(std::string(manifestBytes.begin(), manifestBytes.end()), manifest, &err) || !manifest.IsObject()) {
        res.message = "Addon '" + fileName + "': oge_addon.json no es valido. " + err;
        return res;
    }
    const std::string id = manifest.GetString("id");
    if (!IsValidAddonId(id)) {
        res.message = "Addon '" + fileName + "': el 'id' no es valido (usa minusculas, numeros, '_' o '-').";
        return res;
    }
    res.addonId = id;

    // Validate every path before writing anything
    uint64_t totalBytes = 0;
    for (const auto& e : zip.Entries()) {
        if (!prefix.empty() && e.name.rfind(prefix, 0) != 0) continue;
        const std::string rel = e.name.substr(prefix.size());
        if (rel.empty()) continue;
        if (!IsSafeZipEntryName(rel)) {
            res.message = "Addon '" + fileName + "': contiene una ruta no permitida (" + e.name + ").";
            return res;
        }
        if (rel.rfind("cache/", 0) == 0) continue; // never shipped, always local
        totalBytes += e.uncompressedSize;
    }
    if (totalBytes > (1024ull << 20)) {
        res.message = "Addon '" + fileName + "': es demasiado grande (mas de 1 GB).";
        return res;
    }

    std::error_code ec;
    if (root_.empty()) {
        res.message = "No se encontro la carpeta de addons de OGE.";
        return res;
    }
    fs::create_directories(root_, ec);
    const fs::path finalDir = root_ / U8(id);
    const fs::path stagingDir = root_ / U8(id + ".installing");
    fs::remove_all(stagingDir, ec);
    fs::create_directories(stagingDir, ec);
    if (ec) {
        res.message = "No se pudo crear la carpeta del addon en " + PathToUtf8(root_) + ".";
        return res;
    }

    for (const auto& e : zip.Entries()) {
        if (!prefix.empty() && e.name.rfind(prefix, 0) != 0) continue;
        const std::string rel = e.name.substr(prefix.size());
        if (rel.empty() || rel.rfind("cache/", 0) == 0) continue;
        const fs::path dst = stagingDir / U8(rel);
        if (e.isDirectory) {
            fs::create_directories(dst, ec);
            continue;
        }
        fs::create_directories(dst.parent_path(), ec);
        std::vector<uint8_t> bytes;
        if (!zip.Extract(e, bytes, &err)) {
            fs::remove_all(stagingDir, ec);
            res.message = "Addon '" + fileName + "': " + err;
            return res;
        }
        std::ofstream out(dst, std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!out) {
            fs::remove_all(stagingDir, ec);
            res.message = "Addon '" + fileName + "': no se pudo escribir " + rel + ".";
            return res;
        }
    }

    InstalledAddon check;
    if (!ReadManifest(stagingDir, check, &err)) {
        fs::remove_all(stagingDir, ec);
        res.message = "Addon '" + fileName + "': " + err;
        return res;
    }

    // Upgrade: keep the previous install's local cache (downloads, thumbnails)
    if (fs::exists(finalDir, ec)) {
        res.upgraded = true;
        const fs::path oldCache = finalDir / "cache";
        if (fs::is_directory(oldCache, ec)) {
            fs::rename(oldCache, stagingDir / "cache", ec);
            ec.clear();
        }
        fs::remove_all(finalDir, ec);
        if (ec) {
            res.message = "No se pudo reemplazar la version anterior del addon (cierra programas que usen sus archivos).";
            fs::remove_all(stagingDir, ec);
            return res;
        }
    }
    fs::rename(stagingDir, finalDir, ec);
    if (ec) {
        res.message = "No se pudo terminar la instalacion del addon.";
        fs::remove_all(stagingDir, ec);
        return res;
    }

    Scan();
    const InstalledAddon* a = Find(id);
    res.ok = (a != nullptr);
    if (!res.ok) {
        res.message = "El addon se copio pero no se pudo cargar.";
    } else if (!a->supported) {
        res.message = "Addon '" + a->name + "' instalado, pero esta version de OGE no conoce su tipo (" + a->kind + ").";
    } else {
        res.message = std::string(res.upgraded ? "Addon actualizado: " : "Addon instalado y activo: ") +
                      a->name + " " + a->version;
    }
    return res;
}

} // namespace oge
