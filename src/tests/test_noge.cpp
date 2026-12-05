// NOGE, the third render engine: self-test (--verify-noge) and its demo (--generate-noge-demo).

#include "tests/self_tests.hpp"

#include "core/gl_loader.hpp"
#include "material/texture_manager.hpp"
#include "render/renderer.hpp"
#include "runtime/game_pack.hpp"
#include "scene/camera.hpp"
#include "scene/ogre_demo_scenes.hpp"
#include "scene/oge_format.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <cmath>
#include <iostream>
#include <vector>

namespace oge_editor {

namespace {

constexpr int kW = 640, kH = 400;

struct Shot {
    double mean = 0.0, spread = 0.0;
    std::vector<uint8_t> px;
};

Shot Grab() {
    Shot s;
    s.px.resize(static_cast<size_t>(kW * kH * 3));
    glFinish();
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, kW, kH, GL_RGB, GL_UNSIGNED_BYTE, s.px.data());
    double sum = 0.0, sq = 0.0;
    for (uint8_t v : s.px) {
        sum += v;
        sq += static_cast<double>(v) * v;
    }
    const double n = static_cast<double>(s.px.size());
    s.mean = sum / n;
    s.spread = std::sqrt(std::max(0.0, sq / n - s.mean * s.mean));
    return s;
}

double Diff(const Shot& a, const Shot& b) {
    double d = 0.0;
    for (size_t i = 0; i < a.px.size(); ++i) d += std::abs(static_cast<int>(a.px[i]) - static_cast<int>(b.px[i]));
    return d / static_cast<double>(a.px.size());
}

} // namespace

int RunNogeSelfTest() {
    bool all = true;
    auto check = [&](const std::string& what, bool ok, const std::string& detail = {}) {
        std::cout << (ok ? "  [OK] " : "  [FALLO] ") << what << (detail.empty() ? "" : " (" + detail + ")") << "\n";
        all &= ok;
    };
    std::cout << "[OGE] NOGE (tercer motor de render)\n";

    // The switch goes NOGRE -> OGRE -> NOGE -> NOGRE
    check("El interruptor pasa por los tres motores en orden",
          oge::NextRenderMode(oge::RenderMode::Normal) == oge::RenderMode::OGRE && oge::NextRenderMode(oge::RenderMode::OGRE) == oge::RenderMode::NOGE &&
              oge::NextRenderMode(oge::RenderMode::NOGE) == oge::RenderMode::Normal && std::string(oge::RenderModeName(oge::RenderMode::Normal)) == "NOGRE");

    // Settings: presets, limits, and they survive saving
    {
        oge::NogeSettings s;
        oge::ApplyNogePreset(s, oge::NogePreset::Night);
        const bool night = s.preset == static_cast<int>(oge::NogePreset::Night) && s.sunStrength < 1.0f && s.renderScale == 1.0f;
        oge::NogeSettings wild;
        wild.renderScale = 9.0f;
        wild.minScale = -3.0f;
        wild.shadowResolution = 777;
        wild.lowFog = 5.0f;
        oge::ClampNogeSettings(wild);
        check("Perfiles y límites de los parámetros", night && wild.renderScale == 1.0f && wild.minScale == 0.5f && wild.shadowResolution == 1024 && wild.lowFog == 1.0f);

        oge::Scene scene;
        oge::ApplyNogePreset(scene.noge, oge::NogePreset::Dusk);
        scene.noge.lowFogColor = glm::vec3(0.2f, 0.4f, 0.6f);
        scene.noge.autoResolution = 0;
        std::vector<uint8_t> bytes;
        oge::Scene back;
        std::string err;
        const bool ok = oge::SerializeSceneToBytes(scene, bytes, &err) && oge::DeserializeSceneFromBytes(bytes.data(), bytes.size(), "noge", back, &err);
        check("Los parámetros de NOGE se guardan con la escena", ok && back.noge == scene.noge, err);
        oge::Scene old;
        check("Una escena sin NOGE abre con sus valores de fábrica", old.noge == oge::NogeSettings{});
    }

    // A game exported with NOGE opens with NOGE
    {
        oge::GameBundle b;
        b.renderMode = oge::RenderMode::NOGE;
        std::vector<uint8_t> bytes;
        oge::GameBundle back;
        std::string err;
        const bool ok = oge::SerializeGameBundle(b, bytes, &err) && oge::DeserializeGameBundle(bytes.data(), bytes.size(), back, &err);
        check("Un juego exportado con NOGE se abre con NOGE", ok && back.renderMode == oge::RenderMode::NOGE, err);
    }

    // Pictures: the five OGRE demos in the three engines
    if (!glfwInit()) {
        check("Ventana OpenGL", false);
        return 1;
    }
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* win = glfwCreateWindow(kW, kH, "OGE_NOGE", nullptr, nullptr);
    if (!win) {
        check("Ventana OpenGL", false);
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(win);
    oge::Renderer renderer;
    const bool init = oge::LoadOpenGLFunctions() && renderer.Initialize();
    check("Los shaders compilan (también la luz por píxel)", init);
    if (init) {
        for (int d = 0; d < oge::kOgreDemoCount; ++d) {
            oge::GameBundle demo;
            if (!oge::CreateOgreDemoBundle(d, demo)) continue;
            oge::TextureManager textures;
            for (const auto& t : demo.packedTextures) textures.InsertPackedTexture(t);
            renderer.UploadSceneAssets(demo.scene);
            oge::Camera cam;
            cam.FrameScene(demo.scene.cameraTarget, demo.scene.cameraDistance, demo.scene.cameraYaw, demo.scene.cameraPitch);
            const oge::ViewportRect vp{0, 0, kW, kH};
            auto shot = [&](oge::RenderMode m) {
                for (int i = 0; i < 3; ++i)
                    renderer.RenderScene(cam, kW, kH, vp, demo.scene, demo.materials, textures, 0, m, 2.0f, demo.ogreBloomIntensity, demo.ogreBlurIntensity, oge::TransformGuideOverlay{}, false);
                return Grab();
            };
            demo.scene.noge.autoResolution = 0; // Same size every time, so the pictures can be compared
            const Shot nogre = shot(oge::RenderMode::Normal), ogre = shot(oge::RenderMode::OGRE);
            const Shot noge = shot(oge::RenderMode::NOGE);
            const Shot nogre2 = shot(oge::RenderMode::Normal), ogre2 = shot(oge::RenderMode::OGRE);
            const std::string name = oge::OgreDemoTitle(d);
            char info[160];
            std::snprintf(info, sizeof(info), "media %.0f, contraste %.0f, distinto de OGRE %.1f, de NOGRE %.1f", noge.mean, noge.spread, Diff(noge, ogre), Diff(noge, nogre));
            check("NOGE dibuja '" + name + "'", noge.mean > 12.0 && noge.mean < 240.0 && noge.spread > 8.0 && Diff(noge, ogre) > 2.0 && Diff(noge, nogre) > 2.0, info);
            std::snprintf(info, sizeof(info), "NOGRE %.2f, OGRE %.2f", Diff(nogre, nogre2), Diff(ogre, ogre2));
            check("NOGRE y OGRE quedan igual tras usar NOGE en '" + name + "'", Diff(nogre, nogre2) < 0.5 && Diff(ogre, ogre2) < 0.5, info);
            if (d == 0) {
                demo.scene.noge.renderScale = 0.5f;
                const Shot half = shot(oge::RenderMode::NOGE);
                check("Resolución fija al 50% (imagen reescalada a la ventana)", std::abs(renderer.LastNogeScale() - 0.5f) < 0.01f && half.mean > 12.0 && Diff(half, noge) < 20.0);
                demo.scene.noge.renderScale = 1.0f;
                demo.scene.noge.autoResolution = 1;
                for (int i = 0; i < 30; ++i)
                    renderer.RenderScene(cam, kW, kH, vp, demo.scene, demo.materials, textures, 0, oge::RenderMode::NOGE, 2.0f + i / 60.0f, 0.3f, 0.0f, oge::TransformGuideOverlay{}, false);
                glFinish();
                const float sc = renderer.LastNogeScale();
                check("Resolución automática dentro de sus límites", sc >= demo.scene.noge.minScale - 0.01f && sc <= 1.0f,
                      "escala " + std::to_string(sc) + ", GPU " + std::to_string(renderer.LastNogeGpuMs()) + " ms");
                demo.scene.noge.lowFog = 0.0f;
                demo.scene.noge.ambientOcclusion = 0.0f;
                demo.scene.noge.bloom = 0.0f;
                demo.scene.noge.autoResolution = 0;
                const Shot plain = shot(oge::RenderMode::NOGE);
                check("Sin niebla, oclusión ni bloom la imagen cambia", Diff(plain, noge) > 0.5);
            }
            textures.Shutdown();
        }
    }
    renderer.Shutdown();
    glfwDestroyWindow(win);
    glfwTerminate();
    std::cout << (all ? "[OGE] NOGE: todo OK\n" : "[OGE] NOGE: HAY FALLOS\n");
    return all ? 0 : 1;
}

/// The "Luces y Sombras" demo of OGRE, opened with NOGE and the forest look.
int RunNogeDemoGenerator(const std::string& path) {
    oge::GameBundle demo;
    std::string err;
    if (!oge::CreateOgreDemoBundle(0, demo, &err)) {
        std::cerr << "[OGE] " << err << "\n";
        return 1;
    }
    demo.gameTitle = "NOGE - Luces y Sombras";
    demo.renderMode = oge::RenderMode::NOGE;
    oge::ApplyNogePreset(demo.scene.noge, oge::NogePreset::Forest);
    demo.scene.noge.lowFog = 0.45f;
    if (!oge::SaveOgeProject(path, demo, &err)) {
        std::cerr << "[OGE] " << err << "\n";
        return 1;
    }
    std::cout << "[OGE] Demo de NOGE guardada en " << path << "\n";
    return 0;
}

} // namespace oge_editor
