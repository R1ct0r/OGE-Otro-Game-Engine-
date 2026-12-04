#pragma once

// PolyHaven asset library addon ("asset_library" / "polyhaven").
//  * Catalogs (textures / HDRIs) come from api.polyhaven.com, cached on disk for 24 h
//    (an old cache is used when there is no internet).
//  * Thumbnails are downloaded and decoded by worker threads, uploaded to the GPU on the
//    main thread a few per frame, and cached on disk.
//  * Applying an asset downloads ONLY what OGE's Base node uses (Color, Rugosidad, Normal and
//    Alpha when the texture has one) at 1k, or the 1k .hdr of an HDRI, into the addon cache.
//    The editor then copies the files into the project's "textures_<proyecto>" folder.

#include "addons/addon_manager.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace oge {

enum class PhKind : int { Textures = 0, Hdris = 1 };
enum class PhCatalogState { Idle, Loading, Ready, Failed };
enum class PhMapRole { Color = 0, Alpha = 1, Roughness = 2, Normal = 3, Hdri = 4 };

struct PhAsset {
    std::string id;
    std::string name;
    std::vector<std::string> categories;
    std::string searchKey;  // lowercase name + id + tags
    int downloads = 0;
};

struct PhCategory {
    std::string key;    // PolyHaven key ("all" = every asset)
    std::string label;  // Spanish label from the addon manifest
    int count = 0;
};

struct PhFile {
    PhMapRole role = PhMapRole::Color;
    std::string path;  // UTF-8, inside the addon cache
};

// Where the editor should put the result (opaque to the library).
struct PhApplyTarget {
    uint32_t materialId = 0;
    bool environment = false;
    uint32_t baseNodeId = 0;   // 0 = choose automatically
    float canvasX = 0.0f;
    float canvasY = 0.0f;
    bool hasCanvasPos = false;
};

struct PhFinished {
    PhKind kind = PhKind::Textures;
    std::string assetId;
    std::string assetName;
    PhApplyTarget target;
    bool ok = false;
    std::string error;
    std::vector<PhFile> files;
};

struct PhPendingView {
    PhKind kind = PhKind::Textures;
    std::string assetId;
    std::string assetName;
    PhApplyTarget target;
    float progress = 0.0f;  // 0..1
};

const char* PhMapRoleLabel(PhMapRole role);

class PolyHavenLibrary {
public:
    explicit PolyHavenLibrary(const InstalledAddon& addon, int workerThreads = 4);
    ~PolyHavenLibrary();
    PolyHavenLibrary(const PolyHavenLibrary&) = delete;
    PolyHavenLibrary& operator=(const PolyHavenLibrary&) = delete;

    // Stops the workers and frees GPU thumbnails (call while the GL context is alive).
    void Shutdown();
    // Main thread, once per frame: publishes finished catalogs and uploads thumbnails.
    void Update(int maxThumbUploads = 10);

    const std::string& AddonName() const { return addonName_; }
    const std::filesystem::path& CacheDir() const { return cacheDir_; }
    bool IsInCache(const std::filesystem::path& p) const;

    // ----- Catalog (main thread) -----
    void EnsureCatalog(PhKind kind);           // Starts loading once
    void RetryCatalog(PhKind kind);
    PhCatalogState CatalogState(PhKind kind) const;
    std::string CatalogError(PhKind kind) const;
    bool CatalogIsStale(PhKind kind) const;    // Shown from an old cache (offline)
    const std::vector<PhCategory>& Categories(PhKind kind) const { return data_[Idx(kind)].categories; }
    const std::vector<PhAsset>& Assets(PhKind kind) const { return data_[Idx(kind)].assets; }
    bool AssetHasCategory(const PhAsset& a, const std::string& categoryKey) const;
    // Spanish label of a PolyHaven category key (from the addon manifest)
    std::string CategoryLabel(const std::string& key) const { return CategoryLabelFor(key); }

    // GL texture of the asset thumbnail, 0 while not loaded yet (requests it).
    unsigned int Thumbnail(PhKind kind, const std::string& assetId);
    bool IsDownloaded(PhKind kind, const std::string& assetId) const;

    // ----- Downloads -----
    void RequestApply(PhKind kind, const std::string& assetId, const std::string& assetName, const PhApplyTarget& target);
    std::vector<PhPendingView> Pending() const;
    float PendingProgress(PhKind kind, const std::string& assetId) const;  // -1 when not downloading
    std::vector<PhFinished> TakeFinished();

    // ----- Blocking helpers (self-tests / tools) -----
    bool LoadCatalogBlocking(PhKind kind, std::string* outError = nullptr);
    bool DownloadBlocking(PhKind kind, const std::string& assetId, std::vector<PhFile>& outFiles, std::string* outError = nullptr);

private:
    struct CatalogData {
        std::vector<PhCategory> categories;
        std::vector<PhAsset> assets;
    };
    struct PendingJob {
        PhKind kind = PhKind::Textures;
        std::string assetId;
        std::string assetName;
        PhApplyTarget target;
        std::atomic<float> progress{0.0f};
    };
    struct ThumbResult {
        PhKind kind = PhKind::Textures;
        std::string assetId;
        int w = 0;
        int h = 0;
        std::vector<uint8_t> rgba;
        bool ok = false;
    };
    enum class ThumbState : uint8_t { Queued, Ready, Failed };
    struct ThumbSlot {
        ThumbState state = ThumbState::Queued;
        unsigned int glTex = 0;
        int lastWantedFrame = 0;
    };
    struct Task {
        enum class Type { Catalog, Download, Thumb } type = Type::Thumb;
        PhKind kind = PhKind::Textures;
        std::string assetId;
        std::shared_ptr<PendingJob> job;
    };

    static int Idx(PhKind k) { return static_cast<int>(k); }
    static std::string ThumbKey(PhKind k, const std::string& id) { return std::to_string(Idx(k)) + ":" + id; }

    void WorkerLoop();
    void RunCatalogTask(PhKind kind);
    void RunThumbTask(PhKind kind, const std::string& assetId);
    void RunDownloadTask(const std::shared_ptr<PendingJob>& job);
    bool FetchCatalog(PhKind kind, CatalogData& out, bool& outStale, std::string& err);
    bool BuildCatalog(PhKind kind, const std::string& json, CatalogData& out, std::string& err) const;
    bool DownloadAsset(PhKind kind, const std::string& assetId, std::vector<PhFile>& outFiles, std::string& err,
                       std::atomic<float>* progress);
    std::string CategoryLabelFor(const std::string& key) const;
    std::vector<std::string> MapKeysFor(const char* roleKey, std::initializer_list<const char*> fallback) const;
    std::string ThumbUrl(PhKind kind, const std::string& id) const;
    std::filesystem::path AssetDir(PhKind kind, const std::string& id) const;
    void Enqueue(Task t, bool front);

    // Config from the manifest
    std::string addonName_;
    std::string apiUrl_ = "https://api.polyhaven.com";
    std::string thumbUrl_ = "https://cdn.polyhaven.com/asset_img/thumbs/{id}.png?width={w}&height={h}&format=jpg";
    std::string textureRes_ = "1k";
    std::string hdriRes_ = "1k";
    JsonValue manifest_;
    std::filesystem::path cacheDir_;

    // Main-thread data
    CatalogData data_[2];
    PhCatalogState catalogState_[2] = {PhCatalogState::Idle, PhCatalogState::Idle};
    std::string catalogError_[2];
    bool catalogStale_[2] = {false, false};
    std::unordered_map<std::string, ThumbSlot> thumbs_;
    std::unordered_set<std::string> downloaded_[2];
    int frame_ = 0;

    // Shared with workers
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Task> highQueue_;   // catalogs + downloads (FIFO)
    std::deque<Task> thumbQueue_;  // thumbnails (newest first)
    std::vector<std::thread> workers_;
    bool stop_ = false;
    bool catalogReady_[2] = {false, false};
    CatalogData catalogResult_[2];
    std::string catalogResultError_[2];
    bool catalogResultStale_[2] = {false, false};
    bool catalogResultOk_[2] = {false, false};
    std::vector<ThumbResult> thumbResults_;
    std::vector<std::shared_ptr<PendingJob>> pending_;
    std::vector<PhFinished> finished_;
};

} // namespace oge
