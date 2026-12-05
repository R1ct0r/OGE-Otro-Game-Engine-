// --scene-shot: pictures of any .oge from chosen cameras, in a hidden window (it never touches the user's screen).

#include "tests/self_tests.hpp"

#include "animation/scene_evaluator.hpp"
#include "core/gl_loader.hpp"
#include "material/ogre_material.hpp"
#include "material/texture_manager.hpp"
#include "render/renderer.hpp"
#include "runtime/game_pack.hpp"
#include "scene/camera.hpp"
#include "scene/oge_format.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace oge_editor {

namespace {

std::vector<uint32_t> ParseIds(const std::string& text) {
    std::vector<uint32_t> ids;
    std::stringstream in(text);
    for (std::string part; std::getline(in, part, ',');) {
        if (!part.empty() && part != "-") ids.push_back(static_cast<uint32_t>(std::stoul(part)));
    }
    return ids;
}

} // namespace

// First line: "out.ppm columns width height". Each other line, one picture:
// "scene.oge mode yaw pitch distance targetX targetY targetZ [frame] [selected ids, first active: 3,5,8 or -] [seconds to run]"
// mode: 0 Normal (NOGRE), 1 OGRE, 2 NOGE. Times are printed, to compare the cost of each mode.
int RunSceneShots(const std::string& listPath) {
    std::ifstream list(listPath);
    std::string line, file;
    int columns = 2, w = 960, h = 540;
    if (!std::getline(list, line) || !(std::istringstream(line) >> file >> columns >> w >> h)) return 1;
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* win = glfwCreateWindow(w, h, "OGE_Shots", nullptr, nullptr);
    if (!win) return 1;
    glfwMakeContextCurrent(win);
    glfwSwapInterval(0);
    oge::Renderer renderer;
    oge::TextureManager textures;
    if (!oge::LoadOpenGLFunctions() || !renderer.Initialize()) return 1;

    std::vector<std::vector<uint8_t>> tiles;
    std::string loaded;
    oge::Scene scene;
    oge::OgreMaterialLibrary materials;
    while (std::getline(list, line)) {
        std::istringstream in(line);
        std::string path, sel = "-";
        int mode = 0;
        float yaw = -1.2f, pitch = 0.4f, dist = 12.0f, frame = 1.0f, run = 0.0f;
        glm::vec3 target(0.0f);
        if (!(in >> path >> mode >> yaw >> pitch >> dist >> target.x >> target.y >> target.z)) continue;
        in >> frame >> sel >> run;
        if (path != loaded) {
            std::string err;
            oge::GameBundle project;
            if (!oge::LoadOgeProject(path, project, &err)) {
                std::cout << "No se pudo abrir " << path << ": " << err << "\n";
                continue;
            }
            scene = std::move(project.scene);
            materials = std::move(project.materials);
            textures.Shutdown();
            for (const auto& pt : project.packedTextures) textures.InsertPackedTexture(pt);
            renderer.UploadSceneAssets(scene);
            loaded = path;
        }
        char* tweakBuf = nullptr;
        size_t tweakLen = 0;
        const char* tweak = (_dupenv_s(&tweakBuf, &tweakLen, "OGE_NOGE") == 0) ? tweakBuf : nullptr;
        if (tweak) { // "lowFog=0,bloom=0": tries NOGE settings without touching the file
            std::istringstream items(tweak);
            std::string item;
            while (std::getline(items, item, ',')) {
                const auto eq = item.find('=');
                if (eq == std::string::npos) continue;
                const std::string key = item.substr(0, eq);
                const float v = std::strtof(item.c_str() + eq + 1, nullptr);
                oge::NogeSettings& n = scene.noge;
                if (key == "lowFog") n.lowFog = v;
                else if (key == "atmosphere") n.atmosphere = v;
                else if (key == "bloom") n.bloom = v;
                else if (key == "ao") n.ambientOcclusion = v;
                else if (key == "sky") n.skyLight = v;
                else if (key == "sun") n.sunStrength = v;
                else if (key == "spec") n.specular = v;
                else if (key == "exposure") n.exposure = v;
                else if (key == "auto") n.autoResolution = v > 0.5f ? 1 : 0;
            }
        }
        std::free(tweakBuf);
        scene.timeline.currentFrame = frame;
        oge::EvaluateSceneAtFrame(scene, frame);
        const std::vector<uint32_t> ids = ParseIds(sel);
        oge::TransformGuideOverlay guide;
        if (ids.size() > 1) guide.alsoSelected.assign(ids.begin() + 1, ids.end());
        oge::Camera cam;
        cam.FrameScene(target, dist, yaw, pitch);
        const oge::ViewportRect vp{0, 0, w, h};
        const oge::RenderMode rm = mode == 1 ? oge::RenderMode::OGRE : mode == 2 ? oge::RenderMode::NOGE : oge::RenderMode::Normal;
        float t = 0.0f;
        const auto draw = [&]() {
            renderer.RenderScene(cam, w, h, vp, scene, materials, textures, ids.empty() ? 0u : ids[0], rm, t, 0.3f, 0.0f, guide, false);
        };
        for (; t < run; t += 1.0f / 60.0f) draw(); // Effects that build up over time
        for (int i = 0; i < 3; ++i) draw();
        glFinish();
        const auto t0 = std::chrono::steady_clock::now();
        constexpr int kTimed = 20;
        for (int i = 0; i < kTimed; ++i) draw();
        glFinish();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / kTimed;
        std::vector<uint8_t> px(static_cast<size_t>(w * h * 3));
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
        tiles.push_back(std::move(px));
        std::cout << path << " modo " << mode << " | " << ms << " ms por imagen\n";
    }
    const int rows = (static_cast<int>(tiles.size()) + columns - 1) / columns;
    std::ofstream out(file, std::ios::binary);
    out << "P6\n" << w * columns << " " << h * rows << "\n255\n";
    const std::vector<char> black(static_cast<size_t>(w * 3));
    for (int r = 0; r < rows; ++r) {
        for (int y = h - 1; y >= 0; --y) {
            for (int c = 0; c < columns; ++c) {
                const size_t i = static_cast<size_t>(r * columns + c);
                out.write(i < tiles.size() ? reinterpret_cast<const char*>(tiles[i].data()) + static_cast<size_t>(y) * w * 3 : black.data(), w * 3);
            }
        }
    }
    renderer.Shutdown();
    textures.Shutdown();
    glfwDestroyWindow(win);
    return 0;
}

} // namespace oge_editor
