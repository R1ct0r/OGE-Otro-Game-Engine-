#include "addons/polyhaven_library.hpp"

#include "addons/http_client.hpp"
#include "core/gl_loader.hpp"
#include "core/paths.hpp"

#include <stb_image.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>

namespace oge {

namespace fs = std::filesystem;

namespace {

constexpr int kThumbTexW = 128;
constexpr int kThumbTexH = 128;
constexpr int kThumbHdriW = 192;
constexpr int kThumbHdriH = 96;
constexpr size_t kMaxQueuedThumbs = 160;

fs::path U8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

bool ReadFile(const fs::path& p, std::string& out) {
    std::ifstream in(p, std::ios::binary);
    if (!in) return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

bool WriteFileAtomic(const fs::path& p, const uint8_t* data, size_t size) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const fs::path tmp = p.parent_path() / (p.filename().wstring() + L".part");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
        if (!out) return false;
    }
    fs::rename(tmp, p, ec);
    if (ec) {
        fs::remove(p, ec);
        ec.clear();
        fs::rename(tmp, p, ec);
    }
    return !ec;
}

std::string Lower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

std::string SafeFileName(const std::string& s) {
    std::string out;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '_' || c == '-' || c == '.';
        out.push_back(ok ? c : '_');
    }
    while (!out.empty() && out[0] == '.') out.erase(out.begin());
    return out.empty() ? std::string("archivo") : out;
}

bool IsSafeAssetId(const std::string& id) {
    if (id.empty() || id.size() > 120) return false;
    for (char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

// "1k" -> 1, "2k" -> 2, "8k" -> 8 ...
int ResolutionRank(const std::string& r) {
    return std::atoi(r.c_str());
}

std::string KindName(PhKind k) { return (k == PhKind::Textures) ? "textures" : "hdris"; }

} // namespace

const char* PhMapRoleLabel(PhMapRole role) {
    switch (role) {
    case PhMapRole::Color: return "Color";
    case PhMapRole::Alpha: return "Alpha";
    case PhMapRole::Roughness: return "Rugosidad";
    case PhMapRole::Normal: return "Normal";
    case PhMapRole::Hdri: return "HDRI";
    }
    return "Mapa";
}

PolyHavenLibrary::PolyHavenLibrary(const InstalledAddon& addon, int workerThreads) {
    addonName_ = addon.name;
    manifest_ = addon.manifest;
    apiUrl_ = manifest_.GetString("api_url", apiUrl_);
    while (!apiUrl_.empty() && apiUrl_.back() == '/') apiUrl_.pop_back();
    thumbUrl_ = manifest_.GetString("thumb_url", thumbUrl_);
    textureRes_ = manifest_.GetString("texture_resolution", textureRes_);
    hdriRes_ = manifest_.GetString("hdri_resolution", hdriRes_);
    cacheDir_ = addon.dir / "cache";

    // Assets downloaded in earlier sessions
    for (int k = 0; k < 2; ++k) {
        std::error_code ec;
        const fs::path dir = cacheDir_ / "files" / KindName(static_cast<PhKind>(k));
        if (!fs::is_directory(dir, ec)) continue;
        for (const auto& e : fs::directory_iterator(dir, ec)) {
            if (e.is_directory(ec) && fs::exists(e.path() / "files.json", ec)) {
                downloaded_[k].insert(PathToUtf8(e.path().filename()));
            }
        }
    }

    const int n = std::clamp(workerThreads, 1, 8);
    for (int i = 0; i < n; ++i) {
        workers_.emplace_back([this] { WorkerLoop(); });
    }
}

PolyHavenLibrary::~PolyHavenLibrary() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
    workers_.clear();
}

void PolyHavenLibrary::Shutdown() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
        highQueue_.clear();
        thumbQueue_.clear();
    }
    cv_.notify_all();
    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
    workers_.clear();
    for (auto& [key, slot] : thumbs_) {
        if (slot.glTex != 0) {
            GLuint t = slot.glTex;
            glDeleteTextures(1, &t);
            slot.glTex = 0;
        }
    }
    thumbs_.clear();
}

bool PolyHavenLibrary::IsInCache(const fs::path& p) const {
    std::error_code ec;
    const fs::path a = fs::weakly_canonical(p, ec);
    const fs::path b = fs::weakly_canonical(cacheDir_, ec);
    const std::wstring as = a.wstring();
    const std::wstring bs = b.wstring();
    if (bs.empty() || as.size() <= bs.size()) return false;
    return _wcsnicmp(as.c_str(), bs.c_str(), bs.size()) == 0;
}

// ----------------------------------------------------------------------------------------
// Worker side
// ----------------------------------------------------------------------------------------

void PolyHavenLibrary::Enqueue(Task t, bool front) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stop_) return;
        if (t.type == Task::Type::Thumb) {
            if (front) thumbQueue_.push_front(std::move(t));
            else thumbQueue_.push_back(std::move(t));
        } else {
            highQueue_.push_back(std::move(t));
        }
    }
    cv_.notify_one();
}

void PolyHavenLibrary::WorkerLoop() {
    stbi_set_flip_vertically_on_load_thread(0); // Thumbnails are drawn top-down by ImGui
    while (true) {
        Task task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [&] { return stop_ || !highQueue_.empty() || !thumbQueue_.empty(); });
            if (stop_) return;
            if (!highQueue_.empty()) {
                task = std::move(highQueue_.front());
                highQueue_.pop_front();
            } else {
                task = std::move(thumbQueue_.front());
                thumbQueue_.pop_front();
            }
        }
        switch (task.type) {
        case Task::Type::Catalog: RunCatalogTask(task.kind); break;
        case Task::Type::Thumb: RunThumbTask(task.kind, task.assetId); break;
        case Task::Type::Download: RunDownloadTask(task.job); break;
        }
    }
}

std::string PolyHavenLibrary::CategoryLabelFor(const std::string& key) const {
    if (key == "all") return "Todas";
    if (const JsonValue* labels = manifest_.Get("category_labels")) {
        const std::string l = labels->GetString(key);
        if (!l.empty()) return l;
    }
    std::string out = key;
    const std::string coll = "collection: ";
    if (out.rfind(coll, 0) == 0) {
        out = "Coleccion: " + out.substr(coll.size());
    }
    for (char& c : out) {
        if (c == '_' || c == '-') c = ' ';
    }
    if (!out.empty() && out[0] >= 'a' && out[0] <= 'z') out[0] = static_cast<char>(out[0] - 'a' + 'A');
    return out;
}

bool PolyHavenLibrary::BuildCatalog(PhKind kind, const std::string& json, CatalogData& out, std::string& err) const {
    JsonValue root;
    if (!ParseJson(json, root, &err) || !root.IsObject()) {
        if (err.empty()) err = "Respuesta inesperada del servidor.";
        return false;
    }
    out = CatalogData{};
    std::map<std::string, int> counts;
    out.assets.reserve(root.members.size());
    for (const auto& [id, v] : root.members) {
        if (!v.IsObject() || !IsSafeAssetId(id)) continue;
        PhAsset a;
        a.id = id;
        a.name = v.GetString("name", id);
        a.downloads = static_cast<int>(v.GetNumber("download_count", 0.0));
        std::string key = Lower(a.name) + " " + Lower(id);
        if (const JsonValue* cats = v.Get("categories"); cats && cats->IsArray()) {
            for (const auto& c : cats->items) {
                if (!c.IsString()) continue;
                a.categories.push_back(c.str);
                ++counts[c.str];
                key += " " + Lower(c.str);
            }
        }
        if (const JsonValue* tags = v.Get("tags"); tags && tags->IsArray()) {
            for (const auto& t : tags->items) {
                if (t.IsString()) key += " " + Lower(t.str);
            }
        }
        a.searchKey = std::move(key);
        out.assets.push_back(std::move(a));
    }
    if (out.assets.empty()) {
        err = "El catalogo de PolyHaven llego vacio.";
        return false;
    }
    std::sort(out.assets.begin(), out.assets.end(), [](const PhAsset& a, const PhAsset& b) {
        if (a.downloads != b.downloads) return a.downloads > b.downloads;
        return a.id < b.id;
    });

    out.categories.push_back({"all", CategoryLabelFor("all"), static_cast<int>(out.assets.size())});
    std::vector<PhCategory> normal;
    std::vector<PhCategory> collections;
    for (const auto& [k, c] : counts) {
        PhCategory cat{k, CategoryLabelFor(k), c};
        if (k.rfind("collection:", 0) == 0) collections.push_back(std::move(cat));
        else normal.push_back(std::move(cat));
    }
    auto byCount = [](const PhCategory& a, const PhCategory& b) {
        if (a.count != b.count) return a.count > b.count;
        return a.label < b.label;
    };
    std::sort(normal.begin(), normal.end(), byCount);
    std::sort(collections.begin(), collections.end(), byCount);
    out.categories.insert(out.categories.end(), normal.begin(), normal.end());
    out.categories.insert(out.categories.end(), collections.begin(), collections.end());
    (void)kind;
    return true;
}

bool PolyHavenLibrary::FetchCatalog(PhKind kind, CatalogData& out, bool& outStale, std::string& err) {
    outStale = false;
    const fs::path cacheFile = cacheDir_ / ("catalog_" + KindName(kind) + ".json");
    std::error_code ec;
    std::string cached;
    const bool haveCache = fs::exists(cacheFile, ec) && ReadFile(cacheFile, cached) && !cached.empty();
    bool fresh = false;
    if (haveCache) {
        const auto age = fs::file_time_type::clock::now() - fs::last_write_time(cacheFile, ec);
        fresh = !ec && age < std::chrono::hours(24);
    }
    if (fresh && BuildCatalog(kind, cached, out, err)) return true;

    const HttpResponse r = HttpGet(apiUrl_ + "/assets?t=" + KindName(kind));
    if (r.Ok()) {
        const std::string text(r.body.begin(), r.body.end());
        std::string parseErr;
        if (BuildCatalog(kind, text, out, parseErr)) {
            WriteFileAtomic(cacheFile, r.body.data(), r.body.size());
            return true;
        }
        err = parseErr;
    } else {
        err = r.error;
    }
    if (haveCache) {
        std::string cacheErr;
        if (BuildCatalog(kind, cached, out, cacheErr)) {
            outStale = true;
            err.clear();
            return true;
        }
    }
    return false;
}

void PolyHavenLibrary::RunCatalogTask(PhKind kind) {
    CatalogData data;
    bool stale = false;
    std::string err;
    const bool ok = FetchCatalog(kind, data, stale, err);
    std::lock_guard<std::mutex> lock(mutex_);
    const int k = Idx(kind);
    catalogResult_[k] = std::move(data);
    catalogResultOk_[k] = ok;
    catalogResultStale_[k] = stale;
    catalogResultError_[k] = err;
    catalogReady_[k] = true;
}

std::string PolyHavenLibrary::ThumbUrl(PhKind kind, const std::string& id) const {
    std::string url = thumbUrl_;
    const bool hdri = (kind == PhKind::Hdris);
    auto replace = [&](const std::string& from, const std::string& to) {
        for (size_t p = url.find(from); p != std::string::npos; p = url.find(from, p + to.size())) {
            url.replace(p, from.size(), to);
        }
    };
    replace("{id}", id);
    replace("{w}", std::to_string(hdri ? kThumbHdriW : kThumbTexW));
    replace("{h}", std::to_string(hdri ? kThumbHdriH : kThumbTexH));
    return url;
}

void PolyHavenLibrary::RunThumbTask(PhKind kind, const std::string& assetId) {
    ThumbResult res;
    res.kind = kind;
    res.assetId = assetId;
    const fs::path file = cacheDir_ / "thumbs" / KindName(kind) / U8(assetId + ".jpg");
    std::string bytes;
    std::error_code ec;
    if (!(fs::exists(file, ec) && ReadFile(file, bytes) && !bytes.empty())) {
        const HttpResponse r = HttpGet(ThumbUrl(kind, assetId), {}, 15000);
        if (r.Ok() && !r.body.empty()) {
            bytes.assign(r.body.begin(), r.body.end());
            WriteFileAtomic(file, r.body.data(), r.body.size());
        }
    }
    if (!bytes.empty()) {
        int w = 0, h = 0, ch = 0;
        unsigned char* px = stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()),
                                                  static_cast<int>(bytes.size()), &w, &h, &ch, 4);
        if (px && w > 0 && h > 0 && w <= 1024 && h <= 1024) {
            res.w = w;
            res.h = h;
            res.rgba.assign(px, px + static_cast<size_t>(w) * h * 4);
            res.ok = true;
        } else if (!px) {
            fs::remove(file, ec); // Corrupt cache entry: fetch again next time
        }
        if (px) stbi_image_free(px);
    }
    std::lock_guard<std::mutex> lock(mutex_);
    thumbResults_.push_back(std::move(res));
}

std::vector<std::string> PolyHavenLibrary::MapKeysFor(const char* roleKey, std::initializer_list<const char*> fallback) const {
    std::vector<std::string> keys;
    if (const JsonValue* maps = manifest_.Get("texture_maps")) {
        if (const JsonValue* arr = maps->Get(roleKey); arr && arr->IsArray()) {
            for (const auto& v : arr->items) {
                if (v.IsString()) keys.push_back(v.str);
            }
        }
    }
    if (keys.empty()) {
        for (const char* f : fallback) keys.emplace_back(f);
    }
    return keys;
}

fs::path PolyHavenLibrary::AssetDir(PhKind kind, const std::string& id) const {
    return cacheDir_ / "files" / KindName(kind) / U8(id);
}

bool PolyHavenLibrary::DownloadAsset(PhKind kind, const std::string& assetId, std::vector<PhFile>& outFiles,
                                     std::string& err, std::atomic<float>* progress) {
    outFiles.clear();
    if (!IsSafeAssetId(assetId)) {
        err = "Identificador de recurso no valido.";
        return false;
    }
    const fs::path dir = AssetDir(kind, assetId);
    const fs::path marker = dir / "files.json";
    std::error_code ec;

    // Already downloaded (works offline)
    {
        std::string text;
        JsonValue m;
        if (fs::exists(marker, ec) && ReadFile(marker, text) && ParseJson(text, m) && m.IsObject()) {
            bool allThere = true;
            std::vector<PhFile> files;
            if (const JsonValue* arr = m.Get("files"); arr && arr->IsArray()) {
                for (const auto& f : arr->items) {
                    const std::string name = SafeFileName(f.GetString("file"));
                    const int role = static_cast<int>(f.GetNumber("role", -1.0));
                    if (role < 0 || role > 4) { allThere = false; break; }
                    const fs::path p = dir / U8(name);
                    if (!fs::exists(p, ec)) { allThere = false; break; }
                    files.push_back({static_cast<PhMapRole>(role), PathToUtf8(p)});
                }
            }
            if (allThere && !files.empty()) {
                outFiles = std::move(files);
                if (progress) progress->store(1.0f);
                return true;
            }
        }
    }

    const HttpResponse info = HttpGet(apiUrl_ + "/files/" + assetId);
    if (!info.Ok()) {
        err = info.error;
        return false;
    }
    JsonValue files;
    if (!ParseJson(std::string(info.body.begin(), info.body.end()), files, &err) || !files.IsObject()) {
        if (err.empty()) err = "Respuesta inesperada del servidor.";
        return false;
    }

    struct Wanted {
        PhMapRole role;
        std::string url;
        uint64_t size = 0;
    };
    std::vector<Wanted> wanted;

    // Picks <entry>[res][format] with the requested resolution, else the closest smaller/larger one
    auto pick = [&](const JsonValue& entry, const std::string& res, std::initializer_list<const char*> formats,
                    Wanted& w) -> bool {
        if (!entry.IsObject()) return false;
        const JsonValue* chosen = entry.Get(res);
        if (!chosen) {
            int best = 1 << 30;
            const int want = ResolutionRank(res);
            for (const auto& [r, v] : entry.members) {
                const int rank = ResolutionRank(r);
                if (rank <= 0) continue;
                const int score = std::abs(rank - want) * 2 + (rank > want ? 1 : 0);
                if (score < best) { best = score; chosen = &v; }
            }
        }
        if (!chosen || !chosen->IsObject()) return false;
        for (const char* f : formats) {
            const JsonValue* fmt = chosen->Get(f);
            if (fmt && fmt->IsObject()) {
                w.url = fmt->GetString("url");
                w.size = static_cast<uint64_t>(fmt->GetNumber("size", 0.0));
                if (!w.url.empty()) return true;
            }
        }
        return false;
    };

    if (kind == PhKind::Hdris) {
        Wanted w{PhMapRole::Hdri};
        const JsonValue* hdri = files.Get("hdri");
        if (!hdri || !pick(*hdri, hdriRes_, {"hdr", "exr"}, w)) {
            err = "Este HDRI no tiene archivo descargable.";
            return false;
        }
        wanted.push_back(std::move(w));
    } else {
        struct RoleSpec {
            PhMapRole role;
            std::vector<std::string> keys;
            bool preferPng;
        };
        const RoleSpec specs[] = {
            {PhMapRole::Color, MapKeysFor("color", {"Diffuse", "diffuse", "Color", "albedo"}), false},
            {PhMapRole::Alpha, MapKeysFor("alpha", {"Alpha", "alpha", "Opacity", "opacity", "mask"}), true},
            {PhMapRole::Roughness, MapKeysFor("roughness", {"Rough", "rough", "Roughness"}), false},
            {PhMapRole::Normal, MapKeysFor("normal", {"nor_gl", "Normal", "normal"}), false},
        };
        for (const auto& spec : specs) {
            for (const auto& key : spec.keys) {
                const JsonValue* entry = files.Get(key);
                if (!entry) continue;
                Wanted w{spec.role};
                const bool ok = spec.preferPng ? pick(*entry, textureRes_, {"png", "jpg"}, w)
                                               : pick(*entry, textureRes_, {"jpg", "png"}, w);
                if (ok) {
                    wanted.push_back(std::move(w));
                    break;
                }
            }
        }
        bool hasColor = std::any_of(wanted.begin(), wanted.end(), [](const Wanted& w) { return w.role == PhMapRole::Color; });
        if (!hasColor) {
            // Some textures only ship color variants ("col_1", "col_2", "col_03"...): use the first one
            std::vector<std::string> variants;
            for (const auto& [key, v] : files.members) {
                const std::string lk = Lower(key);
                if (lk.rfind("col", 0) == 0 || lk.rfind("diff", 0) == 0 || lk.rfind("albedo", 0) == 0) variants.push_back(key);
            }
            std::sort(variants.begin(), variants.end());
            for (const auto& key : variants) {
                Wanted w{PhMapRole::Color};
                if (pick(*files.Get(key), textureRes_, {"jpg", "png"}, w)) {
                    wanted.insert(wanted.begin(), std::move(w));
                    hasColor = true;
                    break;
                }
            }
        }
        if (!hasColor) {
            err = "Esta textura no tiene mapa de color.";
            return false;
        }
    }

    uint64_t totalBytes = 0;
    for (const auto& w : wanted) totalBytes += std::max<uint64_t>(w.size, 1);
    uint64_t doneBytes = 0;

    fs::create_directories(dir, ec);
    std::string markerJson = "{\"id\":\"" + assetId + "\",\"files\":[";
    for (size_t i = 0; i < wanted.size(); ++i) {
        const auto& w = wanted[i];
        const size_t slash = w.url.find_last_of('/');
        std::string name = SafeFileName(slash == std::string::npos ? w.url : w.url.substr(slash + 1));
        const size_t q = name.find('?');
        if (q != std::string::npos) name.resize(q);
        const fs::path dst = dir / U8(name);

        const bool alreadyThere = fs::exists(dst, ec) && (w.size == 0 || fs::file_size(dst, ec) == w.size);
        if (!alreadyThere) {
            const uint64_t base = doneBytes;
            const HttpResponse r = HttpGet(w.url, [&](uint64_t got, uint64_t) {
                if (progress && totalBytes > 0) {
                    progress->store(std::min(0.99f, static_cast<float>(base + got) / static_cast<float>(totalBytes)));
                }
                bool stopNow = false;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    stopNow = stop_;
                }
                return !stopNow;
            }, 60000);
            if (!r.Ok()) {
                err = r.error;
                return false;
            }
            if (w.size != 0 && r.body.size() != w.size) {
                err = "La descarga llego incompleta, intentalo de nuevo.";
                return false;
            }
            if (!WriteFileAtomic(dst, r.body.data(), r.body.size())) {
                err = "No se pudo guardar la descarga en " + PathToUtf8(dir) + ".";
                return false;
            }
        }
        doneBytes += std::max<uint64_t>(w.size, 1);
        if (progress && totalBytes > 0) progress->store(std::min(0.99f, static_cast<float>(doneBytes) / static_cast<float>(totalBytes)));
        outFiles.push_back({w.role, PathToUtf8(dst)});
        markerJson += std::string(i ? "," : "") + "{\"role\":" + std::to_string(static_cast<int>(w.role)) +
                      ",\"file\":\"" + name + "\"}";
    }
    markerJson += "]}";
    WriteFileAtomic(marker, reinterpret_cast<const uint8_t*>(markerJson.data()), markerJson.size());
    if (progress) progress->store(1.0f);
    return true;
}

void PolyHavenLibrary::RunDownloadTask(const std::shared_ptr<PendingJob>& job) {
    PhFinished fin;
    fin.kind = job->kind;
    fin.assetId = job->assetId;
    fin.assetName = job->assetName;
    fin.target = job->target;
    fin.ok = DownloadAsset(job->kind, job->assetId, fin.files, fin.error, &job->progress);
    std::lock_guard<std::mutex> lock(mutex_);
    pending_.erase(std::remove(pending_.begin(), pending_.end(), job), pending_.end());
    finished_.push_back(std::move(fin));
}

// ----------------------------------------------------------------------------------------
// Main-thread side
// ----------------------------------------------------------------------------------------

void PolyHavenLibrary::Update(int maxThumbUploads) {
    ++frame_;
    std::vector<ThumbResult> ready;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (int k = 0; k < 2; ++k) {
            if (!catalogReady_[k]) continue;
            catalogReady_[k] = false;
            if (catalogResultOk_[k]) {
                data_[k] = std::move(catalogResult_[k]);
                catalogState_[k] = PhCatalogState::Ready;
                catalogStale_[k] = catalogResultStale_[k];
                catalogError_[k].clear();
            } else {
                catalogState_[k] = PhCatalogState::Failed;
                catalogError_[k] = catalogResultError_[k];
            }
            catalogResult_[k] = CatalogData{};
        }
        const size_t take = std::min(thumbResults_.size(), static_cast<size_t>(std::max(1, maxThumbUploads)));
        ready.assign(std::make_move_iterator(thumbResults_.begin()), std::make_move_iterator(thumbResults_.begin() + static_cast<std::ptrdiff_t>(take)));
        thumbResults_.erase(thumbResults_.begin(), thumbResults_.begin() + static_cast<std::ptrdiff_t>(take));

        // Forget queued thumbnails that scrolled away long ago (they are asked again when visible)
        if (thumbQueue_.size() > kMaxQueuedThumbs) {
            while (thumbQueue_.size() > kMaxQueuedThumbs) {
                thumbs_.erase(ThumbKey(thumbQueue_.back().kind, thumbQueue_.back().assetId));
                thumbQueue_.pop_back();
            }
        }
    }

    for (auto& r : ready) {
        ThumbSlot& slot = thumbs_[ThumbKey(r.kind, r.assetId)];
        if (!r.ok) {
            slot.state = ThumbState::Failed;
            continue;
        }
        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, r.w, r.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, r.rgba.data());
        glBindTexture(GL_TEXTURE_2D, 0);
        if (slot.glTex != 0) {
            GLuint old = slot.glTex;
            glDeleteTextures(1, &old);
        }
        slot.glTex = tex;
        slot.state = ThumbState::Ready;
    }
}

void PolyHavenLibrary::EnsureCatalog(PhKind kind) {
    const int k = Idx(kind);
    if (catalogState_[k] != PhCatalogState::Idle) return;
    catalogState_[k] = PhCatalogState::Loading;
    Task t;
    t.type = Task::Type::Catalog;
    t.kind = kind;
    Enqueue(std::move(t), false);
}

void PolyHavenLibrary::RetryCatalog(PhKind kind) {
    const int k = Idx(kind);
    if (catalogState_[k] == PhCatalogState::Loading) return;
    catalogState_[k] = PhCatalogState::Idle;
    // Failed thumbnails get another chance too
    for (auto it = thumbs_.begin(); it != thumbs_.end();) {
        if (it->second.state == ThumbState::Failed) it = thumbs_.erase(it);
        else ++it;
    }
    EnsureCatalog(kind);
}

PhCatalogState PolyHavenLibrary::CatalogState(PhKind kind) const { return catalogState_[Idx(kind)]; }
std::string PolyHavenLibrary::CatalogError(PhKind kind) const { return catalogError_[Idx(kind)]; }
bool PolyHavenLibrary::CatalogIsStale(PhKind kind) const { return catalogStale_[Idx(kind)]; }

bool PolyHavenLibrary::AssetHasCategory(const PhAsset& a, const std::string& categoryKey) const {
    if (categoryKey.empty() || categoryKey == "all") return true;
    return std::find(a.categories.begin(), a.categories.end(), categoryKey) != a.categories.end();
}

unsigned int PolyHavenLibrary::Thumbnail(PhKind kind, const std::string& assetId) {
    const std::string key = ThumbKey(kind, assetId);
    auto it = thumbs_.find(key);
    if (it == thumbs_.end()) {
        ThumbSlot slot;
        slot.state = ThumbState::Queued;
        slot.lastWantedFrame = frame_;
        thumbs_.emplace(key, slot);
        Task t;
        t.type = Task::Type::Thumb;
        t.kind = kind;
        t.assetId = assetId;
        Enqueue(std::move(t), true); // Newest request first: what is on screen now loads first
        return 0;
    }
    it->second.lastWantedFrame = frame_;
    return it->second.glTex;
}

bool PolyHavenLibrary::IsDownloaded(PhKind kind, const std::string& assetId) const {
    return downloaded_[Idx(kind)].count(assetId) > 0;
}

void PolyHavenLibrary::RequestApply(PhKind kind, const std::string& assetId, const std::string& assetName, const PhApplyTarget& target) {
    auto job = std::make_shared<PendingJob>();
    job->kind = kind;
    job->assetId = assetId;
    job->assetName = assetName;
    job->target = target;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stop_) return;
        pending_.push_back(job);
    }
    Task t;
    t.type = Task::Type::Download;
    t.kind = kind;
    t.assetId = assetId;
    t.job = job;
    Enqueue(std::move(t), false);
}

std::vector<PhPendingView> PolyHavenLibrary::Pending() const {
    std::vector<PhPendingView> out;
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& j : pending_) {
        out.push_back({j->kind, j->assetId, j->assetName, j->target, j->progress.load()});
    }
    return out;
}

float PolyHavenLibrary::PendingProgress(PhKind kind, const std::string& assetId) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& j : pending_) {
        if (j->kind == kind && j->assetId == assetId) return j->progress.load();
    }
    return -1.0f;
}

std::vector<PhFinished> PolyHavenLibrary::TakeFinished() {
    std::vector<PhFinished> out;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        out.swap(finished_);
    }
    for (const auto& f : out) {
        if (f.ok) downloaded_[Idx(f.kind)].insert(f.assetId);
    }
    return out;
}

bool PolyHavenLibrary::LoadCatalogBlocking(PhKind kind, std::string* outError) {
    CatalogData data;
    bool stale = false;
    std::string err;
    if (!FetchCatalog(kind, data, stale, err)) {
        if (outError) *outError = err;
        catalogState_[Idx(kind)] = PhCatalogState::Failed;
        catalogError_[Idx(kind)] = err;
        return false;
    }
    data_[Idx(kind)] = std::move(data);
    catalogState_[Idx(kind)] = PhCatalogState::Ready;
    catalogStale_[Idx(kind)] = stale;
    return true;
}

bool PolyHavenLibrary::DownloadBlocking(PhKind kind, const std::string& assetId, std::vector<PhFile>& outFiles, std::string* outError) {
    std::string err;
    const bool ok = DownloadAsset(kind, assetId, outFiles, err, nullptr);
    if (ok) downloaded_[Idx(kind)].insert(assetId);
    if (!ok && outError) *outError = err;
    return ok;
}

} // namespace oge
