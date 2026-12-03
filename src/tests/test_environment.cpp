// Environment self-test (--verify-environment): interactive grass, grass hidden under moving objects, rain.

#include "tests/self_tests.hpp"

#include "environment/env_systems.hpp"
#include "scene/scene.hpp"
#include "scene/oge_format.hpp"
#include "scene/pego_demo_scenes.hpp"
#include "core/paths.hpp"
#include <filesystem>
#include <chrono>
#include <cmath>
#include <iostream>

namespace oge_editor {

namespace {

oge::Scene MakeGrassScene() {
    oge::Scene s;
    oge::MeshAsset ground;
    ground.id = 1;
    ground.boundsMin = glm::vec3(-5.0f, -5.0f, 0.0f);
    ground.boundsMax = glm::vec3(5.0f, 5.0f, 0.0f);
    ground.vertices = {
        {{-5.0f, -5.0f, 0.0f}, {0, 0, 1}}, {{5.0f, -5.0f, 0.0f}, {0, 0, 1}}, {{5.0f, 5.0f, 0.0f}, {0, 0, 1}},
        {{-5.0f, -5.0f, 0.0f}, {0, 0, 1}}, {{5.0f, 5.0f, 0.0f}, {0, 0, 1}}, {{-5.0f, 5.0f, 0.0f}, {0, 0, 1}},
    };
    s.meshAssets.push_back(ground);
    oge::SceneObject terrain;
    terrain.id = 1;
    terrain.name = "Terreno";
    terrain.shape = oge::ShapeType::Mesh;
    terrain.meshAssetId = 1;
    s.objects.push_back(terrain);
    oge::MeasureMeshForGrass(s, s.objects[0]);
    return s;
}

/// Characters, NPCs and dynamic bodies push grass; static objects do not; a character standing on a
/// platform 2 m above does not flatten the grass below; blades bend away from the pusher and get lower.
bool GrassPushTest() {
    oge::Scene s = MakeGrassScene();
    oge::SceneObject ch;
    ch.id = 2;
    ch.shape = oge::ShapeType::Character;
    ch.halfExtents = glm::vec3(0.35f, 0.35f, 0.9f);
    ch.position = glm::vec3(0.0f);
    s.objects.push_back(ch);
    oge::SceneObject crate;
    crate.id = 3;
    crate.shape = oge::ShapeType::Box;
    crate.halfExtents = glm::vec3(0.4f);
    crate.physicsEnabled = true;
    crate.motion = oge::MotionType::Dynamic;
    crate.position = glm::vec3(4.0f, 0.0f, 0.4f);
    s.objects.push_back(crate);
    oge::SceneObject rock = crate;
    rock.id = 4;
    rock.motion = oge::MotionType::Static;
    rock.position = glm::vec3(-4.0f, 0.0f, 0.4f);
    s.objects.push_back(rock);

    std::vector<glm::vec4> pushers;
    oge::CollectGrassPushers(s, glm::vec3(0.0f, -10.0f, 3.0f), pushers);
    const bool countOk = pushers.size() == 2;

    const glm::vec3 nearTuft(0.25f, 0.0f, 0.0f);
    const glm::vec3 off = oge::ComputeGrassPushOffset(nearTuft, 0.45f, 1.0f, pushers);
    const bool bendsAway = off.x > 0.1f && off.z < -0.05f;
    const glm::vec3 offRoot = oge::ComputeGrassPushOffset(nearTuft, 0.45f, 0.0f, pushers);
    const bool rootStays = glm::length(offRoot) < 1e-5f;
    const glm::vec3 offFar = oge::ComputeGrassPushOffset(glm::vec3(2.0f, 2.0f, 0.0f), 0.45f, 1.0f, pushers);
    const bool farUntouched = glm::length(offFar) < 1e-5f;
    const glm::vec3 offCrate = oge::ComputeGrassPushOffset(glm::vec3(4.0f, 0.3f, 0.0f), 0.45f, 1.0f, pushers);
    const bool crateBends = offCrate.y > 0.05f;

    s.objects[1].position = glm::vec3(0.0f, 0.0f, 2.0f); // character up on a platform
    oge::CollectGrassPushers(s, glm::vec3(0.0f, -10.0f, 3.0f), pushers);
    const bool platformOk = glm::length(oge::ComputeGrassPushOffset(nearTuft, 0.45f, 1.0f, pushers)) < 1e-5f;

    const bool ok = countOk && bendsAway && rootStays && farUntouched && crateBends && platformOk;
    std::cout << "[OGE] Pasto interactivo: empujadores=" << pushers.size() << " se aparta=" << bendsAway
              << " raiz fija=" << rootStays << " lejos intacto=" << farUntouched << " caja dinamica=" << crateBends
              << " personaje en plataforma alta no aplasta=" << platformOk << " -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

int CountTuftsNear(const std::vector<oge::GrassRenderTuft>& tufts, const glm::vec2& c, float r) {
    int n = 0;
    for (const auto& t : tufts) {
        if (glm::length(glm::vec2(t.worldPos.x, t.worldPos.y) - c) < r) ++n;
    }
    return n;
}

/// Moving a rock that hides grass: the grass under its new place hides, the old place grows back.
bool GrassOccluderMoveTest() {
    oge::Scene s = MakeGrassScene();
    oge::PaintGrassZone(s, s.objects[0], glm::vec3(0.0f), 1.6f, 1.0f);
    oge::PaintGrassZone(s, s.objects[0], glm::vec3(3.0f, 0.0f, 0.0f), 1.6f, 1.0f);
    s.objects[0].grass.objectCullingEnabled = true;
    oge::SceneObject rock;
    rock.id = 2;
    rock.name = "Roca";
    rock.shape = oge::ShapeType::Box;
    rock.halfExtents = glm::vec3(0.8f, 0.8f, 0.6f);
    rock.position = glm::vec3(0.0f, 0.0f, 0.4f);
    s.objects.push_back(rock);
    const glm::vec3 cam(0.0f, -30.0f, 10.0f);
    std::vector<oge::GrassRenderTuft> vis;
    oge::CollectVisibleGrassTufts(s, s.objects[0], cam, nullptr, true, vis);
    const int atA1 = CountTuftsNear(vis, glm::vec2(0.0f), 0.5f);
    const int atB1 = CountTuftsNear(vis, glm::vec2(3.0f, 0.0f), 0.5f);
    s.objects[1].position = glm::vec3(3.0f, 0.0f, 0.4f); // move the rock (like G in the editor)
    oge::CollectVisibleGrassTufts(s, s.objects[0], cam, nullptr, false, vis);
    const int atA2 = CountTuftsNear(vis, glm::vec2(0.0f), 0.5f);
    const int atB2 = CountTuftsNear(vis, glm::vec2(3.0f, 0.0f), 0.5f);
    const bool ok = atA1 == 0 && atB1 > 5 && atA2 > 5 && atB2 == 0;
    std::cout << "[OGE] Pasto bajo objeto movido: antes A=" << atA1 << " B=" << atB1 << " | despues A=" << atA2
              << " B=" << atB2 << " -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

/// Environment demo: rain on, grass painted (thousands of tufts, none on the path), rocks hide grass,
/// it survives save/load (paint mask + rain).
bool EnvironmentDemoTest() {
    oge::Scene demo;
    if (!oge::CreateEnvironmentDemoScene(0, demo)) return false;
    const oge::SceneObject* terrain = nullptr;
    for (const auto& o : demo.objects) {
        if (o.shape == oge::ShapeType::Mesh && o.grass.enabled) terrain = &o;
    }
    if (!terrain) return false;
    std::vector<oge::GrassRenderTuft> vis;
    oge::CollectVisibleGrassTufts(demo, *terrain, glm::vec3(0.0f, -40.0f, 30.0f), nullptr, true, vis);
    int onPath = 0;
    for (const auto& t : vis) {
        if (std::abs(t.worldPos.y) < 0.5f && std::abs(t.worldPos.x) < 15.0f) ++onPath;
    }
    const int nearRock = CountTuftsNear(vis, glm::vec2(-6.0f, 5.0f), 0.4f);
    const std::string tmp = oge::PathToUtf8(std::filesystem::temp_directory_path() / "oge_env_demo_test.oge");
    oge::Scene back;
    std::string err;
    const bool io = oge::SaveOgeScene(tmp, demo, &err) && oge::LoadOgeScene(tmp, back, &err) && back.rain.enabled &&
                    back.objects.size() == demo.objects.size();
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    {
        // (info) CPU cost of preparing the grass each frame (what the renderer does before drawing)
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 20; ++i) oge::CollectVisibleGrassTufts(demo, *terrain, glm::vec3(0.0f, -40.0f, 30.0f), nullptr, false, vis);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20.0;
        std::cout << "[OGE] (info) preparar pasto por fotograma: " << ms << " ms" << "\n";
    }
    const bool ok = demo.rain.enabled && vis.size() > 3000 && onPath == 0 && nearRock == 0 && io;
    std::cout << "[OGE] Demo Entorno '" << oge::EnvironmentDemoTitle(0) << "': objetos=" << demo.objects.size()
              << " matas de pasto visibles=" << vis.size() << " en el camino=" << onPath << " dentro de roca=" << nearRock
              << " guardar/abrir=" << io << " -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

} // namespace

int RunEnvironmentSelfTest() {
    bool ok = true;
    ok = GrassPushTest() && ok;
    ok = GrassOccluderMoveTest() && ok;
    ok = EnvironmentDemoTest() && ok;
    std::cout << (ok ? "[OGE] Entorno OK\n" : "[OGE] Entorno FALLO\n");
    return ok ? 0 : 1;
}

} // namespace oge_editor
