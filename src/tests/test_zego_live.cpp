// ZEGO Vivo self-test (--verify-zego-vivo): real-time cloth <-> character interaction.
//   * A character walks through a hanging curtain (unbaked): the cloth wakes BEFORE the contact (prediction),
//     is pushed aside, never ends inside the body, keeps its pinned edge, then settles and sleeps again.
//   * A baked curtain plays its bake for free while nobody is near, wakes exactly on the bake (no pop),
//     deviates while the character passes, then returns to the bake and sleeps.
//   * Budget: with many cloths only "Telas a la vez" are awake; far cloths never wake; cost per frame.
//   * Body proxy: capsules built from skinned vertices follow the bones.
//   * .oge keeps the ZEGO Vivo settings; old files load with the defaults.

#include "tests/self_tests.hpp"

#include "animation/scene_evaluator.hpp"
#include "physics/zego_cloth.hpp"
#include "physics/zego_live.hpp"
#include "scene/oge_format.hpp"
#include "scene/pego_demo_scenes.hpp"
#include "scene/scene.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace oge_editor {
namespace {

bool Check(bool cond, const std::string& what) {
    std::cout << "[OGE] ZEGO Vivo " << (cond ? "OK   " : "FALLO") << " " << what << "\n";
    return cond;
}

uint32_t AddCharacter(oge::Scene& s, const glm::vec3& pos) {
    oge::SceneObject c;
    c.id = 900;
    c.name = "Personaje";
    c.shape = oge::ShapeType::Character;
    c.halfExtents = glm::vec3(0.3f, 0.3f, 0.9f);
    c.position = c.initialPosition = c.localPosition = pos;
    s.objects.push_back(c);
    return c.id;
}

// Curtain 1.6 m wide, hanging in the XZ plane at y = 0, top edge pinned at z = 2.2.
oge::Scene MakeCurtainScene(uint32_t& curtainId) {
    oge::Scene s;
    s.timeline.frameStart = 1.0f;
    s.timeline.frameEnd = 49.0f;
    s.timeline.fps = 24.0f;
    s.timeline.currentFrame = 1.0f;
    oge::SceneObject floor;
    floor.id = 1;
    floor.name = "Suelo";
    floor.shape = oge::ShapeType::Box;
    floor.halfExtents = glm::vec3(6.0f, 6.0f, 0.05f);
    floor.position = floor.initialPosition = floor.localPosition = glm::vec3(0, 0, -0.05f);
    floor.physicsEnabled = true;
    s.objects.push_back(floor);
    curtainId = oge::CreateZegoClothSheet(s, glm::vec3(0.0f, 0.0f, 1.4f), 1.6f, 24, true);
    if (oge::SceneObject* c = s.FindById(curtainId)) {
        oge::ApplyZegoPreset(c->zego, oge::ZegoClothPreset::Curtain);
        c->zego.pinMode = oge::ZegoPinMode::TopEdge;
    }
    return s;
}

std::vector<glm::vec3> ClothWorld(const oge::Scene& s, uint32_t id) {
    std::vector<glm::vec3> out;
    const oge::SceneObject* o = s.FindById(id);
    if (!o) return out;
    for (const auto& v : o->softBodyDeformedVertices) out.push_back(v.position + o->position);
    return out;
}

float DistToCapsule(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b) {
    const glm::vec3 ab = b - a;
    const float t = std::clamp(glm::dot(p - a, ab) / glm::dot(ab, ab), 0.0f, 1.0f);
    return glm::length(p - (a + ab * t));
}

// Walks the character along +Y through x = 0 and records what happened.
struct WalkResult {
    float wakeY = 99.0f;       // Character y when the cloth woke up
    float maxPush = 0.0f;      // Largest +Y displacement of the cloth
    float minBodyDist = 99.0f; // Closest cloth particle to the body axis (fallback capsule r = 0.3)
    float pinnedMove = 0.0f;
    bool sleptAgain = false;
    float maxStepMs = 0.0f;
    float avgAwakeMs = 0.0f;
    float meanAbsYAfter = 99.0f;
    float wakeDeviation = -1.0f;
};

WalkResult Walk(oge::Scene& s, uint32_t clothId, uint32_t charId, bool baked) {
    WalkResult r;
    oge::ZegoLiveWorld live;
    const float dt = 1.0f / 60.0f;
    const glm::vec3 cam(6.0f, -6.0f, 3.0f);
    std::vector<glm::vec3> start;
    std::vector<size_t> pinnedIdx;
    float awakeMsSum = 0.0f;
    int awakeFrames = 0;
    bool wasAwake = false;
    for (int f = 0; f < 60 * 9; ++f) {
        const float t = f * dt;
        oge::SceneObject* ch = s.FindById(charId);
        // 1 s standing far away, then walk at 1.4 m/s from y = -3 to y = 3, then stand there.
        const float y = std::clamp(-3.0f + std::max(t - 1.0f, 0.0f) * 1.4f, -3.0f, 3.0f);
        ch->position = glm::vec3(0.1f, y, 0.0f);
        if (s.timeline.isPlaying) {
            s.timeline.currentFrame += dt * s.timeline.fps;
            if (s.timeline.currentFrame > s.timeline.frameEnd) s.timeline.currentFrame = s.timeline.frameStart;
            oge::EvaluateSceneAtFrame(s, s.timeline.currentFrame);
        }
        live.Step(s, dt, cam);
        const auto& st = live.Stats();
        r.maxStepMs = std::max(r.maxStepMs, st.lastStepMs);
        const bool awake = live.IsAwake(clothId);
        if (awake) {
            awakeMsSum += st.lastStepMs;
            ++awakeFrames;
            if (!wasAwake && r.wakeY > 90.0f) {
                r.wakeY = y;
                if (baked) r.wakeDeviation = live.MaxDeviationFromBake(clothId);
            }
        }
        if (f == 60 * 9 - 1) r.sleptAgain = (r.wakeY < 90.0f) && !awake; // Woke at some point, asleep at the end
        wasAwake = awake;
        const auto pts = ClothWorld(s, clothId);
        if (pts.empty()) continue;
        if (start.empty()) {
            start = pts;
            float topZ = -1e9f;
            for (const auto& p : pts) topZ = std::max(topZ, p.z);
            for (size_t i = 0; i < pts.size(); ++i) {
                if (pts[i].z > topZ - 1e-3f) pinnedIdx.push_back(i);
            }
        }
        if (pts.size() != start.size()) continue;
        const glm::vec3 a = ch->position + glm::vec3(0, 0, 0.3f), b = ch->position + glm::vec3(0, 0, 1.45f);
        for (size_t i = 0; i < pts.size(); ++i) {
            r.maxPush = std::max(r.maxPush, pts[i].y - start[i].y);
            if (awake) r.minBodyDist = std::min(r.minBodyDist, DistToCapsule(pts[i], a, b));
        }
        for (size_t i : pinnedIdx) r.pinnedMove = std::max(r.pinnedMove, glm::length(pts[i] - start[i]));
        if (f == 60 * 9 - 1) {
            float sum = 0.0f;
            for (size_t i = 0; i < pts.size(); ++i) sum += std::abs(pts[i].y - start[i].y);
            r.meanAbsYAfter = sum / static_cast<float>(pts.size());
        }
    }
    r.avgAwakeMs = awakeFrames ? awakeMsSum / static_cast<float>(awakeFrames) : 0.0f;
    return r;
}

bool UnbakedCurtainTest() {
    bool ok = true;
    uint32_t curtain = 0;
    oge::Scene s = MakeCurtainScene(curtain);
    const uint32_t ch = AddCharacter(s, glm::vec3(0.1f, -3.0f, 0.0f));
    s.timeline.isPlaying = false;
    const WalkResult r = Walk(s, curtain, ch, false);
    std::cout << "[OGE] ZEGO Vivo   cortina sin hornear: se desperto con el personaje en y=" << r.wakeY
              << ", empuje max " << r.maxPush << " m, distancia min al cuerpo " << r.minBodyDist << " m, borde fijo "
              << r.pinnedMove << " m, media final " << r.meanAbsYAfter << " m, " << r.avgAwakeMs << " ms/frame (max "
              << r.maxStepMs << ")\n";
    ok = Check(r.wakeY < -0.45f, "se despierta ANTES de que el personaje la toque (prediccion)") && ok;
    ok = Check(r.maxPush > 0.20f, "el personaje aparta la cortina al pasar") && ok;
    ok = Check(r.minBodyDist > 0.26f, "la tela no queda dentro del cuerpo") && ok;
    ok = Check(r.pinnedMove < 0.001f, "el borde sujeto no se mueve") && ok;
    ok = Check(r.sleptAgain, "vuelve a dormir cuando el personaje se aleja") && ok;
    ok = Check(r.meanAbsYAfter < 0.06f, "vuelve a colgar en su sitio") && ok;
    ok = Check(r.avgAwakeMs < 6.0f, "coste por frame bajo mientras esta despierta") && ok;
    return ok;
}

bool BakedCurtainTest() {
    bool ok = true;
    uint32_t curtain = 0;
    oge::Scene s = MakeCurtainScene(curtain);
    oge::SceneObject* c = s.FindById(curtain);
    const oge::MeshAsset* asset = s.FindMeshAsset(c->meshAssetId);
    oge::ZegoWeldedMesh welded;
    if (!asset || !oge::BuildZegoWeldedMesh(*asset, welded)) return Check(false, "malla de la cortina");
    // Synthetic bake: the curtain sways gently (+-4 cm at the bottom) like a light breeze.
    auto bake = std::make_shared<oge::ZegoBakeCache>();
    bake->vertexCount = static_cast<uint32_t>(welded.positions.size());
    bake->frameCount = 49;
    bake->frameStart = 1.0f;
    bake->fps = 24.0f;
    bake->origin = c->position;
    bake->weldIndex = welded.weldIndex;
    const float topZ = 0.8f;
    for (uint32_t f = 0; f < bake->frameCount; ++f) {
        const float sway = 0.04f * std::sin(static_cast<float>(f) / 48.0f * 6.2831853f);
        for (const auto& p : welded.positions) {
            const float hang = (topZ - p.z) / 1.6f;
            bake->positions.push_back(c->position + p + glm::vec3(0.0f, sway * hang, 0.0f));
        }
    }
    c->zego.bake = bake;
    c->zego.liveFollow = 0.6f;
    const uint32_t ch = AddCharacter(s, glm::vec3(0.1f, -3.0f, 0.0f));
    s.timeline.isPlaying = true;
    oge::EvaluateSceneAtFrame(s, s.timeline.currentFrame);
    const WalkResult r = Walk(s, curtain, ch, true);
    std::cout << "[OGE] ZEGO Vivo   cortina horneada: despierta en y=" << r.wakeY << " (desvio al despertar "
              << r.wakeDeviation << " m), empuje max " << r.maxPush << " m, distancia min " << r.minBodyDist
              << " m, " << r.avgAwakeMs << " ms/frame\n";
    ok = Check(r.wakeY < -0.45f, "horneada: se despierta antes del contacto") && ok;
    ok = Check(r.wakeDeviation >= 0.0f && r.wakeDeviation < 0.01f, "horneada: al despertar arranca justo en el horneado (sin salto)") && ok;
    ok = Check(r.maxPush > 0.20f, "horneada: el personaje la aparta") && ok;
    ok = Check(r.minBodyDist > 0.26f, "horneada: no queda dentro del cuerpo") && ok;
    ok = Check(r.sleptAgain, "horneada: vuelve al horneado y se duerme") && ok;
    // Asleep again: what is drawn is the bake itself
    oge::EvaluateSceneAtFrame(s, 20.0f);
    const auto pts = ClothWorld(s, curtain);
    std::vector<glm::vec3> expect;
    float maxErr = 0.0f;
    if (pts.size() == welded.weldIndex.size()) {
        for (size_t k = 0; k < pts.size(); ++k) {
            const glm::vec3 b = bake->positions[19 * bake->vertexCount + welded.weldIndex[k]];
            maxErr = std::max(maxErr, glm::length(pts[k] - b));
        }
    }
    ok = Check(maxErr < 0.002f, "horneada: dormida se ve exactamente el horneado") && ok;
    return ok;
}

bool BudgetTest() {
    bool ok = true;
    oge::Scene s;
    s.timeline.currentFrame = 1.0f;
    s.zegoGlobal.liveMaxActive = 3;
    s.zegoGlobal.liveMaxDistance = 30.0f;
    std::vector<uint32_t> ids;
    for (int i = 0; i < 10; ++i) {
        // A clothesline: 10 towels in a row (1 m apart), pinned at the two top corners
        const uint32_t id = oge::CreateZegoClothSheet(s, glm::vec3(static_cast<float>(i) * 1.0f, 0.0f, 1.5f), 0.8f, 14, true);
        oge::SceneObject* o = s.FindById(id);
        o->zego.pinMode = oge::ZegoPinMode::TopCorners;
        ids.push_back(id);
    }
    // One far away towel
    const uint32_t far = oge::CreateZegoClothSheet(s, glm::vec3(200.0f, 0.0f, 1.5f), 0.8f, 14, true);
    s.FindById(far)->zego.pinMode = oge::ZegoPinMode::TopCorners;
    const uint32_t ch = AddCharacter(s, glm::vec3(-2.0f, 0.0f, 0.0f));
    oge::ZegoLiveWorld live;
    int maxAwake = 0;
    bool farWoke = false;
    float msSum = 0.0f;
    int frames = 0;
    for (int f = 0; f < 60 * 8; ++f) {
        // Walks along the line, touching every towel
        s.FindById(ch)->position = glm::vec3(-2.0f + f / 60.0f * 1.6f, 0.05f, 0.0f);
        live.Step(s, 1.0f / 60.0f, glm::vec3(4.0f, -8.0f, 3.0f));
        maxAwake = std::max(maxAwake, live.Stats().awakeCloths);
        farWoke = farWoke || live.IsAwake(far);
        msSum += live.Stats().lastStepMs;
        ++frames;
    }
    std::cout << "[OGE] ZEGO Vivo   tendedero de 10 toallas: max despiertas " << maxAwake << ", media "
              << msSum / frames << " ms/frame, preparacion " << live.Stats().buildMs << " ms\n";
    ok = Check(maxAwake >= 1 && maxAwake <= 3, "nunca mas telas despiertas que 'Telas a la vez' (3)") && ok;
    ok = Check(!farWoke, "las telas lejanas no se calculan") && ok;
    ok = Check(msSum / frames < 4.0f, "tendedero completo: coste medio bajo") && ok;

    // No live cloths: nothing to do, costs nothing
    oge::Scene empty;
    oge::ZegoLiveWorld live2;
    live2.Step(empty, 1.0f / 60.0f, glm::vec3(0.0f));
    ok = Check(live2.Stats().liveCloths == 0 && live2.Stats().awakeCloths == 0, "escena sin telas: no hace nada") && ok;
    return ok;
}

bool UnbakedDrapeTest() {
    // A free tablecloth without bake starts pre-settled over the table (not floating flat).
    bool ok = true;
    oge::Scene s;
    s.timeline.currentFrame = 1.0f;
    oge::SceneObject table;
    table.id = 1;
    table.name = "Mesa";
    table.shape = oge::ShapeType::Box;
    table.halfExtents = glm::vec3(0.5f, 0.35f, 0.38f);
    table.position = table.initialPosition = table.localPosition = glm::vec3(0, 0, 0.38f);
    table.physicsEnabled = true;
    s.objects.push_back(table);
    const uint32_t id = oge::CreateZegoClothSheet(s, glm::vec3(0.0f, 0.0f, 1.0f), 1.6f, 24, false);
    oge::ZegoLiveWorld live;
    live.Step(s, 1.0f / 60.0f, glm::vec3(5.0f, -5.0f, 3.0f));
    const auto pts = ClothWorld(s, id);
    float minZ = 1e9f, centerZ = 0.0f, best = 1e9f;
    for (const auto& p : pts) {
        minZ = std::min(minZ, p.z);
        const float d = glm::length(glm::vec2(p.x, p.y));
        if (d < best) {
            best = d;
            centerZ = p.z;
        }
    }
    std::cout << "[OGE] ZEGO Vivo   mantel sin hornear asentado: centro z=" << centerZ << ", punto mas bajo z=" << minZ
              << " (preparacion " << live.Stats().buildMs << " ms)\n";
    ok = Check(!pts.empty() && centerZ > 0.755f && centerZ < 0.82f, "mantel sin hornear: empieza apoyado sobre la mesa") && ok;
    ok = Check(minZ < 0.55f, "mantel sin hornear: los bordes cuelgan") && ok;
    ok = Check(live.Stats().buildMs < 1500.0f, "asentado inicial rapido") && ok;
    return ok;
}

bool BodyProxyTest() {
    // Two "bones": a vertical cylinder of vertices (torso) and a horizontal one (arm).
    std::vector<glm::vec3> pts;
    std::vector<int> bones;
    for (int i = 0; i < 400; ++i) {
        const float a = i * 0.7f, t = (i % 40) / 39.0f;
        pts.push_back(glm::vec3(0.15f * std::cos(a), 0.15f * std::sin(a), 0.9f + t * 0.6f));
        bones.push_back(3);
        pts.push_back(glm::vec3(0.2f + t * 0.5f, 0.05f * std::cos(a), 1.4f + 0.05f * std::sin(a)));
        bones.push_back(7);
    }
    const oge::ZegoBodyProxy proxy = oge::BuildZegoBodyProxy(pts, bones);
    bool ok = Check(proxy.capsules.size() == 2, "cuerpo: una capsula por hueso");
    if (proxy.capsules.size() == 2) {
        ok = Check(std::abs(proxy.capsules[0].radius - 0.15f) < 0.04f, "cuerpo: radio del torso") && ok;
        ok = Check(std::abs(proxy.capsules[1].radius - 0.05f) < 0.03f, "cuerpo: radio del brazo") && ok;
    }
    return ok;
}

bool FormatTest() {
    bool ok = true;
    uint32_t curtain = 0;
    oge::Scene s = MakeCurtainScene(curtain);
    s.zegoGlobal.liveQuality = 2;
    s.zegoGlobal.liveMaxActive = 5;
    s.zegoGlobal.liveMaxDistance = 22.0f;
    s.zegoGlobal.livePresettle = false;
    s.FindById(curtain)->zego.liveInteraction = false;
    s.FindById(curtain)->zego.liveFollow = 0.25f;
    const std::string path = (std::filesystem::temp_directory_path() / "oge_zego_vivo_test.oge").string();
    std::string err;
    oge::Scene loaded;
    const bool saved = oge::SaveOgeScene(path, s, &err) && oge::LoadOgeScene(path, loaded, &err);
    std::filesystem::remove(path);
    ok = Check(saved, "guardar y cargar .oge " + err) && ok;
    const oge::SceneObject* c = loaded.FindById(curtain);
    ok = Check(saved && c && !c->zego.liveInteraction && std::abs(c->zego.liveFollow - 0.25f) < 1e-5f &&
                   loaded.zegoGlobal.liveQuality == 2 && loaded.zegoGlobal.liveMaxActive == 5 &&
                   std::abs(loaded.zegoGlobal.liveMaxDistance - 22.0f) < 1e-4f && !loaded.zegoGlobal.livePresettle,
               ".oge conserva los ajustes de telas en el juego") && ok;
    return ok;
}

bool DemoTest(const std::string& savePath) {
    bool ok = true;
    oge::Scene s;
    std::string err;
    ok = Check(oge::CreateZegoDemoScene(1, s, &err) && !oge::ZegoDemoNeedsBake(1), "demo Tendedero creada " + err) && ok;
    int cloths = 0;
    std::vector<uint32_t> stripIds, laundryIds;
    for (const auto& o : s.objects) {
        if (!o.zego.enabled) continue;
        ++cloths;
        (o.name.rfind("Tira", 0) == 0 ? stripIds : laundryIds).push_back(o.id);
    }
    ok = Check(cloths == 9 && stripIds.size() == 5, "demo: 5 tiras y 4 prendas tendidas") && ok;
    if (!savePath.empty()) {
        ok = Check(oge::SaveOgeScene(savePath, s, &err), "demo guardada en " + savePath) && ok;
    }
    oge::SceneObject* ch = nullptr;
    for (auto& o : s.objects) {
        if (o.shape == oge::ShapeType::Character) ch = &o;
    }
    if (!ch) {
        std::cout << "[OGE] ZEGO Vivo   (sin ChICO.fbx: se omite el paseo del personaje real)\n";
        return ok;
    }
    const uint32_t chId = ch->id;
    const bool skinned = !ch->skinnedCharacterVertices.empty();
    oge::ZegoLiveWorld live;
    std::unordered_map<uint32_t, std::vector<glm::vec3>> start;
    std::unordered_map<uint32_t, float> push;
    float msSum = 0.0f;
    int frames = 0, maxAwake = 0;
    for (int f = 0; f < 60 * 8; ++f) {
        const float t = f / 60.0f;
        // Walk straight through the strip curtain (y = -1.5) and the sheet hanging at x = -0.55 (towel)
        const float y = std::min(-4.2f + std::max(t - 0.5f, 0.0f) * 1.4f, 3.5f);
        s.FindById(chId)->position = glm::vec3(-0.45f, y, 0.0f);
        live.Step(s, 1.0f / 60.0f, glm::vec3(4.0f, -7.0f, 3.0f));
        msSum += live.Stats().lastStepMs;
        ++frames;
        maxAwake = std::max(maxAwake, live.Stats().awakeCloths);
        for (uint32_t id : stripIds) {
            const auto pts = ClothWorld(s, id);
            auto& st = start[id];
            if (st.empty()) st = pts;
            if (st.size() != pts.size()) continue;
            for (size_t i = 0; i < pts.size(); ++i) push[id] = std::max(push[id], glm::length(pts[i] - st[i]));
        }
        const uint32_t towel = laundryIds.size() > 1 ? laundryIds[1] : 0;
        if (towel) {
            const auto pts = ClothWorld(s, towel);
            auto& st = start[towel];
            if (st.empty()) st = pts;
            if (st.size() == pts.size()) {
                for (size_t i = 0; i < pts.size(); ++i) push[towel] = std::max(push[towel], pts[i].y - st[i].y);
            }
        }
    }
    float bestStrip = 0.0f;
    for (uint32_t id : stripIds) bestStrip = std::max(bestStrip, push[id]);
    const float towelPush = laundryIds.size() > 1 ? push[laundryIds[1]] : 0.0f;
    std::cout << "[OGE] ZEGO Vivo   demo con el personaje real (" << (skinned ? "cuerpo por capsulas de la piel" : "capsula simple")
              << "): tira apartada " << bestStrip << " m, toalla empujada " << towelPush << " m, hasta " << maxAwake
              << " telas despiertas, media " << msSum / frames << " ms/frame, preparacion " << live.Stats().buildMs << " ms\n";
    ok = Check(bestStrip > 0.15f, "demo: el personaje aparta las tiras de la puerta") && ok;
    ok = Check(towelPush > 0.10f, "demo: el personaje empuja la toalla tendida") && ok;
    ok = Check(msSum / frames < 6.0f, "demo: coste medio bajo con 9 telas y viento") && ok;
    ok = Check(live.Stats().buildMs < 150.0f, "demo: la preparacion al pulsar P es rapida") && ok;
    return ok;
}

} // namespace

int RunZegoLiveSelfTest(const std::string& savePath) {
    bool ok = BodyProxyTest();
    ok = UnbakedCurtainTest() && ok;
    ok = BakedCurtainTest() && ok;
    ok = UnbakedDrapeTest() && ok;
    ok = BudgetTest() && ok;
    ok = FormatTest() && ok;
    ok = DemoTest(savePath) && ok;
    std::cout << "[OGE] ZEGO Vivo " << (ok ? "OK" : "FALLO") << "\n";
    return ok ? 0 : 1;
}

} // namespace oge_editor
