// Blender base of Extras Animados: only the weapons and adornments given to animations, editable in Blender.

#include "tests/self_tests.hpp"

#include "core/paths.hpp"
#include "editor/extras_blender_base.hpp"
#include "extras/extra_base.hpp"
#include "import/blend_importer.hpp"
#include "procgen/asset_base.hpp"
#include "procgen/asset_kit.hpp"
#include "scene/oge_format.hpp"
#include "scene/pego_demo_scenes.hpp"
#include "extras/extra_settings.hpp"
#include "scene/scene.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <thread>

namespace oge_editor {

namespace {

/// The editor for a while, until nothing is pending.
void WaitExtras(oge::ExtrasBlenderBase& base, oge::Scene& scene, const std::string& path, std::string& message, bool& isError) {
    int quiet = 0;
    for (int i = 0; i < 4000 && quiet < 5; ++i) {
        base.Update(scene, path, false, 1.0f, message, isError);
        quiet = base.Busy() ? 0 : quiet + 1;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

oge::AnimExtra Extra(uint32_t clip, int weapon, int ornament) {
    oge::AnimExtra e;
    e.assetId = 1;
    e.clipId = clip;
    e.clipName = "Clip " + std::to_string(clip);
    e.s.weapon = weapon;
    e.s.ornament = ornament;
    return e;
}

} // namespace

/// Writes the base of a scene with the changes of extras_base_style.py (for the demo).
bool MakeStyledExtrasBase(const oge::Scene& scene, const std::filesystem::path& blend, std::string* err) {
    std::error_code ec;
    std::filesystem::remove(blend, ec);
    return oge::CreateExtrasBlenderBase(oge::ExtrasBaseSlots(scene.animExtras), blend, err) &&
           oge::RunBlenderScript("../src/tests/extras_base_style.py", blend, {}, 300, err);
}

int RunExtrasBaseSelfTest() {
    namespace fs = std::filesystem;
    bool all = true;
    auto check = [&](const char* what, bool ok, const std::string& detail = {}) {
        std::cout << (ok ? "  [OK] " : "  [FALLO] ") << what << (detail.empty() ? "" : " (" + detail + ")") << "\n";
        all &= ok;
    };
    const fs::path dir = fs::temp_directory_path() / u8"oge_base_extras ñ";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const std::string path = oge::PathToUtf8(dir / "Mi juego.oge");
    const fs::path file = oge::ExtrasBlenderBase::FileOf(path);
    oge::Scene scene;
    scene.animExtras = {Extra(1, 1, 0), Extra(2, 0, 1), Extra(3, 0, 0)}; // Sword, wings, only magic
    std::string message, err;
    bool isError = false;

    oge::ExtrasBlenderBase base;
    base.Saved(scene, path, "");
    WaitExtras(base, scene, path, message, isError);
    check("al guardar se crea la base con lo asignado", fs::exists(file, ec) && scene.extrasBase && scene.extrasBase->keys.size() == 2, message);
    check("sin cambios, se usan los modelos generados", scene.extrasBase && scene.extrasBase->bytes.empty() && !oge::GetExtraKit(scene.extrasBase));

    check("el usuario cambia la espada y añade otras alas", oge::RunBlenderScript("../src/tests/extras_base_style.py", file, {}, 300, &err), err);
    WaitExtras(base, scene, path, message, isError);
    const auto kit = oge::GetExtraKit(scene.extrasBase);
    check("OGE lee los modelos nuevos solo", kit && kit->models == 2, message);
    const oge::ExtraShape sword = oge::MakeExtraShape(kit.get(), true, scene.animExtras[0].s);
    const oge::ExtraShape generated = oge::BuildExtraWeapon(scene.animExtras[0].s);
    bool red = false, shines = false;
    for (const auto& v : sword.verts) {
        red |= v.hasOwn && v.own.r > 0.8f && v.own.g < 0.4f; // Blender gives sRGB
        shines |= v.hasOwn && v.ownGlow > 0.5f;
    }
    glm::vec3 c0 = sword.verts.empty() ? glm::vec3(-1.0f) : sword.verts[0].own;
    check("la espada es la suya, con sus colores y su brillo", red && shines && sword.zMax > 1.2f && sword.zMax < 1.3f && sword.zMin < -0.1f,
          std::to_string(red) + std::to_string(shines) + " z " + std::to_string(sword.zMin) + ".." + std::to_string(sword.zMax) + " c " + std::to_string(c0.r) + "," + std::to_string(c0.g) + " n " + std::to_string(sword.verts.size()));
    check("la estela sigue a la hoja nueva", sword.trailTip.z > generated.trailTip.z * (sword.zMax / generated.zMax) * 0.99f);
    const oge::ExtraShape wings = oge::MakeExtraShape(kit.get(), false, scene.animExtras[1].s);
    const oge::ExtraShape wingsBuilt = oge::BuildExtraOrnament(scene.animExtras[1].s);
    float top = -1e9f, built = -1e9f;
    for (const auto& v : wings.verts) top = std::max(top, v.pos.z);
    for (const auto& v : wingsBuilt.verts) built = std::max(built, v.pos.z);
    bool builtin = !wings.verts.empty();
    for (const auto& v : wings.verts) builtin &= !v.hasOwn;
    check("las alas nuevas usan los colores de OGE", builtin && top > built * 1.4f && top < built * 1.6f, std::to_string(top) + " / " + std::to_string(built));
    oge::ExtraSettings other = scene.animExtras[1].s;
    other.seed = 2;
    check("con varios modelos, cada semilla usa uno", oge::MakeExtraShape(kit.get(), false, other).verts.size() == wingsBuilt.verts.size());

    scene.animExtras.push_back(Extra(4, 7, 0)); // An axe, given later
    oge::BlenderBaseStatus st;
    base.FillStatus(scene, path, st);
    check("un arma nueva aparece como pendiente", st.missing.size() == 1 && st.missing[0] == "Hacha");
    base.Request(scene, path, oge::BlenderBaseAction::AddNew, "", message, isError);
    WaitExtras(base, scene, path, message, isError);
    base.FillStatus(scene, path, st);
    auto blend1 = file;
    blend1 += "1";
    check("se añade sin perder lo del usuario", st.missing.empty() && scene.extrasBase->keys.size() == 3 && oge::GetExtraKit(scene.extrasBase) && oge::GetExtraKit(scene.extrasBase)->models == 2 && fs::exists(blend1, ec), message);

    check("se guarda en el proyecto", oge::SaveOgeScene(path, scene, &err), err);
    oge::Scene loaded;
    const bool ok = oge::LoadOgeScene(path, loaded, &err);
    check("y se abre igual, sin Blender", ok && loaded.extrasBase && loaded.extrasBase->bytes == scene.extrasBase->bytes && loaded.extrasBase->keys == scene.extrasBase->keys, err);

    const std::string next = oge::PathToUtf8(dir / "Otro juego.oge");
    oge::Scene fresh;
    fresh.animExtras = {Extra(1, 1, 0)};
    oge::ExtrasBlenderBase other2;
    other2.Request(fresh, next, oge::BlenderBaseAction::UseOther, oge::PathToUtf8(file), message, isError);
    WaitExtras(other2, fresh, next, message, isError);
    const auto reused = oge::GetExtraKit(fresh.extrasBase);
    check("otro proyecto usa esta base", !isError && reused && reused->models == 2 && fs::exists(oge::ExtrasBlenderBase::FileOf(next), ec), message);

    base.Request(scene, path, oge::BlenderBaseAction::Restore, "", message, isError);
    WaitExtras(base, scene, path, message, isError);
    int files = 0;
    for (const auto& e : fs::directory_iterator(dir, ec)) files += e.path().extension() == ".blend" ? 1 : 0;
    check("volver a los generados conserva el archivo del usuario", !isError && !oge::GetExtraKit(scene.extrasBase) && fs::exists(file, ec) && files == 3, message);

    fs::remove_all(dir, ec);
    return all ? 0 : 1;
}

} // namespace oge_editor

namespace oge_editor {

/// --make-extras-base <out.blend>: a base with a sword and wings changed like a user would (for pictures and the demo).
int RunMakeExtrasBase(const std::string& out) {
    oge::Scene scene;
    scene.animExtras = {Extra(1, 1, 0), Extra(2, 0, 1)};
    std::string err;
    const bool ok = MakeStyledExtrasBase(scene, out, &err);
    std::cout << (ok ? "creada" : err) << "\n";
    return ok ? 0 : 1;
}

} // namespace oge_editor

namespace oge_editor {

/// --generate-extras-base-demo <path.oge>: the extras demo with a sword and wings changed in its Blender base, next to it.
int RunExtrasBaseDemoGenerator(const std::string& path) {
    oge::Scene s;
    std::string err;
    if (!oge::CreateExtrasDemoScene(s, &err)) {
        std::cerr << err << "\n";
        return 1;
    }
    const oge::CharacterAsset& ch = s.characterAssets.front();
    s.animExtras.clear();
    for (const auto& c : ch.animations) { // Classic sword in every animation, angel wings when standing still
        const bool still = c.name.find("Idle") != std::string::npos;
        s.animExtras.push_back({ch.id, c.id, c.name, oge::MakeExtraSettings(still ? 13 : 0, 0, oge::AnalyzeExtraClip(ch, c), c.name, 1)});
    }
    const auto blend = oge::ExtrasBlenderBase::FileOf(path);
    if (!MakeStyledExtrasBase(s, blend, &err) || !(s.extrasBase = oge::ReadExtrasBlenderBase(blend, &err)) || !oge::SaveOgeScene(path, s, &err)) {
        std::cerr << err << "\n";
        return 1;
    }
    std::cout << "[OGE] Demo: " << path << " con " << oge::GetExtraKit(s.extrasBase)->models << " modelos propios\n";
    return 0;
}

} // namespace oge_editor
