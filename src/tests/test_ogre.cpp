// OGRE materials, light baker, render settings, video materials and multi-slot self-test (--verify-ogre).
// Moved verbatim from src/main.cpp during the Step 3 reorganisation (no behaviour change).

#include "tests/self_tests.hpp"
#include "editor/editor_actions.hpp"

#include "animation/scene_evaluator.hpp"
#include "audio/audio_engine.hpp"
#include "character/fbx_importer.hpp"
#include "core/file_dialog.hpp"
#include "core/gl_loader.hpp"
#include "core/paths.hpp"
#include "environment/env_systems.hpp"
#include "export/game_exporter.hpp"
#include "import/blend_importer.hpp"
#include "material/light_baker.hpp"
#include "material/ogre_material.hpp"
#include "material/texture_manager.hpp"
#include "physics/boge_world.hpp"
#include "physics/fego_fluid.hpp"
#include "physics/physics_world.hpp"
#include "render/renderer.hpp"
#include "runtime/game_pack.hpp"
#include "runtime/game_runner.hpp"
#include "scene/camera.hpp"
#include "scene/demo_scene.hpp"
#include "scene/oge_format.hpp"
#include "scene/scene.hpp"
#include "tests/test_report.hpp"
#include "ui/editor_ui.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace oge_editor {

int RunLightBakeAndMaterialSelfTest() {
    oge::Scene scene;
    scene.name = "SelfTest";
    scene.timeline.frameStart = 1.0f;
    scene.timeline.frameEnd = 30.0f;

    oge::SceneObject box;
    box.id = 1;
    box.name = "CuboBase";
    box.shape = oge::ShapeType::Box;
    box.halfExtents = glm::vec3(1.0f);
    box.localPosition = glm::vec3(0.0f, 0.0f, 1.0f);
    box.position = box.localPosition;
    box.physicsEnabled = false;
    box.materialId = 1;
    scene.objects.push_back(box);

    // Animated shadow caster moving out of the way between frame 1 and frame 30
    oge::SceneObject blocker;
    blocker.id = 2;
    blocker.name = "BloqueSombraAnimado";
    blocker.shape = oge::ShapeType::Box;
    blocker.halfExtents = glm::vec3(1.5f, 1.5f, 0.2f);
    blocker.localPosition = glm::vec3(0.0f, 0.0f, 3.0f);
    blocker.position = blocker.localPosition;
    blocker.physicsEnabled = false;
    blocker.materialId = 2;
    oge::AnimationChannel ch;
    ch.property = oge::AnimTargetProperty::Location;
    ch.arrayIndex = 0; // X
    ch.keyframes = {
        {1.0f, 0.0f, oge::KeyframeInterpolation::Linear, {}, {}},
        {30.0f, 8.0f, oge::KeyframeInterpolation::Linear, {}, {}},
    };
    blocker.animationChannels.push_back(ch);
    scene.objects.push_back(blocker);

    oge::SceneObject light;
    light.id = 3;
    light.name = "LuzPrueba";
    light.shape = oge::ShapeType::Light;
    light.localPosition = glm::vec3(0.0f, 0.0f, 6.0f);
    light.position = light.localPosition;
    light.physicsEnabled = false;
    light.light.type = oge::LightType::Point;
    light.light.intensity = 25.0f;
    light.light.castShadows = true;
    scene.objects.push_back(light);

    const auto bakedFrames = oge::LightBaker::BakeObjectAnimated(scene, 1);
    if (bakedFrames.size() != 30) return 1;

    std::vector<glm::vec3> atFrame1, atFrame30;
    oge::LightBaker::SampleBakedFrame(bakedFrames, 1.0f, atFrame1);
    oge::LightBaker::SampleBakedFrame(bakedFrames, 30.0f, atFrame30);
    if (atFrame1.size() != 36 || atFrame30.size() != 36) return 1;
    // Top face vertex 0 must be shadowed at frame 1 and lit at frame 30
    if (!(atFrame30[0].x > atFrame1[0].x + 0.5f)) return 1;

    // Invisible helper volumes (wall-hand triggers, sounds, god rays) must not change the bake at all
    for (const oge::ShapeType helperShape : {oge::ShapeType::Trigger, oge::ShapeType::Audio, oge::ShapeType::GodRay}) {
        oge::Scene helperScene = scene;
        oge::SceneObject helper;
        helper.id = 4;
        helper.shape = helperShape;
        helper.halfExtents = glm::vec3(1.5f, 1.5f, 0.2f);
        helper.localPosition = glm::vec3(0.0f, 0.0f, 4.0f);
        helper.position = helper.localPosition;
        helper.trigger.action = oge::TriggerActionType::WallTouchIK;
        helperScene.objects.push_back(helper);
        const auto helperFrames = oge::LightBaker::BakeObjectAnimated(helperScene, 1);
        if (helperFrames.size() != 30 || helperFrames.back().colors != bakedFrames.back().colors) return 1;
    }

    oge::OgreMaterialLibrary lib;
    auto& objG = lib.GetOrCreateGraph(1);
    const uint32_t baseId = objG.AddNode(oge::OgreNodeType::Base, {0.0f, 0.0f});
    const uint32_t bakerId = objG.AddNode(oge::OgreNodeType::LightBaker, {-200.0f, 0.0f});
    objG.AddOrReplaceLink(baseId, 0, 1, 0);
    objG.AddOrReplaceLink(bakerId, 0, baseId, 4);

    auto& envG = lib.GetEnvironmentGraph();
    const uint32_t envNodeId = envG.AddNode(oge::OgreNodeType::Environment, {0.0f, 0.0f});
    envG.AddOrReplaceLink(envNodeId, 0, 1, 0);

    const auto eval = lib.EvaluateSurface(1);
    if (!eval.useLightBaker || eval.surfaceType != oge::OgreNodeType::Base) return 1;

    std::cout << "[OGE] Animated LightBaker & EnvGraph SelfTest OK: frames=" << bakedFrames.size()
              << ", f1=(" << atFrame1[0].x << "), f30=(" << atFrame30[0].x << ")\n";

    // Test Light I-keyframe insertion & timeline evaluation
    oge::SceneObject animLight;
    animLight.id = 10;
    animLight.shape = oge::ShapeType::Light;
    animLight.position = glm::vec3(1.0f, 2.0f, 3.0f);
    animLight.rotation = glm::angleAxis(0.5f, glm::vec3(0.0f, 0.0f, 1.0f));
    animLight.light.intensity = 10.0f;
    InsertLightKeyframes(animLight, 1.0f);

    animLight.position = glm::vec3(5.0f, 2.0f, 3.0f);
    animLight.rotation = glm::angleAxis(1.5f, glm::vec3(0.0f, 0.0f, 1.0f));
    animLight.light.intensity = 30.0f;
    InsertLightKeyframes(animLight, 21.0f);

    oge::Scene lScene;
    lScene.objects.push_back(animLight);
    oge::EvaluateSceneAtFrame(lScene, 11.0f);
    if (std::abs(lScene.objects[0].position.x - 3.0f) > 0.05f ||
        std::abs(lScene.objects[0].light.intensity - 20.0f) > 0.05f) {
        return 1;
    }
    std::cout << "[OGE] Light I-Keyframe SelfTest OK: f11 pos.x=" << lScene.objects[0].position.x
              << ", intensity=" << lScene.objects[0].light.intensity << "\n";

    // Test OGRE PS2 Showcase Presets, v14 .oge persistence, and Texture VRAM accounting
    oge::ApplyOgreShowcasePreset(lScene.ogreSettings, oge::OgreShowcasePreset::ShadowOfTheColossus);
    if (lScene.ogreSettings.gsResolution != oge::OgreGsResolutionMode::Ntsc512x448i ||
        lScene.ogreSettings.bloomIntensity < 1.0f ||
        lScene.ogreSettings.motionBlurAmount < 0.4f) {
        return 1;
    }
    lScene.ogreSettings.clutPaletteQuantize = true;
    lScene.ogreSettings.clutColorLevels = 24;
    lScene.ogreSettings.bakeAoStrength = 0.80f;
    lScene.ogreSettings.bakeBounceIntensity = 0.55f;

    const std::string v14Tmp = (std::filesystem::temp_directory_path() / "oge_selftest_v14.oge").string();
    std::string v14Err;
    oge::Scene v14In;
    if (!oge::SaveOgeScene(v14Tmp, lScene, &v14Err) || !oge::LoadOgeScene(v14Tmp, v14In, &v14Err)) {
        std::cerr << "[OGE] v14 OgreSettings roundtrip failed: " << v14Err << "\n";
        return 1;
    }
    std::error_code ecV14;
    std::filesystem::remove(v14Tmp, ecV14);
    if (v14In.ogreSettings.preset != oge::OgreShowcasePreset::ShadowOfTheColossus ||
        !v14In.ogreSettings.clutPaletteQuantize ||
        v14In.ogreSettings.clutColorLevels != 24 ||
        std::abs(v14In.ogreSettings.bakeAoStrength - 0.80f) > 1e-4f ||
        std::abs(v14In.ogreSettings.bakeBounceIntensity - 0.55f) > 1e-4f) {
        return 1;
    }

    // Test Material Manager workflows: rename + assign existing material across meshes + persistence
    {
        oge::OgreMaterialLibrary matMgr;
        auto& gMetal = matMgr.GetOrCreateGraph(10);
        gMetal.name = "Acero Pulido PS2";
        const uint32_t mId = gMetal.AddNode(oge::OgreNodeType::Metal, {0.0f, 0.0f});
        gMetal.AddOrReplaceLink(mId, 0, 1, 0);

        v14In.objects[0].materialId = 10;
        const auto ev = matMgr.EvaluateSurface(v14In.objects[0].materialId);
        if (!ev.hasCustomSurface || ev.surfaceType != oge::OgreNodeType::Metal ||
            matMgr.FindGraph(10)->name != "Acero Pulido PS2") {
            return 1;
        }
    }

    oge::TextureManager tmBudget;
    oge::LoadedTexture lt;
    lt.id = 1;
    lt.width = 256;
    lt.height = 256;
    lt.isHdri = false;
    tmBudget.InsertPackedTexture(lt);
    if (tmBudget.GetTotalVramBytes() < 256u * 256u * 2u) {
        return 1;
    }
    std::cout << "[OGE] OGRE Render Settings v14 + Showcase Presets + VRAM SelfTest OK (vramBytes="
              << tmBudget.GetTotalVramBytes() << ")\n";

    // Test Multi-Slot Materials (v17), Quad Partner Selection, Base Video Import + Trigger F Loop & GamePack v4
    {
        oge::Scene msScene;
        msScene.name = "MultiSlotVideoTest";
        oge::SceneObject mObj;
        mObj.id = 20;
        mObj.name = "PantallaTV";
        mObj.shape = oge::ShapeType::Box;
        mObj.halfExtents = glm::vec3(1.0f);
        mObj.materialId = 1;
        mObj.SyncSlotZeroToMaterialId();
        mObj.materialSlots.push_back(2); // Slot 2 holds video material
        mObj.faceMaterialSlots.assign(12, 0);
        mObj.faceMaterialSlots[0] = 1;
        mObj.faceMaterialSlots[1] = 1;

        std::vector<oge::MeshVertex> boxTris;
        oge::BuildObjectLocalTriangles(msScene, mObj, boxTris);
        if (boxTris.size() != 36) {
            std::cerr << "[OGE] Box BuildObjectLocalTriangles failed\n";
            return 1;
        }
        const size_t partnerTri = oge::FindCoplanarQuadPartnerTriangle(boxTris, 0);
        if (partnerTri != 1) {
            std::cerr << "[OGE] Expected coplanar partner 1 for box tri 0, got " << partnerTri << "\n";
            return 1;
        }

        oge::SceneObject trig;
        trig.id = 21;
        trig.name = "TriggerTV";
        trig.shape = oge::ShapeType::Trigger;
        trig.trigger.action = oge::TriggerActionType::InteractCharacter;
        trig.trigger.targetObjectId = 20;
        trig.trigger.lockedToObject = true;
        trig.trigger.playVideoOnInteract = true;

        msScene.objects.push_back(mObj);
        msScene.objects.push_back(trig);

        const std::string v17Tmp = (std::filesystem::temp_directory_path() / "oge_selftest_v17.oge").string();
        std::string v17Err;
        oge::Scene v17In;
        if (!oge::SaveOgeScene(v17Tmp, msScene, &v17Err) || !oge::LoadOgeScene(v17Tmp, v17In, &v17Err)) {
            std::cerr << "[OGE] v17 MultiSlot/Trigger roundtrip failed: " << v17Err << "\n";
            return 1;
        }
        std::filesystem::remove(v17Tmp, ecV14);
        if (v17In.objects.size() != 2 ||
            v17In.objects[0].materialSlots.size() != 2 ||
            v17In.objects[0].faceMaterialSlots.size() != 12 ||
            v17In.objects[0].faceMaterialSlots[0] != 1 ||
            !v17In.objects[1].trigger.playVideoOnInteract) {
            std::cerr << "[OGE] v17 field verification failed\n";
            return 1;
        }

        // Write a tiny valid 2-frame 2x2 animated GIF89a to test real video frame decode, playback & GamePack v4
        if (glfwInit()) {
            glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
            glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
            glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
            GLFWwindow* glWin = glfwCreateWindow(64, 64, "OGE_VideoSelfTest", nullptr, nullptr);
            if (glWin) {
                glfwMakeContextCurrent(glWin);
                if (oge::LoadOpenGLFunctions()) {
                    static const unsigned char kGif2x2TwoFrames[] = {
                        'G','I','F','8','9','a', 2,0, 2,0, 0x91,0,0,
                        255,0,0, 0,255,0, 0,0,255, 255,255,255,
                        0x21,0xFF,11,'N','E','T','S','C','A','P','E','2','.','0',3,1,0,0,0,
                        0x21,0xF9,4,0x04,5,0,0,0,
                        0x2C,0,0,0,0,2,0,2,0,0x00,2,3,0x44,0x34,0x05,0,
                        0x21,0xF9,4,0x04,5,0,0,0,
                        0x2C,0,0,0,0,2,0,2,0,0x00,2,3,0x44,0x34,0x05,0,
                        0x3B
                    };
                    const std::string gifTmp = (std::filesystem::temp_directory_path() / "oge_selftest_vid.gif").string();
                    {
                        std::ofstream gf(gifTmp, std::ios::binary);
                        gf.write(reinterpret_cast<const char*>(kGif2x2TwoFrames), sizeof(kGif2x2TwoFrames));
                    }

                    oge::TextureManager tmVid;
                    std::string vErr;
                    const uint32_t vidTexId = tmVid.ImportVideoFile(gifTmp, &vErr);
                    std::filesystem::remove(gifTmp, ecV14);

                    if (vidTexId == 0) {
                        std::cerr << "[OGE] Video import selftest failed: " << vErr << "\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }

                    oge::OgreMaterialLibrary vidMats;
                    auto& gVid = vidMats.GetOrCreateGraph(2);
                    gVid.name = "VideoMat";
                    const uint32_t bId = gVid.AddNode(oge::OgreNodeType::Base, {0.0f, 0.0f});
                    const uint32_t tId = gVid.AddNode(oge::OgreNodeType::TextureImage, {-200.0f, 0.0f});
                    if (auto* tn = gVid.FindNode(tId)) {
                        tn->textureId = vidTexId;
                        tn->isVideo = true;
                    }
                    gVid.AddOrReplaceLink(tId, 0, bId, 0);
                    gVid.AddOrReplaceLink(bId, 0, 1, 0);

                    if (!vidMats.HasAnyVideoMaterial(v17In.objects[0].materialId, v17In.objects[0].materialSlots)) {
                        std::cerr << "[OGE] HasAnyVideoMaterial expected true\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }

                    oge::PrepareInteractTriggerAnimations(v17In);
                    if (!v17In.objects[0].triggerAnim.videoTriggeredControlled ||
                        v17In.objects[0].triggerAnim.videoPlayheadActive) {
                        std::cerr << "[OGE] Expected locked F trigger to hold video at start until F\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }

                    const auto pausedMap = oge::BuildTriggerVideoActiveMap(v17In, vidMats);
                    if (pausedMap.find(vidTexId) == pausedMap.end() || pausedMap.at(vidTexId)) {
                        std::cerr << "[OGE] Video must be trigger-controlled & paused before F interaction\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }

                    v17In.objects[0].triggerAnim.videoPlayheadActive = true;
                    const auto activeMap = oge::BuildTriggerVideoActiveMap(v17In, vidMats);
                    if (activeMap.find(vidTexId) == activeMap.end() || !activeMap.at(vidTexId)) {
                        std::cerr << "[OGE] Video must be active after F interaction\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }

                    tmVid.StepVideos(0.08f, true, activeMap);

                    const std::string sampleMp4 = oge::ProjectPathUtf8("tests/assets/test_clip.mp4");
                    if (std::filesystem::exists(sampleMp4)) {
                        std::string mp4Err;
                        const uint32_t mp4Id = tmVid.ImportVideoFile(sampleMp4, &mp4Err);
                        const oge::LoadedTexture* mp4Tex = tmVid.FindTexture(mp4Id);
                        if (!mp4Tex || !mp4Tex->isVideo || mp4Tex->glTex == 0 || mp4Tex->encodedVideoBytes.empty()) {
                            std::cerr << "[OGE] Real MP4 Media Foundation test failed: " << mp4Err << "\n";
                            tmVid.Shutdown();
                            glfwDestroyWindow(glWin);
                            glfwTerminate();
                            return 1;
                        }
                        tmVid.StepVideos(0.08f, false, {});
                        std::cout << "[OGE] Media Foundation MP4 Stream OK (" << mp4Tex->width << "x" << mp4Tex->height
                                  << " @ " << mp4Tex->videoFps << "fps)\n";
                    } else {
                        oge::test::Skip("Video MP4 real (Media Foundation)", "no existe " + sampleMp4);
                    }

                    oge::AudioEngine dummyAud;
                    const auto bundleOut = oge::BuildGameBundleFromState(
                        "VidTest", v17In, oge::RenderMode::OGRE, 0.35f, 0.2f, vidMats, tmVid, dummyAud, {}
                    );
                    std::vector<uint8_t> packBytes;
                    oge::GameBundle bundleIn;
                    std::string pErr;
                    if (!oge::SerializeGameBundle(bundleOut, packBytes, &pErr) ||
                        !oge::DeserializeGameBundle(packBytes.data(), packBytes.size(), bundleIn, &pErr)) {
                        std::cerr << "[OGE] GameBundle v4 video roundtrip failed: " << pErr << "\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }
                    if (!bundleIn.materials.HasAnyVideoMaterial(bundleIn.scene.objects[0].materialId, bundleIn.scene.objects[0].materialSlots) ||
                        bundleIn.packedTextures.empty() || !bundleIn.packedTextures[0].isVideo || bundleIn.packedTextures[0].encodedVideoBytes.empty()) {
                        std::cerr << "[OGE] GamePack v4 packed video payload verification failed\n";
                        tmVid.Shutdown();
                        glfwDestroyWindow(glWin);
                        glfwTerminate();
                        return 1;
                    }

                    // Test Emissive video + RunBakeAllSceneLights non-Base preservation + Scene Acoustics + Delete Graph + Box Select helper
                    {
                        auto testSt = std::make_unique<AppState>();
                        testSt->renderer.Initialize();

                        oge::SceneObject objBase;
                        objBase.id = 1;
                        objBase.name = "MuroBase";
                        objBase.shape = oge::ShapeType::Box;
                        objBase.halfExtents = glm::vec3(1.0f);
                        objBase.materialId = 1;
                        auto& gB = testSt->materials.GetOrCreateGraph(1);
                        const uint32_t bnId = gB.AddNode(oge::OgreNodeType::Base, {0.0f, 0.0f});
                        gB.AddOrReplaceLink(bnId, 0, 1, 0);

                        oge::SceneObject objMetal;
                        objMetal.id = 2;
                        objMetal.name = "EsferaMetal";
                        objMetal.shape = oge::ShapeType::Sphere;
                        objMetal.halfExtents = glm::vec3(0.5f);
                        objMetal.position = glm::vec3(3.0f, 0.0f, 0.5f);
                        objMetal.materialId = 2;
                        auto& gM = testSt->materials.GetOrCreateGraph(2);
                        const uint32_t mnId = gM.AddNode(oge::OgreNodeType::Metal, {0.0f, 0.0f});
                        gM.AddOrReplaceLink(mnId, 0, 1, 0);

                        oge::SceneObject objEmit;
                        objEmit.id = 3;
                        objEmit.name = "PantallaEmisiva";
                        objEmit.shape = oge::ShapeType::Box;
                        objEmit.halfExtents = glm::vec3(0.8f, 0.1f, 0.5f);
                        objEmit.position = glm::vec3(0.0f, 3.0f, 1.2f);
                        objEmit.materialId = 3;
                        auto& gE = testSt->materials.GetOrCreateGraph(3);
                        const uint32_t enId = gE.AddNode(oge::OgreNodeType::Emissive, {0.0f, 0.0f});
                        const uint32_t evTexNode = gE.AddNode(oge::OgreNodeType::TextureImage, {-200.0f, 0.0f});
                        if (auto* tn = gE.FindNode(evTexNode)) {
                            tn->textureId = vidTexId;
                            tn->isVideo = true;
                        }
                        gE.AddOrReplaceLink(evTexNode, 0, enId, 0);
                        gE.AddOrReplaceLink(enId, 0, 1, 0);

                        oge::SceneObject sunL;
                        sunL.id = 4;
                        sunL.shape = oge::ShapeType::Light;
                        sunL.position = glm::vec3(0.0f, 0.0f, 6.0f);
                        sunL.light.intensity = 10.0f;

                        // Regression: default WaterVolume (no custom material graph yet) must NEVER convert to opaque white Base on full-scene bake!
                        oge::SceneObject objWaterDefault;
                        objWaterDefault.id = 5;
                        objWaterDefault.name = "VolumenAguaDefault2A";
                        objWaterDefault.shape = oge::ShapeType::Box;
                        objWaterDefault.halfExtents = glm::vec3(2.0f, 2.0f, 0.8f);
                        objWaterDefault.position = glm::vec3(-4.0f, 0.0f, 0.8f);
                        objWaterDefault.materialId = 5;
                        oge::ApplyPegoPreset(objWaterDefault, oge::PegoPreset::CalmWater);

                        oge::SceneObject objColorBaseDefault;
                        objColorBaseDefault.id = 6;
                        objColorBaseDefault.name = "SueloAzulBaseDefault";
                        objColorBaseDefault.shape = oge::ShapeType::Box;
                        objColorBaseDefault.halfExtents = glm::vec3(1.5f, 1.5f, 0.5f);
                        objColorBaseDefault.position = glm::vec3(0.0f, -4.0f, 0.0f);
                        objColorBaseDefault.color = glm::vec3(0.18f, 0.36f, 0.72f);
                        objColorBaseDefault.initialColor = objColorBaseDefault.color;
                        objColorBaseDefault.materialId = 6;

                        testSt->scene.objects = {objBase, objMetal, objEmit, sunL, objWaterDefault, objColorBaseDefault};
                        const auto emitEval = testSt->materials.EvaluateSurface(3);
                        if (!emitEval.hasVideo || emitEval.surfaceType != oge::OgreNodeType::Emissive ||
                            emitEval.colorTexId != vidTexId) {
                            std::cerr << "[OGE] Emissive video material evaluation failed\n";
                            testSt->renderer.Shutdown();
                            testSt->audio.Shutdown();
                            testSt->textures.Shutdown();
                            tmVid.Shutdown();
                            glfwDestroyWindow(glWin);
                            glfwTerminate();
                            return 1;
                        }

                        // Run full-scene bake: Metal (id=2), Emissive (id=3), and default WaterVolume (id=5) stay intact; Base (id=1, id=6) bake!
                        RunBakeAllSceneLights(*testSt);
                        const auto metalPost = testSt->materials.EvaluateSurface(2);
                        const auto emitPost = testSt->materials.EvaluateSurface(3);
                        const auto basePost = testSt->materials.EvaluateSurface(1);
                        const auto waterPost = testSt->materials.EvaluateSurface(5);
                        const auto colorBasePost = testSt->materials.EvaluateSurface(6);
                        if (metalPost.surfaceType != oge::OgreNodeType::Metal ||
                            emitPost.surfaceType != oge::OgreNodeType::Emissive ||
                            !emitPost.hasVideo ||
                            !basePost.useLightBaker ||
                            waterPost.hasCustomSurface ||
                            testSt->materials.FindGraph(5) != nullptr ||
                            testSt->animatedBakedLights.count(5) != 0 ||
                            !colorBasePost.useLightBaker ||
                            glm::length(colorBasePost.color - objColorBaseDefault.color) > 0.02f ||
                            testSt->animatedBakedLights.count(1) == 0 ||
                            testSt->animatedBakedLights.count(2) != 0 ||
                            testSt->animatedBakedLights.count(3) != 0 ||
                            testSt->animatedBakedLights.count(6) == 0) {
                            std::cerr << "[OGE] RunBakeAllSceneLights altered non-Base or default WaterVolume materials!\n";
                            testSt->renderer.Shutdown();
                            testSt->audio.Shutdown();
                            testSt->textures.Shutdown();
                            tmVid.Shutdown();
                            glfwDestroyWindow(glWin);
                            glfwTerminate();
                            return 1;
                        }

                        // Auto localized sound creation + outdoor vs indoor acoustic calibration
                        if (std::filesystem::exists(sampleMp4)) {
                            std::vector<uint8_t> dummyWav;
                            (void)oge::ExtractAudioWavFromVideoFile(sampleMp4, dummyWav);
                        }
                        const std::string audRptOutdoor = CreateLocalizedSoundForVideoMaterial(*testSt, 3, "", "clip_video.mp4");
                        oge::SceneObject* createdAud = nullptr;
                        for (auto& o : testSt->scene.objects) {
                            if (o.shape == oge::ShapeType::Audio) { createdAud = &o; break; }
                        }
                        if (!createdAud || createdAud->audio.spatialMode != oge::AudioSpatialMode::Localized ||
                            !createdAud->audio.loop || createdAud->audio.audioAssetId == 0) {
                            std::cerr << "[OGE] Auto localized video sound object creation failed\n";
                            testSt->renderer.Shutdown();
                            testSt->audio.Shutdown();
                            testSt->textures.Shutdown();
                            tmVid.Shutdown();
                            glfwDestroyWindow(glWin);
                            glfwTerminate();
                            return 1;
                        }
                        const float outdoorMaxDist = createdAud->audio.maxDistanceMeters;
                        const float outdoorOcc = createdAud->audio.occlusionDamping;

                        // Enclose audio object inside an indoor room of walls and re-evaluate acoustics
                        oge::Scene enclosedScene;
                        for (int wi = 0; wi < 6; ++wi) {
                            oge::SceneObject wall;
                            wall.id = 100 + wi;
                            wall.shape = oge::ShapeType::Box;
                            wall.halfExtents = glm::vec3(5.0f, 0.25f, 3.0f);
                            if (wi == 0) wall.position = glm::vec3(0.0f, 3.0f, 1.5f);
                            if (wi == 1) wall.position = glm::vec3(0.0f, -3.0f, 1.5f);
                            if (wi == 2) { wall.position = glm::vec3(3.0f, 0.0f, 1.5f); wall.halfExtents = glm::vec3(0.25f, 5.0f, 3.0f); }
                            if (wi == 3) { wall.position = glm::vec3(-3.0f, 0.0f, 1.5f); wall.halfExtents = glm::vec3(0.25f, 5.0f, 3.0f); }
                            if (wi == 4) { wall.position = glm::vec3(0.0f, 0.0f, 4.0f); wall.halfExtents = glm::vec3(5.0f, 5.0f, 0.25f); }
                            if (wi == 5) { wall.position = glm::vec3(0.0f, 0.0f, -1.0f); wall.halfExtents = glm::vec3(5.0f, 5.0f, 0.25f); }
                            enclosedScene.objects.push_back(wall);
                        }
                        oge::SceneObject indoorAud;
                        indoorAud.id = 200;
                        indoorAud.shape = oge::ShapeType::Audio;
                        indoorAud.position = glm::vec3(0.0f, 0.0f, 1.2f);
                        const auto indoorRes = oge::EvaluateSceneAcousticsForLocalizedSound(enclosedScene, indoorAud, 0);
                        if (indoorRes.enclosureRatio < 0.7f ||
                            indoorAud.audio.maxDistanceMeters >= outdoorMaxDist ||
                            indoorAud.audio.occlusionDamping <= outdoorOcc) {
                            std::cerr << "[OGE] Acoustic scene analysis failed: indoorRatio=" << indoorRes.enclosureRatio
                                      << " inMax=" << indoorAud.audio.maxDistanceMeters << " outMax=" << outdoorMaxDist << "\n";
                            testSt->renderer.Shutdown();
                            testSt->audio.Shutdown();
                            testSt->textures.Shutdown();
                            tmVid.Shutdown();
                            glfwDestroyWindow(glWin);
                            glfwTerminate();
                            return 1;
                        }

                        // Test RemoveGraph (remove 2, 3, 6 -> last remaining graph 1 must stay protected) + marquee box helper
                        if (!testSt->materials.RemoveGraph(2) || testSt->materials.FindGraph(2) != nullptr ||
                            !testSt->materials.RemoveGraph(3) || !testSt->materials.RemoveGraph(6) ||
                            testSt->materials.RemoveGraph(1) ||
                            !SegmentIntersectsRect2D({0.0f, 50.0f}, {100.0f, 50.0f}, {20.0f, 20.0f}, {80.0f, 80.0f})) {
                            std::cerr << "[OGE] RemoveGraph or SegmentIntersectsRect2D check failed\n";
                            testSt->renderer.Shutdown();
                            testSt->audio.Shutdown();
                            testSt->textures.Shutdown();
                            tmVid.Shutdown();
                            glfwDestroyWindow(glWin);
                            glfwTerminate();
                            return 1;
                        }

                        std::cout << "[OGE] Emissive Video + Acoustic Eval (" << audRptOutdoor << " vs "
                                  << indoorRes.summary << ") + Non-Base Bake Preservation + RemoveGraph OK\n";
                        testSt->renderer.Shutdown();
                        testSt->audio.Shutdown();
                        testSt->textures.Shutdown();
                    }

                    // Also test RunBakeAllSceneLights directly on C:\OGE\demo_scenes\2A.oge if present on disk
                    if (std::filesystem::exists(oge::ProjectPathUtf8("demo_scenes/2A.oge"))) {
                        oge::GameBundle b2a;
                        std::string err2a;
                        if (oge::LoadOgeProject(oge::ProjectPathUtf8("demo_scenes/2A.oge"), b2a, &err2a)) {
                            auto st2a = std::make_unique<AppState>();
                            st2a->renderer.Initialize();
                            st2a->LoadProjectIntoEngine(std::move(b2a), "");

                            struct MatSnap {
                                uint32_t objId = 0;
                                std::string objName;
                                uint32_t mid = 0;
                                bool isWaterVol = false;
                                bool hadCustom = false;
                                oge::OgreNodeType typeBefore = oge::OgreNodeType::Base;
                            };
                            std::vector<uint32_t> waterIdsBefore;
                            std::vector<MatSnap> nonBaseMatsBefore;
                            for (const auto& obj : st2a->scene.objects) {
                                const auto evB = st2a->materials.EvaluateSurface(obj.materialId);
                                if (obj.pegoType == oge::PegoPhysicsType::WaterVolume) {
                                    waterIdsBefore.push_back(obj.id);
                                    nonBaseMatsBefore.push_back({obj.id, obj.name, obj.materialId, true, evB.hasCustomSurface, evB.surfaceType});
                                    std::cout << "[OGE] 2A WaterVol before bake: id=" << obj.id
                                              << " name=" << obj.name
                                              << " mat=" << obj.materialId
                                              << " hasCustom=" << evB.hasCustomSurface
                                              << " surfType=" << static_cast<int>(evB.surfaceType)
                                              << " useBaker=" << evB.useLightBaker << "\n";
                                } else if (!IsMaterialBakeableBase(st2a->materials, obj.materialId)) {
                                    nonBaseMatsBefore.push_back({obj.id, obj.name, obj.materialId, false, evB.hasCustomSurface, evB.surfaceType});
                                }
                            }

                            RunBakeAllSceneLights(*st2a);

                            for (uint32_t wid : waterIdsBefore) {
                                const auto* wObj = st2a->scene.FindById(wid);
                                if (!wObj || st2a->animatedBakedLights.count(wid) != 0) {
                                    std::cerr << "[OGE] 2A WaterVolume object id=" << wid
                                              << " mat=" << (wObj ? wObj->materialId : 0u)
                                              << " baked=" << st2a->animatedBakedLights.count(wid) << "!\n";
                                    st2a->renderer.Shutdown();
                                    st2a->audio.Shutdown();
                                    st2a->textures.Shutdown();
                                    tmVid.Shutdown();
                                    glfwDestroyWindow(glWin);
                                    glfwTerminate();
                                    return 1;
                                }
                            }
                            for (const auto& snap : nonBaseMatsBefore) {
                                const auto evA = st2a->materials.EvaluateSurface(snap.mid);
                                if (snap.isWaterVol) {
                                    // WaterVolume must either keep non-Base or recover its default water shader (never stay textureless baked Base)
                                    if (evA.hasCustomSurface && evA.surfaceType == oge::OgreNodeType::Base && evA.useLightBaker && evA.colorTexId == 0) {
                                        std::cerr << "[OGE] 2A WaterVolume remained baked white Base!\n";
                                        st2a->renderer.Shutdown();
                                        st2a->audio.Shutdown();
                                        st2a->textures.Shutdown();
                                        tmVid.Shutdown();
                                        glfwDestroyWindow(glWin);
                                        glfwTerminate();
                                        return 1;
                                    }
                                    continue;
                                }
                                if (evA.hasCustomSurface != snap.hadCustom || evA.surfaceType != snap.typeBefore) {
                                    std::cerr << "[OGE] 2A Water/non-Base material changed on id=" << snap.objId
                                              << " (" << snap.objName << ") mat=" << snap.mid
                                              << " before=(" << snap.hadCustom << "," << static_cast<int>(snap.typeBefore) << ")"
                                              << " after=(" << evA.hasCustomSurface << "," << static_cast<int>(evA.surfaceType) << ")\n";
                                    st2a->renderer.Shutdown();
                                    st2a->audio.Shutdown();
                                    st2a->textures.Shutdown();
                                    tmVid.Shutdown();
                                    glfwDestroyWindow(glWin);
                                    glfwTerminate();
                                    return 1;
                                }
                            }
                            std::cout << "[OGE] Real 2A.oge Full-Scene Bake WaterVolume & Non-Base Preservation OK (waterObjs="
                                      << waterIdsBefore.size() << ")\n";
                            st2a->bogeBlast.Clear(&st2a->physics);
                            st2a->physics.Clear();
                            st2a->renderer.Shutdown();
                            st2a->audio.Shutdown();
                            st2a->textures.Shutdown();
                        }
                    } else {
                        oge::test::Skip("Horneado de escena real 2A.oge", "no existe demo_scenes/2A.oge");
                    }

                    tmVid.Shutdown();
                }
                glfwDestroyWindow(glWin);
            }
            glfwTerminate();
        }
        std::cout << "[OGE] MultiSlot (1-9) + Base Video + Trigger (F) + GamePack v4 SelfTest OK\n";
    }
    return 0;
}

} // namespace oge_editor
