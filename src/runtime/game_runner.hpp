#pragma once

#include "audio/audio_engine.hpp"
#include "character/als_animator.hpp"
#include "material/light_baker.hpp"
#include "physics/fego_fluid.hpp"
#include "physics/physics_world.hpp"
#include "render/renderer.hpp"
#include "scene/camera.hpp"
#include "scene/scene.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct GLFWwindow;

namespace oge {

/// Returns true if any object in the scene has timeline animation, drivers, instances, or mesh frames.
bool SceneHasAnimatedPlayback(const Scene& scene);

/// Samples pre-baked animated lighting at `frame` and uploads vertex colors to the GPU renderer.
void SyncBakedLightsForScene(
    const std::unordered_map<uint32_t, std::vector<BakedFrameData>>& bakedLights,
    float frame,
    Renderer& renderer
);

/// Advances timeline animation, baked lights, JoltPhysics, and FEGO fluids for one frame.
void StepPlaySimulation(
    Scene& scene,
    PhysicsWorld& physics,
    const std::unordered_map<uint32_t, std::vector<BakedFrameData>>& bakedLights,
    Renderer& renderer,
    float dt,
    AudioEngine* audio = nullptr,
    const Camera* listenerCamera = nullptr,
    FegoFluidWorld* fegoFluids = nullptr
);

/// Moves the orbit camera smoothly via keyboard inputs during Play Mode or standalone games.
void ApplyPlayCameraInput(
    Camera& camera,
    bool forward,
    bool backward,
    bool left,
    bool right,
    bool up,
    bool down,
    bool speedBoost,
    float dt
);

/// Manages active Play Mode / Exported Game character controllers, ALS animations,
/// procedural IK, F-interact triggers, and Spring-Arm Third-Person Camera.
class PlayCharacterSession {
public:
    void Reset(Scene& scene);

    static CharacterInputState PollInput(
        GLFWwindow* window,
        bool& inOutPrevLmb,
        bool& inOutPrevRmb,
        bool& inOutPrevSpace,
        bool& inOutPrevInteract
    );

    void Step(
        Scene& scene,
        PhysicsWorld& physics,
        Camera& camera,
        AudioEngine* audio,
        const CharacterInputState& input,
        float mouseDeltaX,
        float mouseDeltaY,
        float dt
    );

    const std::string& LastDebugState() const { return lastDebugState_; }

private:
    std::unordered_map<uint32_t, AlsAnimator> animators_;
    std::unordered_map<uint32_t, float> facingYawByObj_;
    std::string lastDebugState_;
};

} // namespace oge
