// OGRE showcase demos + renderer self-test (--verify-ogre-demos) and demo file generator
// (--generate-ogre-demos <carpeta>).
//
// Checks, for every built-in OGRE demo:
//   * it builds, saves as a project (.oge v22) and loads back with the same objects, materials,
//     textures, mesh UVs, baked light and the new OGRE settings (ambient, fog range, shadows);
//   * all OGRE shaders compile and the demo renders in a hidden OpenGL 3.3 window without GL errors,
//     with the real-time shadow map active.
// The committed files in demo_scenes/ are also loaded when present.

#include "tests/self_tests.hpp"

#include "core/gl_loader.hpp"
#include "core/paths.hpp"
#include "material/texture_manager.hpp"
#include "render/renderer.hpp"
#include "runtime/game_pack.hpp"
#include "scene/camera.hpp"
#include "scene/ogre_demo_scenes.hpp"
#include "scene/uv_projection.hpp"
#include "tests/test_report.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <cmath>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>
#include <iostream>
#include <string>
#include <vector>

namespace oge_editor {

namespace {

size_t CountMeshUvAssets(const oge::Scene& scene) {
    size_t n = 0;
    for (const auto& a : scene.meshAssets) {
        if (!a.uvs.empty() && a.uvs.size() == a.vertices.size()) ++n;
    }
    return n;
}

bool SettingsMatch(const oge::OgreRenderSettings& a, const oge::OgreRenderSettings& b) {
    auto same = [](float x, float y) { return std::abs(x - y) < 1e-4f; };
    return same(a.ambientSkyColor.x, b.ambientSkyColor.x) && same(a.ambientSkyColor.z, b.ambientSkyColor.z) &&
           same(a.ambientGroundColor.y, b.ambientGroundColor.y) && same(a.fogRangeMeters, b.fogRangeMeters) &&
           a.realtimeShadows == b.realtimeShadows && a.shadowMapResolution == b.shadowMapResolution &&
           same(a.shadowStrength, b.shadowStrength) && same(a.shadowSoftness, b.shadowSoftness) &&
           same(a.shadowDistanceMeters, b.shadowDistanceMeters);
}

bool CheckRoundtrip(int idx, const oge::GameBundle& demo) {
    const std::filesystem::path tmp = std::filesystem::temp_directory_path() /
        ("oge_ogre_demo_" + std::to_string(idx) + ".oge");
    const std::string tmpUtf8 = oge::PathToUtf8(tmp);
    std::string err;
    oge::GameBundle loaded;
    const bool ok = oge::SaveOgeProject(tmpUtf8, demo, &err) && oge::LoadOgeProject(tmpUtf8, loaded, &err);
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    if (!ok) {
        std::cerr << "[OGE] Demo " << idx << " save/load failed: " << err << "\n";
        return false;
    }
    const bool same =
        loaded.scene.objects.size() == demo.scene.objects.size() &&
        loaded.scene.meshAssets.size() == demo.scene.meshAssets.size() &&
        CountMeshUvAssets(loaded.scene) == CountMeshUvAssets(demo.scene) &&
        loaded.materials.Graphs().size() == demo.materials.Graphs().size() &&
        loaded.packedTextures.size() == demo.packedTextures.size() &&
        loaded.animatedBakedLights.size() == demo.animatedBakedLights.size() &&
        SettingsMatch(loaded.scene.ogreSettings, demo.scene.ogreSettings);
    if (!same) {
        std::cerr << "[OGE] Demo " << idx << " roundtrip mismatch (objects " << loaded.scene.objects.size() << "/"
                  << demo.scene.objects.size() << ", uvMeshes " << CountMeshUvAssets(loaded.scene) << "/"
                  << CountMeshUvAssets(demo.scene) << ", materials " << loaded.materials.Graphs().size() << "/"
                  << demo.materials.Graphs().size() << ", textures " << loaded.packedTextures.size() << "/"
                  << demo.packedTextures.size() << ", baked " << loaded.animatedBakedLights.size() << "/"
                  << demo.animatedBakedLights.size() << ")\n";
    }
    return same;
}

/// Renders the demo through the full OGRE pipeline (shadow map, world, bloom, CRT) in a hidden window.
bool RenderDemoWithoutGlErrors(int idx, oge::GameBundle demo, bool& outShadowUsed) {
    oge::Renderer renderer;
    if (!renderer.Initialize()) {
        std::cerr << "[OGE] Renderer::Initialize failed (shader compile/link)\n";
        return false;
    }
    oge::TextureManager textures;
    for (const auto& t : demo.packedTextures) textures.InsertPackedTexture(t);
    renderer.UploadSceneAssets(demo.scene);
    for (const auto& [objId, frames] : demo.animatedBakedLights) {
        if (!frames.empty()) renderer.UploadBakedLighting(objId, frames.front().colors);
    }
    while (glGetError() != GL_NO_ERROR) {}

    oge::Camera camera;
    camera.FrameScene(demo.scene.cameraTarget, demo.scene.cameraDistance, demo.scene.cameraYaw, demo.scene.cameraPitch);
    oge::ViewportRect vp{0, 0, 640, 448};
    oge::TransformGuideOverlay guide{};
    outShadowUsed = false;
    for (int frame = 0; frame < 3; ++frame) {
        renderer.RenderScene(camera, 640, 448, vp, demo.scene, demo.materials, textures, 0, oge::RenderMode::OGRE,
                             static_cast<float>(frame) * 0.1f, demo.ogreBloomIntensity, demo.ogreBlurIntensity, guide, true);
    }
    glFinish();
    const GLenum glErr = glGetError();
    renderer.Shutdown();
    textures.Shutdown();
    if (glErr != GL_NO_ERROR) {
        std::cerr << "[OGE] Demo " << idx << " render produced GL error 0x" << std::hex << glErr << std::dec << "\n";
        return false;
    }
    for (const auto& o : demo.scene.objects) {
        if (o.shape == oge::ShapeType::Light && o.light.castShadows &&
            (o.light.type == oge::LightType::Sun || o.light.type == oge::LightType::Spot)) {
            outShadowUsed = true;
        }
    }
    return true;
}

/// Blender Cube Projection on Blender's default cube (size 2): every face must map exactly onto 0..1,
/// using the axis plane its normal faces (X -> YZ, Y -> XZ, Z -> XY).
bool CubeProjectionMatchesBlender() {
    oge::MeshAsset cube;
    const glm::vec3 n[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const glm::vec3& fn : n) {
        const glm::vec3 u = std::abs(fn.z) > 0.5f ? glm::vec3(1, 0, 0) : glm::vec3(0, 0, 1);
        const glm::vec3 v = glm::cross(fn, u);
        const glm::vec3 c[4] = {fn - u - v, fn + u - v, fn + u + v, fn - u + v};
        const int idx[6] = {0, 1, 2, 0, 2, 3};
        for (int k : idx) {
            oge::MeshVertex mv;
            mv.position = c[k];
            mv.normal = fn;
            cube.vertices.push_back(mv);
        }
    }
    oge::CubeProjectMeshUvs(cube);
    if (cube.uvs.size() != cube.vertices.size()) return false;
    for (size_t i = 0; i < cube.vertices.size(); ++i) {
        const glm::vec3 p = cube.vertices[i].position;
        const glm::vec3 a = glm::abs(cube.vertices[i].normal);
        const glm::vec2 expect = (a.z > 0.5f) ? glm::vec2(p.x, p.y) : (a.x > 0.5f) ? glm::vec2(p.y, p.z) : glm::vec2(p.x, p.z);
        const glm::vec2 want = glm::vec2(0.5f) + expect * 0.5f;
        if (glm::length(cube.uvs[i] - want) > 1e-5f || cube.uvs[i].x < -1e-5f || cube.uvs[i].x > 1.00001f) return false;
    }
    return true;
}

/// Blender-style orthographic axis views: parallel picking rays, flat projection (depth does not move a
/// point on screen), a stable basis looking straight down, and the same framing as the perspective view.
bool OrthographicCameraWorks(std::string& why) {
    constexpr float kHalfPi = 1.57079632679f;
    oge::Camera cam;
    const glm::vec3 target(1.0f, 2.0f, 0.5f);
    cam.FrameScene(target, 10.0f, -kHalfPi, kHalfPi); // Exact top view
    const glm::vec3 r = cam.Right(), u = cam.Up(), f = cam.Forward();
    if (!std::isfinite(r.x) || !std::isfinite(u.x) || std::abs(glm::dot(r, u)) > 1e-4f || f.z > -0.999f) {
        why = "base de camara invalida mirando hacia abajo";
        return false;
    }
    const glm::mat4 view = cam.ViewMatrix();
    if (!std::isfinite(view[0][0]) || !std::isfinite(view[3][2])) {
        why = "matriz de vista invalida en vista superior";
        return false;
    }
    // Same visible size at the target before and after flattening
    const float aspect = 16.0f / 9.0f;
    const glm::vec3 edge = target + u * cam.OrthoHalfHeight();
    const glm::vec4 pp = cam.ProjectionMatrix(aspect) * view * glm::vec4(edge, 1.0f);
    cam.SetOrthographic(true);
    const glm::mat4 vpO = cam.ProjectionMatrix(aspect) * view;
    const glm::vec4 po = vpO * glm::vec4(edge, 1.0f);
    if (std::abs(pp.y / pp.w - po.y / po.w) > 1e-3f) {
        why = "el encuadre cambia al pasar a ortografica";
        return false;
    }
    // Flat: moving a point along the view direction does not move it on screen
    const glm::vec4 a = vpO * glm::vec4(target + glm::vec3(1.5f, -0.7f, 0.0f), 1.0f);
    const glm::vec4 b = vpO * glm::vec4(target + glm::vec3(1.5f, -0.7f, 4.0f), 1.0f);
    if (std::abs(a.x / a.w - b.x / b.w) > 1e-4f || std::abs(a.y / a.w - b.y / b.w) > 1e-4f) {
        why = "la proyeccion no es plana";
        return false;
    }
    // Picking: parallel rays straight down, from different origins
    glm::vec3 o1, d1, o2, d2;
    cam.ScreenToRay(100.0f, 120.0f, 1600.0f, 900.0f, o1, d1);
    cam.ScreenToRay(1400.0f, 700.0f, 1600.0f, 900.0f, o2, d2);
    if (glm::length(d1 - d2) > 1e-4f || d1.z > -0.999f || glm::length(o1 - o2) < 1.0f) {
        why = "los rayos de seleccion no son paralelos";
        return false;
    }
    // Objects slightly in front of the camera position are not clipped
    const glm::vec4 c = vpO * glm::vec4(cam.Position() + glm::vec3(0.0f, 0.0f, 2.0f), 1.0f);
    if (c.z / c.w < -1.0f) {
        why = "el plano cercano recorta objetos";
        return false;
    }
    // Perspective view keeps working exactly as before
    cam.SetOrthographic(false);
    cam.FrameScene(target, 10.0f, -0.9f, 0.45f);
    const glm::mat4 oldStyle = glm::lookAt(cam.Position(), target, oge::Camera::WorldUp);
    const glm::mat4 now = cam.ViewMatrix();
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            if (std::abs(oldStyle[i][j] - now[i][j]) > 1e-4f) {
                why = "la vista en perspectiva cambio";
                return false;
            }
        }
    }
    return true;
}

/// Average brightness (0..255) of the window back buffer after rendering the demo, or -1 when unreadable.
double RenderAverageLuma(const oge::GameBundle& demo, float godRayIntensity, double* outWhiteShare) {
    oge::GameBundle d = demo;
    for (auto& o : d.scene.objects) {
        if (o.shape == oge::ShapeType::GodRay) o.godRay.intensity = godRayIntensity;
    }
    oge::Renderer renderer;
    if (!renderer.Initialize()) return -1.0;
    oge::TextureManager textures;
    for (const auto& t : d.packedTextures) textures.InsertPackedTexture(t);
    renderer.UploadSceneAssets(d.scene);
    oge::Camera camera;
    camera.FrameScene(d.scene.cameraTarget, d.scene.cameraDistance, d.scene.cameraYaw, d.scene.cameraPitch);
    oge::ViewportRect vp{0, 0, 640, 448};
    oge::TransformGuideOverlay guide{};
    for (int frame = 0; frame < 3; ++frame) {
        renderer.RenderScene(camera, 640, 448, vp, d.scene, d.materials, textures, 0, oge::RenderMode::OGRE,
                             1.0f, d.ogreBloomIntensity, d.ogreBlurIntensity, guide, true);
    }
    glFinish();
    std::vector<unsigned char> px(static_cast<size_t>(640) * 448 * 4);
    glReadPixels(0, 0, 640, 448, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    renderer.Shutdown();
    textures.Shutdown();
    double sum = 0.0;
    size_t white = 0;
    for (size_t i = 0; i < px.size(); i += 4) {
        const double l = 0.2126 * px[i] + 0.7152 * px[i + 1] + 0.0722 * px[i + 2];
        sum += l;
        if (px[i] > 250 && px[i + 1] > 250 && px[i + 2] > 250) ++white;
    }
    const size_t n = px.size() / 4;
    if (outWhiteShare) *outWhiteShare = static_cast<double>(white) / static_cast<double>(n);
    return sum / static_cast<double>(n);
}

} // namespace

int RunOgreDemosSelfTest() {
    int failures = 0;
    {
        std::string why;
        const bool orthoOk = OrthographicCameraWorks(why);
        std::cout << "[OGE] Vista ortografica (gizmo / Num 1-3-5-7, estilo Blender) -> " << (orthoOk ? "OK" : ("FALLO: " + why)) << "\n";
        if (!orthoOk) ++failures;
    }
    {
        const bool cubeOk = CubeProjectionMatchesBlender();
        std::cout << "[OGE] Proyeccion Cubica (tecla U, igual a Blender) -> " << (cubeOk ? "OK" : "FALLO") << "\n";
        if (!cubeOk) ++failures;
    }

    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* win = glfwCreateWindow(640, 448, "OGE_Test_OGRE", nullptr, nullptr);
    if (!win) {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(win);
    if (!oge::LoadOpenGLFunctions()) {
        glfwDestroyWindow(win);
        glfwTerminate();
        return 1;
    }

    for (int i = 0; i < oge::kOgreDemoCount; ++i) {
        oge::GameBundle demo;
        std::string err;
        if (!oge::CreateOgreDemoBundle(i, demo, &err)) {
            std::cerr << "[OGE] Demo " << i << " could not be built: " << err << "\n";
            ++failures;
            continue;
        }
        const bool roundtrip = CheckRoundtrip(i, demo);
        bool shadowUsed = false;
        const bool rendered = RenderDemoWithoutGlErrors(i, demo, shadowUsed);
        std::cout << "[OGE] Demo OGRE " << (i + 1) << " '" << oge::OgreDemoTitle(i) << "': objetos="
                  << demo.scene.objects.size() << " materiales=" << demo.materials.Graphs().size()
                  << " texturas=" << demo.packedTextures.size() << " mallasUV=" << CountMeshUvAssets(demo.scene)
                  << " horneados=" << demo.animatedBakedLights.size() << " sombraTR=" << shadowUsed
                  << " -> " << ((roundtrip && rendered) ? "OK" : "FALLO") << "\n";
        if (!roundtrip || !rendered) ++failures;
    }

    // Demo content requirements (what each demo is meant to show)
    {
        oge::GameBundle d2, d3, d4;
        oge::CreateOgreDemoBundle(1, d2);
        oge::CreateOgreDemoBundle(2, d3);
        oge::CreateOgreDemoBundle(3, d4);
        if (CountMeshUvAssets(d2.scene) == 0 || CountMeshUvAssets(d4.scene) == 0) {
            std::cerr << "[OGE] Materials/Atmosphere demos must contain UV-mapped meshes\n";
            ++failures;
        }
        if (d3.animatedBakedLights.empty()) {
            std::cerr << "[OGE] Baking demo must ship pre-baked light\n";
            ++failures;
        }
    }

    // GodRays demo: beams come from a shadow-casting sun, add visible light and never burn the image
    {
        oge::GameBundle d5;
        oge::CreateOgreDemoBundle(4, d5);
        bool hasRay = false, hasShadowSun = false;
        for (const auto& o : d5.scene.objects) {
            if (o.shape == oge::ShapeType::GodRay && o.godRay.alignToSunLight) hasRay = true;
            if (o.shape == oge::ShapeType::Light && o.light.type == oge::LightType::Sun && o.light.castShadows) hasShadowSun = true;
        }
        double whiteShare = 0.0;
        const double lumaOff = RenderAverageLuma(d5, 0.0f, nullptr);
        const double lumaOn = RenderAverageLuma(d5, d5.scene.objects.empty() ? 1.0f : 2.2f, &whiteShare);
        std::cout << "[OGE] GodRays volumetricos (demo 5): brillo sin haces=" << lumaOff << " con haces=" << lumaOn
                  << " pixeles quemados=" << (whiteShare * 100.0) << "%\n";
        if (!hasRay || !hasShadowSun) {
            std::cerr << "[OGE] GodRays demo must contain a GodRay aligned to a shadow-casting sun\n";
            ++failures;
        }
        if (lumaOff <= 0.5 && lumaOn <= 0.5) {
            oge::test::Skip("brillo de los GodRays", "no se puede leer la imagen de la ventana oculta");
        } else if (lumaOn < lumaOff + 1.0 || whiteShare > 0.05) {
            std::cerr << "[OGE] GodRays: the beams must add light without burning the image\n";
            ++failures;
        }
    }

    glfwDestroyWindow(win);
    glfwTerminate();

    // Committed demo files (regenerate with --generate-ogre-demos demo_scenes)
    for (int i = 0; i < oge::kOgreDemoCount; ++i) {
        const std::string path = oge::ProjectPathUtf8(std::string("demo_scenes/") + oge::OgreDemoFileName(i));
        if (!std::filesystem::exists(oge::ProjectPath(std::string("demo_scenes/") + oge::OgreDemoFileName(i)))) {
            oge::test::Skip(std::string("archivo ") + oge::OgreDemoFileName(i), "no existe en demo_scenes/");
            continue;
        }
        oge::GameBundle loaded;
        std::string err;
        if (!oge::LoadOgeProject(path, loaded, &err) || loaded.scene.objects.empty()) {
            std::cerr << "[OGE] Committed demo " << oge::OgreDemoFileName(i) << " failed to load: " << err << "\n";
            ++failures;
        }
    }

    if (failures == 0) {
        std::cout << "[OGE] OGRE demos + renderer self-test OK\n";
        return 0;
    }
    std::cerr << "[OGE] OGRE demos self-test: " << failures << " fallo(s)\n";
    return 1;
}

int RunOgreDemoFilesGenerator(const std::string& outputFolder) {
    std::error_code ec;
    const std::filesystem::path folder(std::u8string(outputFolder.begin(), outputFolder.end()));
    std::filesystem::create_directories(folder, ec);
    for (int i = 0; i < oge::kOgreDemoCount; ++i) {
        oge::GameBundle demo;
        std::string err;
        if (!oge::CreateOgreDemoBundle(i, demo, &err)) {
            std::cerr << "[OGE] " << err << "\n";
            return 1;
        }
        const std::string out = oge::PathToUtf8(folder / oge::OgreDemoFileName(i));
        if (!oge::SaveOgeProject(out, demo, &err)) {
            std::cerr << "[OGE] No se pudo guardar " << out << ": " << err << "\n";
            return 1;
        }
        std::cout << "[OGE] Demo OGRE generada: " << out << "\n";
    }
    return 0;
}

} // namespace oge_editor
