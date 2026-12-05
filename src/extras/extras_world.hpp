#pragma once

// Live "Extras Animados": follows the bones of each character and builds what the renderer draws.

#include "character/als_animator.hpp"
#include "extras/extra_settings.hpp"
#include "extras/extra_shapes.hpp"
#include <cstdint>
#include <glm/glm.hpp>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace oge {

class PhysicsWorld;
struct ExtraKit;
struct Scene;

/// Solid: lit weapons. Glow: magic, drawn over the scene. The meaning of `misc` and `tint` is in renderer_extras.cpp.
struct ExtraVertex {
    glm::vec3 pos{0.0f}, normal{0.0f};
    glm::vec2 uv{0.0f};
    glm::vec4 color{1.0f}, misc{0.0f}, tint{0.0f};
};

struct ExtraLight {
    glm::vec3 pos{0.0f}, color{1.0f};
    float intensity = 1.0f, range = 5.0f;
};

/// One animation that is playing.
struct ExtraLayer {
    uint32_t clipId = 0;
    std::string clipName;
    float progress = 0.0f;            // 0..1
};

/// What a character is doing in this frame.
struct ExtraPose {
    uint32_t objectId = 0;
    const CharacterAsset* asset = nullptr;
    const std::vector<AlsAnimator::BoneLocalPose>* pose = nullptr;
    glm::mat4 model{1.0f};
    ExtraLayer layers[2];             // Action (upper body) and base; no name: nothing
    bool grounded = true;
    glm::vec3 aim{0.0f};              // Where shots go (zero: forwards)
    glm::vec3 drift{0.0f};            // Ground speed under a preview that walks on the spot
};

struct SceneObject;

/// Colour that OGE gives to a part of a weapon or adornment (glow: how much it shines).
glm::vec3 ExtraSurfaceColor(const ExtraSettings& s, ExtraPart part, float edge, float& glow);

/// Sends what a character object is doing to the extras of the scene (does nothing if it has none).
void SubmitExtras(Scene& scene, const SceneObject& obj, const CharacterAsset& ch, ExtraPose in);
/// Same, from the result of the animator.
void SubmitExtras(Scene& scene, const SceneObject& obj, const CharacterAsset& ch, const AlsAnimator& animator, const AlsStepResult& step, bool grounded, const glm::vec3& aim);

class ExtrasWorld {
public:
    /// Call once per frame for every animated character, before Step.
    void Submit(const std::vector<AnimExtra>& extras, const ExtraPose& in);
    /// `physics` can be null (editor preview): nothing is pushed then.
    void Step(Scene& scene, PhysicsWorld* physics, float dt);
    void Clear() { *this = ExtrasWorld{}; }
    bool Empty() const { return actors_.empty() && particles_.empty() && effects_.empty() && shots_.empty(); }

    const std::vector<ExtraVertex>& Solid() const { return solid_; }
    const std::vector<ExtraVertex>& Glow() const { return glow_; }
    const std::vector<ExtraLight>& Lights() const { return lights_; }

private:
    enum class Part : uint8_t { Weapon, Ornament, Circle, Aura };

    struct Frame {                    // Place of a hand, the head or the back
        glm::vec3 pos{0.0f};
        glm::mat3 rot{1.0f};
    };
    struct Rig {                      // Measured once on the bind pose, so that it fits any character
        size_t vertexCount = 0;
        float scale = 1.0f, headSize = 0.1f, headDepth = 1.0f;
        glm::mat4 grip[2]{glm::mat4(1.0f), glm::mat4(1.0f)}, head{1.0f}, back{1.0f};
    };
    struct Item {                     // Something that appears, stays and fades
        Part part = Part::Weapon;
        int hand = 0;
        ExtraSettings s;
        ExtraShape shape;
        bool built = false, wanted = false, shot = false;
        uint32_t kit = 0;                // Blender base the shape was made with (ExtraKit::id)
        float amount = 0.0f, hold = 0.0f, spin = 0.0f;
        float ground[17]{};
        bool hasGround = false;
        Frame frame;                  // Weapon in the world
        float frameScale = 1.0f;
    };
    struct TrailPoint {
        glm::vec3 a{0.0f}, b{0.0f};
        float age = 0.0f, power = 0.0f, along = 0.0f;
    };
    struct Trail {
        ExtraSettings s;
        std::vector<TrailPoint> points;
        glm::vec3 last{0.0f};
        bool fed = false;
    };
    struct Foot {
        float low = 0.0f, high = 0.0f, rest = 0.0f;
        bool ready = false, down = true;
    };
    struct Played {                   // Last progress of each layer, to notice the exact moment of the blow
        std::string name;
        float progress = -1.0f;
    };
    struct Actor {
        bool fresh = false, grounded = true, wasGrounded = true, placed = false, preview = false;
        float idle = 0.0f, scale = 1.0f, headSize = 0.1f, headDepth = 1.0f, emit = 0.0f, airTime = 0.0f;
        glm::vec3 root{0.0f}, lastRoot{0.0f}, forward{0.0f, -1.0f, 0.0f}, hips{0.0f}, chest{0.0f}, aim{0.0f}, drift{0.0f};
        Frame hands[2], head, back;
        glm::vec3 feet[2]{};
        glm::vec3 lightAt{0.0f}, lightColor{1.0f}; // Near light, from the root; it changes little by little
        float light = 0.0f;
        float footHeight[2]{};
        Foot foot[2];
        Played played[2];
        ExtraSettings active[2];
        bool on[2] = {false, false};
        float at[2] = {0.0f, 0.0f};
        std::string clip[2];
        std::vector<Item> items;
        std::unordered_map<int, Trail> trails;
    };
    struct Particle {
        glm::vec3 pos{0.0f}, vel{0.0f}, color{1.0f}, core{1.0f};
        float age = 0.0f, life = 1.0f, size = 0.05f, rot = 0.0f, spin = 0.0f, glow = 1.0f, alpha = 1.0f;
        int symbol = 0;
        ExtraMotion motion = ExtraMotion::Float;
        uint32_t owner = 0;
    };
    struct Effect {
        enum Type : uint8_t { Mark, Wave, Emblem, Flash, Bloom } type = Mark;
        glm::vec3 pos{0.0f}, normal{0.0f, 0.0f, 1.0f}, forward{0.0f, -1.0f, 0.0f}, color{1.0f}, core{1.0f};
        float size = 0.2f, age = 0.0f, life = 1.0f, glow = 1.0f, alpha = 1.0f;
        int symbol = 0;
        uint32_t owner = 0;
    };
    struct Shot {
        glm::vec3 pos{0.0f}, dir{0.0f, -1.0f, 0.0f}, side{1.0f, 0.0f, 0.0f};
        float gone = 0.0f, age = 0.0f, scale = 1.0f;
        ExtraSettings s;
        uint32_t owner = 0;
    };

    const Rig& RigOf(const CharacterAsset& ch);
    Item& Want(Actor& a, Part part, int hand, const ExtraSettings& s);
    void StepActor(Scene& scene, PhysicsWorld* physics, uint32_t id, Actor& a, float dt);
    void StepFeet(Scene& scene, PhysicsWorld* physics, uint32_t id, Actor& a, float dt);
    void Strike(Scene& scene, PhysicsWorld* physics, uint32_t id, Actor& a, const ExtraSettings& s);
    void Push(Scene& scene, PhysicsWorld* physics, uint32_t id, const glm::vec3& center, float radius, const glm::vec3& dir, float power);
    void StepShots(Scene& scene, PhysicsWorld* physics, float dt);
    void StepParticles(float dt);
    void FeedTrail(Actor& a, int key, const ExtraSettings& s, const glm::vec3& p0, const glm::vec3& p1, float dt);
    void Burst(const ExtraSettings& s, uint32_t owner, const glm::vec3& at, const glm::vec3& dir, int count, float speed, float scale);
    void AddParticle(const ExtraSettings& s, uint32_t owner, const glm::vec3& at, const glm::vec3& vel, float scale);
    void AddWave(const ExtraSettings& s, uint32_t owner, const glm::vec3& at, const glm::vec3& normal, float size, float life);
    bool Ground(Scene& scene, PhysicsWorld* physics, uint32_t ignore, const glm::vec3& p, float down, glm::vec3& at, glm::vec3& normal) const;

    // Drawing
    void DrawShape(const ExtraShape& shape, const Frame& f, float scale, float amount, const ExtraSettings& s, bool hideArrow, float depth = 1.0f);
    void DrawWeapon(uint32_t owner, Actor& a, Item& it);
    void DrawCircle(Actor& a, Item& it);
    void DrawAura(Actor& a, Item& it);
    void DrawTrails(Actor& a);
    void DrawEffects();
    void Quad(const glm::vec3& c, const glm::vec3& x, const glm::vec3& y, int shape, const glm::vec4& color, const glm::vec3& core, float glow, float mode, float time);
    void Sprite(const glm::vec3& c, float size, float rot, int symbol, const glm::vec4& color, const glm::vec3& core, float glow);
    void Line(const std::vector<glm::vec3>& p, float half, int shape, const glm::vec4& color, const glm::vec3& core, float glow, bool fade);
    float Random(float lo, float hi);

    std::unordered_map<uint32_t, Actor> actors_;
    std::unordered_map<uint32_t, Rig> rigs_;
    std::vector<Particle> particles_;
    std::vector<Effect> effects_;
    std::vector<Shot> shots_;
    std::vector<ExtraVertex> solid_, glow_;
    std::vector<ExtraLight> lights_;
    uint32_t random_ = 0x1234567u;
    std::shared_ptr<const ExtraKit> kit_; // Models of the Blender base of the scene
    float time_ = 0.0f;
};

} // namespace oge
