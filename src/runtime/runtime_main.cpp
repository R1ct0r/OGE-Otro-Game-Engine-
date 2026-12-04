#include "animation/scene_evaluator.hpp"
#include "core/gl_loader.hpp"
#include "core/high_performance_gpu.hpp"
#include "physics/physics_world.hpp"
#include "render/renderer.hpp"
#include "cinematics/cinematic_player.hpp"
#include "runtime/game_pack.hpp"
#include "runtime/game_runner.hpp"
#include "scene/camera.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

struct RuntimeState {
    oge::Camera camera;
    oge::Renderer renderer;
    oge::PhysicsWorld physics;
    oge::BogeBlastWorld bogeBlast;
    oge::ZegoLiveWorld zegoLive;
    oge::FegoFluidWorld fegoFluids;
    oge::GameBundle bundle;
    oge::PlayCharacterSession characterSession;
    oge::CinematicPlayer cinematics;
    bool draggingOrbit = false;
    bool draggingPan = false;
    bool firstDragSample = true;
    bool thirdPersonMouseCaptured = false;
    bool prevLmb = false;
    bool prevRmb = false;
    bool prevSpace = false;
    bool prevInteract = false;
    double lastMouseX = 0.0;
    double lastMouseY = 0.0;
    float frameMouseDx = 0.0f;
    float frameMouseDy = 0.0f;
};

void RuntimeKeyCallback(GLFWwindow* window, int key, int /*scancode*/, int action, int /*mods*/) {
    auto* st = static_cast<RuntimeState*>(glfwGetWindowUserPointer(window));
    if (!st || action != GLFW_PRESS) return;

    if (key == GLFW_KEY_ESCAPE) {
        glfwSetWindowShouldClose(window, GLFW_TRUE);
    } else if (key == GLFW_KEY_SPACE && st->bundle.scene.characterAssets.empty()) {
        st->bundle.scene.timeline.isPlaying = !st->bundle.scene.timeline.isPlaying;
    }
}

void RuntimeScrollCallback(GLFWwindow* window, double /*xoffset*/, double yoffset) {
    auto* st = static_cast<RuntimeState*>(glfwGetWindowUserPointer(window));
    if (!st) return;
    st->camera.Zoom(static_cast<float>(yoffset));
}

void RuntimeMouseButtonCallback(GLFWwindow* window, int button, int action, int mods) {
    auto* st = static_cast<RuntimeState*>(glfwGetWindowUserPointer(window));
    if (!st) return;

    if (button == GLFW_MOUSE_BUTTON_MIDDLE || button == GLFW_MOUSE_BUTTON_RIGHT) {
        if (action == GLFW_PRESS) {
            const bool shiftHeld = (mods & GLFW_MOD_SHIFT) != 0;
            st->draggingPan = shiftHeld;
            st->draggingOrbit = !shiftHeld;
            st->firstDragSample = true;
            glfwGetCursorPos(window, &st->lastMouseX, &st->lastMouseY);
        } else if (action == GLFW_RELEASE) {
            st->draggingOrbit = false;
            st->draggingPan = false;
        }
    }
}

void RuntimeCursorPosCallback(GLFWwindow* window, double xpos, double ypos) {
    auto* st = static_cast<RuntimeState*>(glfwGetWindowUserPointer(window));
    if (!st) return;

    if (st->thirdPersonMouseCaptured) {
        if (st->firstDragSample) {
            st->lastMouseX = xpos;
            st->lastMouseY = ypos;
            st->firstDragSample = false;
            return;
        }
        st->frameMouseDx += static_cast<float>(xpos - st->lastMouseX);
        st->frameMouseDy += static_cast<float>(ypos - st->lastMouseY);
        st->lastMouseX = xpos;
        st->lastMouseY = ypos;
        return;
    }

    if (!st->draggingOrbit && !st->draggingPan) return;

    if (st->firstDragSample) {
        st->lastMouseX = xpos;
        st->lastMouseY = ypos;
        st->firstDragSample = false;
        return;
    }

    const float dx = static_cast<float>(xpos - st->lastMouseX);
    const float dy = static_cast<float>(ypos - st->lastMouseY);
    st->lastMouseX = xpos;
    st->lastMouseY = ypos;

    if (st->draggingPan) {
        st->camera.Pan(dx, dy);
    } else {
        st->camera.Orbit(dx, dy);
    }
}

void ShowFatalMessage(const std::string& msg) {
#ifdef _WIN32
    const int wlen = MultiByteToWideChar(CP_UTF8, 0, msg.c_str(), static_cast<int>(msg.size()), nullptr, 0);
    std::wstring wmsg(static_cast<size_t>(wlen > 0 ? wlen : 0), L'\0');
    if (wlen > 0) MultiByteToWideChar(CP_UTF8, 0, msg.c_str(), static_cast<int>(msg.size()), wmsg.data(), wlen);
    MessageBoxW(nullptr, wmsg.empty() ? L"Error al iniciar el juego OGE." : wmsg.c_str(), L"OGE Runtime", MB_OK | MB_ICONERROR);
#else
    std::cerr << msg << '\n';
#endif
}

bool InitializeBundleScene(RuntimeState& st, oge::TextureManager& texMgr) {
    for (const auto& pt : st.bundle.packedTextures) {
        texMgr.InsertPackedTexture(pt);
    }

    st.bundle.scene.timeline.currentFrame = st.bundle.scene.timeline.frameStart;
    st.bundle.scene.timeline.isPlaying = oge::SceneHasAnimatedPlayback(st.bundle.scene);
    oge::PrepareInteractTriggerAnimations(st.bundle.scene);

    st.renderer.UploadSceneAssets(st.bundle.scene);
    oge::EvaluateSceneAtFrame(st.bundle.scene, st.bundle.scene.timeline.currentFrame);
    oge::SyncBakedLightsForScene(st.bundle.animatedBakedLights, st.bundle.scene.timeline.currentFrame, st.renderer);

    if (!st.physics.BuildFromScene(st.bundle.scene)) {
        return false;
    }
    st.bogeBlast.BuildFromScene(st.bundle.scene, st.physics);
    st.fegoFluids.BuildFromScene(st.bundle.scene, &st.physics);

    st.characterSession.Reset(st.bundle.scene);
    st.camera.FrameScene(
        st.bundle.scene.cameraTarget,
        st.bundle.scene.cameraDistance,
        st.bundle.scene.cameraYaw,
        st.bundle.scene.cameraPitch
    );
    st.cinematics.BeginSession(st.bundle.scene, st.camera);
    return true;
}

} // namespace

int main(int argc, char** argv) {
    const bool verifyEmbedded = (argc >= 2 && std::strcmp(argv[1], "--verify-embedded") == 0);

    std::vector<uint8_t> rawBundle;
    std::string err;
    if (!oge::LoadEmbeddedGameBundle(rawBundle, &err)) {
        if (!verifyEmbedded) ShowFatalMessage(err);
        return 1;
    }

    auto st = std::make_unique<RuntimeState>();
    if (!oge::DeserializeGameBundle(rawBundle.data(), rawBundle.size(), st->bundle, &err)) {
        if (!verifyEmbedded) ShowFatalMessage(err);
        return 1;
    }
    rawBundle.clear();

    if (!glfwInit()) {
        if (!verifyEmbedded) ShowFatalMessage("No se pudo inicializar GLFW.");
        return 1;
    }

    oge::PhysicsWorld::InitializeEngineGlobals();

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_SAMPLES, 4);
    glfwWindowHint(GLFW_STENCIL_BITS, 8);
    if (verifyEmbedded) {
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    }

    const std::string title = st->bundle.gameTitle.empty() ? "OGE Juego" : st->bundle.gameTitle;
    GLFWwindow* window = glfwCreateWindow(
        verifyEmbedded ? 320 : 1280,
        verifyEmbedded ? 240 : 720,
        title.c_str(),
        nullptr,
        nullptr
    );
    if (!window) {
        oge::PhysicsWorld::ShutdownEngineGlobals();
        glfwTerminate();
        return 1;
    }

    oge::ApplyAppWindowIcon(window);
    glfwMakeContextCurrent(window);
    glfwSwapInterval(verifyEmbedded ? 0 : 1);

    if (!oge::LoadOpenGLFunctions()) {
        glfwDestroyWindow(window);
        oge::PhysicsWorld::ShutdownEngineGlobals();
        glfwTerminate();
        return 1;
    }

    oge::TextureManager textures;
    oge::AudioEngine audio;
    for (const auto& aa : st->bundle.packedAudioAssets) {
        audio.InsertPackedAsset(aa);
    }
    if (!verifyEmbedded) {
        audio.Initialize();
    }

    if (!st->renderer.Initialize() || !InitializeBundleScene(*st, textures)) {
        audio.Shutdown();
        textures.Shutdown();
        st->renderer.Shutdown();
        glfwDestroyWindow(window);
        oge::PhysicsWorld::ShutdownEngineGlobals();
        glfwTerminate();
        return 1;
    }
    textures.ApplyGsTextureSettings(
        static_cast<int>(st->bundle.scene.ogreSettings.textureFilter),
        st->bundle.scene.ogreSettings.clutPaletteQuantize,
        st->bundle.scene.ogreSettings.clutColorLevels
    );
    textures.ResetAllVideosToStart();
    audio.ResetPlaySessionAudio(st->bundle.scene);

    if (verifyEmbedded) {
        for (int i = 0; i < 30; ++i) {
            oge::StepPlaySimulation(
                st->bundle.scene, st->physics, st->bundle.animatedBakedLights, st->renderer, 1.0f / 60.0f, &audio, &st->camera, &st->fegoFluids, &st->bogeBlast, &st->zegoLive
            );
        }
        int fbW = 0, fbH = 0;
        glfwGetFramebufferSize(window, &fbW, &fbH);
        const oge::ViewportRect vp{0, 0, fbW, fbH};
        const oge::TransformGuideOverlay guide{};
        st->renderer.RenderScene(
            st->camera, fbW, fbH, vp, st->bundle.scene, st->bundle.materials, textures,
            0, st->bundle.renderMode, 0.5f, st->bundle.ogreBloomIntensity, st->bundle.ogreBlurIntensity, guide, true
        );
        st->bogeBlast.Clear(&st->physics);
        st->physics.Clear();
        audio.Shutdown();
        textures.Shutdown();
        st->renderer.Shutdown();
        glfwDestroyWindow(window);
        oge::PhysicsWorld::ShutdownEngineGlobals();
        glfwTerminate();
        return 0;
    }

    glfwSetWindowUserPointer(window, st.get());
    glfwSetKeyCallback(window, RuntimeKeyCallback);
    glfwSetScrollCallback(window, RuntimeScrollCallback);
    glfwSetMouseButtonCallback(window, RuntimeMouseButtonCallback);
    glfwSetCursorPosCallback(window, RuntimeCursorPosCallback);

    if (st->bundle.scene.thirdPersonCamera.enabled && !st->bundle.scene.characterAssets.empty()) {
        st->thirdPersonMouseCaptured = true;
        st->firstDragSample = true;
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    }

    double lastTime = glfwGetTime();
    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();
        const double now = glfwGetTime();
        const float dt = std::min(static_cast<float>(now - lastTime), 0.1f); // A hitch must not tunnel characters
        lastTime = now;

        const bool hasThirdPersonChar = st->bundle.scene.thirdPersonCamera.enabled &&
            !st->bundle.scene.characterAssets.empty();
        if (!hasThirdPersonChar) {
            oge::ApplyPlayCameraInput(
                st->camera,
                glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_UP) == GLFW_PRESS,
                glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_DOWN) == GLFW_PRESS,
                glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_LEFT) == GLFW_PRESS,
                glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_RIGHT) == GLFW_PRESS,
                glfwGetKey(window, GLFW_KEY_E) == GLFW_PRESS,
                glfwGetKey(window, GLFW_KEY_Q) == GLFW_PRESS,
                glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS || glfwGetKey(window, GLFW_KEY_RIGHT_SHIFT) == GLFW_PRESS,
                dt
            );
        }

        if (st->cinematics.Step(st->bundle.scene, st->physics, st->camera, st->characterSession, dt, &audio)) {
            st->frameMouseDx = 0.0f;
            st->frameMouseDy = 0.0f;
        } else if (!st->bundle.scene.characterAssets.empty()) {
            const oge::CharacterInputState cinp = oge::PlayCharacterSession::PollInput(
                window, st->prevLmb, st->prevRmb, st->prevSpace, st->prevInteract
            );
            st->characterSession.Step(
                st->bundle.scene,
                st->physics,
                st->camera,
                &audio,
                cinp,
                st->frameMouseDx,
                st->frameMouseDy,
                dt,
                &st->bogeBlast
            );
            st->frameMouseDx = 0.0f;
            st->frameMouseDy = 0.0f;
        }
        st->cinematics.BlendToGameplay(st->camera, dt);

        oge::StepPlaySimulation(st->bundle.scene, st->physics, st->bundle.animatedBakedLights, st->renderer, dt, &audio, &st->camera, &st->fegoFluids, &st->bogeBlast, &st->zegoLive);
        st->camera.SetFarPlane(st->bundle.scene.terrain.enabled ? st->bundle.scene.terrain.viewDistance + 250.0f : 300.0f);
        textures.StepVideos(dt, true, oge::BuildTriggerVideoActiveMap(st->bundle.scene, st->bundle.materials));

        int fbW = 0, fbH = 0;
        glfwGetFramebufferSize(window, &fbW, &fbH);
        const oge::ViewportRect vp{0, 0, fbW, fbH};
        const oge::TransformGuideOverlay guide{};

        st->renderer.RenderScene(
            st->camera, fbW, fbH, vp,
            st->bundle.scene, st->bundle.materials, textures,
            0, st->bundle.renderMode, static_cast<float>(now),
            st->bundle.ogreBloomIntensity, st->bundle.ogreBlurIntensity, guide, true
        );
        glfwSwapBuffers(window);
    }

    st->bogeBlast.Clear(&st->physics);
    st->physics.Clear();
    audio.Shutdown();
    textures.Shutdown();
    st->renderer.Shutdown();
    glfwDestroyWindow(window);
    oge::PhysicsWorld::ShutdownEngineGlobals();
    glfwTerminate();
    return 0;
}
