#pragma once

// OGE addons: a .zip with an "oge_addon.json" manifest (at its root or inside one top folder).
// Installing = dropping the .zip on the 3D view: it is validated, extracted to <OGE>/addons/<id>/
// and stays active from then on (every installed addon is loaded when OGE starts).
//
// Addons are data, never executable code: the manifest names a "kind" that OGE implements
// natively (first one: "asset_library" with provider "polyhaven"). Unknown kinds are kept
// installed but reported as not supported by this OGE version.

#include "addons/json_lite.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace oge {

constexpr const char* kAddonManifestName = "oge_addon.json";

struct InstalledAddon {
    std::string id;
    std::string name;
    std::string version;
    std::string kind;
    std::string provider;
    std::string description;
    std::filesystem::path dir;
    JsonValue manifest;
    bool supported = false;
};

struct AddonInstallResult {
    bool ok = false;
    bool upgraded = false;   // Replaced an older install of the same id
    std::string addonId;
    std::string message;     // Spanish, shown in the status bar
};

class AddonManager {
public:
    // Folder that holds installed addons (default: <OGE project root>/addons).
    void SetRoot(const std::filesystem::path& root) { root_ = root; }
    const std::filesystem::path& Root() const { return root_; }

    // Reads every <root>/<id>/oge_addon.json. Returns how many addons are loaded.
    int Scan();
    AddonInstallResult InstallFromZip(const std::string& zipPathUtf8);

    const std::vector<InstalledAddon>& Addons() const { return addons_; }
    const InstalledAddon* Find(const std::string& id) const;
    const InstalledAddon* FindByKind(const std::string& kind, const std::string& provider) const;

    // Incremented on every successful install / scan change, so users of an addon can reload.
    int Generation() const { return generation_; }

    static bool IsValidAddonId(const std::string& id);
    static bool IsSupportedKind(const std::string& kind, const std::string& provider);

private:
    bool ReadManifest(const std::filesystem::path& dir, InstalledAddon& out, std::string* err) const;

    std::filesystem::path root_;
    std::vector<InstalledAddon> addons_;
    int generation_ = 0;
};

} // namespace oge
