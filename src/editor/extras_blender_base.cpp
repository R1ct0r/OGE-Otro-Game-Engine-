#include "editor/extras_blender_base.hpp"

#include "core/paths.hpp"
#include "extras/extra_base.hpp"
#include "import/blend_importer.hpp"
#include "procgen/asset_base.hpp"
#include "procgen/asset_kit.hpp"
#include <algorithm>

namespace oge {

namespace fs = std::filesystem;

struct ExtrasBlenderBase::Job {
    std::thread worker;
    std::atomic<bool> done{false}, cancel{false};
    Work work = Work::Read;
    fs::path file;
    std::string project;
    std::shared_ptr<const AssetBase> base;
    std::string error;
    ~Job() {
        cancel = true;
        if (worker.joinable()) worker.join();
    }
};

namespace {

bool Own(const Scene& s) { return s.extrasBase && !s.extrasBase->bytes.empty(); }

/// Slots the project uses that the .blend does not have.
std::vector<std::string> Missing(const Scene& scene) {
    std::vector<std::string> out;
    if (!scene.extrasBase) return out;
    const auto& keys = scene.extrasBase->keys;
    for (const auto& [key, s] : ExtrasBaseSlots(scene.animExtras)) {
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) out.push_back(key);
    }
    return out;
}

} // namespace

ExtrasBlenderBase::ExtrasBlenderBase() = default;
ExtrasBlenderBase::~ExtrasBlenderBase() = default;

fs::path ExtrasBlenderBase::FileOf(const std::string& ogePath) {
    if (ogePath.empty()) return {};
    const fs::path p(std::u8string(ogePath.begin(), ogePath.end()));
    fs::path name = p.stem();
    name += " - Base Extras.blend";
    return p.parent_path() / name;
}

void ExtrasBlenderBase::Start(const Scene& scene, const fs::path& file, Work work) {
    if (job_) return;
    error_.clear();
    job_ = std::make_unique<Job>();
    Job* j = job_.get();
    j->work = work;
    j->file = file;
    j->project = project_;
    const auto slots = ExtrasBaseSlots(scene.animExtras);
    j->worker = std::thread([j, slots] {
        bool ok = true;
        if (j->work == Work::Create) ok = CreateExtrasBlenderBase(slots, j->file, &j->error, &j->cancel);
        else if (j->work == Work::Add) ok = AddToExtrasBlenderBase(slots, j->file, &j->error, &j->cancel);
        if (ok) j->base = ReadExtrasBlenderBase(j->file, &j->error, &j->cancel); // Also learns which slots it has
        if (j->base) GetExtraKit(j->base);                                      // Ready before it is needed
        j->done = true;
    });
}

void ExtrasBlenderBase::Saved(const Scene& scene, const std::string& ogePath, const std::string& previous) {
    project_ = ogePath;
    const fs::path file = FileOf(ogePath);
    std::error_code ec;
    if (file.empty() || fs::exists(file, ec)) return;
    const fs::path before = FileOf(previous);
    if (!before.empty() && fs::exists(before, ec)) { // Saved under another name
        fs::copy_file(before, file, ec);
        if (!ec) return;
    }
    // A style of its own without its .blend: a new one would replace it
    if (!ExtrasBaseSlots(scene.animExtras).empty() && !Own(scene)) Start(scene, file, Work::Create);
}

bool ExtrasBlenderBase::Update(Scene& scene, const std::string& ogePath, bool playing, float dt, std::string& message, bool& isError) {
    if (ogePath != project_) {
        project_ = ogePath;
        tried_ = seen_ = 0;
        error_.clear();
    }
    if (playing) return false; // Weapons never change in the middle of a game
    bool changed = false;
    if (job_ && job_->done) {
        const std::unique_ptr<Job> j = std::move(job_);
        j->worker.join();
        if (j->project == project_) {
            const std::string name = PathToUtf8(j->file.filename());
            if (!j->base) {
                error_ = message = j->error;
                isError = true;
                openAfter_ = false;
            } else {
                const bool before = Own(scene);
                scene.extrasBase = j->base;
                tried_ = j->base->stamp;
                changed = before || Own(scene) || j->work != Work::Read;
                isError = false;
                if (j->work == Work::Create) message = news_.empty() ? "Base de Blender de los extras creada: " + name : news_;
                else if (j->work == Work::Add) message = "Extras nuevos añadidos a " + name;
                else if (changed) message = "Armas y adornos actualizados desde " + name;
                if (openAfter_) OpenInBlender(j->file);
                openAfter_ = false;
                news_.clear();
            }
        }
    }
    wait_ -= dt;
    if (wait_ > 0.0f || ogePath.empty() || job_) return changed;
    wait_ = 0.7f;
    const fs::path file = FileOf(ogePath);
    const int64_t stamp = FileStamp(file);
    const bool known = stamp == 0 || stamp == tried_ || (scene.extrasBase && scene.extrasBase->stamp == stamp);
    if (!known && stamp == seen_) { // It stayed the same for a moment: Blender finished writing it
        tried_ = stamp;
        Start(scene, file, Work::Read);
    }
    seen_ = stamp;
    return changed;
}

void ExtrasBlenderBase::Request(Scene& scene, const std::string& ogePath, BlenderBaseAction what, const std::string& other, std::string& message, bool& isError) {
    const fs::path file = FileOf(ogePath);
    if (file.empty() || job_) return;
    project_ = ogePath;
    std::error_code ec;
    const bool exists = fs::exists(file, ec);
    isError = false;
    auto keepOld = [&]() { // Nothing of the user is ever deleted
        if (!fs::exists(file, ec)) return true;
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
            return false;
        }
        message = news_ = "Tu base anterior quedó guardada como " + PathToUtf8(kept.filename());
        return true;
    };
    if (what == BlenderBaseAction::Open) {
        if (!exists) {
            if (ExtrasBaseSlots(scene.animExtras).empty()) {
                message = "Ninguna animación tiene armas ni adornos todavía.";
                isError = true;
                return;
            }
            openAfter_ = true;
            Start(scene, file, Work::Create);
        } else if (!OpenInBlender(file)) {
            message = "No se encontró Blender en este equipo.";
            isError = true;
        }
    } else if (what == BlenderBaseAction::Refresh && exists) {
        Start(scene, file, Work::Read);
    } else if (what == BlenderBaseAction::AddNew && exists) {
        Start(scene, file, Work::Add);
    } else if (what == BlenderBaseAction::Restore) {
        if (!keepOld()) return;
        scene.extrasBase.reset();
        if (!ExtrasBaseSlots(scene.animExtras).empty()) Start(scene, file, Work::Create);
    } else if (what == BlenderBaseAction::UseOther && !other.empty()) {
        const fs::path from(std::u8string(other.begin(), other.end()));
        if (fs::equivalent(from, file, ec)) return;
        if (!keepOld()) return;
        fs::copy_file(from, file, ec);
        if (ec) {
            message = "No se pudo copiar " + PathToUtf8(from.filename());
            isError = true;
            return;
        }
        news_.clear();
        Start(scene, file, Work::Read);
        message = "Leyendo la base de " + PathToUtf8(from.filename()) + "...";
    }
}

void ExtrasBlenderBase::FillStatus(const Scene& scene, const std::string& ogePath, BlenderBaseStatus& o) const {
    o = {};
    o.saved = !ogePath.empty();
    o.busy = job_ != nullptr;
    o.creating = job_ && job_->work != Work::Read;
    o.error = error_;
    o.any = !ExtrasBaseSlots(scene.animExtras).empty();
    o.file = PathToUtf8(FileOf(ogePath).filename());
    o.exists = seen_ != 0;
    o.own = Own(scene);
    if (o.exists) o.missing = Missing(scene);
    for (auto& m : o.missing) m = ExtrasSlotName(m);
    if (o.own) {
        if (const auto kit = GetExtraKit(scene.extrasBase)) {
            o.models = kit->models;
            o.notes = kit->messages;
        }
    }
}

} // namespace oge
