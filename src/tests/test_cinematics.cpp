// Cinematics self-test (--verify-cinematics):
//   * The Semi-Auto planner reads the surroundings: wall detour, stairs, gap, ledge, low ceiling, pool, unreachable place.
//   * Transitions are smooth: no jumps in position, direction or pose between consecutive frames.
//   * Cinematics survive save/load, open the game, and are fired by their box; control returns to the player.
//   * Static cameras cut; animations change only during the cinematic; sounds start on their frame and may go on in the game.
//   * F inside a sound trigger suspends the character's own F animation.
//   * UVs made in OGE (U key) survive a .blend sync, also in projects saved before v25.

#include "tests/self_tests.hpp"

#include "character/fbx_importer.hpp"
#include "cinematics/cinematic_planner.hpp"
#include "cinematics/cinematic_player.hpp"
#include "audio/audio_engine.hpp"
#include "core/paths.hpp"
#include "editor/app_state.hpp"
#include "editor/editor_actions.hpp"
#include "animation/scene_evaluator.hpp"
#include "runtime/game_runner.hpp"
#include "scene/oge_format.hpp"
#include "scene/pego_demo_scenes.hpp"
#include "scene/uv_projection.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>

namespace oge_editor {

namespace {

int gFailures = 0;

void Check(bool ok, const std::string& what) {
    std::cout << (ok ? "  [OK]    " : "  [FALLO] ") << what << "\n";
    if (!ok) ++gFailures;
}

uint32_t AddBox(oge::Scene& s, const glm::vec3& pos, const glm::vec3& half) {
    oge::SceneObject o;
    o.id = s.NextObjectId();
    o.name = "Caja " + std::to_string(o.id);
    o.shape = oge::ShapeType::Box;
    o.halfExtents = half;
    o.motion = oge::MotionType::Static;
    o.physicsEnabled = true;
    o.InferPegoTypeFromLegacy();
    o.position = o.initialPosition = o.localPosition = pos;
    s.objects.push_back(o);
    return o.id;
}

struct Route {
    bool found = false;
    bool uses[oge::kCinematicMoveCount] = {};
    float length = 0.0f;
};

Route FindRoute(const oge::Scene& s, const glm::vec3& a, const glm::vec3& b, bool climb = false) {
    oge::CinematicNavMap nav;
    nav.Build(s, glm::min(a, b) - glm::vec3(10.0f), glm::max(a, b) + glm::vec3(10.0f), 1.8f);
    oge::CinematicNavMap::Abilities who;
    who.canClimb = climb;
    who.height = 1.75f;
    std::vector<oge::CinematicNavMap::PathPoint> path;
    Route r;
    r.found = nav.FindPath(a, b, who, path);
    for (size_t i = 1; i < path.size(); ++i) {
        r.uses[static_cast<size_t>(path[i].move)] = true;
        r.length += glm::length(path[i].position - path[i - 1].position);
    }
    return r;
}

void TestRoutes() {
    using M = oge::CinematicMove;
    auto uses = [](const Route& r, M m) { return r.uses[static_cast<size_t>(m)]; };
    auto floor = [](oge::Scene& s) { AddBox(s, {0, 0, -0.25f}, {14, 14, 0.25f}); };
    {
        oge::Scene s;
        floor(s);
        const Route open = FindRoute(s, {-4, 0, 0}, {4, 0, 0});
        Check(open.found && uses(open, M::Walk) && open.length < 8.6f && !uses(open, M::Jump), "Terreno libre: camina en linea recta");
        AddBox(s, {0, 0, 1.5f}, {0.1f, 3.0f, 1.5f});
        const Route wall = FindRoute(s, {-4, 0, 0}, {4, 0, 0});
        Check(wall.found && wall.length > 9.0f && !uses(wall, M::Jump), "Muro en medio: lo rodea");
    }
    {
        oge::Scene s;
        floor(s);
        for (int i = 0; i < 8; ++i) {
            const float top = 0.2f * static_cast<float>(i + 1);
            AddBox(s, {0.4f * static_cast<float>(i), 0, top * 0.5f}, {0.2f, 1.2f, top * 0.5f});
        }
        AddBox(s, {4.4f, 0, 0.8f}, {1.4f, 1.2f, 0.8f});
        const Route stairs = FindRoute(s, {-3, 0, 0}, {4.4f, 0, 1.6f});
        Check(stairs.found && !uses(stairs, M::Jump), "Escalera: la sube caminando");
        const Route down = FindRoute(s, {4.4f, 0, 1.6f}, {-3, 0, 0});
        Check(down.found, "Escalera: la baja");
    }
    {
        oge::Scene s;
        AddBox(s, {-4, 0, 1.0f}, {3.0f, 2.0f, 1.0f});
        AddBox(s, {3.6f, 0, 1.0f}, {3.0f, 2.0f, 1.0f}); // 1.6 m gap
        const Route gap = FindRoute(s, {-4, 0, 2.0f}, {4, 0, 2.0f});
        Check(gap.found && uses(gap, M::Jump), "Hueco entre plataformas: salta");
    }
    {
        oge::Scene s;
        floor(s);
        AddBox(s, {0, 0, 2.2f}, {1.5f, 14.0f, 0.8f}); // Ceiling at 1.4 m across the whole floor
        const Route low = FindRoute(s, {-4, 0, 0}, {4, 0, 0});
        Check(low.found && uses(low, M::Crouch), "Techo bajo: se agacha");
    }
    {
        oge::Scene s;
        AddBox(s, {-6, 0, -0.25f}, {3.0f, 6.0f, 0.25f});
        AddBox(s, {6, 0, -0.25f}, {3.0f, 6.0f, 0.25f});
        AddBox(s, {0, 0, -3.25f}, {3.0f, 6.0f, 0.25f});
        const uint32_t w = AddBox(s, {0, 0, -1.6f}, {3.0f, 6.0f, 1.45f});
        oge::ApplyPegoPreset(*s.FindById(w), oge::PegoPreset::CalmWater);
        const Route pool = FindRoute(s, {-5, 0, 0}, {5, 0, 0});
        Check(pool.found && uses(pool, M::Swim), "Piscina: la cruza nadando");
    }
    {
        oge::Scene s;
        floor(s);
        AddBox(s, {4, 0, 1.5f}, {2.0f, 2.0f, 1.5f});
        Check(!FindRoute(s, {-4, 0, 0}, {4, 0, 3.0f}).found, "Muro de 3 m sin animacion de escalar: no hay camino");
        const Route climb = FindRoute(s, {-4, 0, 0}, {4, 0, 3.0f}, true);
        Check(climb.found && uses(climb, M::Climb), "Muro de 3 m con animacion de escalar: lo escala");
        const Route fall = FindRoute(s, {4, 0, 3.0f}, {-4, 0, 0});
        Check(fall.found && uses(fall, M::Fall), "Baja del muro dejandose caer");
    }
}

/// Largest change between consecutive frames of a planned cinematic.
struct Smoothness {
    float step = 0.0f, yaw = 0.0f, bone = 0.0f, boneFrame = 0.0f;
};

Smoothness Measure(const oge::Cinematic& cin, const oge::CharacterAsset& ch) {
    Smoothness m;
    glm::vec3 p0(0.0f);
    float y0 = 0.0f;
    std::vector<glm::mat4> b0;
    for (float f = 1.0f; f <= cin.lengthFrames; f += 1.0f) {
        glm::vec3 p(0.0f);
        float y = 0.0f;
        oge::CinematicPose pose;
        if (!oge::EvaluateCinematicCharacter(cin, ch, f, p, y, pose)) return {1e9f, 1e9f, 1e9f, 1e9f};
        std::vector<glm::mat4> b;
        oge::AlsAnimator::PoseBoneMatrices(ch, pose, b);
        if (f > 1.0f) {
            m.step = std::max(m.step, glm::length(p - p0));
            m.yaw = std::max(m.yaw, std::abs(oge::WrapPi(y - y0)));
            for (size_t i = 0; i < b.size(); ++i) {
                const float d = glm::length(glm::vec3(b[i][3]) - glm::vec3(b0[i][3]));
                if (d > m.bone) {
                    m.bone = d;
                    m.boneFrame = f;
                }
            }
        }
        p0 = p;
        y0 = y;
        b0 = b;
    }
    return m;
}

/// Largest change per frame of the clips themselves at their own speed: the transitions must not exceed it.
float ClipMotion(const oge::Cinematic& cin, const oge::CharacterAsset& ch) {
    float best = 0.0f;
    for (const auto& s : cin.spans) {
        std::vector<glm::mat4> a, b;
        oge::CinematicPose pose;
        for (float t = 0.0f; t < 1.5f; t += 1.0f / cin.fps) {
            oge::SampleCinematicClip(cin, ch, s.clip, t, pose);
            oge::AlsAnimator::PoseBoneMatrices(ch, pose, b);
            for (size_t i = 0; i < a.size(); ++i) best = std::max(best, glm::length(glm::vec3(b[i][3]) - glm::vec3(a[i][3])));
            a = b;
        }
    }
    return best;
}

void Report(const char* label, const oge::Cinematic& cin, const oge::CharacterAsset& ch) {
    const Smoothness m = Measure(cin, ch);
    std::cout << "    " << label << ": " << cin.lengthFrames << " fotogramas, paso max " << m.step << " m, giro max "
              << glm::degrees(m.yaw) << " grados, hueso max " << m.bone << " m en " << m.boneFrame << " (la propia animacion: " << ClipMotion(cin, ch) << ")\n";
    for (const auto& a : cin.actions) {
        std::cout << "      accion desde " << a.startFrame << " (" << a.travelSummary << (a.travelBlocked ? ", BLOQUEADO" : "") << ")\n";
    }
    for (const auto& s : cin.spans) {
        std::cout << "      " << s.startFrame << "-" << s.endFrame << " " << cin.clipSet->clips[static_cast<size_t>(s.clip)].name
                  << " tiempo=" << static_cast<int>(s.timing) << " v=" << s.metersPerSecond << " in=" << s.clipIn << " out=" << s.clipOut << "\n";
    }
}

std::shared_ptr<oge::CinematicClipSet> LoadFolder(const std::filesystem::path& folder, const oge::CharacterAsset& ch) {
    oge::CharacterAsset rig = ch;
    rig.animations.clear();
    int n = 0;
    std::string err;
    if (!oge::ImportMixamoAnimationsFolder(oge::PathToUtf8(folder), rig, n, &err)) return nullptr;
    auto set = std::make_shared<oge::CinematicClipSet>();
    for (const auto& b : ch.bones) {
        set->boneNames.push_back(b.name);
        set->boneParents.push_back(b.parentIndex);
    }
    set->clips = std::move(rig.animations);
    return set;
}

void TestPlanAndPlay(const std::string& projectPath) {
    const std::filesystem::path root = oge::ProjectPath("character_and_animations");
    oge::CharacterAsset ch;
    std::string err;
    if (!std::filesystem::exists(root / "ChICO.fbx") || !oge::ImportRiggedCharacterFbx(oge::PathToUtf8(root / "ChICO.fbx"), ch, &err)) {
        std::cout << "  (sin ChICO.fbx: se omiten las pruebas con personaje)\n";
        return;
    }
    int n = 0;
    oge::ImportMixamoAnimationsFolder(oge::PathToUtf8(root), ch, n, &err);
    ch.id = 1;
    ch.characterPhysicsApplied = true;

    oge::Scene s;
    AddBox(s, {0, 0, -0.25f}, {20, 20, 0.25f});
    AddBox(s, {0, 0.6f, 1.5f}, {0.15f, 4.0f, 1.5f});
    s.characterAssets.push_back(ch);
    oge::SceneObject c;
    c.id = s.NextObjectId();
    c.name = "Heroe";
    c.shape = oge::ShapeType::Character;
    c.characterAssetId = 1;
    c.pegoType = oge::PegoPhysicsType::Kinematic;
    c.motion = oge::MotionType::Kinematic;
    c.physicsEnabled = true;
    c.halfExtents = glm::vec3(ch.radiusMeters, ch.radiusMeters, ch.heightMeters * 0.5f);
    c.position = c.initialPosition = c.localPosition = glm::vec3(-8, -8, 0);
    s.objects.push_back(c);
    const uint32_t heroId = c.id;
    s.thirdPersonCamera.enabled = true;

    // Numbered actions = the character's own idle and attack-free clips; the rest is borrowed from the character
    auto set = std::make_shared<oge::CinematicClipSet>();
    for (const auto& b : ch.bones) {
        set->boneNames.push_back(b.name);
        set->boneParents.push_back(b.parentIndex);
    }
    for (const auto& clip : ch.animations) {
        if (clip.role == oge::CharacterAnimRole::Idle) {
            set->clips.push_back(clip);
            set->clips.back().name = "1_Reposo";
            break;
        }
    }
    Check(!set->clips.empty(), "Personaje con animacion de reposo");
    if (set->clips.empty()) return;
    oge::Cinematic cin;
    cin.number = 3;
    cin.mode = oge::CinematicMode::SemiAuto;
    cin.clipSet = set;
    cin.actions.resize(3);
    cin.actions[0].position = {-3, 0, 0};
    cin.actions[0].yaw = 2.6f;
    cin.actions[1].position = {3, 0, 0};
    cin.actions[1].yaw = -1.5f;
    cin.actions[2].position = {3.1f, 0.1f, 0};
    cin.actions[2].yaw = 1.2f;
    for (auto& a : cin.actions) {
        a.clip = 0;
        a.durationFrames = 48;
    }
    oge::CinematicNavMap nav;
    oge::PlanCinematic(cin, s, s.characterAssets[0], nav);
    Report("Rodear muro", cin, ch);
    Smoothness m = Measure(cin, ch);
    Check(!cin.actions[1].travelBlocked && cin.actions[1].travelSummary.find("Caminar") != std::string::npos, "Planifica caminar entre acciones");
    Check(m.step < 0.12f && m.yaw < 0.22f && m.bone < ClipMotion(cin, ch) * 1.25f, "Transiciones suaves (posicion, giro y pose)");
    glm::vec3 p(0.0f);
    float y = 0.0f;
    oge::CinematicPose pose;
    oge::EvaluateCinematicCharacter(cin, ch, cin.lengthFrames, p, y, pose);
    Check(glm::length(p - cin.actions[2].position) < 0.01f && std::abs(oge::WrapPi(y - 1.2f)) < 0.01f, "Termina exactamente donde se coloco");
    cin.cameraKeys.push_back({1.0f, {0, -10, 3}, -1.5f, 0.2f, 8.0f});
    cin.cameraKeys.push_back({60.0f, {4, -10, 3}, -1.2f, 0.2f, 8.0f});

    // Save / load
    s.cinematics.push_back(cin);
    s.startCinematicNumber = 3;
    oge::SceneObject box;
    box.id = s.NextObjectId();
    box.name = "Box";
    box.shape = oge::ShapeType::Trigger;
    box.physicsEnabled = true;
    box.pegoType = oge::PegoPhysicsType::Static;
    box.halfExtents = glm::vec3(1.0f);
    box.position = box.initialPosition = box.localPosition = glm::vec3(-8, 4, 1);
    box.trigger.action = oge::TriggerActionType::PlayCinematic;
    box.trigger.cinematicNumber = 3;
    s.objects.push_back(box);
    const std::string tmp = (std::filesystem::temp_directory_path() / "oge_selftest_cinematic.oge").string();
    oge::Scene in;
    const bool io = oge::SaveOgeScene(tmp, s, &err) && oge::LoadOgeScene(tmp, in, &err);
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    Check(io && in.cinematics.size() == 1 && in.startCinematicNumber == 3 && in.FindById(box.id)->trigger.cinematicNumber == 3 &&
              in.cinematics[0].actions.size() == 3 && in.cinematics[0].cameraKeys.size() == 2, "Guardar y abrir proyecto con cinematicas " + err);
    if (!io || in.cinematics.empty()) return;
    const Smoothness after = Measure(in.cinematics[0], in.characterAssets[0]);
    Check(std::abs(after.bone - m.bone) < 0.01f, "La animacion guardada es identica");

    // Opening cinematic, then the box
    oge::PhysicsWorld physics;
    physics.BuildFromScene(in);
    oge::PlayCharacterSession session;
    session.Reset(in);
    oge::Camera cam;
    oge::CinematicPlayer player;
    oge::PrepareInteractTriggerAnimations(in);
    player.BeginSession(in, cam);
    Check(player.Active(), "La cinematica inicial arranca con el juego");
    const oge::CharacterInputState none;
    auto run = [&](float seconds, const oge::CharacterInputState& input) {
        float biggest = 0.0f;
        glm::vec3 last = cam.Position();
        for (float t = 0.0f; t < seconds; t += 1.0f / 60.0f) {
            if (!player.Step(in, physics, cam, session, 1.0f / 60.0f)) session.Step(in, physics, cam, nullptr, input, 0, 0, 1.0f / 60.0f);
            player.BlendToGameplay(cam, 1.0f / 60.0f);
            physics.Step(in, 1.0f / 60.0f);
            if (t > 0.0f) biggest = std::max(biggest, glm::length(cam.Position() - last));
            last = cam.Position();
        }
        return biggest;
    };
    const float camJump = run(cin.lengthFrames / cin.fps + 2.0f, none);
    const glm::vec3 end = in.FindById(heroId)->position;
    Check(!player.Active() && glm::length(glm::vec2(end) - glm::vec2(cin.actions[2].position)) < 0.15f && std::abs(end.z) < 0.15f,
          "Al terminar, el jugador controla al personaje donde acabo");
    std::cout << "    salto maximo de camara por fotograma: " << camJump << " m\n";
    Check(camJump < 0.6f, "La camara vuelve al juego sin cortes");
    physics.TeleportCharacter(heroId, glm::vec3(-8, 4, 0.05f));
    in.FindById(heroId)->position = glm::vec3(-8, 4, 0.05f);
    run(0.2f, none);
    Check(player.Active(), "Entrar en el box reproduce su cinematica");
    run(cin.lengthFrames / cin.fps + 1.0f, none);
    physics.TeleportCharacter(heroId, glm::vec3(-8, 4, 0.05f));
    in.FindById(heroId)->position = glm::vec3(-8, 4, 0.05f);
    run(0.2f, none);
    Check(!player.Active(), "El box con 'una sola vez' no la repite");

    // F inside a sound trigger: the character's F animation stays suspended
    {
        oge::SceneObject* t = in.FindById(box.id);
        t->trigger.action = oge::TriggerActionType::TriggerAudio;
        auto pressF = [&](oge::TriggerAudioActivation mode) {
            t->trigger.audioActivation = mode;
            session.Reset(in);
            run(0.5f, none);
            oge::CharacterInputState f;
            f.interactPressed = true;
            f.keyStates[70] = true; // GLFW_KEY_F
            session.Step(in, physics, cam, nullptr, f, 0, 0, 1.0f / 60.0f);
            float moved = 0.0f;
            const auto before = in.FindById(heroId)->skinnedCharacterVertices;
            run(0.5f, none);
            const auto& now = in.FindById(heroId)->skinnedCharacterVertices;
            for (size_t i = 0; i < now.size() && i < before.size(); ++i) moved = std::max(moved, glm::length(now[i].position - before[i].position));
            return moved;
        };
        const float free = pressF(oge::TriggerAudioActivation::OnEnter);
        const float held = pressF(oge::TriggerAudioActivation::OnInteract);
        std::cout << "    movimiento al pulsar F: fuera " << free << " m, en trigger de sonido " << held << " m\n";
        Check(held < 0.12f && free > held * 2.0f, "F en un trigger de sonido suspende la animacion de F");
    }
    physics.Clear();

    // The user's own folder, in their scene when a project is given
    const std::filesystem::path user = oge::ProjectPath("cinematics/1");
    if (std::filesystem::exists(user)) {
        oge::Scene project;
        const oge::CharacterAsset* hero = &ch;
        const oge::Scene* where = &s;
        glm::vec3 base(-3, -3, 0);
        if (!projectPath.empty() && oge::LoadOgeScene(projectPath, project, &err)) {
            if (const auto* o = project.FindCharacterObject()) {
                base = o->position;
                hero = project.FindCharacterAsset(o->characterAssetId);
                where = &project;
            }
        }
        if (auto folder = hero ? LoadFolder(user, *hero) : nullptr) {
            oge::Cinematic uc;
            uc.mode = oge::CinematicMode::SemiAuto;
            uc.clipSet = folder;
            std::vector<std::pair<int, int>> order;
            for (size_t i = 0; i < folder->clips.size(); ++i) {
                const int num = oge::CinematicActionNumber(folder->clips[i].name);
                if (num > 0) order.emplace_back(num, static_cast<int>(i));
            }
            std::sort(order.begin(), order.end());
            for (size_t i = 0; i < order.size(); ++i) {
                oge::CinematicAction a;
                a.clip = order[i].second;
                a.position = base + glm::vec3(0.0f, -3.0f * static_cast<float>(i), 0.0f);
                a.yaw = (i == 0) ? 1.5f : 0.0f;
                a.durationFrames = 60;
                uc.actions.push_back(a);
            }
            oge::CinematicNavMap nav2;
            oge::PlanCinematic(uc, *where, *hero, nav2);
            Report("cinematics/1", uc, *hero);
            m = Measure(uc, *hero);
            Check(m.step < 0.12f && m.yaw < 0.22f && m.bone < ClipMotion(uc, *hero) * 1.25f, "cinematics/1: transiciones suaves");
        }
    }
}

void TestUvSync(const std::string& projectPath) {
    oge::Scene old;
    oge::MeshAsset mesh;
    mesh.id = 1;
    for (const glm::vec3& p : {glm::vec3(0, 0, 0), glm::vec3(2, 0, 0), glm::vec3(2, 3, 0)}) mesh.vertices.push_back({p, glm::vec3(0, 0, 1)});
    mesh.uvs = {{0, 0}, {1, 0}, {1, 1}};
    oge::SceneObject o;
    o.id = 1;
    o.name = "Muro";
    o.shape = oge::ShapeType::Mesh;
    o.meshAssetId = 1;
    o.fromBlendSource = true;
    old.meshAssets.push_back(mesh);
    old.objects.push_back(o);
    mesh.id = 2;
    o.id = 2;
    o.name = "Piso";
    o.meshAssetId = 2;
    old.meshAssets.push_back(mesh);
    old.objects.push_back(o);
    oge::Scene blend = old;
    blend.meshAssets[0].vertices[2].position = glm::vec3(2, 5, 0); // Edited in Blender

    AppState st;
    st.scene = old;
    oge::CubeProjectMeshUvs(st.scene.meshAssets[0]); // U key in OGE
    int a = 0, u = 0, r = 0;
    st.MergeSyncedBlendScene(std::move(blend), a, u, r, false);
    const oge::MeshAsset* wall = nullptr;
    const oge::MeshAsset* floor = nullptr;
    for (const auto& ma : st.scene.meshAssets) {
        if (ma.id == st.scene.objects[0].meshAssetId) wall = &ma;
        if (ma.id == st.scene.objects[1].meshAssetId) floor = &ma;
    }
    Check(wall && oge::MeshUvsAreCubeProjected(*wall) && std::abs(wall->uvs[2].y - 3.0f) < 1e-3f, "UV hechas en OGE: sobreviven a editar el .blend");
    Check(floor && std::abs(floor->uvs[2].y - 1.0f) < 1e-3f, "UV de Blender: siguen siendo las de Blender");
    st.physics.Clear();

    if (!projectPath.empty()) {
        oge::Scene p;
        std::string err;
        if (oge::LoadOgeScene(projectPath, p, &err)) {
            size_t withUv = 0, cube = 0;
            for (const auto& ma : p.meshAssets) {
                withUv += ma.uvs.empty() ? 0 : 1;
                cube += ma.cubeProjectedUvs ? 1 : 0;
            }
            std::cout << "    proyecto: " << p.meshAssets.size() << " mallas, " << withUv << " con UV, " << cube << " con UV de OGE; blend: "
                      << p.linkedBlendPath << "\n";
        }
    }
}

} // namespace

static void TestShotsAnimationsAndSounds() {
    oge::Scene s;
    s.timeline.fps = 24.0f;
    s.timeline.frameStart = 1.0f;
    s.timeline.frameEnd = 48.0f;
    s.timeline.isPlaying = true;
    const uint32_t doorId = AddBox(s, {0, 0, 1}, {0.5f, 0.5f, 0.5f});
    oge::SceneObject& door = *s.FindById(doorId);
    door.motion = oge::MotionType::Kinematic;
    door.InferPegoTypeFromLegacy();
    UpsertKeyframe(door, oge::AnimTargetProperty::Location, 2, 1.0f, 1.0f);
    UpsertKeyframe(door, oge::AnimTargetProperty::Location, 2, 48.0f, 5.0f);
    auto addSound = [&](const char* name, bool onTrigger) {
        oge::SceneObject o;
        o.id = s.NextObjectId();
        o.name = name;
        o.shape = oge::ShapeType::Audio;
        o.audio.playOnTriggerOnly = onTrigger;
        s.objects.push_back(o);
        return o.id;
    };
    const uint32_t onceId = addSound("Golpe", true), gameId = addSound("Musica", false), freeId = addSound("Ambiente", false);

    oge::Cinematic c;
    c.number = 1;
    c.lengthFrames = 48.0f;
    c.cameraKeys.push_back({1.0f, {0, 0, 0}, 0.0f, 0.0f, 5.0f});
    c.cameraKeys.push_back({10.0f, {10, 0, 0}, 0.0f, 0.0f, 5.0f, true, false}); // Arrives moving, then stays
    c.cameraKeys.push_back({30.0f, {20, 0, 0}, 0.0f, 0.0f, 5.0f, true, true});
    c.cameraKeys.push_back({40.0f, {30, 0, 0}, 0.0f, 0.0f, 5.0f});
    c.meshAnims.push_back({doorId, door.name, 20.0f});
    c.sounds.push_back({onceId, "Golpe", 12.0f, oge::CinematicSoundMode::Once});
    c.sounds.push_back({gameId, "Musica", 24.0f, oge::CinematicSoundMode::InGame});
    s.cinematics.push_back(c);
    s.startCinematicNumber = 1;

    const std::string tmp = (std::filesystem::temp_directory_path() / "oge_selftest_cinematic2.oge").string();
    oge::Scene in;
    std::string err;
    const bool io = oge::SaveOgeScene(tmp, s, &err) && oge::LoadOgeScene(tmp, in, &err);
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    Check(io && in.cinematics.size() == 1 && in.cinematics[0].sounds.size() == 2 && in.cinematics[0].sounds[1].mode == oge::CinematicSoundMode::InGame &&
              in.cinematics[0].sounds[1].startFrame == 24.0f && in.cinematics[0].cameraKeys[1].still && !in.cinematics[0].cameraKeys[1].cut &&
              in.cinematics[0].cameraKeys[2].cut, "Sonidos y camaras estaticas se guardan " + err);
    if (!io) return;

    auto camX = [&](float f) {
        oge::CinematicCameraKey k;
        oge::EvaluateCinematicCamera(in.cinematics[0], f, k);
        return k.position.x;
    };
    Check(camX(5.0f) > 1.0f && camX(5.0f) < 9.0f && camX(10.0f) == 10.0f && camX(29.9f) == 10.0f && camX(30.0f) == 20.0f && camX(39.9f) == 20.0f &&
              camX(40.0f) == 30.0f && camX(90.0f) == 30.0f, "Camara estatica: quieta hasta el siguiente keyframe y corte limpio");

    oge::PhysicsWorld physics;
    physics.BuildFromScene(in);
    oge::PlayCharacterSession session;
    session.Reset(in);
    oge::Camera cam;
    oge::AudioEngine audio;
    oge::CinematicPlayer player;
    oge::PrepareInteractTriggerAnimations(in);
    in.timeline.isPlaying = true;
    player.BeginSession(in, cam);
    constexpr float kDt = 1.0f / 60.0f;
    std::vector<float> mix(735 * 2);
    float frame = 1.0f;
    auto run = [&](float untilFrame) {
        while (frame < untilFrame) {
            player.Step(in, physics, cam, session, kDt, &audio);
            in.timeline.currentFrame += kDt * 24.0f;
            if (in.timeline.currentFrame > in.timeline.frameEnd) in.timeline.currentFrame = in.timeline.frameStart;
            oge::StepInteractTriggerAnimations(in, kDt);
            oge::EvaluateSceneAtFrame(in, in.timeline.currentFrame);
            audio.Update(in, cam, kDt);
            audio.RenderMixForTest(mix.data(), 735);
            frame += kDt * 24.0f;
        }
    };
    auto sounding = [&](uint32_t id) {
        bool playing = false;
        audio.GetVoiceCursorFrame(id, &playing);
        return playing;
    };
    run(10.0f);
    Check(!sounding(onceId) && !sounding(gameId) && sounding(freeId), "Los sonidos esperan su momento; los demas suenan normal");
    Check(std::abs(in.FindById(doorId)->position.z - 1.0f) < 0.01f, "La animacion espera el inicio de su barra");
    run(20.0f);
    Check(sounding(onceId) && !sounding(gameId), "Cada sonido empieza en su fotograma");
    run(40.0f);
    const float doorZ = in.FindById(doorId)->position.z;
    Check(doorZ > 1.2f && doorZ < 4.5f, "La animacion se reproduce desplazada dentro de la cinematica");
    const double before = audio.GetVoiceCursorFrame(gameId);
    run(52.0f);
    const double after = audio.GetVoiceCursorFrame(gameId);
    Check(!player.Active() && sounding(gameId) && std::abs(after - before - 0.5 * 44100.0) < 2500.0, "Sonido In Game: continua en el juego sin reiniciarse");
    run(90.0f);
    Check(sounding(gameId) && !sounding(onceId), "Sonido de unica reproduccion: termina con la cinematica");
    const auto& anim = in.FindById(doorId)->triggerAnim;
    const float expected = oge::EvaluateAnimationChannel(in.FindById(doorId)->animationChannels[0], in.timeline.currentFrame);
    Check(anim.state == oge::TriggerAnimState::IdleUncontrolled && std::abs(in.FindById(doorId)->position.z - expected) < 0.01f,
          "Fuera de la cinematica la animacion sigue intacta");
    physics.Clear();
}

// "Se queda así al terminar": the door stays open, and each kind of trigger can use it again.
static void TestAnimationStays() {
    using S = oge::TriggerAnimState;
    struct Case {
        const char* name;
        oge::TriggerActionType action;
        oge::TriggerInteractPlayMode mode;
    };
    const Case cases[] = {{"sin trigger", oge::TriggerActionType::DetectOnly, oge::TriggerInteractPlayMode::PlayOnce},
                          {"tecla F con reversa", oge::TriggerActionType::InteractCharacter, oge::TriggerInteractPlayMode::PlayAndReverse},
                          {"tecla F", oge::TriggerActionType::InteractCharacter, oge::TriggerInteractPlayMode::PlayOnce},
                          {"zona automatica con reversa", oge::TriggerActionType::AnimationTrigger, oge::TriggerInteractPlayMode::PlayAndReverse},
                          {"zona automatica", oge::TriggerActionType::AnimationTrigger, oge::TriggerInteractPlayMode::PlayOnce}};
    oge::Scene base;
    std::string err;
    if (!oge::CreateCinematicDemoScene(base, &err)) return;
    for (const Case& c : cases) {
        oge::Scene s = base;
        s.startCinematicNumber = 2;
        oge::SceneObject* trig = nullptr;
        oge::SceneObject* gate = nullptr;
        for (auto& o : s.objects) {
            if (o.name == "Interactuar Porton (F)") trig = &o;
            if (o.name == "Porton") gate = &o;
            if (o.trigger.action == oge::TriggerActionType::PlayCinematic) o.trigger.cinematicNumber = 0; // Its box is next to the gate
        }
        trig->trigger.action = c.action;
        trig->trigger.interactPlayMode = c.mode;
        const std::string tmp = (std::filesystem::temp_directory_path() / "oge_selftest_cinematic3.oge").string();
        oge::Scene in;
        const bool io = oge::SaveOgeScene(tmp, s, &err) && oge::LoadOgeScene(tmp, in, &err);
        std::error_code ec;
        std::filesystem::remove(tmp, ec);
        if (!io) {
            Check(false, "Guardar animacion que se queda " + err);
            return;
        }
        const uint32_t gateId = gate->id;
        const glm::vec3 atGate = trig->position - glm::vec3(0.0f, 1.2f, 1.06f), away(-6.0f, -6.0f, 0.02f);
        oge::SceneObject* hero = in.FindCharacterObject();
        oge::PhysicsWorld physics;
        physics.BuildFromScene(in);
        oge::PlayCharacterSession session;
        session.Reset(in);
        oge::Camera cam;
        oge::CinematicPlayer player;
        in.timeline.isPlaying = true;
        oge::PrepareInteractTriggerAnimations(in);
        player.BeginSession(in, cam);
        auto place = [&](const glm::vec3& p) {
            physics.TeleportCharacter(hero->id, p);
            hero->position = p;
        };
        auto run = [&](float seconds, bool pressF = false) {
            for (float t = 0.0f; t < seconds; t += 1.0f / 60.0f) {
                oge::CharacterInputState input;
                input.interactPressed = pressF && t == 0.0f;
                if (!player.Step(in, physics, cam, session, 1.0f / 60.0f)) session.Step(in, physics, cam, nullptr, input, 0, 0, 1.0f / 60.0f);
                oge::StepInteractTriggerAnimations(in, 1.0f / 60.0f);
                oge::EvaluateSceneAtFrame(in, 1.0f);
                physics.Step(in, 1.0f / 60.0f);
            }
        };
        auto height = [&]() { return in.FindById(gateId)->position.z; };
        place(away);
        run(8.0f);
        const bool stayed = !player.Active() && height() > 4.25f;
        bool reused = true;
        const bool reverse = c.mode == oge::TriggerInteractPlayMode::PlayAndReverse;
        if (c.action == oge::TriggerActionType::InteractCharacter) {
            place(atGate);
            run(0.3f);
            reused = height() > 4.25f; // Only F uses it
            run(0.5f, true);
            reused = reused && height() < 4.2f;
            if (reverse) {
                run(3.0f);
                reused = reused && height() < 1.95f; // Closed
                run(3.0f, true);
                reused = reused && height() > 4.25f; // And opened again
            }
        } else if (c.action == oge::TriggerActionType::AnimationTrigger) {
            place(atGate);
            run(0.5f);
            reused = reverse ? height() > 4.25f : height() < 4.2f;
            if (reverse) {
                place(away);
                run(4.5f);
                reused = reused && height() < 1.95f && in.FindById(gateId)->triggerAnim.state == S::PausedAtStart;
            }
        }
        Check(stayed && reused, std::string("La animacion se queda como termino y se puede volver a usar: ") + c.name);
        physics.Clear();
    }
}

// Creation mode: the scene comes back untouched, the result is stored, and undo removes it.
static void TestEditor() {
    auto state = std::make_unique<AppState>();
    std::string err;
    if (!oge::CreateCinematicDemoScene(state->scene, &err)) {
        std::cout << "  (sin personaje: se omite el modo de creacion)\n";
        return;
    }
    const auto clips = state->scene.cinematics[0].clipSet;
    state->scene.cinematics.clear();
    state->scene.startCinematicNumber = 0;
    const oge::SceneObject hero = state->scene.objects.back();
    auto& ed = state->cinematicEditor;

    ed.BeginSemiAuto(*state, 1, clips);
    Check(ed.Editing() && ed.Draft().actions.size() == 2 && ed.SelectedAction() == 0, "Semi-Auto muestra la primera accion");
    ed.SetActionDuration(*state, 60.0f);
    Check(ed.SelectedAction() == 1, "Al soltar las teclas aparece la siguiente accion");
    ed.SetActionDuration(*state, 40.0f);
    ed.OnKey(*state, GLFW_KEY_I, 0);
    ed.OnKey(*state, GLFW_KEY_S, GLFW_MOD_SHIFT);
    Check(ed.Draft().cameraKeys.size() == 1 && ed.Draft().lengthFrames >= 60.0f, "Duracion y keyframe de camara");
    ed.OnKey(*state, GLFW_KEY_I, 0);
    ed.OnKey(*state, GLFW_KEY_Z, GLFW_MOD_CONTROL);
    ed.SaveAndClose(*state, 1);
    const oge::SceneObject& after = state->scene.objects.back();
    Check(!ed.Open() && state->scene.cinematics.size() == 1 && after.position == hero.position && after.rotation == hero.rotation,
          "Guardar la cinematica deja la escena como estaba");

    ed.Edit(*state, 1);
    Check(ed.Editing() && ed.Draft().cameraKeys.size() == 1 && ed.Draft().actions[0].durationFrames == 60.0f,
          "Continuar una cinematica conserva el trabajo aunque la carpeta sea de otro proyecto");
    ed.Discard(*state);

    ed.BeginManual(*state, 2);
    ed.OnKey(*state, GLFW_KEY_I, 0);
    Check(ed.Draft().cameraKeys.size() == 1 && ed.Draft().poseKeys.size() == 1, "Manual guarda camara y personaje");
    ed.OnKey(*state, GLFW_KEY_KP_7, 0);
    state->camera.SetOrthographic(true);
    ed.OnKey(*state, GLFW_KEY_I, 0);
    Check(state->camTweenActive && state->camera.IsOrthographic() && ed.Draft().cameraKeys.size() == 1 && !ed.Draft().cameraKeys[0].still,
          "Las vistas del gizmo funcionan y no cambian la camara de la cinematica");
    ed.OnKey(*state, GLFW_KEY_RIGHT, 0);
    ed.OnKey(*state, GLFW_KEY_B, GLFW_MOD_CONTROL);
    Check(ed.Draft().cameraKeys.size() == 2 && ed.Draft().cameraKeys[1].still && !state->camera.IsOrthographic(), "Ctrl+B crea una camara estatica");
    ed.SaveAndClose(*state, 2);
    state->PerformUndo(false);
    Check(state->scene.cinematics.size() == 1, "Ctrl+Z deshace la cinematica creada");
}

int RunCinematicsSelfTest(const std::string& projectPath) {
    gFailures = 0;
    oge::PhysicsWorld::InitializeEngineGlobals();
    TestRoutes();
    TestUvSync(projectPath);
    TestPlanAndPlay(projectPath);
    TestShotsAnimationsAndSounds();
    TestAnimationStays();
    TestEditor();
    oge::PhysicsWorld::ShutdownEngineGlobals();
    std::cout << "[OGE] Cinematicas: " << (gFailures == 0 ? "OK" : std::to_string(gFailures) + " fallos") << "\n";
    return gFailures == 0 ? 0 : 1;
}

} // namespace oge_editor
