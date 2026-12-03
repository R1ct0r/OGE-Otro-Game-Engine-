// Sound self-test (--verify-audio): checks the audio improvements of point 6.
//   * Clean mixer: normal-volume sounds pass unchanged (the old limiter squashed them) and loud overlaps never clip.
//   * No clicks: a restarted sound fades in from silence in a few milliseconds.
//   * Walls muffle: a sound behind a wall loses its treble (low-pass), not only volume.
//   * Sound triggers fire when a moving object (ball) enters them even with a player character in the scene,
//     and the character itself still fires them exactly once.
//   * Occlusion raycasts are cached: many localized sounds near a big mesh stay cheap.

#include "tests/self_tests.hpp"

#include "audio/audio_engine.hpp"
#include "physics/physics_world.hpp"
#include "scene/camera.hpp"
#include "scene/oge_format.hpp"
#include "scene/pego_demo_scenes.hpp"
#include "core/paths.hpp"
#include <filesystem>
#include "scene/scene.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

namespace oge_editor {

namespace {

/// 16-bit stereo 44.1 kHz WAV: constant level (freqHz = 0) or a sine of the given frequency
std::vector<uint8_t> MakeWav(float amplitude, float freqHz, float seconds) {
    const uint32_t frames = static_cast<uint32_t>(44100.0f * seconds);
    const uint32_t dataSize = frames * 4u;
    std::vector<uint8_t> out(44u + dataSize, 0);
    auto wr32 = [&](size_t o, uint32_t v) { for (int i = 0; i < 4; ++i) out[o + i] = static_cast<uint8_t>((v >> (8 * i)) & 0xFFu); };
    auto wr16 = [&](size_t o, uint32_t v) { out[o] = static_cast<uint8_t>(v & 0xFFu); out[o + 1] = static_cast<uint8_t>((v >> 8) & 0xFFu); };
    std::memcpy(out.data(), "RIFF", 4);
    wr32(4, 36u + dataSize);
    std::memcpy(out.data() + 8, "WAVEfmt ", 8);
    wr32(16, 16u); wr16(20, 1u); wr16(22, 2u); wr32(24, 44100u); wr32(28, 44100u * 4u); wr16(32, 4u); wr16(34, 16u);
    std::memcpy(out.data() + 36, "data", 4);
    wr32(40, dataSize);
    for (uint32_t i = 0; i < frames; ++i) {
        const float v = (freqHz > 0.0f) ? amplitude * std::sin(6.2831853f * freqHz * static_cast<float>(i) / 44100.0f) : amplitude;
        const int16_t s = static_cast<int16_t>(std::clamp(v, -1.0f, 1.0f) * 32767.0f);
        wr16(44u + i * 4u, static_cast<uint16_t>(s));
        wr16(46u + i * 4u, static_cast<uint16_t>(s));
    }
    return out;
}

uint32_t AddAsset(oge::AudioEngine& eng, std::vector<uint8_t> bytes) {
    oge::AudioAsset a;
    a.displayName = "test.wav";
    a.encodedBytes = std::move(bytes);
    return eng.InsertPackedAsset(std::move(a));
}

oge::SceneObject MakeAudio(uint32_t id, uint32_t assetId, oge::AudioSpatialMode mode, const glm::vec3& pos, float volume) {
    oge::SceneObject o;
    o.id = id;
    o.name = "Sonido " + std::to_string(id);
    o.shape = oge::ShapeType::Audio;
    o.position = o.initialPosition = pos;
    o.audio.spatialMode = mode;
    o.audio.audioAssetId = assetId;
    o.audio.volume = volume;
    o.audio.loop = true;
    o.audio.playing = true;
    return o;
}

float Peak(const std::vector<float>& buf, size_t from = 0, size_t to = SIZE_MAX) {
    float p = 0.0f;
    for (size_t i = from; i < std::min(to, buf.size()); ++i) p = std::max(p, std::abs(buf[i]));
    return p;
}

float Rms(const std::vector<float>& buf) {
    double acc = 0.0;
    for (float v : buf) acc += static_cast<double>(v) * v;
    return buf.empty() ? 0.0f : static_cast<float>(std::sqrt(acc / static_cast<double>(buf.size())));
}

bool MixerTest() {
    oge::Camera cam;
    cam.FrameScene(glm::vec3(0.0f), 5.0f, 0.0f, 0.2f);
    // (a) one sound at level 0.5 must come out at 0.5 (old tanh limiter gave 0.46)
    float single = 0.0f;
    {
        oge::AudioEngine eng;
        oge::Scene scene;
        const uint32_t dc = AddAsset(eng, MakeWav(0.5f, 0.0f, 1.0f));
        scene.objects.push_back(MakeAudio(1, dc, oge::AudioSpatialMode::General, {0, 0, 0}, 1.0f));
        for (int i = 0; i < 60; ++i) eng.Update(scene, cam, 1.0f / 60.0f);
        std::vector<float> buf(2048 * 2);
        eng.RenderMixForTest(buf.data(), 2048);
        single = Peak(buf, 2000);
    }
    // (b) three loud sounds together (sum 1.8) must never clip past 1.0
    float loud = 0.0f;
    {
        oge::AudioEngine eng;
        oge::Scene scene;
        const uint32_t dc = AddAsset(eng, MakeWav(0.6f, 0.0f, 1.0f));
        for (uint32_t k = 1; k <= 3; ++k) scene.objects.push_back(MakeAudio(k, dc, oge::AudioSpatialMode::General, {0, 0, 0}, 1.0f));
        for (int i = 0; i < 60; ++i) eng.Update(scene, cam, 1.0f / 60.0f);
        std::vector<float> buf(2048 * 2);
        eng.RenderMixForTest(buf.data(), 2048);
        loud = Peak(buf, 2000);
    }
    // (c) restarting a playing sound fades in from silence (no click) and is back to full level within ~25 ms
    float firstSamples = 1.0f, after25ms = 0.0f;
    {
        oge::AudioEngine eng;
        oge::Scene scene;
        const uint32_t dc = AddAsset(eng, MakeWav(0.5f, 0.0f, 1.0f));
        scene.objects.push_back(MakeAudio(1, dc, oge::AudioSpatialMode::General, {0, 0, 0}, 1.0f));
        for (int i = 0; i < 60; ++i) eng.Update(scene, cam, 1.0f / 60.0f);
        std::vector<float> buf(2048 * 2);
        eng.RenderMixForTest(buf.data(), 2048);
        eng.TriggerObjectPlayback(1);
        eng.RenderMixForTest(buf.data(), 2048);
        firstSamples = Peak(buf, 0, 16);
        after25ms = std::abs(buf[1100 * 2]);
    }
    const bool ok = std::abs(single - 0.5f) < 0.01f && loud < 1.0f && loud > 0.85f && firstSamples < 0.05f && after25ms > 0.48f;
    std::cout << "[OGE] Mezclador: sonido normal 0.5 -> " << single << " (sin aplastar) | 3 sonidos fuertes -> pico " << loud
              << " (<1, sin saturar) | reinicio: primeras muestras " << firstSamples << ", a los 25 ms " << after25ms
              << " (sin chasquido) -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

bool MuffleTest() {
    // 6 kHz tone 10 m in front of the listener; measure the output with and without a wall in between
    auto measure = [](bool wall, float& outCutoff, float& outGain, int& outHits) {
        oge::AudioEngine eng;
        oge::Scene scene;
        const uint32_t tone = AddAsset(eng, MakeWav(0.5f, 6000.0f, 1.0f));
        oge::SceneObject src = MakeAudio(1, tone, oge::AudioSpatialMode::Localized, {0, 10, 1.5f}, 1.0f);
        src.audio.minDistanceMeters = 1.0f;
        src.audio.maxDistanceMeters = 40.0f;
        scene.objects.push_back(src);
        if (wall) {
            oge::SceneObject w;
            w.id = 2;
            w.name = "Muro";
            w.shape = oge::ShapeType::Box;
            w.halfExtents = glm::vec3(4.0f, 0.15f, 3.0f);
            w.position = w.initialPosition = glm::vec3(0, 5, 1.5f);
            scene.objects.push_back(w);
        }
        oge::Camera cam;
        cam.FrameScene(glm::vec3(0, 0.01f, 1.5f), 0.01f, -1.5707963f, 0.0f);
        for (int i = 0; i < 90; ++i) eng.Update(scene, cam, 1.0f / 60.0f);
        std::vector<float> buf(8192 * 2);
        eng.RenderMixForTest(buf.data(), 8192); // let the filter settle
        eng.RenderMixForTest(buf.data(), 8192);
        const oge::SceneObject* o = scene.FindById(1);
        outCutoff = o->audio.muffleCutoffHz;
        outGain = o->audio.effectiveGain;
        outHits = o->audio.occludingHits;
        return Rms(buf);
    };
    float cClear = 0, gClear = 0, cWall = 0, gWall = 0;
    int hClear = 0, hWall = 0;
    const float rClear = measure(false, cClear, gClear, hClear);
    const float rWall = measure(true, cWall, gWall, hWall);
    // Tone level relative to the plain volume: ~1 when clear, much lower behind the wall (treble removed)
    const float toneClear = rClear / std::max(gClear, 1e-5f);
    const float toneWall = rWall / std::max(gWall, 1e-5f);
    const bool ok = hClear == 0 && hWall >= 1 && cClear > 15000.0f && cWall < 3000.0f && toneWall < toneClear * 0.5f;
    std::cout << "[OGE] Muro amortigua: sin muro corte=" << cClear << " Hz agudos=" << toneClear << " | con muro corte=" << cWall
              << " Hz agudos=" << toneWall << " -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

bool BodyAudioTriggerTest() {
    oge::Scene scene;
    oge::SceneObject floor;
    floor.id = 1;
    floor.name = "Suelo";
    floor.shape = oge::ShapeType::Box;
    floor.halfExtents = glm::vec3(30.0f, 30.0f, 0.25f);
    floor.position = floor.initialPosition = glm::vec3(0.0f, 0.0f, -0.25f);
    oge::ApplyPegoPreset(floor, oge::PegoPreset::Concrete);
    scene.objects.push_back(floor);

    oge::SceneObject ch;
    ch.id = 2;
    ch.name = "Jugador";
    ch.shape = oge::ShapeType::Character;
    ch.characterAssetId = 1; // marks "the scene has a player character" (the old code then ignored bodies)
    ch.halfExtents = glm::vec3(0.4f, 0.4f, 0.9f);
    ch.position = ch.initialPosition = glm::vec3(-8, 0, 0.02f);
    ch.physicsEnabled = true;
    ch.pegoType = oge::PegoPhysicsType::Kinematic;
    ch.motion = oge::MotionType::Kinematic;
    scene.objects.push_back(ch);

    auto makeTrig = [](uint32_t id, const glm::vec3& pos) {
        oge::SceneObject t;
        t.id = id;
        t.name = "Trigger Sonido " + std::to_string(id);
        t.shape = oge::ShapeType::Trigger;
        t.halfExtents = glm::vec3(1.0f, 1.0f, 1.0f);
        t.position = t.initialPosition = pos;
        t.trigger.action = oge::TriggerActionType::TriggerAudio;
        t.InferPegoTypeFromLegacy();
        return t;
    };
    scene.objects.push_back(makeTrig(3, {4, 0, 1.0f}));  // the ball falls into this one
    scene.objects.push_back(makeTrig(4, {-4, 0, 1.0f})); // the character walks through this one

    oge::SceneObject ball;
    ball.id = 5;
    ball.name = "Pelota";
    ball.shape = oge::ShapeType::Sphere;
    ball.halfExtents = glm::vec3(0.3f);
    ball.position = ball.initialPosition = glm::vec3(4, 0, 4.0f);
    oge::ApplyPegoPreset(ball, oge::PegoPreset::RubberBall);
    scene.objects.push_back(ball);

    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(scene)) return false;
    oge::SceneObject* c = nullptr;
    for (auto& o : scene.objects) {
        if (o.id == 2) c = &o;
    }
    int ballEvents = 0, charEvents = 0;
    const float dt = 1.0f / 60.0f;
    for (int f = 0; f < 240; ++f) {
        physics.Step(scene, dt);
        const glm::vec3 vel = (f > 30 && c->position.x < -1.0f) ? glm::vec3(4.0f, 0, 0) : glm::vec3(0.0f);
        physics.StepCharacter(scene, *c, vel, false, 5.0f, false, 0.35f, dt);
        for (const auto& ev : physics.ConsumeTriggeredAudioEvents()) {
            if (ev.triggerObjectId == 3) ++ballEvents;
            if (ev.triggerObjectId == 4) ++charEvents;
        }
    }
    const bool ok = ballEvents >= 1 && charEvents == 1;
    std::cout << "[OGE] Trigger de sonido con personaje en escena: pelota lo activa " << ballEvents << " vez/veces, personaje "
              << charEvents << " vez (esperado 1) -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

bool OcclusionCostTest() {
    oge::Scene scene;
    if (!oge::CreateEnvironmentDemoScene(0, scene)) return false;
    oge::AudioEngine eng;
    const uint32_t tone = AddAsset(eng, MakeWav(0.3f, 440.0f, 0.5f));
    uint32_t nextId = 5000;
    for (int k = 0; k < 8; ++k) {
        scene.objects.push_back(MakeAudio(nextId++, tone, oge::AudioSpatialMode::Localized,
                                          {-12.0f + 3.0f * static_cast<float>(k), 6.0f, 1.0f}, 0.8f));
    }
    oge::Camera cam;
    const auto t0 = std::chrono::steady_clock::now();
    constexpr int kFrames = 300;
    for (int f = 0; f < kFrames; ++f) {
        // Slowly walking listener (like a player)
        cam.FrameScene(glm::vec3(-10.0f + 0.04f * static_cast<float>(f), -6.0f, 1.6f), 4.0f, 0.3f, 0.2f);
        eng.Update(scene, cam, 1.0f / 60.0f);
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / kFrames;
    const bool ok = ms < 2.0;
    std::cout << "[OGE] Coste de 8 sonidos 3D junto al terreno del demo Entorno: " << ms << " ms por fotograma (esperado < 2) -> "
              << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

/// Sound demo: the ball reaches the bell trigger by itself, the speaker is muffled from outside the room
/// and clear from inside, and the scene survives save/load.
bool SoundDemoTest() {
    oge::Scene demo;
    if (!oge::CreateSoundDemoScene(0, demo)) return false;
    uint32_t bellTrig = 0, speaker = 0;
    for (const auto& o : demo.objects) {
        if (o.shape == oge::ShapeType::Trigger && o.trigger.action == oge::TriggerActionType::TriggerAudio) bellTrig = o.id;
        if (o.shape == oge::ShapeType::Audio && o.name.find("Altavoz") != std::string::npos) speaker = o.id;
    }
    // Ball only (characters are driven by the game loop, not needed here)
    oge::Scene phys = demo;
    phys.objects.erase(std::remove_if(phys.objects.begin(), phys.objects.end(), [](const oge::SceneObject& o) {
        return o.shape == oge::ShapeType::Character || o.shape == oge::ShapeType::Npc;
    }), phys.objects.end());
    oge::PhysicsWorld physics;
    if (!physics.BuildFromScene(phys)) return false;
    int bell = 0;
    for (int f = 0; f < 300; ++f) {
        physics.Step(phys, 1.0f / 60.0f);
        for (const auto& ev : physics.ConsumeTriggeredAudioEvents()) {
            if (ev.triggerObjectId == bellTrig) ++bell;
        }
    }
    glm::vec3 ballEnd(0.0f);
    for (const auto& o : phys.objects) {
        if (o.shape == oge::ShapeType::Sphere) ballEnd = o.position;
    }
    auto hitsFrom = [&](const glm::vec3& ear) {
        oge::AudioEngine eng;
        oge::Scene sc = demo;
        oge::Camera cam;
        cam.FrameScene(ear + glm::vec3(0.01f, 0, 0), 0.01f, 0.0f, 0.0f);
        for (int i = 0; i < 10; ++i) eng.Update(sc, cam, 1.0f / 60.0f);
        const oge::SceneObject* o = sc.FindById(speaker);
        return std::make_pair(o ? o->audio.occludingHits : -1, o ? o->audio.muffleCutoffHz : 0.0f);
    };
    const auto outside = hitsFrom(glm::vec3(8.0f, -8.0f, 1.6f)); // south of the room, behind its wall
    const auto inside = hitsFrom(glm::vec3(7.0f, 0.0f, 1.6f));
    const std::string tmp = oge::PathToUtf8(std::filesystem::temp_directory_path() / "oge_sound_demo_test.oge");
    oge::Scene back;
    std::string err;
    bool io = oge::SaveOgeScene(tmp, demo, &err) && oge::LoadOgeScene(tmp, back, &err) && back.objects.size() == demo.objects.size();
    if (io) {
        const oge::SceneObject* t = back.FindById(bellTrig);
        io = t && t->trigger.targetAudioObjectId != 0;
    }
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    const bool ok = bellTrig != 0 && speaker != 0 && bell >= 1 && outside.first >= 1 && outside.second < 3000.0f &&
                    inside.first == 0 && inside.second > 15000.0f && io;
    std::cout << "[OGE] Demo Sonido: campana por la pelota=" << bell << " (pelota termina en " << ballEnd.x << ", " << ballEnd.y
              << ", " << ballEnd.z << ") | altavoz desde fuera: muros=" << outside.first
              << " corte=" << outside.second << " Hz | desde dentro: muros=" << inside.first << " corte=" << inside.second
              << " Hz | guardar/abrir=" << io << " -> " << (ok ? "OK" : "FALLO") << "\n";
    return ok;
}

} // namespace

int RunAudioSelfTest() {
    bool ok = MixerTest();
    ok = MuffleTest() && ok;
    ok = BodyAudioTriggerTest() && ok;
    ok = OcclusionCostTest() && ok;
    ok = SoundDemoTest() && ok;
    std::cout << "[OGE] Sonido " << (ok ? "OK" : "FALLO") << "\n";
    oge::PhysicsWorld::ShutdownEngineGlobals();
    return ok ? 0 : 1;
}

} // namespace oge_editor
