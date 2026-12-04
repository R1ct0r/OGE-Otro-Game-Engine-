// Blender bases of the procedural generators.

#include "tests/self_tests.hpp"

#include "core/paths.hpp"
#include "editor/blender_bases.hpp"
#include "import/blend_importer.hpp"
#include "procgen/asset_base.hpp"
#include "procgen/asset_kit.hpp"
#include "procgen/city_world.hpp"
#include "procgen/terrain_world.hpp"
#include "scene/oge_format.hpp"
#include "scene/pego_demo_scenes.hpp"
#include "scene/scene.hpp"
#include "tests/test_report.hpp"
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <thread>

namespace {

struct Print { // FNV-1a
    uint64_t h = 1469598103934665603ull;
    void Add(const void* p, size_t n) {
        for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t*>(p)[i]) * 1099511628211ull;
    }
    template <typename T>
    void Pod(const T& v) { Add(&v, sizeof(T)); }
    void Groups(const std::vector<oge::TerrainPropGroup>& groups) {
        for (const auto& g : groups) {
            Pod(g.asset);
            Pod(g.variant);
            for (const auto& i : g.items) Pod(i);
        }
    }
};

/// What a user would do in Blender.
bool Restyle(const std::filesystem::path& blend, bool city, std::string* err) {
    return oge::RunBlenderScript("../src/tests/base_style.py", blend, {city ? L"city" : L"land"}, 300, err);
}

/// The editor for a while, until nothing is pending.
bool Wait(oge::BlenderBases& bases, oge::Scene& scene, const std::string& path, std::string& message) {
    bool changed = false, isError = false;
    int quiet = 0;
    for (int i = 0; i < 3000 && quiet < 5; ++i) {
        changed |= bases.Update(scene, path, false, 1.0f, message, isError);
        std::array<oge::BlenderBaseStatus, 2> st;
        bases.FillStatus(scene, path, st);
        quiet = st[0].busy || st[1].busy ? 0 : quiet + 1;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return changed;
}

} // namespace

namespace oge_editor {

/// Style of the .blend in the OGE_BASE_LAND and OGE_BASE_CITY variables, for the render tools.
void UseTestBases(oge::Scene& scene) {
    static std::map<std::string, std::shared_ptr<const oge::AssetBase>> read;
    for (const bool city : {false, true}) {
        char* file = nullptr;
        size_t n = 0;
        if (_dupenv_s(&file, &n, city ? "OGE_BASE_CITY" : "OGE_BASE_LAND") != 0 || !file) continue;
        auto& base = read[file];
        if (!base) base = oge::ReadBlenderBase(file, nullptr);
        (city ? scene.cityBase : scene.landBase) = base;
        std::free(file);
    }
}

/// "city out.blend" or "land out.blend"
int RunMakeBase(const std::string& spec) {
    const bool city = spec.rfind("city ", 0) == 0;
    std::string err;
    const bool ok = oge::CreateBlenderBase(city, spec.substr(5), &err);
    std::cout << (ok ? "creada" : err) << "\n";
    return ok ? 0 : 1;
}

int RunReadBase(const std::string& spec) {
    const bool city = spec.rfind("city ", 0) == 0;
    std::string err;
    const auto base = oge::ReadBlenderBase(spec.substr(5), &err);
    if (!base) {
        std::cout << err << "\n";
        return 1;
    }
    const auto kit = oge::GetAssetKit(city ? nullptr : base, city ? base : nullptr);
    const size_t side = city ? 1 : 0;
    std::cout << base->bytes.size() << " bytes, " << kit->ownModels[side] << " modelos, " << kit->ownTextures[side] << " texturas\n";
    for (const auto& m : kit->messages[side]) std::cout << "  " << m << "\n";
    return 0;
}

int RunBasesSelfTest() {
    namespace fs = std::filesystem;
    bool all = true;
    auto check = [&](const char* what, bool ok, const std::string& detail = {}) {
        std::cout << (ok ? "  [OK] " : "  [FALLO] ") << what << (detail.empty() ? "" : " (" + detail + ")") << "\n";
        all &= ok;
    };
    const fs::path dir = fs::temp_directory_path() / u8"oge_bases_prueba ñ";
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const std::string path = oge::PathToUtf8(dir / "Mi juego.oge");
    oge::Scene scene;
    scene.terrain.enabled = scene.city.enabled = true;
    std::string err, message;
    {
        oge::BlenderBases bases;
        check("el proyecto se guarda", oge::SaveOgeScene(path, scene, &err), err);
        bases.Saved(scene, path, {});
        Wait(bases, scene, path, message);
        const fs::path land = oge::BlenderBases::FileOf(path, false), city = oge::BlenderBases::FileOf(path, true);
        if (message.find("No se encontro Blender") != std::string::npos) {
            oge::test::Skip("Bases de Blender", "Blender no esta instalado");
            return 0;
        }
        check("al guardar aparecen las dos bases junto al proyecto", fs::exists(land, ec) && fs::exists(city, ec), message);
        const auto untouched = oge::ReadBlenderBase(land, &err), untouchedCity = oge::ReadBlenderBase(city, &err);
        check("sin tocarlas, el estilo es el original", untouched && untouched->bytes.empty() && untouchedCity && untouchedCity->bytes.empty() && &*oge::GetAssetKit(untouched, untouchedCity) == &oge::DefaultAssetKit(), err);

        check("se editan en Blender", Restyle(land, false, &err) && Restyle(city, true, &err), err);
        const bool changed = Wait(bases, scene, path, message);
        const auto kit = oge::GetAssetKit(scene.landBase, scene.cityBase);
        check("OGE nota el cambio solo", changed, message);
        check("lee los modelos y texturas propios", kit->ownModels[0] == 7 && kit->ownTextures[0] == 2 && kit->ownModels[1] == 12 && kit->ownTextures[1] == 1,
              std::to_string(kit->ownModels[0]) + "+" + std::to_string(kit->ownTextures[0]) + ", " + std::to_string(kit->ownModels[1]) + "+" + std::to_string(kit->ownTextures[1]));
        const auto& tree = kit->plants.Get(oge::TerrainAsset::Oak, kit->plants.land[static_cast<size_t>(oge::TerrainAsset::Oak)].front());
        check("el arbol propio tiene version sencilla y tronco solido", !tree.near_.empty() && !tree.far_.empty() && tree.near_.size() <= 3300 * 3 && tree.far_.size() <= 400 * 3 && tree.trunkRadius > 0.15f && tree.trunkRadius < 0.6f,
              std::to_string(tree.near_.size() / 3) + " -> " + std::to_string(tree.far_.size() / 3) + " triangulos, tronco " + std::to_string(tree.trunkRadius));
        const auto& car = kit->vehicles[0][0];
        int wheels[2] = {};
        for (const auto& v : car.mesh) {
            if (v.misc[1] == oge::kCkWheelFront) ++wheels[0];
            if (v.misc[1] == oge::kCkWheelRear) ++wheels[1];
        }
        check("el auto propio tiene ruedas que giran", wheels[0] > 0 && wheels[1] > 0 && car.wheelRadius > 0.25f && car.wheelRadius < 0.45f, "radio " + std::to_string(car.wheelRadius));
        check("un modelo 100 veces mas grande se corrige", !kit->messages[1].empty(), kit->messages[1].empty() ? "" : kit->messages[1][0]);

        check("se guarda dentro del proyecto", oge::SaveOgeScene(path, scene, &err), err);
        oge::Scene loaded;
        const bool ok = oge::LoadOgeScene(path, loaded, &err);
        check("y se abre igual, sin Blender", ok && loaded.landBase && loaded.cityBase && loaded.landBase->bytes == scene.landBase->bytes && loaded.cityBase->bytes == scene.cityBase->bytes && loaded.landBase->stamp == scene.landBase->stamp, err);
        oge::SyncTerrain(loaded);
        check("el mundo usa esos modelos", loaded.terrainWorld->Kit().ownModels[0] == 7 && loaded.terrainWorld->City()->Kit().ownModels[1] == 12);

        // Saved elsewhere
        const std::string copy = oge::PathToUtf8(dir / "Copia.oge");
        bases.Saved(scene, copy, path);
        check("al guardar con otro nombre, la base se copia", fs::exists(oge::BlenderBases::FileOf(copy, false), ec) && fs::file_size(oge::BlenderBases::FileOf(copy, false), ec) == fs::file_size(land, ec));

        bool isError = false;
        bases.Request(scene, path, oge::BlenderBaseAction::Restore, false, message, isError);
        Wait(bases, scene, path, message);
        int files = 0;
        for (const auto& f : fs::directory_iterator(dir, ec)) files += f.path().filename().u8string().find(u8"Mi juego - Base Terreno") == 0 ? 1 : 0;
        check("volver al estilo original conserva el archivo del usuario", !isError && files == 2 && scene.landBase && scene.landBase->bytes.empty() && !scene.cityBase->bytes.empty(), message);
    }
    {   // The .blend is missing: the style of the project is never replaced
        oge::Scene loaded;
        oge::BlenderBases bases;
        fs::remove(oge::BlenderBases::FileOf(path, true), ec);
        check("se abre el proyecto", oge::LoadOgeScene(path, loaded, &err), err);
        bases.Saved(loaded, path, path);
        Wait(bases, loaded, path, message);
        check("sin su .blend, el estilo propio se conserva", loaded.cityBase && !loaded.cityBase->bytes.empty() && !fs::exists(oge::BlenderBases::FileOf(path, true), ec));
    }
    fs::remove_all(dir, ec);
    std::cout << "[OGE] Bases de Blender: " << (all ? "OK" : "FALLO") << "\n";
    return all ? 0 : 1;
}

/// The project and its two .blend files.
int GenerateBasesDemo(const std::string& path) {
    oge::Scene s;
    std::string err;
    bool ok = oge::CreateCityDemoScene(s, &err);
    s.name = "Bases de Blender";
    oge::ApplyCityKind(s.city, oge::CityKind::BigCity);
    s.city.infinite = false;
    s.city.sizeMeters = 1200.0f;
    s.cameraYaw = 1.2f;
    s.terrain.enabled = true;
    for (const bool city : {false, true}) {
        const auto file = oge::BlenderBases::FileOf(path, city);
        std::error_code ec;
        std::filesystem::remove(file, ec);
        ok = ok && oge::CreateBlenderBase(city, file, &err) && Restyle(file, city, &err);
        if (ok) (city ? s.cityBase : s.landBase) = oge::ReadBlenderBase(file, &err);
        ok = ok && (city ? s.cityBase : s.landBase);
    }
    ok = ok && oge::SaveOgeScene(path, s, &err);
    std::cout << "[OGE] " << (ok ? "Demo generada: " + path : err) << "\n";
    return ok ? 0 : 1;
}

/// Fingerprint of the built-in style, to prove that a change does not alter it.
int RunStyleHash() {
    Print city;
    for (int seed : {1992, 7, 5521}) {
        for (int kind = 0; kind < 6; ++kind) {
            oge::CitySettings s;
            s.enabled = true;
            s.seed = seed;
            oge::ApplyCityKind(s, static_cast<oge::CityKind>(kind));
            const oge::CityPlan plan(s);
            for (int j = -5; j <= 5; j += 1) {
                for (int i = -5; i <= 5; i += 2) {
                    const auto c = oge::BuildCityCell(plan, i, j, true);
                    for (const auto* v : {&c->base, &c->detail}) city.Add(v->data(), v->size() * sizeof(oge::CityVertex));
                    city.Add(c->solids.data(), c->solids.size() * sizeof(glm::vec3));
                    city.Groups(c->plants);
                    for (const auto& l : c->lamps) city.Pod(l);
                    for (const auto& p : c->parked) { city.Pod(p.pos); city.Pod(p.yaw); city.Pod(p.type); city.Pod(p.seed); }
                }
            }
        }
    }
    Print land;
    oge::Scene scene;
    scene.terrain.enabled = true;
    oge::SyncTerrain(scene);
    for (int j = -3; j <= 3; ++j) {
        for (int i = -3; i <= 3; ++i) land.Groups(scene.terrainWorld->ChunkObjects(i * 3, j * 3, true)->groups);
    }
    std::cout << "ciudad " << std::hex << city.h << "  terreno " << land.h << std::dec << "\n";
    return 0;
}

} // namespace oge_editor
