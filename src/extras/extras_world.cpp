#include "extras/extras_world.hpp"

#include "character/character_data.hpp"
#include "extras/extra_base.hpp"
#include "physics/physics_world.hpp"
#include "scene/scene.hpp"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace oge {

namespace {

constexpr float kTau = 6.28318530718f;
constexpr glm::vec3 kUp{0.0f, 0.0f, 1.0f};

float Ease(float t) { t = std::clamp(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }
float Pop(float t) { t = std::clamp(t, 0.0f, 1.0f) - 1.0f; return 1.0f + t * t * (2.2f * t + 1.2f); } // Goes slightly over and settles
glm::vec3 SafeNormal(const glm::vec3& v, const glm::vec3& other) { const float l = glm::length(v); return l > 1e-5f ? v / l : other; }
bool HasBone(int32_t b, size_t n) { return b >= 0 && static_cast<size_t>(b) < n; }

bool SameLook(const ExtraSettings& a, const ExtraSettings& b) {
    return a.material == b.material && a.colorA == b.colorA && a.colorB == b.colorB;
}

bool SameShape(const ExtraSettings& a, const ExtraSettings& b) {
    return a.weapon == b.weapon && a.ornament == b.ornament && a.weaponLength == b.weaponLength && a.weaponWidth == b.weaponWidth &&
           a.weaponCurve == b.weaponCurve && a.weaponDetail == b.weaponDetail && a.seed == b.seed;
}

struct Surface {
    glm::vec3 color;
    float glow, shine;
};

Surface SurfaceOf(const ExtraSettings& s, ExtraPart part, float edge) {
    const glm::vec3 a = s.colorA, b = s.colorB;
    const float g = s.glow;
    if (part == ExtraPart::Glow) return {glm::mix(a, b, 0.45f), 0.9f * g, 0.2f};
    if (part == ExtraPart::Grip) {
        switch (static_cast<ExtraMaterial>(s.material)) {
        case ExtraMaterial::Gold: return {{0.30f, 0.12f, 0.08f}, 0.0f, 0.15f};
        case ExtraMaterial::Wood: return {{0.36f, 0.22f, 0.12f}, 0.0f, 0.10f};
        case ExtraMaterial::Bone: return {{0.55f, 0.48f, 0.38f}, 0.0f, 0.10f};
        case ExtraMaterial::Energy: return {a * 0.35f, 0.35f * g, 0.3f};
        case ExtraMaterial::Crystal: return {a * 0.45f + 0.08f, 0.10f * g, 0.6f};
        default: return {{0.13f, 0.11f, 0.12f}, 0.0f, 0.15f};
        }
    }
    if (part == ExtraPart::Accent) {
        switch (static_cast<ExtraMaterial>(s.material)) {
        case ExtraMaterial::Steel: return {glm::mix(glm::vec3(0.62f, 0.50f, 0.28f), a, 0.35f), 0.0f, 0.8f};
        case ExtraMaterial::Gold: return {glm::mix(a, glm::vec3(0.95f, 0.72f, 0.25f), 0.4f), 0.05f * g, 0.9f};
        case ExtraMaterial::Energy: return {b, 0.6f * g, 0.3f};
        case ExtraMaterial::Shadow: return {a * 0.5f + 0.04f, 0.30f * g, 0.5f};
        case ExtraMaterial::Neon: return {b, 0.7f * g, 0.3f};
        default: return {glm::mix(a, b, 0.3f) * 0.8f, 0.0f, 0.4f};
        }
    }
    switch (static_cast<ExtraMaterial>(s.material)) {
    case ExtraMaterial::Steel: return {glm::mix(glm::vec3(0.58f, 0.60f, 0.64f), glm::vec3(0.92f), edge), 0.0f, 1.0f};
    case ExtraMaterial::Gold: return {glm::mix(glm::vec3(0.86f, 0.62f, 0.20f), glm::vec3(1.0f, 0.90f, 0.60f), edge), 0.04f * g, 1.0f};
    case ExtraMaterial::Wood: return {glm::mix(glm::vec3(0.46f, 0.30f, 0.16f), glm::vec3(0.66f, 0.48f, 0.28f), edge), 0.0f, 0.15f};
    case ExtraMaterial::Energy: return {glm::mix(a, b, edge * 0.8f), (0.35f + 0.40f * edge) * g, 0.3f};
    case ExtraMaterial::Crystal: return {glm::mix(a * 0.75f, b, edge), (0.12f + 0.45f * edge) * g, 1.0f};
    case ExtraMaterial::Shadow: return {glm::mix(glm::vec3(0.05f, 0.045f, 0.06f), a, edge * 0.8f), edge * 0.75f * g, 0.5f};
    case ExtraMaterial::Bone: return {glm::mix(glm::vec3(0.78f, 0.72f, 0.58f), glm::vec3(0.95f, 0.91f, 0.80f), edge), 0.0f, 0.2f};
    case ExtraMaterial::Neon: return {glm::mix(glm::vec3(0.09f, 0.10f, 0.13f), a, edge), edge * 1.0f * g, 0.7f};
    }
    return {a, 0.0f, 0.3f};
}

} // namespace

glm::vec3 ExtraSurfaceColor(const ExtraSettings& s, ExtraPart part, float edge, float& glow) {
    const Surface m = SurfaceOf(s, part, edge);
    glow = m.glow;
    return m.color;
}

float ExtrasWorld::Random(float lo, float hi) {
    random_ ^= random_ << 13;
    random_ ^= random_ >> 17;
    random_ ^= random_ << 5;
    return lo + (hi - lo) * static_cast<float>(random_ & 0xFFFFFFu) / 16777215.0f;
}

// ---------------------------------------------------------------------------------------------- Following the character

const ExtrasWorld::Rig& ExtrasWorld::RigOf(const CharacterAsset& ch) {
    Rig& r = rigs_[ch.id];
    if (r.vertexCount == ch.bindVertices.size() + 1) return r;
    r = Rig{};
    r.vertexCount = ch.bindVertices.size() + 1;
    r.scale = std::clamp(ch.heightMeters, 0.3f, 6.0f) / 1.8f;
    const auto& sb = ch.semanticBones;
    const size_t n = ch.bones.size();
    auto bind = [&](int32_t b) { return glm::inverse(ch.bones[static_cast<size_t>(b)].invBindMatrix); };

    for (int h = 0; h < 2; ++h) {
        const int32_t hand = h ? sb.leftHand : sb.rightHand, fore = h ? sb.leftForeArm : sb.rightForeArm;
        if (!HasBone(hand, n)) continue;
        const glm::mat4 m = bind(hand);
        const glm::vec3 p(m[3]);
        const glm::vec3 x = SafeNormal(HasBone(fore, n) ? p - glm::vec3(bind(fore)[3]) : glm::vec3(h ? 1.0f : -1.0f, 0, 0), {h ? 1.0f : -1.0f, 0, 0});
        glm::vec3 z(0.0f, -1.0f, 0.0f);
        z = SafeNormal(z - x * glm::dot(z, x), kUp);
        glm::vec3 y = glm::cross(z, x); // Back of the hand
        if (y.z < 0.0f) y = -y;
        r.grip[h] = glm::inverse(m) * glm::mat4(glm::vec4(x, 0), glm::vec4(y, 0), glm::vec4(z, 0), glm::vec4(p + (x * 0.085f - y * 0.025f) * r.scale, 1));
    }

    // Size of the head and depth of the back, measured on the mesh
    auto percentile = [](std::vector<float>& v, float k) {
        if (v.empty()) return 0.0f;
        const size_t i = static_cast<size_t>(k * static_cast<float>(v.size() - 1));
        std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(i), v.end());
        return v[i];
    };
    r.headSize = 0.095f * r.scale;
    if (HasBone(sb.head, n)) {
        const glm::mat4 m = bind(sb.head);
        glm::vec3 c = glm::vec3(m[3]) + glm::vec3(0, -0.01f, 0.10f) * r.scale;
        std::vector<float> xs, ys, zs;
        for (const auto& v : ch.bindVertices) {
            for (int k = 0; k < 4; ++k) {
                if (v.boneIds[k] == sb.head && v.boneWeights[k] > 0.6f) {
                    xs.push_back(std::abs(v.position.x - m[3].x));
                    ys.push_back(v.position.y);
                    zs.push_back(v.position.z);
                }
            }
        }
        if (xs.size() > 30) {
            r.headSize = std::clamp(percentile(xs, 0.92f), 0.05f * r.scale, 0.45f * r.scale);
            const float top = percentile(zs, 0.97f);
            r.headDepth = std::clamp((percentile(ys, 0.97f) - percentile(ys, 0.03f)) * 0.5f / r.headSize, 0.9f, 1.6f);
            c = {m[3].x, (percentile(ys, 0.08f) + percentile(ys, 0.92f)) * 0.5f, top - r.headSize * 1.05f};
        }
        r.head = glm::inverse(m) * glm::translate(glm::mat4(1.0f), c);
    }
    const int32_t chest = HasBone(sb.spine2, n) ? sb.spine2 : sb.spine;
    if (HasBone(chest, n)) {
        const glm::mat4 m = bind(chest);
        std::vector<float> ys;
        for (const auto& v : ch.bindVertices) {
            if (std::abs(v.position.z - m[3].z - 0.08f * r.scale) < 0.08f * r.scale && std::abs(v.position.x - m[3].x) < 0.08f * r.scale) ys.push_back(v.position.y);
        }
        const float y = ys.size() > 4 ? percentile(ys, 0.95f) : m[3].y + 0.12f * r.scale;
        r.back = glm::inverse(m) * glm::translate(glm::mat4(1.0f), {m[3].x, y, m[3].z + 0.08f * r.scale});
    }
    return r;
}

void ExtrasWorld::Submit(const std::vector<AnimExtra>& extras, const ExtraPose& in) {
    if (!in.asset || !in.pose || in.pose->size() != in.asset->bones.size()) return;
    const AnimExtra* found[2] = {nullptr, nullptr};
    for (int l = 0; l < 2; ++l) {
        if (!in.layers[l].clipName.empty()) found[l] = FindAnimExtra(extras, in.asset->id, in.layers[l].clipId, in.layers[l].clipName);
    }
    const bool known = actors_.count(in.objectId) != 0;
    if (!found[0] && !found[1] && !known) return;

    const CharacterAsset& ch = *in.asset;
    const Rig& rig = RigOf(ch);
    Actor& a = actors_[in.objectId];
    std::vector<glm::mat4> mats;
    AlsAnimator::PoseBoneMatrices(ch, *in.pose, mats);
    const auto& sb = ch.semanticBones;
    const size_t n = mats.size();
    const float size = glm::length(glm::vec3(in.model[2]));
    auto place = [&](int32_t bone, const glm::mat4& local, Frame& f, const glm::vec3& fallback) {
        if (!HasBone(bone, n)) {
            f.pos = fallback;
            return;
        }
        const glm::mat4 m = in.model * mats[static_cast<size_t>(bone)] * local;
        f.pos = m[3];
        for (int c = 0; c < 3; ++c) f.rot[c] = SafeNormal(m[c], glm::mat3(1.0f)[c]);
    };
    auto at = [&](int32_t bone, const glm::vec3& fallback) {
        return HasBone(bone, n) ? glm::vec3(in.model * mats[static_cast<size_t>(bone)][3]) : fallback;
    };

    a.lastRoot = a.placed ? a.root : glm::vec3(in.model[3]);
    a.root = in.model[3];
    a.placed = true;
    a.fresh = true;
    a.scale = rig.scale * size;
    a.headSize = rig.headSize * size;
    a.headDepth = rig.headDepth;
    a.grounded = in.grounded;
    a.drift = in.drift;
    a.forward = SafeNormal(-glm::vec3(in.model[1]), {0, -1, 0});
    a.aim = glm::length(in.aim) > 0.5f ? glm::normalize(in.aim) : glm::vec3(0.0f);
    const glm::vec3 middle = a.root + kUp * (1.0f * a.scale);
    a.hips = at(sb.hips, middle);
    a.chest = at(HasBone(sb.spine2, n) ? sb.spine2 : sb.spine, middle + kUp * (0.3f * a.scale));
    place(sb.rightHand, rig.grip[0], a.hands[0], a.chest);
    place(sb.leftHand, rig.grip[1], a.hands[1], a.chest);
    place(sb.head, rig.head, a.head, a.chest + kUp * (0.4f * a.scale));
    place(HasBone(sb.spine2, n) ? sb.spine2 : sb.spine, rig.back, a.back, a.chest);
    const int32_t feet[2] = {sb.rightFoot, sb.leftFoot};
    for (int f = 0; f < 2; ++f) {
        a.feet[f] = at(feet[f], a.root);
        a.footHeight[f] = HasBone(feet[f], n) ? (a.feet[f].z - a.root.z) / a.scale : 0.0f;
    }
    for (int l = 0; l < 2; ++l) {
        a.clip[l] = in.layers[l].clipName;
        a.at[l] = in.layers[l].progress;
        a.on[l] = found[l] != nullptr;
        if (found[l]) a.active[l] = found[l]->s;
    }
}

ExtrasWorld::Item& ExtrasWorld::Want(Actor& a, Part part, int hand, const ExtraSettings& s) {
    auto type = [part](const ExtraSettings& e) {
        return part == Part::Weapon ? e.weapon : part == Part::Ornament ? e.ornament : part == Part::Circle ? e.circle : e.aura;
    };
    Item* it = nullptr;
    for (auto& i : a.items) {
        if (i.part == part && i.hand == hand && type(i.s) == type(s) && (a.preview || SameLook(i.s, s))) it = &i;
    }
    if (!it) {
        a.items.emplace_back();
        it = &a.items.back();
        it->part = part;
        it->hand = hand;
    }
    if (part == Part::Weapon || part == Part::Ornament) {
        if (!it->built || !SameShape(it->s, s) || it->kit != (kit_ ? kit_->id : 0u)) it->shape = MakeExtraShape(kit_.get(), part == Part::Weapon, s);
        it->built = true;
        it->kit = kit_ ? kit_->id : 0u;
    }
    it->s = s;
    it->wanted = true;
    it->hold = s.linger;
    return *it;
}

bool ExtrasWorld::Ground(Scene& scene, PhysicsWorld* physics, uint32_t ignore, const glm::vec3& p, float down, glm::vec3& at, glm::vec3& normal) const {
    at = p;
    normal = kUp;
    if (!physics) return true; // Preview: the floor is where the character stands
    const RaycastHit h = physics->RaycastScene(scene, p + kUp * 0.6f, -kUp, down + 0.6f, ignore);
    if (!h.hit) return false;
    at = h.position;
    normal = h.normal.z < 0.0f ? -h.normal : h.normal;
    if (normal.z < 0.2f) normal = kUp;
    return true;
}

void SubmitExtras(Scene& scene, const SceneObject& obj, const CharacterAsset& ch, ExtraPose in) {
    if (scene.animExtras.empty() && (!scene.extrasWorld || scene.extrasWorld->Empty())) return;
    if (!scene.extrasWorld) scene.extrasWorld = std::make_shared<ExtrasWorld>();
    in.objectId = obj.id;
    in.asset = &ch;
    in.model = glm::translate(glm::mat4(1.0f), obj.position) * glm::mat4_cast(obj.rotation) * glm::scale(glm::mat4(1.0f), obj.scale);
    scene.extrasWorld->Submit(scene.animExtras, in);
}

void SubmitExtras(Scene& scene, const SceneObject& obj, const CharacterAsset& ch, const AlsAnimator& animator, const AlsStepResult& step, bool grounded, const glm::vec3& aim) {
    ExtraPose in;
    in.pose = &animator.CurrentPose();
    in.layers[0] = {step.activeUpperClipId, step.activeUpperClipName, step.upperProgress};
    in.layers[1] = {step.activeBaseClipId, step.activeBaseClipName, step.baseProgress};
    in.grounded = grounded;
    in.aim = aim;
    SubmitExtras(scene, obj, ch, in);
}

// ---------------------------------------------------------------------------------------------- Simulation

void ExtrasWorld::Step(Scene& scene, PhysicsWorld* physics, float dt) {
    kit_ = GetExtraKit(scene.extrasBase);
    solid_.clear();
    glow_.clear();
    lights_.clear();
    if (Empty()) return;
    dt = std::clamp(dt, 0.0f, 0.1f);
    time_ += dt;
    for (auto it = actors_.begin(); it != actors_.end();) {
        Actor& a = it->second;
        a.idle = a.fresh ? 0.0f : a.idle + dt;
        a.preview = physics == nullptr;
        if (!a.fresh) a.on[0] = a.on[1] = false;
        StepActor(scene, physics, it->first, a, dt);
        a.fresh = false;
        const bool busy = a.light > 0.01f || !a.items.empty() || !a.trails.empty() || a.on[0] || a.on[1];
        if (!busy && a.idle > 0.5f) it = actors_.erase(it);
        else ++it;
    }
    StepShots(scene, physics, dt);
    StepParticles(dt);
    for (auto& e : effects_) {
        e.age += dt;
        if (const auto o = actors_.find(e.owner); o != actors_.end() && e.type != Effect::Emblem) e.pos -= o->second.drift * dt;
    }
    effects_.erase(std::remove_if(effects_.begin(), effects_.end(), [](const Effect& e) { return e.age >= e.life; }), effects_.end());
    DrawEffects();
}

void ExtrasWorld::StepActor(Scene& scene, PhysicsWorld* physics, uint32_t id, Actor& a, float dt) {
    using K = ExtraClipKind;
    for (auto& i : a.items) i.wanted = false;
    for (auto& [key, t] : a.trails) {
        t.fed = false;
        for (auto& q : t.points) {
            q.age += dt;
            q.a -= a.drift * dt;
            q.b -= a.drift * dt;
        }
        size_t old = 0; // The last expired point stays one more frame, so that the tail slides instead of jumping
        while (old + 1 < t.points.size() && t.points[old + 1].age > t.s.trailTime) ++old;
        t.points.erase(t.points.begin(), t.points.begin() + static_cast<std::ptrdiff_t>(old));
        if (t.points.size() == 1 && t.points[0].age > t.s.trailTime) t.points.clear();
    }
    bool have[4] = {false, false, false, false}, hand[2] = {false, false};

    float light = 0.0f;
    glm::vec3 lightColor(1.0f), lightPos = a.chest;
    for (int l = 0; l < 2; ++l) {
        Played& before = a.played[l];
        const bool same = before.name == a.clip[l];
        const float last = same ? before.progress : -1e-3f;
        before = {a.clip[l], a.at[l]};
        if (!a.on[l]) continue;
        const ExtraSettings& s = a.active[l];
        const auto kind = static_cast<K>(s.kind);
        const float p = a.at[l];
        if (p < s.startAt - 1e-4f || p > s.endAt + 1e-4f) continue;

        if (s.weapon != 0) {
            for (int h = 0; h < 2; ++h) {
                if ((s.hand != 2 && s.hand != h) || hand[h]) continue;
                hand[h] = true;
                Item& w = Want(a, Part::Weapon, h, s);
                w.shot = kind == K::Shoot && p >= s.strikeAt;
            }
        }
        auto want = [&](Part part, int32_t type) {
            if (type == 0 || have[static_cast<int>(part)]) return;
            have[static_cast<int>(part)] = true;
            Want(a, part, 0, s);
        };
        want(Part::Ornament, s.ornament);
        want(Part::Circle, s.circle);
        want(Part::Aura, s.aura);
        if (s.light > light) {
            light = s.light;
            lightColor = glm::mix(s.colorA, s.colorB, 0.25f);
            if (s.weapon != 0) lightPos = glm::mix(a.chest, a.hands[s.hand == 1 ? 1 : 0].pos, 0.7f);
        }

        // Trails of the body (the weapon feeds its own below)
        if (s.trail != 0) {
            const glm::vec3 up = kUp * (0.05f * a.scale * s.trailWidth);
            const bool arms = s.trailFrom == static_cast<int>(ExtraTrailFrom::AllLimbs) || (s.trailFrom == 0 && s.weapon == 0);
            if (s.trailFrom != 0) {
                for (int f = 0; f < 2; ++f) FeedTrail(a, 2 + f, s, a.feet[f] - up, a.feet[f] + up, dt);
            }
            if (arms) {
                for (int h = 0; h < 2; ++h) FeedTrail(a, 4 + h, s, a.hands[h].pos - up, a.hands[h].pos + up, dt);
            }
        }

        // The moment of the blow
        const bool crossed = same && last >= 0.0f ? (last < s.strikeAt && p >= s.strikeAt) || (p < last - 0.3f && s.strikeAt <= p) : p >= s.strikeAt && p < s.strikeAt + 0.1f;
        if (crossed && (kind == K::Attack || kind == K::Shoot || kind == K::Gesture || (kind == K::Jump && a.preview))) Strike(scene, physics, id, a, s);

        // Symbols in the air
        a.emit += s.rate * dt;
        const int count = std::min(static_cast<int>(a.emit), 24);
        a.emit -= static_cast<float>(static_cast<int>(a.emit));
        const glm::vec3 moved = dt > 1e-4f ? (a.root - a.lastRoot) / dt : glm::vec3(0.0f);
        for (int i = 0; i < count; ++i) {
            glm::vec3 from;
            const Item* blade = nullptr;
            for (const auto& it : a.items) {
                if (it.part == Part::Weapon && it.wanted && it.amount > 0.2f && (!blade || Random(0, 1) < 0.5f)) blade = &it;
            }
            if (blade && Random(0, 1) < 0.75f) {
                from = blade->frame.pos + blade->frame.rot * glm::mix(blade->shape.trailBase, blade->shape.trailTip, Random(0, 1)) * blade->frameScale;
            } else if (kind == K::Run || kind == K::Walk) {
                from = a.feet[Random(0, 1) < 0.5f ? 0 : 1] + glm::vec3(Random(-0.1f, 0.1f), Random(-0.1f, 0.1f), Random(0.0f, 0.2f)) * a.scale;
            } else {
                const float t = Random(0, kTau), r = Random(0.25f, 0.65f) * a.scale;
                from = glm::vec3(a.hips.x + std::cos(t) * r, a.hips.y + std::sin(t) * r, glm::mix(a.root.z, a.hips.z * 2.0f - a.root.z, Random(0.05f, 0.95f)));
            }
            AddParticle(s, id, from, glm::vec3(Random(-1, 1), Random(-1, 1), Random(-0.5f, 1)) * 0.25f + moved * 0.12f, a.scale);
        }
    }

    // Everything grows and fades by itself, so a change of animation never makes it blink
    for (auto& i : a.items) {
        const float in = i.part == Part::Weapon ? std::max(i.s.appearTime, 0.03f) : 0.35f;
        if (i.wanted) i.amount = std::min(1.0f, i.amount + dt / in);
        else if ((i.hold -= dt) < 0.0f) i.amount -= dt / (in * 1.3f);
        i.spin += dt * (i.part == Part::Aura ? i.s.auraSpin : i.s.circleSpin);
        if (i.part == Part::Weapon) {
            Frame f = a.hands[i.hand];
            const glm::vec3 x = f.rot[0], y = f.rot[1], z = f.rot[2];
            if (i.shape.alongArm) f.rot = i.s.weapon == static_cast<int>(ExtraWeapon::Claws) ? glm::mat3(y, z, x) : glm::mat3(z, y, x);
            glm::mat4 turn = glm::rotate(glm::mat4(1.0f), glm::radians(i.s.weaponPitch), {0, 1, 0});
            turn = glm::rotate(turn, glm::radians(i.s.weaponTwist), kUp);
            if (i.s.weapon == static_cast<int>(ExtraWeapon::Shield) && i.s.kind == static_cast<int>(ExtraClipKind::Block)) { // Defends what is in front
                f.rot = glm::mat3(glm::cross(a.forward, kUp), a.forward, kUp);
            }
            f.rot = f.rot * glm::mat3(turn);
            i.frame = f;
            i.frameScale = a.scale * i.s.size;
            if (i.wanted && i.s.trail != 0 && i.s.trailFrom == 0) {
                const glm::vec3 tip = f.pos + f.rot * i.shape.trailTip * i.frameScale;
                const glm::vec3 base = f.pos + f.rot * i.shape.trailBase * i.frameScale;
                FeedTrail(a, i.hand, i.s, glm::mix(tip, base, std::min(i.s.trailWidth, 1.6f)), tip, dt);
            }
        }
    }
    a.items.erase(std::remove_if(a.items.begin(), a.items.end(), [](const Item& i) { return i.amount <= 0.0f && !i.wanted; }), a.items.end());

    StepFeet(scene, physics, id, a, dt);

    // Circles rest on the floor, whatever its shape
    for (auto& i : a.items) {
        if (i.part != Part::Circle) continue;
        glm::vec3 c, normal;
        const bool floor = Ground(scene, physics, id, a.root, 2.5f, c, normal);
        const float r = i.s.circleRadius * i.s.size * a.scale;
        for (int k = 0; k < 17; ++k) {
            float z = floor ? c.z : a.root.z;
            if (k > 0 && physics && floor) {
                const float t = kTau * static_cast<float>((k - 1) % 8) / 8.0f, d = r * (k < 9 ? 0.5f : 1.0f);
                glm::vec3 q, qn;
                if (Ground(scene, physics, id, {a.root.x + std::cos(t) * d, a.root.y + std::sin(t) * d, c.z}, 0.6f, q, qn)) z = std::clamp(q.z, c.z - 0.6f, c.z + 0.6f);
            }
            i.ground[k] = i.hasGround ? glm::mix(i.ground[k], z, std::min(dt * 22.0f, 1.0f)) : z;
        }
        i.hasGround = true;
        if (!floor) i.amount = std::max(i.amount - dt * 6.0f, 0.0f);
    }

    float shown = 0.0f;
    for (auto& i : a.items) {
        shown = std::max(shown, i.amount);
        if (i.part == Part::Weapon) DrawWeapon(id, a, i);
        else if (i.part == Part::Circle) DrawCircle(a, i);
        else if (i.part == Part::Aura) DrawAura(a, i);
        else {
            const auto o = static_cast<ExtraOrnament>(i.s.ornament);
            const bool body = o == ExtraOrnament::Wings || o == ExtraOrnament::Thrusters;
            DrawShape(i.shape, body ? a.back : a.head, body ? a.scale * i.s.ornamentSize : a.headSize * i.s.ornamentSize, i.amount, i.s, false, body ? 1.0f : a.headDepth);
            if (o == ExtraOrnament::Thrusters && i.amount > 0.4f) {
                for (int k = -1; k <= 1; k += 2) {
                    const glm::vec3 p = a.back.pos + a.back.rot * glm::vec3(0.09f * static_cast<float>(k), 0.07f, -0.20f) * a.scale * i.s.ornamentSize;
                    const float len = (0.16f + 0.03f * std::sin(time_ * 41.0f + static_cast<float>(k))) * a.scale * i.s.ornamentSize * (a.grounded ? 0.7f : 2.0f);
                    Line({p, p - a.back.rot[2] * len * 0.5f, p - a.back.rot[2] * len}, 0.05f * a.scale, 100, {i.s.colorA, i.amount * 0.9f}, i.s.colorB, i.s.glow, true);
                }
            }
        }
    }
    DrawTrails(a);
    for (auto it = a.trails.begin(); it != a.trails.end();) it = it->second.points.empty() && !it->second.fed ? a.trails.erase(it) : std::next(it);
    light *= Ease(shown);
    const float soft = 1.0f - std::exp(-dt * 7.0f);
    if (light > 0.0f) {
        a.lightAt = a.light < 0.01f ? lightPos - a.root : glm::mix(a.lightAt, lightPos - a.root, soft);
        a.lightColor = a.light < 0.01f ? lightColor : glm::mix(a.lightColor, lightColor, soft);
    }
    a.light += (light - a.light) * soft;
    if (a.light > 0.004f) lights_.push_back({a.root + a.lightAt, a.lightColor, a.light * 1.1f, 5.0f * std::max(a.scale, 0.5f)});
}

void ExtrasWorld::FeedTrail(Actor& a, int key, const ExtraSettings& s, const glm::vec3& p0, const glm::vec3& p1, float dt) {
    Trail& t = a.trails[key];
    t.s = s;
    t.fed = true;
    const glm::vec3 local = p1 - a.root; // Only the movement of the body counts, not the walk itself
    const float speed = t.points.empty() || dt < 1e-4f ? 0.0f : glm::length(local - t.last) / dt;
    t.last = local;
    const float need = key < 2 ? 2.2f : 1.4f;
    const float power = glm::smoothstep(need * a.scale, need * 2.6f * a.scale, speed);
    TrailPoint p{p0, p1, 0.0f, power, 0.0f};
    if (!t.points.empty()) {
        p.power = glm::mix(t.points.back().power, power, std::min(dt * 25.0f, 1.0f));
        p.along = t.points.back().along + glm::length(p1 - t.points.back().b);
    }
    t.points.push_back(p);
}

void ExtrasWorld::StepFeet(Scene& scene, PhysicsWorld* physics, uint32_t id, Actor& a, float dt) {
    const ExtraSettings* s = nullptr;
    for (int l = 0; l < 2; ++l) {
        if (a.on[l] && a.active[l].step != 0) s = &a.active[l];
    }
    a.airTime = a.grounded ? a.airTime : a.airTime + dt;
    if (s && a.fresh && !a.preview && static_cast<ExtraClipKind>(s->kind) == ExtraClipKind::Jump && a.wasGrounded && !a.grounded) {
        glm::vec3 p, n;
        if (Ground(scene, physics, id, a.root, 1.0f, p, n)) AddWave(*s, id, p, n, 0.8f * s->stepSize * s->size * a.scale, 0.5f);
    }
    if (a.grounded && !a.wasGrounded && a.airTime > 0.25f) { // Landing of a jump with extras
        for (int l = 0; l < 2; ++l) {
            if (!a.on[l] || static_cast<ExtraClipKind>(a.active[l].kind) != ExtraClipKind::Jump) continue;
            const ExtraSettings& j = a.active[l];
            AddWave(j, id, a.root, kUp, 1.1f * j.stepSize * j.size * a.scale, 0.65f);
            Burst(j, id, a.root + kUp * 0.1f, kUp, static_cast<int>(12.0f * j.impact), 1.6f, a.scale);
        }
    }
    if (a.grounded) a.airTime = 0.0f;
    a.wasGrounded = a.grounded;

    for (int f = 0; f < 2; ++f) { // A step is when a foot that was up reaches the bottom of its own range
        Foot& t = a.foot[f];
        const float h = a.footHeight[f];
        if (!t.ready) t = {h, h, 0.0f, true, true};
        t.low = std::min(h, t.low + dt * 0.06f);
        t.high = std::max(h, t.high - dt * 0.20f);
        t.rest = std::max(t.rest - dt, 0.0f);
        const float range = t.high - t.low;
        if (range < 0.02f || !a.fresh) continue;
        if (t.down) {
            if (h > t.low + range * 0.55f) t.down = false;
            continue;
        }
        if (h > t.low + std::max(range * 0.22f, 0.012f)) continue;
        t.down = true;
        if (!s || !a.grounded || t.rest > 0.0f) continue;
        t.rest = 0.12f;

        glm::vec3 p, n;
        const glm::vec3 side = SafeNormal(glm::cross(a.forward, kUp), {1, 0, 0});
        const glm::vec3 sole(a.feet[f].x + a.forward.x * 0.06f * a.scale, a.feet[f].y + a.forward.y * 0.06f * a.scale, a.root.z);
        if (!Ground(scene, physics, id, sole, 0.7f, p, n)) continue;
        Effect e;
        e.pos = p;
        e.normal = n;
        e.forward = SafeNormal(a.forward + side * (f ? -0.12f : 0.12f), a.forward);
        e.color = s->colorA;
        e.core = s->colorB;
        e.size = 0.21f * s->stepSize * s->size * a.scale;
        e.life = s->stepTime;
        e.glow = s->glow;
        e.symbol = s->stepSymbol;
        e.owner = id;
        switch (static_cast<ExtraStep>(s->step)) {
        case ExtraStep::None: break;
        case ExtraStep::Symbol:
            effects_.push_back(e);
            AddWave(*s, id, p, n, e.size * 1.9f, 0.55f);
            effects_.back().alpha = 0.6f;
            Burst(*s, id, p + n * 0.04f, n, 3, 0.6f, a.scale * 0.8f);
            break;
        case ExtraStep::Ripple:
            AddWave(*s, id, p, n, e.size * 2.4f, s->stepTime * 0.75f);
            Burst(*s, id, p + n * 0.04f, n, 2, 0.6f, a.scale * 0.8f);
            break;
        case ExtraStep::Dust: {
            e.symbol = static_cast<int>(ExtraSymbol::Footprint);
            e.color = glm::vec3(0.07f, 0.06f, 0.05f);
            e.core = e.color;
            e.glow = 0.0f;
            e.alpha = 0.35f;
            effects_.push_back(e);
            for (int k = 0; k < 4; ++k) {
                Particle d;
                d.pos = p + n * 0.05f;
                d.vel = glm::vec3(Random(-1, 1), Random(-1, 1), Random(0.3f, 0.9f)) * 0.45f * a.scale - a.forward * 0.3f;
                d.color = d.core = glm::mix(glm::vec3(0.62f, 0.57f, 0.50f), s->colorB, 0.15f);
                d.life = Random(0.5f, 0.9f);
                d.size = 0.10f * s->stepSize * a.scale;
                d.rot = Random(0, kTau);
                d.spin = Random(-1, 1);
                d.glow = 0.0f;
                d.alpha = 0.30f;
                d.symbol = static_cast<int>(ExtraSymbol::Smoke);
                d.motion = ExtraMotion::Float;
                d.owner = id;
                particles_.push_back(d);
            }
            break;
        }
        case ExtraStep::Bloom: // Things that sprout where the character walks
            e.type = Effect::Bloom;
            for (int k = 0; k < 4; ++k) {
                Effect b = e;
                b.pos += (side * Random(-1, 1) + a.forward * Random(-1, 1)) * e.size * 1.3f;
                b.size = e.size * Random(0.45f, 0.9f);
                b.age = -Random(0.0f, 0.18f);
                b.life = e.life * Random(0.8f, 1.2f);
                b.symbol = k % 2 ? s->symbolB : s->symbolA;
                effects_.push_back(b);
            }
            break;
        }
    }
}

void ExtrasWorld::AddWave(const ExtraSettings& s, uint32_t owner, const glm::vec3& at, const glm::vec3& normal, float size, float life) {
    Effect e;
    e.type = Effect::Wave;
    e.pos = at;
    e.normal = normal;
    e.color = s.colorA;
    e.core = s.colorB;
    e.size = size;
    e.life = std::max(life, 0.1f);
    e.glow = s.glow;
    e.owner = owner;
    effects_.push_back(e);
}

void ExtrasWorld::AddParticle(const ExtraSettings& s, uint32_t owner, const glm::vec3& at, const glm::vec3& vel, float scale) {
    if (particles_.size() > 1400) return;
    Particle p;
    const bool second = Random(0, 1) < 0.4f;
    p.symbol = second ? s.symbolB : s.symbolA;
    p.pos = at;
    p.vel = vel * s.symbolSpeed;
    p.color = second ? glm::mix(s.colorA, s.colorB, 0.35f) : s.colorA;
    p.core = s.colorB;
    p.life = s.symbolLife * Random(0.7f, 1.3f);
    p.size = 0.052f * s.symbolSize * s.size * scale * Random(0.6f, 1.35f);
    p.glow = s.glow;
    p.rot = Random(-0.5f, 0.5f);
    p.spin = Random(-1.6f, 1.6f);
    p.motion = static_cast<ExtraMotion>(s.motion);
    p.owner = owner;
    const auto sym = static_cast<ExtraSymbol>(p.symbol);
    if (sym == ExtraSymbol::Dot) p.size *= 0.6f;
    if (sym == ExtraSymbol::Smoke) {
        p.size *= 2.4f;
        p.alpha = 0.35f;
        p.glow *= 0.25f;
    }
    if (sym == ExtraSymbol::Pixel || sym == ExtraSymbol::Flame || sym == ExtraSymbol::Zero || sym == ExtraSymbol::One || sym == ExtraSymbol::Ghost) p.rot = p.spin = 0.0f;
    particles_.push_back(p);
}

void ExtrasWorld::Burst(const ExtraSettings& s, uint32_t owner, const glm::vec3& at, const glm::vec3& dir, int count, float speed, float scale) {
    for (int i = 0; i < count; ++i) {
        const glm::vec3 r = SafeNormal({Random(-1, 1), Random(-1, 1), Random(-1, 1)}, dir);
        AddParticle(s, owner, at, SafeNormal(dir * 0.8f + r, dir) * speed * Random(0.4f, 1.2f), scale);
    }
}

void ExtrasWorld::Push(Scene& scene, PhysicsWorld* physics, uint32_t id, const glm::vec3& center, float radius, const glm::vec3& dir, float power) {
    if (!physics || power <= 0.0f) return;
    for (const auto& o : scene.objects) {
        // Only free rigid bodies: soft bodies, joints, cloth, fluids and breakable objects keep their own rules
        if (o.id == id || !o.physicsEnabled || o.motion != MotionType::Dynamic || o.pegoType != PegoPhysicsType::Dynamic || o.boge.enabled) continue;
        if (o.shape == ShapeType::Character || o.shape == ShapeType::Npc || o.physicsBodyId == 0xFFFFFFFFu) continue;
        const glm::vec3 d = o.position - center;
        const float dist = glm::length(d);
        if (dist > radius) continue;
        if (dist > 0.05f) { // Nothing is pushed through a wall
            const RaycastHit h = physics->RaycastScene(scene, center, d / dist, dist, id);
            if (h.hit && h.objectId != o.id) continue;
        }
        const float mass = std::clamp(o.material.massKg, 0.1f, 80.0f);
        const glm::vec3 push = SafeNormal(dir + kUp * 0.25f, dir) * (mass * 3.5f * power * (1.0f - 0.5f * dist / radius));
        physics->ApplyManagedRigidBodyImpulse(o.physicsBodyId, push, o.position);
    }
}

void ExtrasWorld::Strike(Scene& scene, PhysicsWorld* physics, uint32_t id, Actor& a, const ExtraSettings& s) {
    const auto kind = static_cast<ExtraClipKind>(s.kind);
    glm::vec3 from = a.hands[s.hand == 1 ? 1 : 0].pos;
    float reach = 0.9f * a.scale;
    for (const auto& i : a.items) {
        if (i.part != Part::Weapon || !i.wanted) continue;
        from = i.frame.pos + i.frame.rot * i.shape.muzzle * i.frameScale;
        if (kind == ExtraClipKind::Attack) reach += glm::length(i.shape.trailTip) * i.frameScale * 0.7f;
        break;
    }
    const glm::vec3 dir = kind == ExtraClipKind::Shoot && glm::length(a.aim) > 0.5f ? a.aim : a.forward;

    if (kind == ExtraClipKind::Jump) {
        AddWave(s, id, a.root, kUp, 1.1f * s.stepSize * s.size * a.scale, 0.6f);
        return;
    }
    if (s.impact > 0.0f) {
        Burst(s, id, from, dir * 0.6f + kUp * 0.4f, static_cast<int>(10.0f * s.impact), 1.4f, a.scale);
        Effect flash;
        flash.type = Effect::Flash;
        flash.pos = from;
        flash.color = s.colorA;
        flash.core = s.colorB;
        flash.size = 0.14f * s.impact * s.size * a.scale;
        flash.life = 0.18f;
        flash.glow = s.glow;
        flash.owner = id;
        if (s.glow > 0.05f) effects_.push_back(flash);
        glm::vec3 p, n;
        if (kind == ExtraClipKind::Attack && from.z - a.root.z < 0.45f * a.scale && Ground(scene, physics, id, {from.x, from.y, a.root.z}, 0.7f, p, n)) { // The weapon reaches the floor
            AddWave(s, id, p, n, 0.9f * s.impact * s.size * a.scale, 0.55f);
            Effect crack;
            crack.pos = p;
            crack.normal = n;
            crack.forward = a.forward;
            crack.color = glm::mix(s.colorA, glm::vec3(0.05f), 0.4f);
            crack.core = s.colorA;
            crack.size = 0.45f * s.impact * s.size * a.scale;
            crack.life = 1.6f;
            crack.glow = s.glow * 0.7f;
            crack.symbol = static_cast<int>(ExtraSymbol::Crack);
            crack.owner = id;
            effects_.push_back(crack);
        } else if (kind == ExtraClipKind::Attack && physics) {
            const RaycastHit h = physics->RaycastScene(scene, a.chest, a.forward, reach, id);
            if (h.hit) {
                Burst(s, id, h.position, h.normal, static_cast<int>(12.0f * s.impact), 2.0f, a.scale);
                AddWave(s, id, h.position, h.normal, 0.5f * s.impact * s.size * a.scale, 0.4f);
            }
        }
    }
    if (kind == ExtraClipKind::Attack) Push(scene, physics, id, a.chest + a.forward * reach * 0.6f, reach * 0.9f, a.forward, s.push);

    if (s.emblem >= 0) {
        Effect e;
        e.type = Effect::Emblem;
        e.pos = a.root - a.forward * (0.55f * a.scale) + kUp * (1.25f * a.scale);
        e.color = s.colorA;
        e.core = s.colorB;
        e.size = 0.85f * s.emblemSize * s.size * a.scale;
        e.life = 1.5f;
        e.glow = s.glow;
        e.symbol = s.emblem;
        e.owner = id;
        effects_.push_back(e);
    }
    if (s.shot != 0) {
        Shot b;
        b.s = s;
        b.owner = id;
        b.dir = dir;
        b.scale = a.scale * s.size;
        b.pos = kind == ExtraClipKind::Shoot ? from : a.chest + dir * (0.5f * a.scale);
        const glm::vec3 side = SafeNormal(glm::cross(dir, kUp), {1, 0, 0});
        b.side = SafeNormal(side + SafeNormal(glm::cross(side, dir), kUp) * 0.35f, side); // Slightly tilted, like a real cut
        shots_.push_back(b);
    }
}

void ExtrasWorld::StepShots(Scene& scene, PhysicsWorld* physics, float dt) {
    for (size_t i = 0; i < shots_.size();) {
        Shot& b = shots_[i];
        const auto type = static_cast<ExtraShot>(b.s.shot);
        const float base = type == ExtraShot::Bullet ? 42.0f : type == ExtraShot::Arrow ? 26.0f : 11.0f;
        const float step = b.age > 0.0f ? base * b.s.shotSpeed * dt : 0.0f;
        b.age += std::max(dt, 1e-4f);
        bool end = b.gone >= b.s.shotRange;
        if (physics && step > 0.0f) {
            const RaycastHit h = physics->RaycastScene(scene, b.pos, b.dir, step + 0.05f, b.owner);
            if (h.hit) {
                Burst(b.s, b.owner, h.position, h.normal, static_cast<int>(12.0f * std::max(b.s.impact, 0.3f)), 2.0f, b.scale);
                AddWave(b.s, b.owner, h.position + h.normal * 0.01f, h.normal, 0.45f * b.scale, 0.4f);
                Push(scene, physics, b.owner, h.position - b.dir * 0.05f, 1.1f * b.scale, b.dir, b.s.push * 0.8f);
                if (const SceneObject* o = scene.FindById(h.objectId); o && o->pegoType == PegoPhysicsType::Dynamic && !o->boge.enabled && o->physicsBodyId != 0xFFFFFFFFu &&
                    glm::length(o->position - h.position) > 1.1f * b.scale) {
                    physics->ApplyManagedRigidBodyImpulse(o->physicsBodyId, b.dir * (std::clamp(o->material.massKg, 0.1f, 80.0f) * 2.0f * b.s.push), h.position);
                }
                end = true;
            }
        }
        if (end) {
            shots_[i] = shots_.back();
            shots_.pop_back();
            continue;
        }
        b.pos += b.dir * step;
        b.gone += step;
        const float fade = std::min(1.0f, b.age * 14.0f) * glm::smoothstep(0.0f, 0.25f, 1.0f - b.gone / std::max(b.s.shotRange, 0.1f));
        const glm::vec4 color(b.s.colorA, fade);
        const float k = b.scale, g = b.s.glow;
        switch (type) {
        case ExtraShot::None: break;
        case ExtraShot::Crescent:
            for (int j = 0; j < 3; ++j) {
                const float r = (0.75f - 0.10f * static_cast<float>(j)) * k;
                Quad(b.pos - b.dir * (0.16f * static_cast<float>(j) * k), b.side * r, b.dir * r, static_cast<int>(ExtraSymbol::Crescent), {b.s.colorA, fade / (1.0f + static_cast<float>(j) * 1.6f)}, b.s.colorB, g, 0.0f, 0.0f);
            }
            break;
        case ExtraShot::Symbol:
            Sprite(b.pos, 0.20f * k, std::sin(b.age * 9.0f) * 0.5f, b.s.symbolA, color, b.s.colorB, g);
            for (int j = 0; j < 3; ++j) {
                const float t = b.age * 8.0f + kTau * static_cast<float>(j) / 3.0f;
                const glm::vec3 up = glm::cross(b.side, b.dir);
                Sprite(b.pos - b.dir * (0.15f * k) + (b.side * std::cos(t) + up * std::sin(t)) * (0.26f * k), 0.09f * k, t, b.s.symbolB, color, b.s.colorB, g);
            }
            break;
        case ExtraShot::Bullet:
            Line({b.pos - b.dir * std::min(b.gone + 0.05f, 0.9f), b.pos}, 0.016f * k, 100, color, glm::vec3(1.0f), std::max(g, 0.3f), true);
            break;
        case ExtraShot::Arrow:
            Line({b.pos - b.dir * 0.55f * k, b.pos}, 0.012f * k, 100, {glm::mix(b.s.colorA, glm::vec3(0.5f, 0.36f, 0.22f), 0.5f), fade}, b.s.colorB, g * 0.4f, false);
            Line({b.pos - b.dir * std::min(b.gone + 0.05f, 1.8f), b.pos}, 0.035f * k, 100, {b.s.colorA, fade * 0.6f * std::min(g, 1.0f)}, b.s.colorB, g, true);
            Quad(b.pos, b.side * 0.07f * k, b.dir * 0.07f * k, static_cast<int>(ExtraSymbol::Triangle), color, b.s.colorB, g, 0.0f, 0.0f);
            break;
        case ExtraShot::Orb:
            Sprite(b.pos, 0.34f * k, 0.0f, static_cast<int>(ExtraSymbol::Dot), color, b.s.colorB, g);
            Line({b.pos - b.dir * std::min(b.gone + 0.05f, 0.9f), b.pos}, 0.07f * k, 100, {b.s.colorA, fade * 0.7f}, b.s.colorB, g, true);
            break;
        }
        if (type != ExtraShot::Bullet && b.s.rate > 0.0f && Random(0, 1) < dt * 40.0f) AddParticle(b.s, b.owner, b.pos, -b.dir * 0.3f, b.scale);
        if (g > 0.1f && type != ExtraShot::Bullet) lights_.push_back({b.pos, b.s.colorA, 1.2f * b.s.light * fade, 4.0f});
        ++i;
    }
}

void ExtrasWorld::StepParticles(float dt) {
    for (size_t i = 0; i < particles_.size();) {
        Particle& p = particles_[i];
        p.age += dt;
        if (p.age >= p.life) {
            particles_[i] = particles_.back();
            particles_.pop_back();
            continue;
        }
        const auto owner = actors_.find(p.owner);
        switch (p.motion) {
        case ExtraMotion::Float: p.vel = p.vel * std::exp(-1.6f * dt) + kUp * (0.75f * dt); break;
        case ExtraMotion::Fall: p.vel = p.vel * std::exp(-0.9f * dt) - kUp * (1.7f * dt) + glm::vec3(std::sin(p.age * 5.0f + p.rot), std::cos(p.age * 4.0f), 0) * (0.5f * dt); break;
        case ExtraMotion::Burst: p.vel = p.vel * std::exp(-3.0f * dt) + SafeNormal(p.vel, kUp) * (2.4f * dt); break;
        case ExtraMotion::Orbit:
        case ExtraMotion::Swirl:
            if (owner != actors_.end()) {
                const glm::vec3 c = owner->second.root;
                const float w = (p.motion == ExtraMotion::Orbit ? 1.6f : 2.6f) * dt, cs = std::cos(w), sn = std::sin(w);
                const glm::vec2 d(p.pos.x - c.x, p.pos.y - c.y);
                p.pos.x = c.x + d.x * cs - d.y * sn;
                p.pos.y = c.y + d.x * sn + d.y * cs;
                if (owner->second.fresh || owner->second.idle < 0.05f) p.pos += (owner->second.root - owner->second.lastRoot) * 0.5f;
            }
            p.vel = p.vel * std::exp(-2.0f * dt) + kUp * ((p.motion == ExtraMotion::Orbit ? 0.15f : 1.1f) * dt);
            break;
        }
        p.pos += p.vel * dt;
        if (owner != actors_.end()) p.pos -= owner->second.drift * dt;
        p.rot += p.spin * dt;
        const float t = p.age / p.life;
        const float smoke = p.symbol == static_cast<int>(ExtraSymbol::Smoke) ? 1.0f + t * 1.6f : 1.0f;
        Sprite(p.pos, p.size * smoke * Pop(std::min(t * 6.0f, 1.0f)), p.rot, p.symbol, {p.color, p.alpha * (1.0f - Ease((t - 0.45f) / 0.55f))}, p.core, p.glow);
        ++i;
    }
}

// ---------------------------------------------------------------------------------------------- Drawing

void ExtrasWorld::Quad(const glm::vec3& c, const glm::vec3& x, const glm::vec3& y, int shape, const glm::vec4& color, const glm::vec3& core, float glow, float mode, float time) {
    static constexpr glm::vec2 kCorner[6] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    const float add = std::clamp(std::max({color.r, color.g, color.b}) * 1.2f - 0.3f, 0.0f, 0.5f) * std::min(glow, 1.0f);
    for (const glm::vec2& k : kCorner) {
        ExtraVertex v;
        v.pos = c + x * k.x + y * k.y;
        v.uv = k;
        v.color = color;
        v.misc = {static_cast<float>(shape), add, glow, mode};
        v.tint = {core, time};
        glow_.push_back(v);
    }
}

void ExtrasWorld::Sprite(const glm::vec3& c, float size, float rot, int symbol, const glm::vec4& color, const glm::vec3& core, float glow) {
    if (color.a < 0.004f || size <= 0.0f) return;
    const size_t first = glow_.size();
    Quad(c, glm::vec3(0.0f), glm::vec3(0.0f), symbol, color, core, glow, 0.0f, 0.0f);
    const float cs = std::cos(rot) * size, sn = std::sin(rot) * size;
    for (size_t i = first; i < glow_.size(); ++i) glow_[i].normal = {glow_[i].uv.x * cs - glow_[i].uv.y * sn, glow_[i].uv.x * sn + glow_[i].uv.y * cs, 0.0f};
}

void ExtrasWorld::Line(const std::vector<glm::vec3>& p, float half, int shape, const glm::vec4& color, const glm::vec3& core, float glow, bool fade) {
    if (p.size() < 2 || color.a < 0.004f) return;
    const float add = std::clamp(std::max({color.r, color.g, color.b}) * 1.2f - 0.3f, 0.0f, 0.5f) * std::min(glow, 1.0f);
    const float n = static_cast<float>(p.size() - 1);
    float along = 0.0f;
    ExtraVertex last[2];
    for (size_t i = 0; i < p.size(); ++i) {
        const glm::vec3 d = p[std::min(i + 1, p.size() - 1)] - p[i ? i - 1 : 0];
        const float t = static_cast<float>(i) / n;
        ExtraVertex v[2];
        for (int k = 0; k < 2; ++k) {
            v[k].pos = p[i];
            v[k].normal = SafeNormal(d, kUp) * half * (fade ? 0.15f + 0.85f * t : 1.0f);
            v[k].uv = {fade ? 1.0f - t : 0.0f, static_cast<float>(k)};
            v[k].color = color;
            v[k].misc = {static_cast<float>(shape), add, glow, 2.0f};
            v[k].tint = {core, along};
        }
        if (i > 0) {
            for (const ExtraVertex& q : {last[0], last[1], v[1], last[0], v[1], v[0]}) glow_.push_back(q);
        }
        if (i + 1 < p.size()) along += glm::length(p[i + 1] - p[i]);
        last[0] = v[0];
        last[1] = v[1];
    }
}

void ExtrasWorld::DrawShape(const ExtraShape& shape, const Frame& f, float scale, float amount, const ExtraSettings& s, bool hideArrow, float depth) {
    const auto appear = static_cast<ExtraAppear>(s.appear);
    const float e = Ease(amount), away = 1.0f - e;
    const float size = scale * (appear == ExtraAppear::Flash ? 0.55f + 0.45f * Pop(amount) : 1.0f);
    const float len = std::max(shape.zMax - shape.zMin, 1e-3f);
    const glm::ivec3 c8 = glm::ivec3(glm::clamp(glm::mix(s.colorA, s.colorB, 0.5f), 0.0f, 1.0f) * 255.0f);
    const float edgeColor = static_cast<float>(c8.r * 65536 + c8.g * 256 + c8.b);
    int lastPiece = -1;
    glm::vec3 fly(0.0f);
    float pieceSize = 1.0f;
    for (const auto& q : shape.verts) {
        if (hideArrow && q.part == ExtraPart::Arrow) continue;
        glm::vec3 p = q.pos;
        if (appear == ExtraAppear::Pieces && amount < 1.0f) {
            if (q.piece != lastPiece) {
                lastPiece = q.piece;
                auto h = [&](float k) { const float v = std::sin(static_cast<float>(q.piece) * k + 1.3f) * 43758.5f; return (v - std::floor(v)) * 2.0f - 1.0f; };
                const float late = std::clamp(amount * 1.6f - 0.6f * (h(78.2f) * 0.5f + 0.5f), 0.0f, 1.0f);
                fly = glm::vec3(h(12.9f), h(39.3f), h(57.1f)) * (0.45f * (1.0f - Ease(late)));
                pieceSize = Ease(late * 1.5f);
            }
            p = fly + glm::vec3(q.pos.x * pieceSize, q.pos.y * pieceSize, q.pos.z);
        }
        const Surface m = q.hasOwn ? Surface{q.own, q.ownGlow * s.glow, 0.45f} : SurfaceOf(s, q.part == ExtraPart::Arrow ? ExtraPart::Grip : q.part, q.edge);
        ExtraVertex v;
        v.pos = f.pos + f.rot * (glm::vec3(p.x, p.y * depth, p.z) * size);
        v.normal = f.rot * q.normal;
        v.uv = {edgeColor, appear == ExtraAppear::Flash ? away : 0.0f};
        v.color = {m.color, (q.pos.z - shape.zMin) / len};
        v.misc = {m.glow, m.shine, amount >= 1.0f ? 2.0f : e, static_cast<float>(s.appear)};
        v.tint = {q.pos, 0.0f};
        solid_.push_back(v);
    }
}

void ExtrasWorld::DrawWeapon(uint32_t owner, Actor& a, Item& it) {
    if (it.amount <= 0.0f) return;
    DrawShape(it.shape, it.frame, it.frameScale, it.amount, it.s, it.shot);
    const auto m = static_cast<ExtraMaterial>(it.s.material);
    const bool shines = m == ExtraMaterial::Energy || m == ExtraMaterial::Neon || it.s.weapon == static_cast<int>(ExtraWeapon::EnergySaber);
    if (shines && it.s.glow > 0.05f && !it.shape.alongArm && it.s.weapon != static_cast<int>(ExtraWeapon::Shield) && it.s.weapon != static_cast<int>(ExtraWeapon::Bow)) { // Halo of the blade
        const glm::vec3 b = it.frame.pos + it.frame.rot * it.shape.trailBase * it.frameScale, t = it.frame.pos + it.frame.rot * it.shape.trailTip * it.frameScale;
        Line({b - (t - b) * 0.2f, b, t, t + (t - b) * 0.06f}, 0.075f * it.frameScale * it.s.weaponWidth, 120, {it.s.colorA, 0.45f * it.amount * std::min(it.s.glow, 1.5f)}, it.s.colorA, it.s.glow, false);
    }
    if (it.s.weapon == static_cast<int>(ExtraWeapon::Shield) && it.amount > 0.5f) { // Its emblem, on both sides
        const float r = 0.15f * it.frameScale * it.s.weaponWidth * Pop(it.amount * 2.0f - 1.0f);
        for (float y : {0.165f, 0.045f}) Quad(it.frame.pos + it.frame.rot * glm::vec3(0.0f, y, 0.0f) * it.frameScale, it.frame.rot[0] * r, it.frame.rot[2] * r, it.s.symbolA, {it.s.colorB, 0.9f}, it.s.colorB, it.s.glow, 0.0f, 0.0f);
    }
    if (it.amount < 1.0f && it.wanted && it.s.rate > 0.0f && Random(0, 1) < 0.6f) { // It is being made
        const glm::vec3 p = it.frame.pos + it.frame.rot * glm::mix(it.shape.trailBase, it.shape.trailTip, it.amount) * it.frameScale;
        AddParticle(it.s, owner, p, glm::vec3(Random(-1, 1), Random(-1, 1), Random(-1, 1)) * 0.5f, a.scale);
    }
}

void ExtrasWorld::DrawCircle(Actor& a, Item& it) {
    const float grow = Pop(it.amount), r = it.s.circleRadius * it.s.size * a.scale * 1.2f;
    const float add = it.s.circle == static_cast<int>(ExtraCircle::Shadow) ? 0.0f : 0.45f * std::min(it.s.glow, 1.0f);
    ExtraVertex v;
    v.color = {it.s.colorA, Ease(it.amount)};
    v.misc = {200.0f + static_cast<float>(it.s.circle), add, static_cast<float>(it.s.symbolA + 64 * it.s.symbolB), 1.0f};
    v.tint = {it.s.colorB, time_};
    const float turn = it.spin * 0.6f, cs = std::cos(turn), sn = std::sin(turn);
    auto point = [&](int ring, int k) {
        const float t = kTau * static_cast<float>(k) / 8.0f, d = 0.5f * static_cast<float>(ring);
        const glm::vec2 q(std::cos(t) * d, std::sin(t) * d);
        ExtraVertex o = v;
        const float z = ring == 0 ? it.ground[0] : it.ground[1 + (ring - 1) * 8 + k % 8];
        o.pos = {a.root.x + q.x * r, a.root.y + q.y * r, z + 0.012f};
        o.uv = glm::vec2(q.x * cs - q.y * sn, q.x * sn + q.y * cs) * (1.2f / std::max(grow, 0.05f));
        return o;
    };
    for (int k = 0; k < 8; ++k) {
        for (const auto& o : {point(0, 0), point(1, k), point(1, k + 1), point(1, k), point(2, k), point(2, k + 1), point(1, k), point(2, k + 1), point(1, k + 1)}) glow_.push_back(o);
    }
}

void ExtrasWorld::DrawAura(Actor& a, Item& it) {
    const ExtraSettings& s = it.s;
    const float r = s.auraRadius * s.size * a.scale * (0.6f + 0.4f * Ease(it.amount)), al = Ease(it.amount), k = a.scale * s.size;
    const glm::vec3 base(a.hips.x, a.hips.y, a.root.z);
    const float high = 1.75f * a.scale * s.auraHeight;
    const glm::vec4 color(s.colorA, al);
    const int n = std::max(s.auraCount, 1);
    const bool music = s.circle == static_cast<int>(ExtraCircle::Stave) || s.trail == static_cast<int>(ExtraTrail::Stave);
    std::vector<glm::vec3> p;
    switch (static_cast<ExtraAura>(s.aura)) {
    case ExtraAura::None: break;
    case ExtraAura::Rings: // Around the body; a stave of five lines with its notes when the style is musical
        for (int ring = 0; ring < std::clamp(n / 2, 1, 4); ++ring) {
            const float f = static_cast<float>(ring);
            const glm::vec3 c = base + kUp * (high * (0.32f + 0.22f * f));
            const glm::vec3 tilt = glm::normalize(glm::vec3(std::sin(f * 2.4f + it.spin * 0.3f) * 0.20f, std::cos(f * 2.4f + it.spin * 0.3f) * 0.20f, 1.0f));
            const glm::vec3 x = SafeNormal(glm::cross(tilt, glm::vec3(0, 1, 0)), {1, 0, 0}), y = glm::cross(tilt, x);
            const float rr = r * (1.0f + 0.12f * f), dir = ring % 2 ? -1.0f : 1.0f;
            auto on = [&](float t, float lift) { return c + (x * std::cos(t) + y * std::sin(t)) * rr + tilt * lift; };
            const int lines = music ? 5 : 1;
            for (int l = 0; l < lines; ++l) {
                p.clear();
                for (int i = 0; i <= 40; ++i) p.push_back(on(kTau * static_cast<float>(i) / 40.0f, (static_cast<float>(l) - static_cast<float>(lines - 1) * 0.5f) * 0.032f * k));
                Line(p, (music ? 0.0055f : 0.011f) * k, 100, color, s.colorB, s.glow, false);
            }
            for (int i = 0; i < n; ++i) {
                const float t = kTau * static_cast<float>(i) / static_cast<float>(n) + it.spin * dir;
                Sprite(on(t, music ? (static_cast<float>(i * 2 % 5) - 2.0f) * 0.032f * k : 0.0f), 0.085f * k * s.symbolSize, 0.0f, i % 2 ? s.symbolB : s.symbolA, color, s.colorB, s.glow);
            }
        }
        break;
    case ExtraAura::Spiral:
        for (int arm = 0; arm < 2; ++arm) {
            p.clear();
            for (int i = 0; i <= 48; ++i) {
                const float t = static_cast<float>(i) / 48.0f, w = t * 9.0f + it.spin * 1.6f + static_cast<float>(arm) * 3.14159f;
                p.push_back(base + glm::vec3(std::cos(w) * r * (1.0f - 0.35f * t), std::sin(w) * r * (1.0f - 0.35f * t), high * t));
            }
            Line(p, 0.022f * k, 100, color, s.colorB, s.glow, true);
        }
        for (int i = 0; i < n; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(n) + it.spin * 0.12f;
            t -= std::floor(t);
            const float w = t * 9.0f + it.spin * 1.6f;
            Sprite(base + glm::vec3(std::cos(w) * r * (1.0f - 0.35f * t), std::sin(w) * r * (1.0f - 0.35f * t), high * t), 0.07f * k * s.symbolSize, 0.0f, i % 2 ? s.symbolB : s.symbolA, {s.colorA, al * std::sin(t * 3.14159f)}, s.colorB, s.glow);
        }
        break;
    case ExtraAura::Orbit:
        for (int i = 0; i < n; ++i) {
            const float f = static_cast<float>(i), t = kTau * f / static_cast<float>(n) + it.spin;
            const float z = high * (0.55f + 0.22f * std::sin(it.spin * 0.8f + f * 2.1f));
            Sprite(base + glm::vec3(std::cos(t) * r, std::sin(t) * r, z), 0.085f * k * s.symbolSize, std::sin(it.spin * 1.3f + f) * 0.3f, i % 2 ? s.symbolB : s.symbolA, color, s.colorB, s.glow);
        }
        break;
    case ExtraAura::Column: {
        for (int i = 0; i < 3; ++i) {
            const float f = static_cast<float>(i);
            Line({base, base + kUp * high * 0.5f, base + kUp * high * 1.35f}, r * (0.95f - 0.28f * f), 121, {s.colorA, al * 0.22f}, s.colorB, s.glow, false);
        }
        for (int i = 0; i < n * 2; ++i) { // Rays that go up
            const float f = static_cast<float>(i);
            float t = f * 0.37f + it.spin * 0.35f;
            t -= std::floor(t);
            const float w = f * 2.4f;
            const glm::vec3 q = base + glm::vec3(std::cos(w) * r * 0.85f, std::sin(w) * r * 0.85f, high * 1.2f * t);
            Line({q, q + kUp * (0.22f * k)}, 0.008f * k, 100, {s.colorB, al * std::sin(t * 3.14159f)}, s.colorB, s.glow, false);
        }
        break;
    }
    case ExtraAura::Lightning: // New bolts about twelve times a second
        for (int i = 0; i < n; ++i) {
            const float tick = std::floor(time_ * 12.0f + static_cast<float>(i) * 0.37f);
            auto h = [&](float q) { const float v = std::sin(tick * 12.9898f + static_cast<float>(i) * 78.233f + q * 37.719f) * 43758.5453f; return v - std::floor(v); };
            if (h(0.0f) < 0.35f) continue;
            const float w = h(1.0f) * kTau, z = h(2.0f) * high;
            p.clear();
            for (int j = 0; j <= 16; ++j) {
                const float t = static_cast<float>(j) / 16.0f, ww = w + t * 1.3f;
                p.push_back(base + glm::vec3(std::cos(ww) * r * (0.70f + 0.18f * h(3.0f + t * 9.0f)), std::sin(ww) * r * (0.70f + 0.18f * h(4.0f + t * 9.0f)), z + (t - 0.5f) * high * 0.35f + (h(5.0f + t * 9.0f) - 0.5f) * 0.10f * k));
            }
            Line(p, 0.009f * k, 100, color, s.colorB, s.glow, false);
        }
        break;
    case ExtraAura::Ribbons:
        for (int i = 0; i < std::clamp(n / 2, 1, 5); ++i) {
            const float f = static_cast<float>(i);
            p.clear();
            for (int j = 0; j <= 26; ++j) {
                const float t = static_cast<float>(j) / 26.0f, w = it.spin * 0.9f + f * kTau / static_cast<float>(std::clamp(n / 2, 1, 5)) + t * 2.6f;
                p.push_back(base + glm::vec3(std::cos(w) * r, std::sin(w) * r, high * (0.50f + 0.16f * std::sin(t * 5.0f + it.spin * 1.7f + f * 1.9f))));
            }
            Line(p, 0.035f * k, 100, {s.colorA, al * 0.8f}, s.colorB, s.glow, true);
        }
        break;
    }
}

void ExtrasWorld::DrawTrails(Actor& a) {
    for (auto& [key, t] : a.trails) {
        const float life = std::max(t.s.trailTime, 0.02f);
        auto& pts = t.points;
        if (pts.size() >= 3) {
            const size_t n = pts.size();
            const int shape = 100 + t.s.trail;
            const float add = t.s.trail == static_cast<int>(ExtraTrail::Ink) ? 0.0f
                : t.s.trail == static_cast<int>(ExtraTrail::Smoke) ? 0.15f : std::clamp(std::max({t.s.colorA.r, t.s.colorA.g, t.s.colorA.b}) * 0.8f, 0.0f, 0.5f) * std::min(t.s.glow, 1.0f);
            auto curve = [](const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, float u) {
                return 0.5f * (2.0f * p1 + (p2 - p0) * u + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * u * u + (3.0f * p1 - p0 - 3.0f * p2 + p3) * u * u * u);
            };
            ExtraVertex last[2];
            bool have = false;
            for (size_t i = 0; i + 1 < n; ++i) {
                const TrailPoint &p0 = pts[i ? i - 1 : 0], &p1 = pts[i], &p2 = pts[i + 1], &p3 = pts[std::min(i + 2, n - 1)];
                for (int k = have ? 1 : 0; k <= 4; ++k) {
                    const float u = static_cast<float>(k) / 4.0f;
                    ExtraVertex v[2];
                    v[0].pos = curve(p0.a, p1.a, p2.a, p3.a, u);
                    v[1].pos = curve(p0.b, p1.b, p2.b, p3.b, u);
                    const float age = std::clamp(glm::mix(p1.age, p2.age, u) / life, 0.0f, 1.0f);
                    for (int e = 0; e < 2; ++e) {
                        v[e].uv = {age, static_cast<float>(e)};
                        v[e].color = {t.s.colorA, glm::mix(p1.power, p2.power, u)};
                        v[e].misc = {static_cast<float>(shape), add, t.s.glow, 0.0f};
                        v[e].tint = {t.s.colorB, glm::mix(p1.along, p2.along, u) / std::max(a.scale, 0.1f)};
                    }
                    if (have) {
                        for (const ExtraVertex& q : {last[0], last[1], v[1], last[0], v[1], v[0]}) glow_.push_back(q);
                    }
                    last[0] = v[0];
                    last[1] = v[1];
                    have = true;
                }
            }
        }
    }
}

void ExtrasWorld::DrawEffects() {
    for (const auto& e : effects_) {
        if (e.age < 0.0f) continue;
        const float t = e.age / e.life;
        const glm::vec3 lift = e.normal * 0.012f;
        switch (e.type) {
        case Effect::Mark: {
            const glm::vec3 y = SafeNormal(e.forward - e.normal * glm::dot(e.forward, e.normal), {0, 1, 0}), x = glm::cross(y, e.normal);
            const float s = e.size * Pop(std::min(e.age * 7.0f, 1.0f));
            Quad(e.pos + lift, x * s, y * s, e.symbol, {e.color, e.alpha * (1.0f - Ease((t - 0.35f) / 0.65f))}, e.core, e.glow, 1.0f, 0.0f);
            break;
        }
        case Effect::Wave: {
            const glm::vec3 x = SafeNormal(glm::cross(std::abs(e.normal.z) > 0.9f ? glm::vec3(0, 1, 0) : kUp, e.normal), {1, 0, 0}), y = glm::cross(e.normal, x);
            Quad(e.pos + lift, x * e.size, y * e.size, 210, {e.color, e.alpha}, e.core, e.glow, 1.0f, t);
            break;
        }
        case Effect::Emblem: {
            const float in = Ease(std::min(t * 3.5f, 1.0f));
            const glm::vec3 p = e.pos + kUp * (e.size * (0.35f * in + 0.25f * t));
            const glm::vec4 color(e.color, 0.9f * in * (1.0f - Ease((t - 0.55f) / 0.45f)));
            Sprite(p, e.size * (0.35f + 0.65f * Pop(std::min(t * 3.5f, 1.0f))), std::sin(e.age * 2.0f) * 0.06f, e.symbol, color, e.core, e.glow * 1.3f);
            break;
        }
        case Effect::Flash:
            Sprite(e.pos, e.size * (0.6f + 1.4f * Ease(t)), 0.4f, static_cast<int>(ExtraSymbol::Spark), {e.color, 1.0f - t}, e.core, e.glow);
            Sprite(e.pos, e.size * 1.6f * (1.0f - t * 0.5f), 0.0f, static_cast<int>(ExtraSymbol::Dot), {e.color, 0.7f * (1.0f - t)}, e.core, e.glow);
            break;
        case Effect::Bloom: {
            const float s = e.size * Pop(std::min(e.age * 4.0f, 1.0f)) * (1.0f - Ease((t - 0.75f) / 0.25f));
            Sprite(e.pos + e.normal * s, s, 0.0f, e.symbol, {e.color, 1.0f}, e.core, e.glow * 0.8f);
            break;
        }
        }
    }
}

} // namespace oge
