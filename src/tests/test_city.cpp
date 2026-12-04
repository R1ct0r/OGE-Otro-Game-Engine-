// Procedural city: self-test (--verify-city) and picture tool (--city-shot).

#include "tests/self_tests.hpp"

#include "core/gl_loader.hpp"
#include "material/ogre_material.hpp"
#include "material/texture_manager.hpp"
#include "physics/physics_world.hpp"
#include "procgen/city_world.hpp"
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

constexpr int kW = 1280, kH = 720;

struct CityCamera {
    GLFWwindow* win = nullptr;
    oge::Renderer renderer;
    oge::TextureManager textures;
    oge::OgreMaterialLibrary materials;
    float time = 5.0f;

    bool Open() {
        if (!glfwInit()) return false;
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        win = glfwCreateWindow(kW, kH, "OGE_City", nullptr, nullptr);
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
    void Frame(oge::Scene& scene, const oge::Camera& cam, bool ogre, bool play, float dt) {
        time += dt;
        const oge::ViewportRect vp{0, 0, kW, kH};
        renderer.RenderScene(cam, kW, kH, vp, scene, materials, textures, 0, ogre ? oge::RenderMode::OGRE : oge::RenderMode::Normal, time, 0.3f, 0.0f, oge::TransformGuideOverlay{}, play);
    }
    void Load(oge::Scene& scene, const oge::Camera& cam, bool ogre, bool play) {
        Frame(scene, cam, ogre, play, 0.01f);
        for (int i = 0, calm = 0; i < 4000 && calm < 4; ++i) {
            calm = scene.terrainWorld->Busy() || scene.terrainWorld->City()->Busy() ? 0 : calm + 1;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            Frame(scene, cam, ogre, play, 0.001f);
        }
    }
    void Save(const std::string& file) {
        std::vector<uint8_t> px(static_cast<size_t>(kW * kH * 3));
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, kW, kH, GL_RGB, GL_UNSIGNED_BYTE, px.data());
        Write(file, px);
    }
    static void Write(const std::string& file, const std::vector<uint8_t>& px) {
        std::ofstream out(file, std::ios::binary);
        out << "P6\n" << kW << " " << kH << "\n255\n";
        for (int r = kH - 1; r >= 0; --r) out.write(reinterpret_cast<const char*>(px.data()) + static_cast<size_t>(r) * kW * 3, kW * 3);
    }
};

} // namespace

/// Each line: file kind seed x y height yaw pitch distance season weather hour lifeSeconds ogre play endless terrain
int RunCityShots(const std::string& listPath) {
    std::ifstream list(listPath);
    CityCamera shot;
    if (!list || !shot.Open()) return 1;
    oge::Scene scene;
    if (!oge::CreateCityDemoScene(scene)) std::cout << "Sin personaje\n";
    shot.renderer.UploadSceneAssets(scene);
    std::string line;
    while (std::getline(list, line)) {
        std::istringstream in(line);
        std::string file;
        int kind = 3, ogre = 1, play = 1;
        float x = 0, y = 0, h = 2, yaw = 0, pitch = 0.2f, dist = 8, life = 0;
        if (!(in >> file >> kind >> scene.city.seed >> x >> y >> h >> yaw >> pitch >> dist >> scene.terrain.season >> scene.terrain.weather >> scene.city.hour >> life)) continue;
        int endless = 1, terrain = 0;
        in >> ogre >> play >> endless >> terrain;
        oge::ApplyCityKind(scene.city, static_cast<oge::CityKind>(kind));
        scene.city.hourAuto = false;
        scene.city.infinite = endless != 0;
        scene.terrain.enabled = terrain != 0;
        UseTestBases(scene);
        oge::SyncTerrain(scene);
        const float z = scene.terrainWorld->HeightAt({x, y});
        oge::Camera cam;
        cam.FrameScene({x, y, z + h}, dist, yaw, pitch);
        cam.SetFarPlane(scene.terrain.viewDistance + 250.0f);
        const auto t0 = std::chrono::steady_clock::now();
        shot.Load(scene, cam, ogre != 0, play != 0);
        const double load = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        for (float t = 0.0f; t < life; t += 1.0f / 30.0f) {
            scene.terrainWorld->Update(cam.Position(), shot.time += 1.0f / 30.0f, true, cam.Forward());
            scene.terrainWorld->City()->UpdateLife(1.0f / 30.0f, {});
        }
        for (int i = 0; i < 5; ++i) shot.Frame(scene, cam, ogre != 0, play != 0, 0.016f);
        glFinish();
        const auto t1 = std::chrono::steady_clock::now();
        for (int i = 0; i < 20; ++i) shot.Frame(scene, cam, ogre != 0, play != 0, 0.0f);
        glFinish();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count() / 20.0;
        shot.Save(file);
        size_t verts = 0;
        for (const auto& c : scene.terrainWorld->City()->Cells()) verts += c->base.size() + c->detail.size();
        std::cout << file << "  " << ms << " ms/cuadro, carga " << load << " s, " << scene.terrainWorld->City()->Cells().size() << " manzanas, " << verts / 1000 << "k vertices, "
                  << scene.terrainWorld->City()->Traffic().Cars().size() << " autos, " << shot.renderer.LastFrameDrawnCount() << " dibujos\n";
    }
    scene.terrainWorld.reset();
    shot.Close();
    return 0;
}

/// Runs along a street looking for jumps between frames. spec: "prefix kind x y yaw speed seconds hour"
int RunCityFilm(const std::string& spec) {
    std::istringstream in(spec);
    std::string prefix;
    int kind = 3;
    float x = 0, y = 0, yaw = 0, speed = 6, seconds = 10;
    oge::Scene scene;
    CityCamera shot;
    if (!shot.Open() || !oge::CreateCityDemoScene(scene)) return 1;
    scene.city.hourAuto = scene.terrain.weatherAuto = false;
    in >> prefix >> kind >> x >> y >> yaw >> speed >> seconds >> scene.city.hour;
    scene.objects.clear();
    oge::ApplyCityKind(scene.city, static_cast<oge::CityKind>(kind));
    oge::SyncTerrain(scene);
    oge::Camera cam;
    auto aim = [&] {
        cam.FrameScene({x, y, scene.terrainWorld->HeightAt({x, y}) + 1.8f}, 5.0f, yaw, 0.12f);
        cam.SetFarPlane(scene.terrain.viewDistance + 250.0f);
    };
    aim();
    shot.Load(scene, cam, true, true);
    std::vector<uint8_t> px(static_cast<size_t>(kW * kH * 3)), last, before;
    std::vector<float> change;
    int dumps = 0;
    const int frames = static_cast<int>(seconds * 60.0f);
    for (int f = 0; f < frames; ++f) {
        const glm::vec2 ahead = glm::normalize(glm::vec2(cam.Forward())) * speed / 60.0f;
        x += ahead.x;
        y += ahead.y;
        aim();
        scene.terrainWorld->City()->UpdateLife(1.0f / 60.0f, {});
        shot.Frame(scene, cam, true, true, 1.0f / 60.0f);
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, kW, kH, GL_RGB, GL_UNSIGNED_BYTE, px.data());
        if (!before.empty()) { // A glitch is a frame unlike the one before and the one after
            size_t odd = 0;
            for (size_t i = 0; i < px.size(); i += 12) {
                const int a = before[i], b = last[i], c = px[i];
                odd += (b - a > 50 && b - c > 50) || (a - b > 50 && c - b > 50);
            }
            change.push_back(static_cast<float>(odd) * 1200.0f / static_cast<float>(px.size()));
            if (change.back() > 1.0f && dumps < 3) { // The three frames, to look at them
                int k = 0;
                for (const auto* img : {&before, &last, &px}) CityCamera::Write(prefix + "_raro" + std::to_string(dumps) + std::to_string(k++) + ".ppm", *img);
                ++dumps;
            }
        }
        before = last;
        last = px;
        if (f % 60 == 0) shot.Save(prefix + std::to_string(f / 60) + ".ppm");
    }
    float worst = 0.0f, sum = 0.0f;
    size_t at = 0;
    for (size_t i = 0; i < change.size(); ++i) {
        sum += change[i];
        if (change[i] > worst) worst = change[i], at = i;
    }
    std::cout << "Pixeles que cambian un solo cuadro: media " << sum / static_cast<float>(change.size()) << " %, peor " << worst << " % en el cuadro " << at << "\n";
    scene.terrainWorld.reset();
    shot.Close();
    return 0;
}

// ---------------------------------------------------------------------------------------------------------- Self-test

namespace {

struct CityCheck {
    bool all = true;
    void operator()(const std::string& what, bool ok, const std::string& detail = {}) {
        all = all && ok;
        std::cout << "[OGE] Ciudad - " << what << (detail.empty() ? "" : " (" + detail + ")") << " -> " << (ok ? "OK" : "FALLO") << "\n";
    }
};

std::string Str(double v) {
    std::ostringstream s;
    s.precision(3);
    s << v;
    return s.str();
}

/// How deep two cars are inside each other (0 = apart).
float Overlap(const oge::CityCar& a, const oge::CityCar& b) {
    const glm::vec3 ha = oge::CityVehicleModelOf(a.type).half, hb = oge::CityVehicleModelOf(b.type).half;
    const glm::vec2 d(b.pos - a.pos), axis[4] = {a.heading, {-a.heading.y, a.heading.x}, b.heading, {-b.heading.y, b.heading.x}};
    float best = 1e9f;
    for (const glm::vec2& n : axis) {
        const float ra = ha.x * std::abs(glm::dot(n, axis[0])) + ha.y * std::abs(glm::dot(n, axis[1]));
        const float rb = hb.x * std::abs(glm::dot(n, axis[2])) + hb.y * std::abs(glm::dot(n, axis[3]));
        best = std::min(best, ra + rb - std::abs(glm::dot(n, d)));
    }
    return std::max(best, 0.0f);
}

void CityBuildChecks(CityCheck& check) {
    bool sound = true, same = true;
    int uses = 0;
    size_t triangles = 0, cells = 0;
    for (int kind = 0; kind + 1 < oge::kCityKindCount; ++kind) {
        oge::CitySettings s;
        s.enabled = true;
        oge::ApplyCityKind(s, static_cast<oge::CityKind>(kind));
        const oge::CityPlan plan(s), again(s);
        for (int j = -6; j <= 6; j += 2) {
            for (int i = -6; i <= 6; i += 2) {
                const auto a = oge::BuildCityCell(plan, i, j, true);
                ++cells;
                triangles += a->base.size() / 2;
                sound = sound && a->base.size() % 4 == 0 && a->detail.size() % 4 == 0 && a->solids.size() % 3 == 0;
                for (const auto& v : a->base) sound = sound && std::isfinite(v.pos.x + v.pos.y + v.pos.z) && v.pos.z < 500.0f && v.pos.z > -100.0f;
                if (i == 0) {
                    const auto b = oge::BuildCityCell(again, i, j, true);
                    same = same && a->base.size() == b->base.size() && a->parked.size() == b->parked.size();
                }
                uses |= 1 << static_cast<int>(plan.Block(i, j).use);
            }
        }
    }
    int kinds = 0;
    for (int b = 0; b < 31; ++b) kinds += (uses >> b) & 1;
    check("todas las manzanas se construyen bien", sound, std::to_string(cells) + " manzanas, " + std::to_string(triangles / cells) + " triangulos cada una");
    check("la misma semilla da la misma ciudad", same);
    check("variedad de manzanas", kinds >= 8, std::to_string(kinds) + " usos distintos");

    oge::Scene s, loaded;
    s.city.enabled = true;
    s.city.seed = 77;
    s.city.kind = 4;
    s.city.districtAmount[3] = 0.33f;
    s.city.trafficLights = false;
    s.city.hour = 21.5f;
    const std::string file = (std::filesystem::temp_directory_path() / "oge_city_test.oge").string();
    std::string err;
    const bool io = oge::SaveOgeScene(file, s, &err) && oge::LoadOgeScene(file, loaded, &err);
    check("guardar y abrir el proyecto conserva la ciudad", io && loaded.city == s.city, err);
    std::error_code ec;
    std::filesystem::remove(file, ec);
}

void TrafficChecks(CityCheck& check, int kind, bool lights) {
    oge::CitySettings s;
    s.enabled = true;
    oge::ApplyCityKind(s, static_cast<oge::CityKind>(kind));
    s.trafficLights = lights;
    s.traffic = 1.5f;
    oge::CityPlan plan(s);
    oge::CityTraffic traffic(plan, oge::DefaultAssetKit());
    const float dt = 1.0f / 30.0f;
    std::unordered_map<uint32_t, bool> inside;
    std::unordered_map<uint32_t, float> stopped;
    std::unordered_map<uint32_t, std::pair<glm::vec3, glm::vec2>> before;
    int jumps = 0;
    float turn = 0.0f;
    int red = 0, crossings = 0, hits = 0, run = 0;
    double speed = 0.0, samples = 0.0;
    float longest = 0.0f, deepest = 0.0f;
    const glm::vec3 eye(45.0f, 45.0f, 2.0f);
    double ms = 0.0;
    for (int f = 0; f < 30 * 240; ++f) {
        const float time = static_cast<float>(f) * dt;
        const auto t0 = std::chrono::steady_clock::now();
        traffic.Update(dt, time, s, eye, {1.0f, 0.0f}, {});
        ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        const auto& cars = traffic.Cars();
        for (size_t i = 0; i < cars.size(); ++i) {
            const oge::CityCar& c = cars[i];
            if (c.turning && !inside[c.id] && inside.count(c.id)) {
                const glm::ivec2 n = glm::ivec2(c.i, c.j) + oge::CityStep(c.dir);
                ++crossings;
                if (lights && plan.HasSignals(n.x, n.y)) {
                    const int offset = plan.SignalOffset(n.x, n.y), axis = c.dir & 1;
                    red += oge::CitySignalState(time, s.greenSeconds, offset, axis) == 0 && time > 3.0f && oge::CitySignalState(time - 2.0f, s.greenSeconds, offset, axis) == 0;
                }
            }
            inside[c.id] = c.turning;
            if (const auto b = before.find(c.id); b != before.end()) { // Smooth movement
                jumps += glm::distance(b->second.first, c.pos) > c.speed * dt * 1.4f + 0.06f;
                turn = std::max(turn, std::acos(std::clamp(glm::dot(b->second.second, c.heading), -1.0f, 1.0f)));
            }
            before[c.id] = {c.pos, c.heading};
            float& w = stopped[c.id];
            w = c.speed < 0.1f ? w + dt : 0.0f;
            longest = std::max(longest, w);
            speed += c.speed;
            samples += 1.0;
            for (size_t k = i + 1; k < cars.size(); ++k) {
                if (glm::distance(c.pos, cars[k].pos) > 14.0f) continue;
                const float o = Overlap(c, cars[k]);
                deepest = std::max(deepest, o);
                hits += o > 0.25f;
            }
            for (const auto& p : traffic.People()) {
                const glm::vec2 d(p.pos - c.pos);
                const glm::vec3 h = oge::CityVehicleModelOf(c.type).half;
                run += c.speed > 1.0f && std::abs(glm::dot(d, c.heading)) < h.x && std::abs(d.x * -c.heading.y + d.y * c.heading.x) < h.y;
            }
        }
    }
    const std::string name = "trafico tipo " + std::to_string(kind) + (lights ? "" : " sin semaforos") + ": ";
    check(name + "los autos circulan", crossings > 60 && speed / samples > 2.0, std::to_string(crossings) + " cruces en 4 min, media " + Str(speed / samples * 3.6) + " km/h");
    check(name + "nadie se salta el rojo", red == 0, std::to_string(red));
    check(name + "los autos no se atraviesan", hits * 2000.0 < samples, std::to_string(hits) + " de " + std::to_string(static_cast<int>(samples)) + ", peor " + Str(deepest) + " m");
    check(name + "movimiento sin saltos", jumps == 0 && turn < 0.12f, std::to_string(jumps) + ", giro maximo " + Str(turn));
    check(name + "sin atascos eternos", longest < 100.0f, "parada mas larga " + Str(longest) + " s");
    check(name + "no atropellan peatones", run * 5000.0 < samples, std::to_string(run));
    std::cout << "[OGE] Ciudad - trafico: " << ms / (30 * 240) << " ms por paso, " << traffic.Cars().size() << " autos, " << traffic.People().size() << " peatones\n";
}

void CityPhysicsChecks(CityCheck& check) {
    oge::Scene scene;
    if (!oge::CreateCityDemoScene(scene)) {
        check("escena de prueba", false);
        return;
    }
    scene.terrain.weatherAuto = false;
    oge::SyncTerrain(scene);
    const oge::TerrainWorld& tw = *scene.terrainWorld;
    const oge::CityPlan& plan = tw.City()->Plan();
    oge::PhysicsWorld physics;
    physics.BuildFromScene(scene);
    uint32_t id = 0;
    for (const auto& o : scene.objects) {
        if (o.shape == oge::ShapeType::Character) id = o.id;
    }
    const float dt = 1.0f / 60.0f;
    float clock = 0.0f;
    double worst = 0.0, total = 0.0;
    int steps = 0;
    auto step = [&](const glm::vec3& v) {
        oge::SceneObject& c = *scene.FindById(id);
        scene.terrainWorld->Update(c.position + glm::vec3(-4.0f, 0.0f, 2.0f), clock += dt, true);
        const auto t0 = std::chrono::steady_clock::now();
        physics.StepCharacter(scene, c, v, false, 6.0f, false, 0.35f, dt);
        physics.Step(scene, dt);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        worst = std::max(worst, ms);
        total += ms;
        ++steps;
    };
    auto over = [&] { const glm::vec3 p = scene.FindById(id)->position; return p.z - tw.HeightAt(glm::vec2(p)); };
    for (int i = 0; i < 120; ++i) step(glm::vec3(0.0f));
    check("el personaje se apoya en la plaza", std::abs(over()) < 0.15f && physics.GetCharacterState(id).grounded, Str(over()) + " m");
    float low = 1e9f;
    for (const auto& o : scene.objects) {
        if (o.motion == oge::MotionType::Dynamic && o.shape == oge::ShapeType::Box) low = std::min(low, o.position.z - tw.HeightAt(glm::vec2(o.position)));
    }
    check("las cajas se apoyan en la plaza", low > 0.3f && low < 0.8f, Str(low) + " m");

    float deepest = 0.0f, walked = 0.0f, dir = 0.1f, stuck = 0.0f;
    glm::vec3 last = scene.FindById(id)->position;
    worst = total = 0.0;
    steps = 0;
    for (int i = 0; i < 60 * 120; ++i) {
        step(glm::vec3(std::cos(dir), std::sin(dir), 0.0f) * 7.0f);
        const glm::vec3 p = scene.FindById(id)->position;
        const float moved = glm::length(glm::vec2(p - last));
        walked += moved;
        stuck = moved < 0.03f ? stuck + dt : 0.0f;
        if (stuck > 0.3f) {
            dir += 1.3f;
            stuck = 0.0f;
        }
        last = p;
        deepest = std::min(deepest, over());
    }
    check("recorrer la ciudad sin caer ni quedarse atrapado", deepest > -0.35f && walked > 300.0f, Str(walked) + " m, minimo " + Str(deepest) + " m");
    std::cout << "[OGE] Ciudad - fisica por paso: media " << total / steps << " ms, peor " << worst << " ms\n";

    // Standing in the middle of the street: the traffic waits
    const glm::vec2 a = plan.Node(0, 0), b = plan.Node(1, 0), d = glm::normalize(b - a);
    const glm::vec2 lane = (a + b) * 0.5f + glm::vec2(d.y, -d.x) * 1.8f;
    physics.TeleportCharacter(id, glm::vec3(lane, tw.HeightAt(lane) + 0.1f));
    float closest = 1e9f;
    for (int i = 0; i < 60 * 40; ++i) {
        step(glm::vec3(0.0f));
        for (const auto& c : tw.City()->Traffic().Cars()) {
            const glm::vec2 q = glm::vec2(scene.FindById(id)->position - c.pos);
            if (std::abs(q.x * -c.heading.y + q.y * c.heading.x) < 1.2f && glm::dot(q, c.heading) > 0.0f) closest = std::min(closest, glm::dot(q, c.heading) - oge::CityVehicleModelOf(c.type).half.x);
        }
    }
    const float pushed = glm::distance(glm::vec2(scene.FindById(id)->position), lane);
    check("los autos frenan ante el personaje", closest > 0.3f && pushed < 1.0f, "el mas cercano a " + Str(closest) + " m");
}

} // namespace

int RunCitySelfTest() {
    CityCheck check;
    CityBuildChecks(check);
    TrafficChecks(check, 3, true);
    TrafficChecks(check, 0, true);
    TrafficChecks(check, 4, false);
    CityPhysicsChecks(check);
    std::cout << "[OGE] Ciudad procedural: " << (check.all ? "OK" : "FALLO") << "\n";
    return check.all ? 0 : 1;
}

int GenerateCityDemo(const std::string& path) {
    oge::Scene demo;
    std::string err;
    if (!oge::CreateCityDemoScene(demo, &err) || !oge::SaveOgeScene(path, demo, &err)) {
        std::cerr << "[OGE] " << err << "\n";
        return 1;
    }
    std::cout << "[OGE] Demo Ciudad generada: " << path << "\n";
    return 0;
}

} // namespace oge_editor
