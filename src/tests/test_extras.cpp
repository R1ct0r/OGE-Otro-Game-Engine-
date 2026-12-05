// "Extras Animados": self-test, demo scene and pictures for checking the look.

#include "ui/editor_ui.hpp"
#include "core/gl_loader.hpp"
#include "editor/extras_preview.hpp"
#include "extras/extras_world.hpp"
#include "physics/physics_world.hpp"
#include "render/renderer.hpp"
#include "runtime/game_runner.hpp"
#include "scene/oge_format.hpp"
#include "scene/pego_demo_scenes.hpp"
#include "tests/self_tests.hpp"

#include "extras/extra_base.hpp"
#include "procgen/asset_kit.hpp"
#include <algorithm>
#include <cstdlib>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <cmath>
#include <cstring>
#include <fstream>
#include <imgui.h>
#include <iostream>
#include <sstream>

namespace oge_editor {

namespace {

bool g_ok = true;

void Check(bool ok, const std::string& what) {
    std::cout << (ok ? "  [OK]    " : "  [FALLO] ") << what << "\n";
    g_ok = g_ok && ok;
}

const oge::CharacterAnimClip* ClipNamed(const oge::CharacterAsset& ch, const std::string& part) {
    for (const auto& c : ch.animations) {
        if (c.name.find(part) != std::string::npos) return &c;
    }
    return nullptr;
}

bool Sane(const std::vector<oge::ExtraVertex>& v, const glm::vec3& around) {
    for (const auto& q : v) {
        if (!std::isfinite(q.pos.x + q.pos.y + q.pos.z + q.normal.x + q.normal.y + q.normal.z + q.color.x + q.color.w + q.tint.w)) return false;
        if (glm::length(q.pos - around) > 80.0f) return false;
    }
    return true;
}

} // namespace

/// Contact sheet. First line: file columns. Then one picture per line:
/// clip theme variant seed seconds yaw pitch distance ogre height (a "_" in the clip name is a space)
int RunExtrasShots(const std::string& listPath) {
    constexpr int kW = 480, kH = 480;
    std::ifstream list(listPath);
    std::string line, file;
    int columns = 4;
    if (!std::getline(list, line) || !(std::istringstream(line) >> file >> columns)) return 1;
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* win = glfwCreateWindow(kW, kH, "OGE_Extras", nullptr, nullptr);
    if (!win) return 1;
    glfwMakeContextCurrent(win);
    oge::Renderer renderer;
    oge::TextureManager textures;
    oge::OgreMaterialLibrary materials;
    oge::Scene scene;
    if (!oge::LoadOpenGLFunctions() || !renderer.Initialize() || !oge::CreateExtrasDemoScene(scene)) return 1;
    renderer.UploadSceneAssets(scene);
    char* own = nullptr;
    size_t ownLen = 0;
    if (_dupenv_s(&own, &ownLen, "OGE_EXTRAS_BASE") == 0 && own) { // Models of a Blender base
        std::string err;
        scene.extrasBase = oge::ReadExtrasBlenderBase(own, &err);
        if (!scene.extrasBase) std::cout << err << "\n";
        std::free(own);
    }
    oge::SceneObject& who = *scene.FindCharacterObject();
    const oge::CharacterAsset& ch = *scene.FindCharacterAsset(who.characterAssetId);

    std::vector<std::vector<uint8_t>> tiles;
    while (std::getline(list, line)) {
        std::istringstream in(line);
        std::string clipName;
        int theme = 0, variant = 0, seed = 1, ogre = 1;
        float high = 1.0f, seconds = 1.0f, yaw = -1.9f, pitch = 0.15f, dist = 3.6f;
        if (!(in >> clipName >> theme >> variant >> seed >> seconds)) continue;
        in >> yaw >> pitch >> dist >> ogre >> high;
        for (char& c : clipName) c = c == '_' ? ' ' : c;
        const oge::CharacterAnimClip* clip = ClipNamed(ch, clipName);
        if (!clip) {
            std::cout << "No existe " << clipName << "\n";
            continue;
        }
        const oge::ExtraClipInfo info = oge::AnalyzeExtraClip(ch, *clip);
        if (seconds < 0.0f) seconds = info.strikeAt * info.seconds - seconds - 1.0f; // -1: the moment of the blow
        scene.animExtras = {{ch.id, clip->id, clip->name, oge::MakeExtraSettings(theme, variant, info, clip->name, seed)}};
        ExtrasPreview preview;
        oge::Camera cam;
        cam.FrameScene(who.position + glm::vec3(0, 0, high), dist, yaw, pitch);
        float t = 0.0f;
        for (; t < seconds; t += 1.0f / 60.0f) {
            preview.Update(scene, who.id, clip->id, false, 1.0f / 60.0f);
            if (scene.extrasWorld) scene.extrasWorld->Step(scene, nullptr, 1.0f / 60.0f);
        }
        const oge::ViewportRect vp{0, 0, kW, kH};
        for (int i = 0; i < 2; ++i) {
            renderer.RenderScene(cam, kW, kH, vp, scene, materials, textures, 0, ogre ? oge::RenderMode::OGRE : oge::RenderMode::Normal, t, 0.3f, 0.0f, oge::TransformGuideOverlay{}, true);
        }
        std::vector<uint8_t> px(static_cast<size_t>(kW * kH * 3));
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, kW, kH, GL_RGB, GL_UNSIGNED_BYTE, px.data());
        tiles.push_back(std::move(px));
        std::cout << clip->name << " | " << oge::ExtraClipKindName(info.kind) << " golpe " << info.strikeAt << " mano " << info.leadLimb << " dura " << info.seconds
                  << " | " << oge::ExtraThemeName(theme) << " / " << oge::ExtraVariantName(theme, variant) << " vertices "
                  << (scene.extrasWorld ? scene.extrasWorld->Glow().size() + scene.extrasWorld->Solid().size() : 0) << "\n";
        preview.Update(scene, 0, 0, false, 0.0f);
    }
    const int rows = (static_cast<int>(tiles.size()) + columns - 1) / columns;
    std::ofstream out(file, std::ios::binary);
    out << "P6\n" << kW * columns << " " << kH * rows << "\n255\n";
    const std::vector<char> black(static_cast<size_t>(kW * 3));
    for (int r = 0; r < rows; ++r) {
        for (int y = kH - 1; y >= 0; --y) {
            for (int c = 0; c < columns; ++c) {
                const size_t i = static_cast<size_t>(r * columns + c);
                out.write(i < tiles.size() ? reinterpret_cast<const char*>(tiles[i].data()) + static_cast<size_t>(y) * kW * 3 : black.data(), kW * 3);
            }
        }
    }
    renderer.Shutdown();
    textures.Shutdown();
    glfwDestroyWindow(win);
    glfwTerminate();
    return 0;
}

int RunExtrasPanelShot(const std::string& listPath) { // First line: image. Other lines: "x y [wheel]" to click or scroll
    constexpr int kW = 1280, kH = 900;
    std::ifstream list(listPath);
    std::string file;
    if (!std::getline(list, file) || !glfwInit()) return 1;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* win = glfwCreateWindow(kW, kH, "OGE_Panel", nullptr, nullptr);
    if (!win) return 1;
    glfwMakeContextCurrent(win);
    oge::EditorUI ui;
    oge::TextureManager textures;
    oge::OgreMaterialLibrary materials;
    oge::Scene scene;
    if (!oge::LoadOpenGLFunctions() || !ui.Initialize(win) || !oge::CreateExtrasDemoScene(scene)) return 1;
    ui.extrasBaseStatus.saved = ui.extrasBaseStatus.exists = ui.extrasBaseStatus.own = true; // As with a base of the user
    ui.extrasBaseStatus.models = 2;
    ui.extrasBaseStatus.file = "Mi juego - Base Extras.blend";
    ui.extrasBaseStatus.missing = {"Hacha"};
    oge::RenderMode panelMode = oge::RenderMode::OGRE; // OGE_PANEL_MODE=0/1/2 draws the panel of another engine
    char* modeBuf = nullptr;
    size_t modeLen = 0;
    if (_dupenv_s(&modeBuf, &modeLen, "OGE_PANEL_MODE") == 0 && modeBuf) {
        panelMode = static_cast<oge::RenderMode>(std::clamp(std::atoi(modeBuf), 0, 2));
        std::free(modeBuf);
    }
    auto frame = [&]() {
        float bloom = 0.3f, blur = 0.0f;
        glClearColor(0.25f, 0.27f, 0.3f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ui.BeginFrame();
        ui.Draw(scene, scene.FindCharacterObject(), materials, textures, false, false, 0.0, "", false, panelMode, false, false, bloom, blur, 1.0f / 60.0f, false);
        ui.EndFrame();
    };
    for (int i = 0; i < 5; ++i) frame();
    for (float x, y, wheel; list >> x >> y >> wheel;) {
        ImGuiIO& io = ImGui::GetIO();
        io.AddMousePosEvent(x, y);
        frame();
        if (wheel != 0.0f) io.AddMouseWheelEvent(0.0f, wheel);
        else io.AddMouseButtonEvent(0, true);
        frame();
        io.AddMouseButtonEvent(0, false);
        for (int i = 0; i < 40; ++i) frame();
    }
    std::vector<uint8_t> px(static_cast<size_t>(kW * kH * 3));
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, kW, kH, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    std::ofstream out(file, std::ios::binary);
    out << "P6\n" << kW << " " << kH << "\n255\n";
    for (int y = kH - 1; y >= 0; --y) out.write(reinterpret_cast<const char*>(px.data()) + static_cast<size_t>(y) * kW * 3, kW * 3);
    std::cout << "extras " << scene.animExtras.size() << "\n";
    ui.Shutdown();
    textures.Shutdown();
    glfwDestroyWindow(win);
    return 0;
}

int RunExtrasDemoGenerator(const std::string& path) {
    oge::Scene s;
    std::string err;
    if (!oge::CreateExtrasDemoScene(s, &err) || !oge::SaveOgeScene(path, s, &err)) {
        std::cerr << err << "\n";
        return 1;
    }
    return 0;
}

int RunExtrasSelfTest() {
    using namespace oge;
    g_ok = true;

    bool shapes = true;
    for (int w = 1; w < kExtraWeaponCount; ++w) {
        for (int seed = 0; seed < 3; ++seed) {
            ExtraSettings s;
            s.weapon = w;
            s.weaponDetail = 0.5f * static_cast<float>(seed);
            s.weaponCurve = static_cast<float>(seed) - 1.0f;
            const ExtraShape shape = BuildExtraWeapon(s);
            shapes = shapes && shape.verts.size() >= 30 && shape.verts.size() % 3 == 0 && shape.zMax > shape.zMin;
            for (const auto& v : shape.verts) shapes = shapes && std::isfinite(v.pos.x + v.pos.y + v.pos.z + v.normal.x) && glm::length(v.pos) < 3.0f;
        }
    }
    Check(shapes, "Las 23 armas se construyen bien con cualquier parametro");

    const auto atlas = BuildExtraSymbolAtlas(32);
    bool symbols = true;
    for (int id = 0; id < kExtraSymbolCount; ++id) {
        int inside = 0, border = 0;
        for (int y = 0; y < 32; ++y) {
            for (int x = 0; x < 32; ++x) {
                const bool in = atlas[static_cast<size_t>((id / 8 * 32 + y) * 256 + id % 8 * 32 + x)] > 127;
                inside += in;
                border += in && (x == 0 || y == 0 || x == 31 || y == 31);
            }
        }
        if (inside < 12 || border > 0) std::cout << "    simbolo " << id << ": " << inside << " / " << border << "\n";
        symbols = symbols && inside >= 12 && border == 0;
    }
    Check(symbols, "Los 48 simbolos se dibujan completos");

    Scene scene;
    std::string err;
    if (!CreateExtrasDemoScene(scene, &err)) {
        std::cout << "  (sin personaje de prueba: " << err << ")\n";
        return g_ok ? 0 : 1;
    }
    SceneObject* who = scene.FindCharacterObject();
    const CharacterAsset& ch = *scene.FindCharacterAsset(who->characterAssetId);

    bool presets = true;
    for (int t = 0; t < kExtraThemeCount; ++t) {
        for (int v = 0; v < kExtraVariantCount; ++v) {
            for (const auto& c : ch.animations) {
                ExtraClipInfo info;
                info.kind = static_cast<ExtraClipKind>(c.id % kExtraClipKindCount);
                for (int seed : {1, 2, 777}) {
                    const ExtraSettings a = MakeExtraSettings(t, v, info, c.name, seed), b = MakeExtraSettings(t, v, info, c.name, seed);
                    presets = presets && a == b;
                }
                presets = presets && !(MakeExtraSettings(t, v, info, c.name, 1) == MakeExtraSettings(t, v, info, c.name, 2));
            }
        }
    }
    Check(presets, "84 variantes: la misma semilla repite el resultado y otra lo cambia");

    // Save and load
    std::vector<uint8_t> bytes;
    Scene back;
    Check(SerializeSceneToBytes(scene, bytes, &err) && DeserializeSceneFromBytes(bytes.data(), bytes.size(), "extras", back, &err) && !scene.animExtras.empty() && back.animExtras == scene.animExtras,
          "Los extras se guardan en el .oge");

    // Every animation with every style, as the editor preview plays it
    bool sane = true, visible = true;
    size_t most = 0;
    for (const auto& c : ch.animations) {
        for (int t = 0; t < kExtraThemeCount; ++t) {
            scene.animExtras = {{ch.id, c.id, c.name, MakeExtraSettings(t, static_cast<int>(c.id) % kExtraVariantCount, AnalyzeExtraClip(ch, c), c.name, t % 3 + 1)}};
            ExtrasPreview preview;
            size_t seen = 0;
            for (int f = 0; f < 45; ++f) {
                preview.Update(scene, who->id, c.id, false, 1.0f / 20.0f);
                if (!scene.extrasWorld) continue;
                scene.extrasWorld->Step(scene, nullptr, 1.0f / 20.0f);
                sane = sane && Sane(scene.extrasWorld->Glow(), who->position) && Sane(scene.extrasWorld->Solid(), who->position);
                seen += scene.extrasWorld->Glow().size() + scene.extrasWorld->Solid().size();
                most = std::max(most, scene.extrasWorld->Glow().size() + scene.extrasWorld->Solid().size());
            }
            const ExtraSettings& s = scene.animExtras[0].s;
            if (seen == 0 && (s.weapon != 0 || s.step != 0 || s.aura != 0 || s.rate > 0.0f)) {
                std::cout << "    no se ve nada: " << c.name << " / " << ExtraThemeName(t) << "\n";
                visible = false;
            }
            preview.Update(scene, 0, 0, false, 0.0f);
            sane = sane && !scene.extrasWorld && who->skinnedCharacterVertices.size() == ch.bindVertices.size() && who->skinnedCharacterVertices[0].position == ch.bindVertices[0].position;
        }
    }
    Check(sane, "Todas las animaciones con todos los estilos: formas correctas y el personaje vuelve a su pose");
    Check(visible, "Siempre se ve algo");
    Check(most < 220000, "Cantidad de geometria razonable (" + std::to_string(most) + " vertices como maximo)");

    // Real game: attack, steps and physics of each type
    if (!CreateExtrasDemoScene(scene, &err)) return 1;
    who = scene.FindCharacterObject();
    auto addBox = [&](const char* name, const glm::vec3& pos, PegoPhysicsType type) {
        SceneObject o;
        o.id = 9000 + static_cast<uint32_t>(scene.objects.size());
        o.name = name;
        o.shape = ShapeType::Box;
        o.halfExtents = glm::vec3(0.3f);
        o.position = o.initialPosition = who->position + pos;
        o.pegoType = type;
        o.motion = type == PegoPhysicsType::Static ? MotionType::Static : MotionType::Dynamic;
        o.physicsEnabled = true;
        scene.objects.push_back(o);
        who = scene.FindCharacterObject();
        return o.id;
    };
    const uint32_t pushed = addBox("Libre", {0.0f, -1.5f, 0.31f}, PegoPhysicsType::Dynamic);
    const uint32_t fixed = addBox("Fija", {1.3f, -0.9f, 0.31f}, PegoPhysicsType::Static);
    for (auto& e : scene.animExtras) e.s.shot = 0;
    PhysicsWorld physics;
    physics.BuildFromScene(scene);
    PlayCharacterSession session;
    session.Reset(scene);
    scene.thirdPersonCamera.enabled = false;
    Camera camera;
    camera.FrameScene(who->position + glm::vec3(0, 0, 1.2f), 5.0f, 1.5708f, 0.2f);
    const glm::vec3 from = scene.FindById(pushed)->position, wall = scene.FindById(fixed)->position;
    bool weapon = false, blink = false, steps = false, floorOk = true;
    float last = 0.0f;
    auto play = [&](int frames, auto input) {
        for (int f = 0; f < frames; ++f) {
            CharacterInputState in;
            input(in, f);
            session.Step(scene, physics, camera, nullptr, in, 0.0f, 0.0f, 1.0f / 60.0f, nullptr);
            physics.Step(scene, 1.0f / 60.0f);
            if (!scene.extrasWorld) continue;
            scene.extrasWorld->Step(scene, &physics, 1.0f / 60.0f);
            const auto& v = scene.extrasWorld->Solid();
            const float now = v.empty() ? 0.0f : std::min(v.front().misc.z, 1.0f);
            blink = blink || std::abs(now - last) > 0.35f;
            last = now;
            weapon = weapon || now > 0.9f;
            for (const auto& g : scene.extrasWorld->Glow()) {
                steps = steps || (g.misc.w == 1.0f && g.misc.x == 210.0f);
                floorOk = floorOk && std::isfinite(g.pos.z);
            }
        }
    };
    play(30, [](CharacterInputState&, int) {});
    const glm::vec3 calm = scene.FindById(pushed)->position;
    play(110, [](CharacterInputState& in, int f) { in.lmbPressed = f == 0; in.lmbHeld = f < 6; });
    const float moved = glm::length(scene.FindById(pushed)->position - calm);
    Check(weapon && !blink, "Al atacar, el arma aparece y desaparece sin parpadeos");
    Check(moved > 0.15f && glm::length(calm - from) < 0.2f, "El golpe empuja el objeto dinamico (" + std::to_string(moved) + " m)");
    Check(glm::length(scene.FindById(fixed)->position - wall) < 1e-3f, "Los objetos estaticos no se mueven");
    steps = false;
    play(150, [](CharacterInputState& in, int) { in.moveForward = true; });
    Check(steps && floorOk, "Al caminar, cada pisada deja su onda en el suelo");
    play(400, [](CharacterInputState&, int) {});
    session.Reset(scene);
    Check(!scene.extrasWorld, "Al terminar el juego no queda nada en la escena");

    scene.animExtras.clear();
    play(60, [](CharacterInputState& in, int) { in.moveForward = true; });
    Check(!scene.extrasWorld, "Sin extras, el motor no hace ningun trabajo de mas");
    return g_ok ? 0 : 1;
}

} // namespace oge_editor
