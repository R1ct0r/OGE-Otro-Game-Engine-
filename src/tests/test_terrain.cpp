// Procedural terrain: self-test (--verify-terrain) and picture tool (--terrain-shot).

#include "tests/self_tests.hpp"

#include "core/gl_loader.hpp"
#include "material/ogre_material.hpp"
#include "material/texture_manager.hpp"
#include "physics/boge_world.hpp"
#include "physics/fego_fluid.hpp"
#include "physics/physics_world.hpp"
#include "physics/zego_live.hpp"
#include "procgen/terrain_world.hpp"
#include "render/renderer.hpp"
#include "scene/camera.hpp"
#include "scene/oge_format.hpp"
#include "scene/pego_demo_scenes.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <thread>

namespace oge_editor {

namespace {

constexpr int kW = 1000, kH = 560;

/// Renders a terrain scene in a hidden window. Returns RGB pixels (bottom row first), empty without OpenGL.
struct TerrainCameraShot {
    GLFWwindow* win = nullptr;
    oge::Renderer renderer;
    oge::TextureManager textures;
    oge::OgreMaterialLibrary materials;

    bool Open() {
        if (!glfwInit()) return false;
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        win = glfwCreateWindow(kW, kH, "OGE_Terrain", nullptr, nullptr);
        if (!win) return false;
        glfwMakeContextCurrent(win);
        return oge::LoadOpenGLFunctions() && renderer.Initialize();
    }
    void Close() {
        renderer.Shutdown();
        textures.Shutdown();
        if (win) glfwDestroyWindow(win);
        glfwTerminate();
    }
    std::vector<uint8_t> Take(oge::Scene& scene, const glm::vec3& target, float distance, float yaw, float pitch, bool ogre, bool play, double* outMs = nullptr) {
        oge::SyncTerrain(scene);
        oge::Camera cam;
        cam.FrameScene(target, distance, yaw, pitch);
        cam.SetFarPlane(scene.terrain.viewDistance + 250.0f);
        const oge::ViewportRect vp{0, 0, kW, kH};
        const oge::TransformGuideOverlay guide{};
        auto frame = [&](float t) {
            renderer.RenderScene(cam, kW, kH, vp, scene, materials, textures, 0, ogre ? oge::RenderMode::OGRE : oge::RenderMode::Normal, t, 0.3f, 0.0f, guide, play);
        };
        frame(5.0f);
        for (int i = 0; i < 400 && scene.terrainWorld->Busy(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            frame(5.0f);
        }
        for (int i = 0; i < 40; ++i) frame(5.0f + 0.1f * static_cast<float>(i));
        glFinish();
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 20; ++i) frame(10.0f);
        glFinish();
        if (outMs) *outMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20.0;
        std::vector<uint8_t> px(static_cast<size_t>(kW * kH * 3));
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, kW, kH, GL_RGB, GL_UNSIGNED_BYTE, px.data());
        return px;
    }
};

} // namespace

/// Prints where the bridges, waterfalls and some plants and rocks of a seed are.
int ListTerrainPlaces(int seed) {
    oge::Scene s;
    s.terrain.enabled = true;
    s.terrain.seed = seed;
    oge::SyncTerrain(s);
    const oge::TerrainGenerator& g = s.terrainWorld->Generator();
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            for (int d = 0; d < 3; ++d) {
                const auto r = g.PathEdge(x, y, d);
                if (r) for (const auto& b : r->bridges) std::cout << "puente " << b.a.x << " " << b.a.y << " -> " << b.b.x << " " << b.b.y << "\n";
            }
        }
    }
    int seen[oge::kTerrainAssetCount] = {};
    for (int c = 0; c < 16; ++c) {
        const auto cell = s.terrainWorld->ChunkObjects(c % 4 - 2, c / 4 - 2, true);
        for (const auto& k : cell->groups) {
            if (!k.items.empty() && seen[static_cast<int>(k.asset)]++ < 4) std::cout << "objeto " << static_cast<int>(k.asset) << " en " << k.items[0].pos.x << " " << k.items[0].pos.y << "\n";
        }
    }
    for (float y = -700.0f; y < 700.0f; y += 3.0f) {
        for (float x = -700.0f; x < 700.0f; x += 3.0f) {
            const auto a = g.Sample({x, y}), b = g.Sample({x + 3.0f, y});
            if (a.UnderWater() && b.UnderWater() && std::abs(a.waterLevel - b.waterLevel) > 2.5f) std::cout << "cascada " << x << " " << y << " salto " << a.waterLevel - b.waterLevel << " suelo " << a.height << "\n";
        }
    }
    return 0;
}

/// Each line of the list: file seed x y height yaw pitch distance season weather ogre
int RunTerrainShots(const std::string& listPath) {
    std::ifstream list(listPath);
    TerrainCameraShot shot;
    if (!list || !shot.Open()) return 1;
    std::string line;
    oge::Scene scene;
    if (!oge::CreateTerrainDemoScene(scene)) std::cout << "Sin personaje\n";
    shot.renderer.UploadSceneAssets(scene);
    while (std::getline(list, line)) {
        std::istringstream in(line);
        std::string file;
        float x = 0, y = 0, h = 2, yaw = 0, pitch = 0.2f, dist = 8;
        int ogre = 1;
        if (!(in >> file >> scene.terrain.seed >> x >> y >> h >> yaw >> pitch >> dist >> scene.terrain.season >> scene.terrain.weather >> ogre)) continue;
        UseTestBases(scene);
        oge::SyncTerrain(scene);
        const float z = scene.terrainWorld->HeightAt({x, y});
        double ms = 0.0;
        const auto px = shot.Take(scene, {x, y, z + h}, dist, yaw, pitch, ogre != 0, true, &ms);
        std::ofstream out(file, std::ios::binary);
        out << "P6\n" << kW << " " << kH << "\n255\n";
        for (int r = kH - 1; r >= 0; --r) out.write(reinterpret_cast<const char*>(px.data()) + static_cast<size_t>(r) * kW * 3, kW * 3);
        std::cout << file << "  " << ms << " ms/cuadro, " << shot.renderer.LastFrameDrawnCount() << " dibujos, suelo " << z << "\n";
    }
    scene.terrainWorld.reset();
    shot.Close();
    return 0;
}

/// Films a run with everything at its shortest (view, season, weather), to look for jumps between frames.
/// spec: "prefix seed x y yaw speed seconds every season weather auto camDistance"
int RunTerrainFilm(const std::string& spec) {
    std::istringstream in(spec);
    std::string prefix;
    oge::Scene scene;
    TerrainCameraShot shot;
    if (!shot.Open() || !oge::CreateTerrainDemoScene(scene)) return 1;
    std::erase_if(scene.objects, [](const oge::SceneObject& o) { return o.shape == oge::ShapeType::Light; });
    float x = 0, y = 0, yaw = 0, speed = 5, seconds = 5, dist = 5;
    int every = 10, automatic = 0;
    in >> prefix >> scene.terrain.seed >> x >> y >> yaw >> speed >> seconds >> every >> scene.terrain.season >> scene.terrain.weather >> automatic >> dist;
    scene.terrain.viewDistance = 300.0f;
    scene.terrain.treeDistance = 230.0f;
    scene.terrain.grassDistance = 100.0f;
    scene.terrain.seasonAuto = scene.terrain.weatherAuto = automatic != 0;
    scene.terrain.seasonMinutes = scene.terrain.weatherMinutes = 0.5f;
    oge::SyncTerrain(scene);
    shot.renderer.UploadSceneAssets(scene);
    oge::SceneObject* hero = nullptr;
    for (auto& o : scene.objects) {
        if (o.shape == oge::ShapeType::Character) hero = &o;
    }
    oge::Camera cam;
    const oge::ViewportRect vp{0, 0, kW, kH};
    const oge::TransformGuideOverlay guide{};
    const int frames = static_cast<int>(seconds * 60.0f);
    for (int f = -60; f < frames; ++f) {
        const float t = static_cast<float>(f + 60) / 60.0f;
        cam.FrameScene({x, y, scene.terrainWorld->HeightAt({x, y}) + 1.2f}, dist, yaw, 0.25f);
        if (f >= 0) {
            const glm::vec2 ahead = glm::normalize(glm::vec2(cam.Forward())) * speed / 60.0f;
            x += ahead.x;
            y += ahead.y;
        }
        const glm::vec3 feet(x, y, scene.terrainWorld->HeightAt({x, y}));
        if (hero) {
            hero->position = feet;
            hero->rotation = glm::angleAxis(std::atan2(cam.Forward().y, cam.Forward().x) + 1.5708f, glm::vec3(0, 0, 1));
        }
        cam.FrameScene(feet + glm::vec3(0, 0, 1.2f), dist, yaw, 0.25f);
        cam.SetFarPlane(550.0f);
        auto draw = [&] { shot.renderer.RenderScene(cam, kW, kH, vp, scene, shot.materials, shot.textures, 0, oge::RenderMode::OGRE, t, 0.3f, 0.0f, guide, true); };
        draw();
        for (int i = 0; i < 400 && f == -60 && scene.terrainWorld->Busy(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            draw();
        }
        if (f < 0 || f % every) continue;
        std::vector<uint8_t> px(static_cast<size_t>(kW * kH * 3));
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, kW, kH, GL_RGB, GL_UNSIGNED_BYTE, px.data());
        std::ofstream out(prefix + std::to_string(1000 + f / every) + ".ppm", std::ios::binary);
        out << "P6\n" << kW << " " << kH << "\n255\n";
        for (int r = kH - 1; r >= 0; --r) out.write(reinterpret_cast<const char*>(px.data()) + static_cast<size_t>(r) * kW * 3, kW * 3);
    }
    scene.terrainWorld.reset();
    shot.Close();
    return 0;
}

// ---------------------------------------------------------------------------------------------------------- Self-test

namespace {

struct Check {
    bool all = true;
    void operator()(const std::string& what, bool ok, const std::string& detail = {}) {
        all = all && ok;
        std::cout << "[OGE] Terreno - " << what << (detail.empty() ? "" : " (" + detail + ")") << " -> " << (ok ? "OK" : "FALLO") << "\n";
    }
};

std::string Num(float v) {
    std::ostringstream s;
    s.precision(3);
    s << v;
    return s.str();
}

oge::SceneObject* Player(oge::Scene& s) {
    for (auto& o : s.objects) {
        if (o.shape == oge::ShapeType::Character) return &o;
    }
    return nullptr;
}

/// First place (spiral search) that satisfies the condition.
template <typename F>
bool FindPlace(const oge::TerrainGenerator& g, float reach, float step, F&& ok, glm::vec2& out) {
    for (float r = 30.0f; r < reach; r += step) {
        for (float a = 0.0f; a < 6.28f; a += step / r) {
            const glm::vec2 p(std::cos(a) * r, std::sin(a) * r);
            if (ok(g.Sample(p))) {
                out = p;
                return true;
            }
        }
    }
    return false;
}

void GeneratorChecks(Check& check) {
    oge::Scene a, b;
    a.terrain.enabled = b.terrain.enabled = true;
    oge::SyncTerrain(a);
    oge::SyncTerrain(b);
    float worst = 0.0f, differs = 0.0f;
    for (int c = -3; c < 3; ++c) {
        const auto left = a.terrainWorld->Chunk(c, 1, true), right = a.terrainWorld->Chunk(c + 1, 1, true), again = b.terrainWorld->Chunk(c, 1, true);
        for (int y = 0; y <= oge::kTerrainQuads; ++y) {
            worst = std::max(worst, std::abs(left->Height(oge::kTerrainQuads, y) - right->Height(0, y)));
            differs = std::max(differs, std::abs(left->Height(y, y) - again->Height(y, y)));
        }
    }
    check("los tramos encajan sin grietas", worst < 0.002f, Num(worst) + " m");
    check("la misma semilla da el mismo mundo", differs == 0.0f);

    // Every path is walkable and reaches the next crossing
    const oge::TerrainGenerator& g = a.terrainWorld->Generator();
    int routes = 0, steep = 0, points = 0, off = 0;
    for (int y = -3; y <= 3; ++y) {
        for (int x = -3; x <= 3; ++x) {
            for (int d = 0; d < 3; ++d) {
                const auto r = g.PathEdge(x, y, d);
                if (!r) continue;
                ++routes;
                for (size_t i = 1; i < r->points.size(); ++i) {
                    const glm::vec3 q = r->points[i] - r->points[i - 1];
                    ++points;
                    if (std::abs(q.z) > 0.9f * glm::length(glm::vec2(q))) ++steep;
                    if (!r->overWater[i - 1] && i + 1 < r->points.size() && std::abs(g.Sample(glm::vec2(r->points[i])).height - r->points[i].z) > 1.2f) ++off;
                }
            }
        }
    }
    check("caminos interconectados", routes > 30, std::to_string(routes) + " tramos");
    check("caminos transitables", steep * 100 < points && off * 25 < points, std::to_string(steep) + " cuestas fuertes y " + std::to_string(off) + " desajustes de " + std::to_string(points));

    // Saving
    oge::Scene s;
    s.terrain.enabled = true;
    s.terrain.seed = 4321;
    s.terrain.swimMinMeters = 17.0f;
    s.terrain.season = 3;
    s.terrain.biomeAmount[4] = 0.25f;
    s.terrain.infinite = false;
    const std::string file = (std::filesystem::temp_directory_path() / "oge_terrain_test.oge").string();
    oge::Scene loaded;
    std::string err;
    const bool io = oge::SaveOgeScene(file, s, &err) && oge::LoadOgeScene(file, loaded, &err);
    check("guardar y abrir el proyecto conserva los parametros", io && loaded.terrain == s.terrain, err);
    std::error_code ec;
    std::filesystem::remove(file, ec);
}

/// The detailed ground (the one with the painted paths) must never blink back to its far version.
void SteadyChecks(Check& check) {
    oge::Scene s;
    s.terrain.enabled = true;
    s.terrain.viewDistance = 300.0f;
    int blinks = 0, coarser = 0;
    for (const glm::vec2 at : {glm::vec2(0.0f), glm::vec2(20.0f, -35.0f), glm::vec2(90.0f, 70.0f)}) {
        for (const float base : {256.0f, 512.0f, 1024.0f}) {
            s.terrain.baseSizeMeters = base;
            s.terrainWorld.reset();
            oge::SyncTerrain(s);
            oge::TerrainWorld& w = *s.terrainWorld;
            const glm::vec3 eye(at, w.HeightAt(at) + 3.0f);
            float time = 0.0f;
            auto step = [&](bool playing) { w.Update(eye, time += 0.007f, playing); };
            auto load = [&](bool playing) {
                step(playing);
                for (int i = 0, calm = 0; i < 4000 && calm < 5; ++i) {
                    calm = w.Busy() ? 0 : calm + 1;
                    std::this_thread::sleep_for(std::chrono::milliseconds(2));
                    step(playing);
                }
            };
            auto level = [&](const glm::vec2& p) {
                for (const auto& t : w.Tiles()) {
                    if (glm::all(glm::greaterThanEqual(p, t->origin)) && glm::all(glm::lessThan(p, t->origin + t->size))) return t->level;
                }
                return 99;
            };
            auto around = [&] {
                std::vector<int> out;
                for (int i = 0; i < 49; ++i) out.push_back(level(glm::vec2(static_cast<float>(i % 7 - 3), static_cast<float>(i / 7 - 3)) * 34.0f + at));
                return out;
            };
            load(false);
            const auto editor = around();
            step(true); // P
            const auto play = around();
            for (size_t i = 0; i < play.size(); ++i) coarser += play[i] > editor[i];
            load(true);
            const auto still = around();
            for (int f = 0; f < 2200; ++f) {
                step(true);
                blinks += around() != still;
            }
        }
    }
    check("el suelo no parpadea al quedarse quieto", blinks == 0, std::to_string(blinks) + " cuadros");
    check("el suelo no pierde detalle al pulsar P", coarser == 0, std::to_string(coarser) + " puntos");
}

template <typename F>
void JudgeBodies(Check& check, const oge::Scene& scene, F&& over) {
    float low = 1e9f;
    std::string name;
    for (const auto& o : scene.objects) {
        if (o.motion != oge::MotionType::Dynamic || !o.physicsEnabled || o.zego.enabled || o.shape == oge::ShapeType::Character) continue;
        if (over(o.position) < low) {
            low = over(o.position);
            name = o.name;
        }
    }
    check("ningun objeto atraviesa el suelo", low > -0.05f, name + " " + Num(low) + " m");
}

void PhysicsChecks(Check& check) {
    oge::Scene scene;
    if (!oge::CreateTerrainDemoScene(scene)) {
        check("escena de prueba", false);
        return;
    }
    scene.terrain.weatherAuto = scene.terrain.seasonAuto = false;
    oge::SceneObject far_; // Far from the character: it needs its own ground
    far_.id = 9001;
    far_.name = "Caja Lejana";
    far_.shape = oge::ShapeType::Box;
    far_.halfExtents = glm::vec3(0.4f);
    far_.physicsEnabled = true;
    far_.motion = oge::MotionType::Dynamic;
    oge::ApplyPegoPreset(far_, oge::PegoPreset::Wood);
    oge::SyncTerrain(scene);
    const oge::TerrainGenerator& g = scene.terrainWorld->Generator();
    far_.initialPosition = far_.position = glm::vec3(700.0f, -420.0f, g.Sample({700.0f, -420.0f}).height + 6.0f);
    scene.objects.push_back(far_);
    glm::vec2 lake(0.0f);
    const bool hasLake = FindPlace(g, 1500.0f, 8.0f, [](const oge::TerrainSample& t) { return t.swimmable && t.UnderWater() && t.waterLevel - t.height > 2.2f; }, lake);
    check("hay agua profunda con box de nado", hasLake);
    far_.id = 9002;
    far_.name = "Caja en el Lago";
    far_.initialPosition = far_.position = glm::vec3(lake, g.Sample(lake).waterLevel + 1.5f);
    scene.objects.push_back(far_);

    oge::PhysicsWorld physics;
    oge::BogeBlastWorld boge;
    oge::FegoFluidWorld fego;
    oge::ZegoLiveWorld zego;
    physics.BuildFromScene(scene);
    boge.BuildFromScene(scene, physics);
    fego.BuildFromScene(scene, &physics);

    const float dt = 1.0f / 60.0f;
    float clock = 0.0f;
    double slowest = 0.0, total = 0.0;
    int steps = 0;
    const uint32_t playerId = Player(scene)->id;
    auto step = [&](const glm::vec3& velocity, bool everything) {
        const auto t0 = std::chrono::steady_clock::now();
        oge::SceneObject& c = *scene.FindById(playerId);
        physics.StepCharacter(scene, c, velocity, false, 6.0f, false, 0.35f, dt);
        physics.Step(scene, dt);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        slowest = std::max(slowest, ms);
        total += ms;
        ++steps;
        if (everything) {
            boge.Step(scene, physics, dt);
            fego.Step(scene, &physics, dt, clock);
            fego.ApplyBuoyancyToBodies(scene, physics, dt);
            zego.Step(scene, dt, c.position);
        }
        clock += dt;
    };
    const oge::TerrainWorld& tw = *scene.terrainWorld;
    auto over = [&](const glm::vec3& p) { return p.z - tw.HeightAt(glm::vec2(p)); };

    // Every physics system at once on the terrain
    uint32_t wallId = 0;
    for (const auto& o : scene.objects) {
        if (o.boge.enabled) wallId = o.id;
    }
    for (int i = 0; i < 60; ++i) step(glm::vec3(0.0f), true);
    check("el personaje se apoya en el suelo", std::abs(over(Player(scene)->position)) < 0.12f && physics.GetCharacterState(playerId).grounded, Num(over(Player(scene)->position)) + " m");
    const bool hit = wallId && boge.ApplyDamageAtWorldPoint(scene, physics, wallId, scene.FindById(wallId)->position, {1, 0, 0}, 500.0f, 3.0f, 4.0f);
    for (int i = 0; i < 240; ++i) step(glm::vec3(0.0f), true);
    JudgeBodies(check, scene, over);
    check("muro rompible sobre el terreno", hit);
    float clothLow = 1e9f;
    bool clothOk = true;
    int cloths = 0;
    for (const auto& o : scene.objects) {
        if (!o.zego.enabled) continue;
        ++cloths;
        for (const auto& v : o.softBodyDeformedVertices) {
            clothOk = clothOk && std::isfinite(v.position.x + v.position.y + v.position.z);
            clothLow = std::min(clothLow, over(v.position + o.position));
        }
    }
    check("la tela se posa en el terreno", cloths > 0 && clothOk && clothLow > -0.06f && clothLow < 0.6f, "punto mas bajo " + Num(clothLow) + " m");
    float surf = 0.0f;
    glm::vec2 flow(0.0f);
    bool fluid = false;
    for (const auto& o : scene.objects) {
        if (o.shape == oge::ShapeType::Fluid && o.fluid.role == oge::FegoFluidRole::Container) {
            fluid = fego.SampleSurface(scene, o.position, surf, flow) && surf > tw.HeightAt(glm::vec2(o.position)) + 0.05f;
        }
    }
    check("el fluido se apoya en el terreno", fluid, "superficie " + Num(surf) + " m");
    const glm::vec3 fp = scene.FindById(9001)->position, lp = scene.FindById(9002)->position;
    check("una caja lejana tambien tiene suelo", over(fp) > 0.0f && over(fp) < 1.5f, Num(over(fp)) + " m");
    oge::TerrainWaterInfo w;
    const bool wet = tw.WaterAt(glm::vec2(lp), w);
    check("una caja flota en el lago", wet && std::abs(lp.z - w.surfaceZ) < 0.6f, Num(lp.z - w.surfaceZ) + " m");

    // Long run far beyond the base terrain
    slowest = total = 0.0;
    steps = 0;
    float deepest = 0.0f, highest = 0.0f;
    glm::vec3 last = Player(scene)->position;
    float stuck = 0.0f, walked = 0.0f, dir = 0.4f;
    for (int i = 0; i < 60 * 150; ++i) {
        step(glm::vec3(std::cos(dir), std::sin(dir), 0.0f) * 9.0f, false);
        const glm::vec3 p = Player(scene)->position;
        const float moved = glm::length(glm::vec2(p - last));
        walked += moved;
        stuck = moved < 0.02f ? stuck + dt : 0.0f;
        if (stuck > 0.4f) { // A cliff or a tree: turn
            dir += 1.1f;
            stuck = 0.0f;
        } else if (i % 240 == 0) {
            dir = 0.4f;
        }
        last = p;
        deepest = std::min(deepest, over(p));
        highest = std::max(highest, over(p));
    }
    check("caminar lejos sin atravesar el suelo", deepest > -0.3f && walked > 600.0f, std::to_string(static_cast<int>(walked)) + " m recorridos, minimo " + Num(deepest) + " m");
    std::cout << "[OGE] Terreno - fisica por paso: media " << total / steps << " ms, peor " << slowest << " ms\n";

    // Swimming
    physics.TeleportCharacter(playerId, glm::vec3(lake, g.Sample(lake).waterLevel + 0.5f));
    for (int i = 0; i < 180; ++i) step(glm::vec3(0.0f), false);
    check("el personaje nada en el lago", physics.GetCharacterState(playerId).inWater, "profundidad " + Num(g.Sample(lake).waterLevel - g.Sample(lake).height) + " m");
    size_t boxes = 0;
    float gap = 0.0f;
    const auto tile = scene.terrainWorld->Chunk(static_cast<int>(std::floor(lake.x / oge::kTerrainChunk)), static_cast<int>(std::floor(lake.y / oge::kTerrainChunk)), true);
    boxes = tile->swimBoxes.size();
    for (const auto& b : tile->swimBoxes) gap = std::max(gap, b.lo.z - b.hi.z);
    check("boxes de nado automaticas", boxes > 0 && gap <= 0.0f, std::to_string(boxes) + " en ese tramo");

    // A larger minimum removes small boxes
    scene.terrain.swimMinMeters = 60.0f;
    oge::SyncTerrain(scene);
    glm::vec2 stream(0.0f);
    const bool narrow = FindPlace(scene.terrainWorld->Generator(), 1200.0f, 5.0f, [](const oge::TerrainSample& t) { return t.UnderWater() && !t.swimmable; }, stream);
    float depth = 0.0f;
    if (narrow) {
        const auto q = scene.terrainWorld->Generator().Sample(stream);
        depth = q.waterLevel - q.height;
    }
    check("el agua mas pequena que el minimo se vadea", narrow && depth < 1.0f, Num(depth) + " m");

    // Finite world: nobody leaves it
    scene.terrain.infinite = false;
    scene.terrain.baseSizeMeters = 256.0f;
    physics.BuildFromScene(scene);
    physics.TeleportCharacter(playerId, {110.0f, 0.0f, scene.terrainWorld->HeightAt({110.0f, 0.0f}) + 0.1f});
    for (int i = 0; i < 600; ++i) step(glm::vec3(8.0f, 0.0f, 0.0f), false);
    check("sin 'infinito' hay un limite solido", Player(scene)->position.x < 128.5f, "x = " + Num(Player(scene)->position.x));
    zego.Clear();
    boge.Clear(&physics);
    fego.Clear();
}

} // namespace

int RunTerrainSelfTest() {
    Check check;
    GeneratorChecks(check);
    SteadyChecks(check);
    PhysicsChecks(check);
    std::cout << "[OGE] Terreno procedural: " << (check.all ? "OK" : "FALLO") << "\n";
    return check.all ? 0 : 1;
}

int GenerateTerrainDemo(const std::string& path) {
    oge::Scene demo;
    std::string err;
    if (!oge::CreateTerrainDemoScene(demo, &err) || !oge::SaveOgeScene(path, demo, &err)) {
        std::cerr << "[OGE] " << err << "\n";
        return 1;
    }
    std::cout << "[OGE] Demo Terreno generada: " << path << "\n";
    return 0;
}

} // namespace oge_editor
