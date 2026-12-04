// ZEGO self-test (--verify-zego): cloth with the ZOZO ppf-contact-solver.
//   * Presets, welding of OGE triangle soups, pin selection and Z-up <-> Y-up conversion.
//   * Bake job: obstacles near the cloth only, moving obstacles get keyframes, water volumes ignored, floor height.
//   * No conflicts: a cloth gets no PEGO body and loses BOGE / grass; other objects are untouched.
//   * Playback follows the timeline (interpolated) and keeps working in P mode.
//   * .oge v23 keeps the cloth settings and the baked cache (16-bit quantized) and the bake is not "stale" after loading.
//   * Real bake on the GPU (when the zego_solver folder is present): a tablecloth drapes over a table and a
//     pinned curtain moves in the wind, both in the same simulation. "--verify-zego file.oge" also saves that scene.

#include "tests/self_tests.hpp"

#include "animation/scene_evaluator.hpp"
#include "core/paths.hpp"
#include "editor/zego_bake_runner.hpp"
#include "physics/physics_world.hpp"
#include "physics/zego_cloth.hpp"
#include "runtime/game_runner.hpp"
#include "scene/oge_format.hpp"
#include "scene/pego_demo_scenes.hpp"
#include "scene/scene.hpp"
#include "tests/test_report.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/gtc/quaternion.hpp>
#include <iostream>
#include <thread>
#include <vector>

namespace oge_editor {

namespace {

bool Check(bool cond, const char* what) {
    std::cout << "[OGE] ZEGO " << (cond ? "OK   " : "FALLO") << " " << what << "\n";
    return cond;
}

oge::SceneObject MakePrimitive(uint32_t id, oge::ShapeType shape, const glm::vec3& pos, const glm::vec3& he) {
    oge::SceneObject o;
    o.id = id;
    o.name = "Obj" + std::to_string(id);
    o.shape = shape;
    o.halfExtents = he;
    o.pegoType = oge::PegoPhysicsType::Static;
    o.SyncMotionFromPegoType();
    o.localPosition = o.initialPosition = o.position = pos;
    return o;
}

// Scene: a horizontal 1 m cloth above a box, a moving sphere next to it, a far box and a water volume.
oge::Scene MakeClothScene(int res) {
    oge::Scene s;
    s.timeline.frameStart = 1.0f;
    s.timeline.frameEnd = 25.0f;
    s.timeline.fps = 24.0f;
    s.timeline.currentFrame = 1.0f;
    const uint32_t clothId = oge::CreateZegoClothSheet(s, glm::vec3(0.0f, 0.0f, 1.1f), 1.0f, res, false);
    s.FindById(clothId)->name = "Tela";
    s.objects.push_back(MakePrimitive(10, oge::ShapeType::Box, glm::vec3(0.0f, 0.0f, 0.4f), glm::vec3(0.3f, 0.3f, 0.4f)));
    oge::SceneObject sphere = MakePrimitive(11, oge::ShapeType::Sphere, glm::vec3(1.3f, 0.0f, 0.3f), glm::vec3(0.15f));
    sphere.pegoType = oge::PegoPhysicsType::None;
    sphere.SyncMotionFromPegoType();
    oge::AnimationChannel ch;
    ch.property = oge::AnimTargetProperty::Location;
    ch.arrayIndex = 1;
    ch.keyframes.push_back({1.0f, 0.0f});
    ch.keyframes.push_back({25.0f, 0.6f});
    sphere.animationChannels.push_back(ch);
    s.objects.push_back(sphere);
    s.objects.push_back(MakePrimitive(12, oge::ShapeType::Box, glm::vec3(40.0f, 0.0f, 0.5f), glm::vec3(0.5f)));
    oge::SceneObject water = MakePrimitive(13, oge::ShapeType::Box, glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(3.0f, 3.0f, 0.5f));
    water.pegoType = oge::PegoPhysicsType::WaterVolume;
    s.objects.push_back(water);
    oge::EvaluateSceneAtFrame(s, s.timeline.frameStart);
    return s;
}

bool BasicsTest() {
    bool ok = true;
    oge::ZegoClothData z;
    oge::ApplyZegoPreset(z, oge::ZegoClothPreset::Silk);
    ok = Check(z.preset == oge::ZegoClothPreset::Silk && z.bendStiffness < 1.0f && z.densityKgM2 < 0.1f,
               "presets: seda ligera y con poca flexion") && ok;
    oge::ApplyZegoPreset(z, oge::ZegoClothPreset::Rubber);
    ok = Check(z.strainLimit == 0.0f, "presets: goma sin limite de estiramiento") && ok;

    oge::Scene s;
    const uint32_t id = oge::CreateZegoClothSheet(s, glm::vec3(0.0f), 1.0f, 8, false);
    const oge::SceneObject* cloth = s.FindById(id);
    const oge::MeshAsset* asset = cloth ? s.FindMeshAsset(cloth->meshAssetId) : nullptr;
    oge::ZegoWeldedMesh welded;
    const bool weldOk = asset && oge::BuildZegoWeldedMesh(*asset, welded);
    ok = Check(weldOk && welded.positions.size() == 81 && welded.faces.size() == 128 &&
                   welded.weldIndex.size() == asset->vertices.size(),
               "soldado de malla: 9x9 vertices, 128 triangulos") && ok;
    ok = Check(cloth && cloth->zego.enabled && cloth->pegoType == oge::PegoPhysicsType::None,
               "tela nueva lista para ZEGO y sin cuerpo PEGO") && ok;

    if (weldOk) {
        const auto top = oge::ComputeZegoPinnedVertices(welded.positions, oge::ZegoPinMode::TopEdge);
        bool allBack = !top.empty();
        for (uint32_t i : top) allBack = allBack && welded.positions[i].y > 0.49f;
        ok = Check(top.size() == 9 && allBack, "sujecion: borde trasero de una tela horizontal (9 vertices)") && ok;
        const auto corners = oge::ComputeZegoPinnedVertices(welded.positions, oge::ZegoPinMode::FourCorners);
        bool cornersOk = corners.size() == 4;
        for (uint32_t i : corners) {
            cornersOk = cornersOk && std::abs(std::abs(welded.positions[i].x) - 0.5f) < 1e-4f &&
                        std::abs(std::abs(welded.positions[i].y) - 0.5f) < 1e-4f;
        }
        ok = Check(cornersOk, "sujecion: 4 esquinas exactas") && ok;
        std::vector<glm::vec3> vertical;
        for (const auto& p : welded.positions) vertical.push_back(glm::vec3(p.x, 0.0f, p.y + 2.0f));
        const auto vtop = oge::ComputeZegoPinnedVertices(vertical, oge::ZegoPinMode::TopEdge);
        bool vtopOk = vtop.size() == 9;
        for (uint32_t i : vtop) vtopOk = vtopOk && vertical[i].z > 2.49f;
        ok = Check(vtopOk, "sujecion: borde superior (Z) de una cortina") && ok;
        const auto side = oge::ComputeZegoPinnedVertices(vertical, oge::ZegoPinMode::SideEdge);
        bool sideOk = side.size() == 9;
        for (uint32_t i : side) sideOk = sideOk && vertical[i].x < -0.49f;
        ok = Check(sideOk, "sujecion: borde lateral (mastil)") && ok;
    }

    const glm::vec3 p(1.0f, 2.0f, 3.0f);
    const glm::vec3 sp = oge::ZegoToSolver(p);
    ok = Check(sp == glm::vec3(1.0f, 3.0f, -2.0f) && oge::ZegoFromSolver(sp) == p,
               "conversion Z-arriba (OGE) <-> Y-arriba (ZOZO)") && ok;
    // A rotation converted like the job does (w, C*v) rotates converted vectors the same way.
    const glm::quat q = glm::angleAxis(0.7f, glm::normalize(glm::vec3(0.3f, -0.5f, 0.8f)));
    const glm::vec3 qv = oge::ZegoToSolver(glm::vec3(q.x, q.y, q.z));
    const glm::quat qs(q.w, qv.x, qv.y, qv.z);
    const glm::vec3 v(0.2f, -1.0f, 0.6f);
    ok = Check(glm::length(oge::ZegoToSolver(q * v) - qs * oge::ZegoToSolver(v)) < 1e-5f,
               "conversion de rotaciones de obstaculos animados") && ok;
    return ok;
}

bool JobTest() {
    bool ok = true;
    oge::Scene s = MakeClothScene(12);
    oge::ZegoJob job;
    std::string err;
    const bool built = oge::BuildZegoJob(s, job, &err);
    ok = Check(built, ("trabajo de horneado construido " + err).c_str()) && ok;
    if (!built) return false;
    bool boxIn = false, sphereAnimated = false, farIn = false, waterIn = false;
    for (const auto& c : job.colliders) {
        if (c.objectId == 10) boxIn = !c.animated;
        if (c.objectId == 11) sphereAnimated = c.animated && c.keyTimes.size() >= 2 &&
                                               std::abs(c.keyTimes.back() - 1.0f) < 1e-4f &&
                                               std::abs(c.keyTranslations.back().y - 0.6f) < 1e-3f;
        if (c.objectId == 12) farIn = true;
        if (c.objectId == 13) waterIn = true;
    }
    ok = Check(job.cloths.size() == 1 && job.cloths[0].worldPositions.size() == 169, "tela incluida (13x13 vertices)") && ok;
    ok = Check(boxIn, "caja cercana = obstaculo fijo") && ok;
    ok = Check(sphereAnimated, "esfera animada = obstaculo con fotogramas clave") && ok;
    ok = Check(!farIn, "objeto lejano descartado (horneado liviano)") && ok;
    ok = Check(!waterIn, "volumen de agua PEGO no es obstaculo") && ok;
    ok = Check(job.hasFloor && std::abs(job.floorZ - 0.0f) < 1e-3f, "piso invisible automatico en el suelo de la caja") && ok;
    ok = Check(job.frames == 24 && std::abs(job.fps - 24.0f) < 1e-4f, "duracion tomada de la linea de tiempo") && ok;
    const std::string json = oge::WriteZegoJobJson(job);
    ok = Check(json.find("\"keys\"") != std::string::npos && json.find("\"gravity\":[0,-9.81,0]") != std::string::npos,
               "JSON para ZOZO con gravedad en Y y fotogramas clave") && ok;

    // Every vertex pinned is refused with a clear message.
    oge::Scene s2 = MakeClothScene(4);
    for (auto& o : s2.objects) {
        if (o.zego.enabled) o.zego.pinMode = oge::ZegoPinMode::TopEdge;
    }
    oge::ZegoJob job2;
    ok = Check(oge::BuildZegoJob(s2, job2, &err) && job2.cloths[0].pinned.size() == 5, "sujecion por borde en tela pequena") && ok;
    oge::Scene empty;
    ok = Check(!oge::BuildZegoJob(empty, job2, &err) && !err.empty(), "escena sin telas: mensaje claro") && ok;
    return ok;
}

bool ConflictTest() {
    bool ok = true;
    oge::Scene s = MakeClothScene(8);
    // Turn the box into "everything" first, then a mesh copy of it into cloth.
    uint32_t clothId = 0;
    for (auto& o : s.objects) {
        if (o.zego.enabled) clothId = o.id;
    }
    oge::SceneObject* cloth = s.FindById(clothId);
    oge::DisableZegoCloth(*cloth);
    cloth->pegoType = oge::PegoPhysicsType::Dynamic;
    cloth->SyncMotionFromPegoType();
    cloth->boge.enabled = true;
    cloth->grass.enabled = true;
    cloth->interactsWithFluid = true;
    std::string reason;
    ok = Check(oge::IsZegoClothEligible(s, *cloth, &reason), "malla elegible como tela") && ok;
    ok = Check(!oge::IsZegoClothEligible(s, *s.FindById(10), &reason) && !reason.empty(),
               "una caja primitiva no es tela (con explicacion)") && ok;
    const std::string note = oge::EnableZegoCloth(s, *cloth);
    ok = Check(cloth->zego.enabled && !cloth->physicsEnabled && cloth->pegoType == oge::PegoPhysicsType::None &&
                   !cloth->boge.enabled && !cloth->grass.enabled && !cloth->interactsWithFluid &&
                   note.find("PEGO") != std::string::npos && note.find("BOGE") != std::string::npos,
               "al convertir se apagan PEGO/BOGE/FEGO/pasto del mismo objeto") && ok;
    // Even if PEGO is switched back on by hand, the cloth never gets a rigid body.
    cloth->pegoType = oge::PegoPhysicsType::Dynamic;
    cloth->SyncMotionFromPegoType();
    oge::PhysicsWorld physics;
    physics.BuildFromScene(s);
    const oge::SceneObject* c2 = s.FindById(clothId);
    const oge::SceneObject* box = s.FindById(10);
    ok = Check(c2->physicsBodyId == 0xFFFFFFFFu, "la tela no crea cuerpo PEGO") && ok;
    ok = Check(box->physicsBodyId != 0xFFFFFFFFu, "los demas objetos PEGO siguen funcionando") && ok;
    physics.Clear();
    return ok;
}

std::shared_ptr<oge::ZegoBakeCache> MakeSyntheticBake(const oge::Scene& s, const oge::SceneObject& cloth, uint32_t frames) {
    const oge::MeshAsset* asset = s.FindMeshAsset(cloth.meshAssetId);
    oge::ZegoWeldedMesh welded;
    oge::BuildZegoWeldedMesh(*asset, welded);
    auto bake = std::make_shared<oge::ZegoBakeCache>();
    bake->vertexCount = static_cast<uint32_t>(welded.positions.size());
    bake->frameCount = frames;
    bake->frameStart = s.timeline.frameStart;
    bake->fps = s.timeline.fps;
    bake->weldIndex = welded.weldIndex;
    bake->origin = cloth.position;
    bake->signature = oge::ComputeZegoSignature(s, cloth);
    for (uint32_t f = 0; f < frames; ++f) {
        for (const auto& p : welded.positions) {
            // Frame f: the sheet falls 0.1 m per frame and sags in the middle.
            const float sag = 0.2f * static_cast<float>(f) * (0.25f - p.x * p.x);
            bake->positions.push_back(cloth.position + p - glm::vec3(0.0f, 0.0f, 0.1f * static_cast<float>(f) + sag));
        }
    }
    return bake;
}

bool PlaybackAndFormatTest() {
    bool ok = true;
    oge::Scene s = MakeClothScene(8);
    oge::SceneObject* cloth = nullptr;
    for (auto& o : s.objects) {
        if (o.zego.enabled) cloth = &o;
    }
    cloth->zego.bake = MakeSyntheticBake(s, *cloth, 5);
    ok = Check(oge::SceneHasAnimatedPlayback(s), "con tela horneada la linea de tiempo se reproduce (P y juegos)") && ok;
    oge::EvaluateSceneAtFrame(s, 2.5f); // Between stored frames 1 and 2
    const oge::MeshAsset* asset = s.FindMeshAsset(cloth->meshAssetId);
    bool sizeOk = cloth->softBodyDeformedVertices.size() == asset->vertices.size();
    float maxErr = 0.0f;
    if (sizeOk) {
        for (size_t c = 0; c < asset->vertices.size(); ++c) {
            const glm::vec3 p = asset->vertices[c].position;
            const float sag = 0.2f * 1.5f * (0.25f - p.x * p.x);
            const glm::vec3 expected = p - glm::vec3(0.0f, 0.0f, 0.15f + sag);
            maxErr = std::max(maxErr, glm::length(cloth->softBodyDeformedVertices[c].position - expected));
        }
    }
    ok = Check(sizeOk && maxErr < 1e-4f, "reproduccion interpolada entre fotogramas horneados") && ok;
    oge::EvaluateSceneAtFrame(s, 100.0f);
    const float lastZ = cloth->softBodyDeformedVertices.empty() ? 0.0f : cloth->softBodyDeformedVertices[0].position.z;
    ok = Check(lastZ < -0.35f, "despues del final la tela se queda en su ultima pose") && ok;
    ok = Check(!oge::ZegoBakeIsStale(s, *cloth), "horneado vigente") && ok;
    cloth->zego.friction += 0.2f;
    ok = Check(oge::ZegoBakeIsStale(s, *cloth), "cambiar la tela marca el horneado como desactualizado") && ok;
    cloth->zego.friction -= 0.2f;

    // P mode: PEGO rebuild must not erase the cloth pose.
    oge::PhysicsWorld physics;
    physics.BuildFromScene(s);
    ok = Check(!cloth->softBodyDeformedVertices.empty(), "entrar en P no borra la pose de la tela") && ok;
    physics.Clear();

    // .oge v23 round trip
    cloth->zego.pinMode = oge::ZegoPinMode::FourCorners;
    s.zegoGlobal.windSpeed = 6.5f;
    s.zegoGlobal.windAngleDeg = 120.0f;
    s.zegoGlobal.quality = 2;
    s.zegoGlobal.floorAuto = false;
    s.zegoGlobal.floorZ = -0.25f;
    cloth->zego.bake = MakeSyntheticBake(s, *cloth, 5);
    std::vector<uint8_t> bytes;
    oge::Scene loaded;
    std::string err;
    const bool rt = oge::SerializeSceneToBytes(s, bytes, &err) &&
                    oge::DeserializeSceneFromBytes(bytes.data(), bytes.size(), "zego", loaded, &err);
    ok = Check(rt, ("guardar y abrir .oge con tela " + err).c_str()) && ok;
    if (rt) {
        const oge::SceneObject* lc = loaded.FindById(cloth->id);
        const bool paramsOk = lc && lc->zego.enabled && lc->zego.pinMode == oge::ZegoPinMode::FourCorners &&
                              std::abs(lc->zego.friction - cloth->zego.friction) < 1e-6f &&
                              loaded.zegoGlobal.quality == 2 && std::abs(loaded.zegoGlobal.windSpeed - 6.5f) < 1e-6f &&
                              !loaded.zegoGlobal.floorAuto && std::abs(loaded.zegoGlobal.floorZ + 0.25f) < 1e-6f;
        ok = Check(paramsOk, "ajustes de tela y de escena conservados") && ok;
        float qErr = 1e9f;
        if (lc && lc->zego.bake && lc->zego.bake->positions.size() == cloth->zego.bake->positions.size()) {
            qErr = 0.0f;
            for (size_t i = 0; i < lc->zego.bake->positions.size(); ++i) {
                qErr = std::max(qErr, glm::length(lc->zego.bake->positions[i] - cloth->zego.bake->positions[i]));
            }
        }
        ok = Check(qErr < 5e-4f, "horneado guardado con precision < 0.5 mm") && ok;
        ok = Check(lc && !oge::ZegoBakeIsStale(loaded, *lc), "tras abrir el archivo el horneado sigue vigente") && ok;
    }

    // Result reader: synthetic ZOZO output in Y-up
    oge::Scene rs = MakeClothScene(4);
    oge::ZegoJob job;
    oge::BuildZegoJob(rs, job, &err);
    const auto path = std::filesystem::temp_directory_path() / "oge_zego_test_result.bin";
    {
        std::ofstream out(path, std::ios::binary);
        out.write("ZEGR", 4);
        const uint32_t hdr[3] = {1u, 1u, 3u};
        out.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
        const uint32_t n = static_cast<uint32_t>(job.cloths[0].worldPositions.size());
        out.write(reinterpret_cast<const char*>(&n), 4);
        for (uint32_t f = 0; f < 3; ++f) {
            for (const auto& p : job.cloths[0].worldPositions) {
                const glm::vec3 y = oge::ZegoToSolver(p - glm::vec3(0.0f, 0.0f, 0.05f * static_cast<float>(f)));
                out.write(reinterpret_cast<const char*>(&y), sizeof(glm::vec3));
            }
        }
    }
    std::vector<std::shared_ptr<oge::ZegoBakeCache>> caches;
    const bool readOk = oge::ReadZegoResultFile(oge::PathToUtf8(path), job, caches, &err);
    std::error_code ec;
    std::filesystem::remove(path, ec);
    ok = Check(readOk && caches.size() == 1 && caches[0]->frameCount == 3 &&
                   glm::length(caches[0]->positions[2 * caches[0]->vertexCount] -
                               (job.cloths[0].worldPositions[0] - glm::vec3(0.0f, 0.0f, 0.1f))) < 1e-5f,
               "lectura del resultado de ZOZO (Y-arriba -> Z-arriba)") && ok;
    ok = Check(readOk && oge::ApplyZegoResultToScene(rs, job, caches) == 1, "resultado aplicado a la tela") && ok;
    return ok;
}

// Showcase scene for the real bake: a tablecloth falling on a table and a curtain in the wind (two cloths at once).
oge::Scene MakeShowcaseScene() {
    oge::Scene s;
    s.name = "ZEGO - Mantel y Cortina";
    s.timeline.frameStart = 1.0f;
    s.timeline.frameEnd = 49.0f;
    s.timeline.fps = 24.0f;
    s.timeline.currentFrame = 1.0f;
    s.cameraTarget = glm::vec3(0.6f, 0.0f, 0.9f);
    s.cameraDistance = 5.2f;
    oge::SceneObject floor = MakePrimitive(1, oge::ShapeType::Box, glm::vec3(0.0f, 0.0f, -0.05f), glm::vec3(4.0f, 4.0f, 0.05f));
    floor.name = "Piso";
    floor.color = floor.initialColor = glm::vec3(0.55f, 0.52f, 0.47f);
    s.objects.push_back(floor);
    oge::SceneObject table = MakePrimitive(2, oge::ShapeType::Box, glm::vec3(0.0f, 0.0f, 0.38f), glm::vec3(0.5f, 0.35f, 0.38f));
    table.name = "Mesa";
    table.color = table.initialColor = glm::vec3(0.45f, 0.30f, 0.18f);
    s.objects.push_back(table);
    const uint32_t clothId = oge::CreateZegoClothSheet(s, glm::vec3(0.0f, 0.0f, 1.05f), 1.6f, 40, false);
    oge::SceneObject* cloth = s.FindById(clothId);
    cloth->name = "Mantel";
    cloth->color = cloth->initialColor = glm::vec3(0.85f, 0.85f, 0.80f);
    const uint32_t curtainId = oge::CreateZegoClothSheet(s, glm::vec3(1.9f, 0.0f, 1.2f), 1.4f, 32, true);
    oge::SceneObject* curtain = s.FindById(curtainId);
    curtain->name = "Cortina";
    curtain->color = curtain->initialColor = glm::vec3(0.70f, 0.18f, 0.20f);
    s.zegoGlobal.windSpeed = 4.0f;
    s.zegoGlobal.windAngleDeg = 90.0f; // Blows towards +Y, through the curtain
    oge::EvaluateSceneAtFrame(s, s.timeline.frameStart);
    return s;
}

bool RealSolverTest(const std::string& savePath) {
    oge::ZegoBakeRunner runner;
    runner.RefreshSolver("", true);
    if (!runner.SolverFound()) {
        oge::test::Skip("ZEGO horneado real con ZOZO", "no esta la carpeta zego_solver");
        return true;
    }
    bool ok = true;
    oge::Scene s = MakeShowcaseScene();
    std::string msg;
    const auto t0 = std::chrono::steady_clock::now();
    const bool started = runner.Start(s, &msg);
    ok = Check(started, ("horneado iniciado: " + msg).c_str()) && ok;
    if (!started) return false;
    int lastShown = -1;
    while (!runner.Poll() && runner.IsRunning()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        if (runner.CurrentFrame() != lastShown && runner.Stage() == "simulando" && runner.CurrentFrame() % 8 == 0) {
            lastShown = runner.CurrentFrame();
            std::cout << "[OGE] ZEGO   simulando " << lastShown << "/" << runner.TotalFrames() << "\n" << std::flush;
        }
        if (std::chrono::steady_clock::now() - t0 > std::chrono::minutes(15)) {
            runner.Cancel();
            break;
        }
    }
    const bool ready = runner.Poll();
    if (!ready) std::cout << "[OGE] ZEGO   mensaje: " << runner.LastMessage() << "\n";
    ok = Check(ready, "ZOZO termino el horneado en la GPU") && ok;
    if (!ready) return false;
    const int applied = runner.ApplyResult(s);
    std::cout << "[OGE] ZEGO   " << runner.LastMessage() << "\n";
    ok = Check(applied == 2, "las 2 telas recibieron su horneado") && ok;
    const oge::SceneObject* cloth = nullptr;
    const oge::SceneObject* curtain = nullptr;
    for (const auto& o : s.objects) {
        if (o.name == "Mantel") cloth = &o;
        if (o.name == "Cortina") curtain = &o;
    }
    if (!cloth || !cloth->zego.bake || !curtain || !curtain->zego.bake) return false;

    {
        const auto& bake = *cloth->zego.bake;
        const glm::vec3* last = bake.positions.data() + static_cast<size_t>(bake.frameCount - 1) * bake.vertexCount;
        float centerZ = 1e9f, centerDist = 1e9f, minZ = 1e9f;
        bool finite = true;
        for (uint32_t i = 0; i < bake.vertexCount; ++i) {
            const glm::vec3 p = last[i];
            finite = finite && std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
            const float d = glm::length(glm::vec2(p.x, p.y));
            if (d < centerDist) {
                centerDist = d;
                centerZ = p.z;
            }
            minZ = std::min(minZ, p.z);
        }
        std::cout << "[OGE] ZEGO   mantel: centro z=" << centerZ << " punto mas bajo z=" << minZ << "\n";
        ok = Check(bake.frameCount == 49 && finite, "mantel: 49 fotogramas validos") && ok;
        ok = Check(centerZ > 0.755f && centerZ < 0.85f, "mantel: cae y se apoya sobre la mesa (no la atraviesa)") && ok;
        ok = Check(minZ < 0.65f && minZ > -0.01f, "mantel: los bordes cuelgan sin atravesar el piso") && ok;
    }
    {
        const auto& bake = *curtain->zego.bake;
        const glm::vec3* first = bake.positions.data();
        const glm::vec3* last = bake.positions.data() + static_cast<size_t>(bake.frameCount - 1) * bake.vertexCount;
        float topZ = -1e9f;
        for (uint32_t i = 0; i < bake.vertexCount; ++i) topZ = std::max(topZ, first[i].z);
        float pinnedMove = 0.0f, maxPush = 0.0f;
        for (uint32_t i = 0; i < bake.vertexCount; ++i) {
            if (first[i].z > topZ - 1e-3f) pinnedMove = std::max(pinnedMove, glm::length(last[i] - first[i]));
        }
        // Largest average push of the free part towards +Y over the whole bake (the curtain swings with gusts).
        for (uint32_t f = 0; f < bake.frameCount; ++f) {
            const glm::vec3* fr = bake.positions.data() + static_cast<size_t>(f) * bake.vertexCount;
            double sum = 0.0;
            int n = 0;
            for (uint32_t i = 0; i < bake.vertexCount; ++i) {
                if (first[i].z < topZ - 0.3f) {
                    sum += fr[i].y - first[i].y;
                    ++n;
                }
            }
            if (n > 0) maxPush = std::max(maxPush, static_cast<float>(sum / n));
        }
        std::cout << "[OGE] ZEGO   cortina: borde fijo se movio " << pinnedMove << " m, viento la empujo " << maxPush << " m\n";
        ok = Check(pinnedMove < 0.005f, "cortina: el borde superior queda fijo") && ok;
        ok = Check(maxPush > 0.10f, "cortina: el viento la mueve hacia +Y") && ok;
    }
    ok = Check(!oge::ZegoBakeIsStale(s, *cloth) && !oge::ZegoBakeIsStale(s, *curtain), "horneados vigentes") && ok;
    if (!savePath.empty()) {
        std::string err;
        s.timeline.currentFrame = s.timeline.frameEnd;
        oge::EvaluateSceneAtFrame(s, s.timeline.currentFrame);
        ok = Check(oge::SaveOgeScene(savePath, s, &err), ("escena guardada en " + savePath + " " + err).c_str()) && ok;
    }
    return ok;
}

bool DemoSceneTest() {
    bool ok = true;
    oge::Scene demo;
    std::string err;
    ok = Check(oge::CreateZegoDemoScene(0, demo, &err), "escena demo ZEGO creada") && ok;
    oge::EvaluateSceneAtFrame(demo, demo.timeline.frameStart);
    oge::ZegoJob job;
    const bool built = oge::BuildZegoJob(demo, job, &err);
    ok = Check(built && job.cloths.size() == 4, ("demo: 4 telas listas para hornear " + err).c_str()) && ok;
    bool ballMoving = false;
    size_t pinnedClothes = 0;
    for (const auto& c : job.colliders) {
        if (c.name == "Pelota Animada") ballMoving = c.animated;
    }
    for (const auto& c : job.cloths) {
        if (!c.pinned.empty()) ++pinnedClothes;
    }
    ok = Check(ballMoving, "demo: la pelota animada es un obstaculo en movimiento") && ok;
    ok = Check(pinnedClothes == 2, "demo: cortina y bandera sujetas, mantel y lona libres") && ok;
    std::vector<uint32_t> ids;
    for (const auto& o : demo.objects) ids.push_back(o.id);
    std::sort(ids.begin(), ids.end());
    ok = Check(std::adjacent_find(ids.begin(), ids.end()) == ids.end(), "demo: ids de objetos unicos") && ok;
    return ok;
}

} // namespace

bool BakeZegoSceneBlocking(oge::Scene& scene, std::string& outMessage) {
    oge::ZegoBakeRunner runner;
    runner.RefreshSolver(scene.zegoGlobal.solverPath, true);
    if (!runner.SolverFound()) {
        outMessage = "no esta la carpeta zego_solver";
        return false;
    }
    if (!runner.Start(scene, &outMessage)) return false;
    int lastShown = -1;
    while (!runner.Poll() && runner.IsRunning()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        if (runner.Stage() == "simulando" && runner.CurrentFrame() / 12 != lastShown) {
            lastShown = runner.CurrentFrame() / 12;
            std::cout << "[OGE] ZEGO   simulando " << runner.CurrentFrame() << "/" << runner.TotalFrames() << "\n" << std::flush;
        }
    }
    if (!runner.Poll()) {
        outMessage = runner.LastMessage();
        return false;
    }
    const int applied = runner.ApplyResult(scene);
    outMessage = runner.LastMessage();
    return applied > 0;
}

int RunZegoSelfTest(const std::string& savePath) {
    bool ok = BasicsTest();
    ok = JobTest() && ok;
    ok = ConflictTest() && ok;
    ok = DemoSceneTest() && ok;
    ok = PlaybackAndFormatTest() && ok;
    ok = RealSolverTest(savePath) && ok;
    std::cout << "[OGE] ZEGO " << (ok ? "OK" : "FALLO") << "\n";
    return ok ? 0 : 1;
}

} // namespace oge_editor
