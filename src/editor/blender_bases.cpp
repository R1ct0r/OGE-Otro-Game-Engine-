#include "editor/blender_bases.hpp"

#include "core/paths.hpp"
#include "import/blend_importer.hpp"
#include "procgen/asset_base.hpp"
#include "procgen/asset_kit.hpp"

namespace oge {

namespace fs = std::filesystem;

struct BlenderBases::Job {
    std::thread worker;
    std::atomic<bool> done{false}, cancel{false};
    bool create = false;
    fs::path file;
    std::string project;
    std::shared_ptr<const AssetBase> base;
    std::shared_ptr<const AssetKit> kit;
    std::string error;
    ~Job() {
        cancel = true;
        if (worker.joinable()) worker.join();
    }
};

namespace {

std::shared_ptr<const AssetBase>& BaseOf(Scene& s, bool city) { return city ? s.cityBase : s.landBase; }
const std::shared_ptr<const AssetBase>& BaseOf(const Scene& s, bool city) { return city ? s.cityBase : s.landBase; }
bool Own(const Scene& s, bool city) { return BaseOf(s, city) && !BaseOf(s, city)->bytes.empty(); }
bool Enabled(const Scene& s, bool city) { return city ? s.city.enabled : s.terrain.enabled; }

} // namespace

BlenderBases::BlenderBases() = default;
BlenderBases::~BlenderBases() = default;

fs::path BlenderBases::FileOf(const std::string& ogePath, bool city) {
    if (ogePath.empty()) return {};
    const fs::path p(std::u8string(ogePath.begin(), ogePath.end()));
    fs::path name = p.stem();
    name += city ? " - Base Ciudad.blend" : " - Base Terreno.blend";
    return p.parent_path() / name;
}

void BlenderBases::Start(const Scene& scene, const fs::path& file, bool city, bool create) {
    Side& s = sides_[city ? 1 : 0];
    if (s.job) return;
    s.error.clear();
    s.job = std::make_unique<Job>();
    Job* j = s.job.get();
    j->create = create;
    j->file = file;
    j->project = project_;
    const auto other = BaseOf(scene, !city);
    j->worker = std::thread([j, city, other] {
        if (j->create) {
            if (CreateBlenderBase(city, j->file, &j->error, &j->cancel)) {
                auto base = std::make_shared<AssetBase>();
                base->stamp = FileStamp(j->file);
                j->base = base;
            }
        } else {
            j->base = ReadBlenderBase(j->file, &j->error, &j->cancel);
        }
        if (j->base) j->kit = city ? GetAssetKit(other, j->base) : GetAssetKit(j->base, other); // Slow part, ready before it is needed
        j->done = true;
    });
}

void BlenderBases::Saved(Scene& scene, const std::string& ogePath, const std::string& previous) {
    project_ = ogePath;
    for (const bool city : {false, true}) {
        const fs::path file = FileOf(ogePath, city);
        std::error_code ec;
        if (fs::exists(file, ec)) continue;
        const fs::path before = FileOf(previous, city);
        if (!before.empty() && fs::exists(before, ec)) { // Saved under another name
            fs::copy_file(before, file, ec);
            if (!ec) continue;
        }
        // A style of its own without its .blend: a new one would replace it
        if (Enabled(scene, city) && !Own(scene, city)) Start(scene, file, city, true);
    }
}

bool BlenderBases::Update(Scene& scene, const std::string& ogePath, bool playing, float dt, std::string& message, bool& isError) {
    if (ogePath != project_) {
        project_ = ogePath;
        for (Side& s : sides_) {
            s.tried = s.seen = 0;
            s.error.clear();
        }
    }
    if (playing) return false; // The world never changes in the middle of a game
    bool changed = false;
    for (const bool city : {false, true}) {
        Side& s = sides_[city ? 1 : 0];
        if (!s.job || !s.job->done) continue;
        const std::unique_ptr<Job> j = std::move(s.job);
        j->worker.join();
        if (j->project != project_) continue; // Another project was opened meanwhile
        const std::string name = PathToUtf8(j->file.filename());
        if (!j->base) {
            s.error = j->error;
            message = j->error;
            isError = true;
            s.openAfter = false;
            continue;
        }
        const bool before = Own(scene, city);
        BaseOf(scene, city) = j->base;
        s.kit = j->kit;
        s.tried = j->base->stamp;
        changed |= before || Own(scene, city);
        isError = false;
        if (j->create) message = s.news.empty() ? "Base de Blender creada: " + name : s.news;
        else if (before || Own(scene, city)) message = "Assets actualizados desde " + name;
        if (s.openAfter) OpenInBlender(j->file);
        s.openAfter = false;
        s.news.clear();
    }
    wait_ -= dt;
    if (wait_ > 0.0f || ogePath.empty()) return changed;
    wait_ = 0.7f;
    for (const bool city : {false, true}) {
        Side& s = sides_[city ? 1 : 0];
        if (s.job || !Enabled(scene, city)) continue;
        const fs::path file = FileOf(ogePath, city);
        const int64_t stamp = FileStamp(file);
        const bool known = stamp == 0 || stamp == s.tried || (BaseOf(scene, city) && BaseOf(scene, city)->stamp == stamp);
        if (!known && stamp == s.seen) {
            s.tried = stamp;
            Start(scene, file, city, false);
        }
        s.seen = stamp;
    }
    return changed;
}

void BlenderBases::Request(Scene& scene, const std::string& ogePath, BlenderBaseAction what, bool city, std::string& message, bool& isError) {
    Side& s = sides_[city ? 1 : 0];
    const fs::path file = FileOf(ogePath, city);
    if (file.empty() || s.job) return;
    project_ = ogePath;
    std::error_code ec;
    const bool exists = fs::exists(file, ec);
    isError = false;
    if (what == BlenderBaseAction::Open) {
        if (!exists) {
            s.openAfter = true;
            Start(scene, file, city, true);
        } else if (!OpenInBlender(file)) {
            message = "No se encontró Blender en este equipo.";
            isError = true;
        }
    } else if (what == BlenderBaseAction::Refresh && exists) {
        Start(scene, file, city, false);
    } else if (what == BlenderBaseAction::Restore) {
        if (exists) { // Nothing of the user is ever deleted
            fs::path kept;
            for (int i = 1; kept.empty() || fs::exists(kept, ec); ++i) {
                fs::path name = file.stem();
                name += " (anterior " + std::to_string(i) + ").blend";
                kept = file.parent_path() / name;
            }
            fs::rename(file, kept, ec);
            if (ec) {
                message = "No se pudo apartar la base actual. Cierra el archivo en Blender e inténtalo otra vez.";
                isError = true;
                return;
            }
            message = s.news = "Tu base anterior quedó guardada como " + PathToUtf8(kept.filename());
        }
        Start(scene, file, city, true);
    }
}

void BlenderBases::FillStatus(const Scene& scene, const std::string& ogePath, std::array<BlenderBaseStatus, 2>& out) const {
    for (const bool city : {false, true}) {
        const size_t i = city ? 1 : 0;
        BlenderBaseStatus& o = out[i];
        const Side& s = sides_[i];
        o = {};
        o.saved = !ogePath.empty();
        o.busy = s.job != nullptr;
        o.creating = s.job && s.job->create;
        o.error = s.error;
        if (!Enabled(scene, city)) continue;
        o.file = PathToUtf8(FileOf(ogePath, city).filename());
        o.exists = s.seen != 0;
        o.own = Own(scene, city);
        if (!o.own || !scene.terrainWorld) continue;
        const auto kit = GetAssetKit(scene.landBase, scene.cityBase);
        o.models = kit->ownModels[i];
        o.textures = kit->ownTextures[i];
        o.notes = kit->messages[i];
    }
}

} // namespace oge
