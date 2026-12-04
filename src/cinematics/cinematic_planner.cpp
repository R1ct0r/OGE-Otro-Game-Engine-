#include "cinematics/cinematic_planner.hpp"

#include "cinematics/cinematic_eval.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace oge {

namespace {

constexpr float kPi = 3.14159265359f;
constexpr float kGravity = 9.81f;

std::string Lower(const std::string& s) {
    std::string r = s;
    for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

bool HasAny(const std::string& low, std::initializer_list<const char*> words) {
    for (const char* w : words) {
        if (low.find(w) != std::string::npos) return true;
    }
    return false;
}

float ClipSeconds(const CharacterAnimClip& c) {
    return static_cast<float>(std::max(c.frameCount - 1, 1)) / std::max(c.fps, 1.0f);
}

size_t RootBoneOf(const CinematicClipSet& set, const CharacterAnimClip& clip) {
    for (size_t b = 0; b < set.boneParents.size() && b < static_cast<size_t>(clip.boneCount); ++b) {
        if (set.boneParents[b] < 0 && !clip.samples.empty() && clip.samples[b].hasTrack) return b;
    }
    return 0;
}

glm::vec2 ClipRootDrift(const CinematicClipSet& set, const CharacterAnimClip& clip) {
    if (clip.frameCount < 2 || clip.samples.empty()) return glm::vec2(0.0f);
    const size_t b = RootBoneOf(set, clip);
    const size_t last = static_cast<size_t>(clip.frameCount - 1) * static_cast<size_t>(clip.boneCount) + b;
    return glm::vec2(clip.samples[last].localPos) - glm::vec2(clip.samples[b].localPos);
}

/// Part of a jump clip between leaving the floor and landing.
void JumpWindow(const CinematicClipSet& set, const CharacterAnimClip& clip, float& outIn, float& outOut) {
    const float dur = ClipSeconds(clip);
    outIn = dur * 0.22f;
    outOut = dur * 0.72f;
    if (clip.frameCount < 8 || clip.samples.empty()) return;
    const size_t b = RootBoneOf(set, clip), n = static_cast<size_t>(clip.boneCount);
    auto z = [&](int f) { return clip.samples[static_cast<size_t>(f) * n + b].localPos.z; };
    int apex = 0;
    for (int f = 1; f < clip.frameCount; ++f) {
        if (z(f) > z(apex)) apex = f;
    }
    if (z(apex) < z(0) + 0.12f) return; // "In Place" clips may not lift the hips
    int takeoff = apex, land = apex;
    while (takeoff > 0 && z(takeoff) > z(0) * 0.97f) --takeoff;
    while (land + 1 < clip.frameCount && z(land) > z(0) * 1.0f) ++land;
    outIn = static_cast<float>(takeoff) / std::max(clip.fps, 1.0f);
    outOut = std::max(static_cast<float>(land) / std::max(clip.fps, 1.0f), outIn + 0.15f);
}

/// Chooses and, if needed, borrows the clips that connect the actions.
class TravelClips {
public:
    TravelClips(Cinematic& cin, const CharacterAsset& ch) : cin_(cin), ch_(ch) {
        for (size_t i = 0; i < cin.clipSet->clips.size(); ++i) {
            const auto& c = cin.clipSet->clips[i];
            if (c.frameCount <= 0 || CinematicActionNumber(c.name) > 0 || IsBorrowed(c.name)) continue;
            const size_t m = static_cast<size_t>(ClassifyTravelClip(c.name));
            if (folder_[m] < 0) folder_[m] = static_cast<int32_t>(i);
        }
    }

    bool FolderHas(CinematicMove m) const { return folder_[static_cast<size_t>(m)] >= 0; }

    int32_t Pick(CinematicMove move) {
        auto folder = [&](std::initializer_list<CinematicMove> order) {
            for (CinematicMove m : order) {
                if (folder_[static_cast<size_t>(m)] >= 0) return folder_[static_cast<size_t>(m)];
            }
            return int32_t{-1};
        };
        using M = CinematicMove;
        using R = CharacterAnimRole;
        int32_t c = -1;
        switch (move) {
        case M::Run:
            c = folder({M::Run});
            if (c < 0) c = Borrow({R::Run});
            break;
        case M::Crouch:
            c = folder({M::Crouch, M::Crawl});
            if (c < 0) c = Borrow({R::CrouchWalk});
            break;
        case M::Crawl:
            c = folder({M::Crawl, M::Crouch});
            if (c < 0) c = Borrow({R::CrouchWalk});
            break;
        case M::Swim:
            c = folder({M::Swim});
            if (c < 0) c = Borrow({R::Swim});
            break;
        case M::Jump:
            c = folder({M::Jump});
            if (c < 0) c = Borrow({R::Jump});
            if (c < 0) c = folder({M::Fall});
            break;
        case M::Fall:
            c = folder({M::Fall, M::Jump});
            if (c < 0) c = Borrow({R::Jump});
            break;
        case M::Climb:
            c = folder({M::Climb, M::Jump});
            if (c < 0) c = Borrow({R::Jump});
            break;
        default:
            break;
        }
        if (c >= 0) return c;
        c = folder({M::Walk, M::None, M::Run, M::Crouch, M::Crawl});
        return c >= 0 ? c : Borrow({R::Walk, R::Run, R::Idle});
    }

private:
    static bool IsBorrowed(const std::string& name) { return name.rfind("Personaje: ", 0) == 0; }

    /// Copies a clip of the character itself into the cinematic (so it keeps working on its own).
    int32_t Borrow(std::initializer_list<CharacterAnimRole> roles) {
        for (CharacterAnimRole role : roles) {
            for (const auto& clip : ch_.animations) {
                if (clip.role != role || clip.frameCount <= 0 || clip.boneCount != static_cast<int32_t>(cin_.clipSet->boneNames.size())) continue;
                const std::string name = "Personaje: " + clip.name;
                for (size_t i = 0; i < cin_.clipSet->clips.size(); ++i) {
                    if (cin_.clipSet->clips[i].name == name) return static_cast<int32_t>(i);
                }
                auto set = std::make_shared<CinematicClipSet>(*cin_.clipSet);
                set->clips.push_back(clip);
                set->clips.back().name = name;
                cin_.clipSet = std::move(set);
                return static_cast<int32_t>(cin_.clipSet->clips.size()) - 1;
            }
        }
        return -1;
    }

    Cinematic& cin_;
    const CharacterAsset& ch_;
    std::array<int32_t, kCinematicMoveCount> folder_{-1, -1, -1, -1, -1, -1, -1, -1, -1};
};

bool IsLeap(CinematicMove m) {
    return m == CinematicMove::Jump || m == CinematicMove::Fall || m == CinematicMove::Climb;
}

struct Leg {
    CinematicMove move = CinematicMove::Walk;
    std::vector<glm::vec3> points;
};

/// Rounds the corners of a path without leaving the corridor it was planned in.
std::vector<glm::vec3> RoundCorners(const std::vector<glm::vec3>& in) {
    if (in.size() < 3) return in;
    std::vector<glm::vec3> out{in.front()};
    for (size_t i = 1; i + 1 < in.size(); ++i) {
        const float la = glm::length(in[i] - in[i - 1]), lb = glm::length(in[i + 1] - in[i]);
        const float r = std::min({0.55f, la * 0.45f, lb * 0.45f});
        if (r < 0.02f) {
            out.push_back(in[i]);
            continue;
        }
        const glm::vec3 a = in[i] + (in[i - 1] - in[i]) * (r / la), b = in[i] + (in[i + 1] - in[i]) * (r / lb);
        for (int k = 0; k <= 4; ++k) {
            const float t = static_cast<float>(k) / 4.0f;
            out.push_back(glm::mix(glm::mix(a, in[i], t), glm::mix(in[i], b, t), t));
        }
    }
    out.push_back(in.back());
    return out;
}

float PathLength(const std::vector<glm::vec3>& p) {
    float l = 0.0f;
    for (size_t i = 1; i < p.size(); ++i) l += glm::length(p[i] - p[i - 1]);
    return l;
}

glm::vec3 PathAt(const std::vector<glm::vec3>& p, float s) {
    for (size_t i = 1; i < p.size(); ++i) {
        const float l = glm::length(p[i] - p[i - 1]);
        if (s <= l) return glm::mix(p[i - 1], p[i], l > 1e-5f ? std::max(s, 0.0f) / l : 1.0f);
        s -= l;
    }
    return p.back();
}

/// Writes the travel between two actions into the cinematic, frame by frame.
class TravelWriter {
public:
    TravelWriter(Cinematic& cin, const CharacterAsset& ch, const CinematicNavMap& nav, float& yaw, float& distance)
        : cin_(cin), ch_(ch), nav_(nav), yaw_(yaw), distance_(distance) {}

    float frame = 1.0f;
    float speed = 0.0f;

    void Ground(const Leg& leg, int32_t clip, float finalYaw, bool last, bool nextIsLeap) {
        const std::vector<glm::vec3> path = RoundCorners(leg.points);
        const float total = PathLength(path);
        const auto& c = cin_.clipSet->clips[static_cast<size_t>(clip)];
        const float cruise = ClipNaturalSpeed(*cin_.clipSet, c, ch_, leg.move);
        const bool swim = (leg.move == CinematicMove::Swim);
        const float facing = FacingOffset(c);
        AddSpan(clip, CinematicSpanTiming::Distance, cruise, cin_.fps * 0.38f);
        const float dt = 1.0f / std::max(cin_.fps, 1.0f);
        const float accel = std::max(cruise * 2.2f, 2.0f);
        float s = 0.0f;
        glm::vec3 pos = path.front();
        float z = cin_.rootKeys.empty() ? pos.z : cin_.rootKeys.back().position.z;
        for (int guard = 0; guard < 200000; ++guard) {
            const float remaining = total - s;
            const glm::vec3 ahead = PathAt(path, std::min(s + std::max(0.35f, speed * 0.28f), total));
            const glm::vec2 dir = glm::vec2(ahead - pos);
            float wanted = (glm::length(dir) > 0.03f) ? std::atan2(dir.x, -dir.y) + facing : lastWanted_;
            lastWanted_ = wanted;
            if (last && remaining < 0.8f) {
                // Start turning towards the next action's direction during the last steps
                const float w = 1.0f - std::max(remaining, 0.0f) / 0.8f;
                wanted += WrapPi(finalYaw - wanted) * w * w;
            }
            const float err = WrapPi(wanted - yaw_);
            const float turn = Turn(err, dt);
            // Slow down to turn, to stop, and to not cut the corner
            const float aim = cruise * std::clamp(0.12f + 0.88f * (std::cos(err) * 1.15f), 0.12f, 1.0f);
            const float braking = (last && !nextIsLeap) ? std::sqrt(2.0f * accel * std::max(remaining, 0.0f)) + 0.12f : cruise;
            const float target = std::min(aim, braking);
            speed += std::clamp(target - speed, -accel * 1.6f * dt, accel * dt);
            const float step = std::min(speed * dt, std::max(remaining, 0.0f));
            s += step;
            distance_ += step + std::abs(turn) * 0.16f; // Turning on the spot also moves the feet
            pos = PathAt(path, s);
            // Follow the real floor, gliding over the steps of a staircase
            float floorZ = pos.z;
            if (!swim) nav_.GroundAt(pos, 0.6f, 0.8f, floorZ);
            z += (floorZ - z) * std::clamp(dt * (swim ? 5.0f : 11.0f), 0.0f, 1.0f);
            frame += 1.0f;
            Key(glm::vec3(glm::vec2(pos), z));
            if (remaining - step <= 1e-3f) break;
        }
        if (last) {
            // Finish the turn on the spot before the action begins
            for (int guard = 0; guard < 120 && std::abs(WrapPi(finalYaw - yaw_)) > 0.30f; ++guard) {
                const float turn = Turn(WrapPi(finalYaw - yaw_), dt);
                distance_ += std::abs(turn) * 0.28f;
                frame += 1.0f;
                Key(glm::vec3(glm::vec2(pos), z));
            }
        }
    }

    void Leap(const glm::vec3& from, const glm::vec3& to, CinematicMove move, int32_t clip) {
        const auto& set = *cin_.clipSet;
        const auto& c = set.clips[static_cast<size_t>(clip)];
        const float dz = to.z - from.z;
        const glm::vec2 flat = glm::vec2(to - from);
        const float dist = glm::length(flat);
        const float wanted = (dist > 0.03f) ? std::atan2(flat.x, -flat.y) : yaw_;
        const bool climbing = (move == CinematicMove::Climb) && ClassifyTravelClip(c.name) == CinematicMove::Climb;
        const float rise = (dz > 0.0f) ? dz + 0.28f : ((move == CinematicMove::Fall) ? 0.06f : 0.38f);
        const float up = std::sqrt(2.0f * rise / kGravity), down = std::sqrt(2.0f * std::max(rise - dz, 0.01f) / kGravity);
        const float seconds = climbing ? std::max(dz / 0.85f, 0.8f) + 0.5f : std::max(up + down, dist / 4.5f);
        const float dt = 1.0f / std::max(cin_.fps, 1.0f);
        if (climbing) {
            AddSpan(clip, CinematicSpanTiming::Distance, 0.85f, cin_.fps * 0.25f);
        } else {
            AddSpan(clip, CinematicSpanTiming::Stretch, 1.0f, cin_.fps * 0.14f);
            JumpWindow(set, c, cin_.spans.back().clipIn, cin_.spans.back().clipOut);
        }
        const int frames = std::max(2, static_cast<int>(std::lround(seconds / dt)));
        const float startFrame = frame;
        for (int i = 1; i <= frames; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(frames);
            glm::vec3 p;
            if (climbing) {
                const float edge = 0.86f; // Straight up, then over the edge
                const float over = std::clamp((u - edge) / (1.0f - edge), 0.0f, 1.0f);
                p = glm::vec3(glm::mix(glm::vec2(from), glm::vec2(to), over), from.z + dz * std::min(u / edge, 1.0f));
                distance_ += std::abs(dz) / static_cast<float>(frames);
            } else {
                // Ballistic arc through both ends
                const float t = u * (up + down);
                p = glm::vec3(glm::mix(glm::vec2(from), glm::vec2(to), u), from.z + kGravity * up * t - 0.5f * kGravity * t * t);
                if (i == frames) p.z = to.z;
                distance_ += dist / static_cast<float>(frames);
            }
            Turn(WrapPi(wanted - yaw_) * 1.5f, dt);
            frame = startFrame + static_cast<float>(i);
            Key(p);
        }
        cin_.spans.back().endFrame = frame;
        speed = climbing ? 0.0f : std::min(dist / seconds, 3.0f) * 0.6f;
    }

private:
    float Turn(float err, float dt) {
        // Turns accelerate and settle like a person, never faster than ~270 degrees per second
        const float target = std::clamp(err * 6.5f, -4.7f, 4.7f);
        turnRate_ += std::clamp(target - turnRate_, -26.0f * dt, 26.0f * dt);
        float d = turnRate_ * dt;
        if (std::abs(d) > std::abs(err)) d = err;
        yaw_ += d;
        return d;
    }

    void Key(const glm::vec3& p) { cin_.rootKeys.push_back({frame, p, yaw_, distance_}); }

    void AddSpan(int32_t clip, CinematicSpanTiming timing, float mps, float blend) {
        if (!cin_.spans.empty()) cin_.spans.back().endFrame = frame;
        CinematicSpan s;
        s.clip = clip;
        s.timing = timing;
        s.startFrame = frame;
        s.endFrame = frame;
        s.blendFrames = blend;
        s.metersPerSecond = mps;
        s.distanceOffset = distance_;
        cin_.spans.push_back(s);
    }

    /// Clips that travel backwards or sideways keep doing so: the body faces accordingly.
    float FacingOffset(const CharacterAnimClip& c) const {
        const glm::vec2 d = ClipRootDrift(*cin_.clipSet, c);
        if (glm::length(d) > 0.4f) return -std::atan2(d.x, -d.y);
        const std::string low = Lower(c.name);
        return HasAny(low, {"backward", "walk back", "walking back", "run back", "running back", "hacia atras"}) ? kPi : 0.0f;
    }

    Cinematic& cin_;
    const CharacterAsset& ch_;
    const CinematicNavMap& nav_;
    float& yaw_;
    float& distance_;
    float turnRate_ = 0.0f;
    float lastWanted_ = 0.0f;
};

} // namespace

const char* CinematicMoveLabel(CinematicMove move) {
    switch (move) {
    case CinematicMove::Walk: return "Caminar";
    case CinematicMove::Run: return "Correr";
    case CinematicMove::Crouch: return "Agachado";
    case CinematicMove::Crawl: return "Gatear";
    case CinematicMove::Swim: return "Nadar";
    case CinematicMove::Jump: return "Saltar";
    case CinematicMove::Climb: return "Escalar";
    case CinematicMove::Fall: return "Caer";
    case CinematicMove::None: break;
    }
    return "Moverse";
}

int CinematicActionNumber(const std::string& name) {
    size_t i = 0;
    int n = 0;
    while (i < name.size() && i < 4 && std::isdigit(static_cast<unsigned char>(name[i]))) n = n * 10 + (name[i++] - '0');
    return (i > 0 && i < name.size() && (name[i] == '_' || name[i] == '-' || name[i] == ' ' || name[i] == '.')) ? n : 0;
}

std::string CinematicClipLabel(const std::string& name) {
    if (CinematicActionNumber(name) == 0) return name;
    size_t i = 0;
    while (i < name.size() && std::isdigit(static_cast<unsigned char>(name[i]))) ++i;
    while (i < name.size() && (name[i] == '_' || name[i] == '-' || name[i] == ' ' || name[i] == '.')) ++i;
    return i < name.size() ? name.substr(i) : name;
}

CinematicMove ClassifyTravelClip(const std::string& clipName) {
    const std::string n = Lower(clipName);
    // Order matters: "Crouched Walking" is a crouch, "Running Jump" is a jump
    if (HasAny(n, {"swim", "nadar", "nado", "treading", "dive", "bucear"})) return CinematicMove::Swim;
    if (HasAny(n, {"climb", "ladder", "escal", "trepar"})) return CinematicMove::Climb;
    if (HasAny(n, {"crawl", "prone", "gate", "arrastr"})) return CinematicMove::Crawl;
    if (HasAny(n, {"crouch", "sneak", "agach", "sigil", "stealth"})) return CinematicMove::Crouch;
    if (HasAny(n, {"jump", "salt", "leap", "hop", "vault"})) return CinematicMove::Jump;
    if (HasAny(n, {"fall", "caer", "caida"})) return CinematicMove::Fall;
    if (HasAny(n, {"run", "jog", "sprint", "corr", "trot"})) return CinematicMove::Run;
    if (HasAny(n, {"walk", "camin", "andar", "strut", "stroll", "march", "step"})) return CinematicMove::Walk;
    return CinematicMove::None;
}

float ClipNaturalSpeed(const CinematicClipSet& set, const CharacterAnimClip& clip, const CharacterAsset& ch, CinematicMove move) {
    float fallback = 1.4f;
    float lo = 0.5f, hi = 2.6f;
    switch (move) {
    case CinematicMove::Run: fallback = 4.2f; lo = 2.0f; hi = 7.5f; break;
    case CinematicMove::Crouch: fallback = 1.0f; lo = 0.4f; hi = 2.2f; break;
    case CinematicMove::Crawl: fallback = 0.6f; lo = 0.25f; hi = 1.4f; break;
    case CinematicMove::Swim: fallback = 1.3f; lo = 0.5f; hi = 2.5f; break;
    default: break;
    }
    if (ClassifyTravelClip(clip.name) == CinematicMove::Run) {
        fallback = 4.2f;
        hi = 7.5f;
    }
    const float seconds = ClipSeconds(clip);
    const float drift = glm::length(ClipRootDrift(set, clip));
    if (drift > 0.4f) return std::clamp(drift / seconds, lo, hi);
    // "In Place" clip: the foot that carries the weight slides back exactly at walking speed
    const auto& sb = ch.semanticBones;
    if (move == CinematicMove::Swim || move == CinematicMove::Crawl || sb.leftFoot < 0 || sb.rightFoot < 0 ||
        clip.boneCount != static_cast<int32_t>(ch.bones.size()) || clip.frameCount < 6) {
        return fallback;
    }
    AlsAnimator animator;
    std::vector<AlsAnimator::BoneLocalPose> pose;
    std::vector<glm::mat4> mats;
    std::vector<std::array<glm::vec3, 2>> feet;
    for (int f = 0; f < clip.frameCount; ++f) {
        animator.SamplePose(ch, clip, static_cast<float>(f) / std::max(clip.fps, 1.0f), false, pose);
        AlsAnimator::PoseBoneMatrices(ch, pose, mats);
        feet.push_back({glm::vec3(mats[static_cast<size_t>(sb.leftFoot)][3]), glm::vec3(mats[static_cast<size_t>(sb.rightFoot)][3])});
    }
    std::vector<float> speeds;
    for (size_t f = 1; f < feet.size(); ++f) {
        const size_t low = (feet[f][0].z < feet[f][1].z) ? 0 : 1;
        speeds.push_back(glm::length(glm::vec2(feet[f][low] - feet[f - 1][low])) * clip.fps);
    }
    std::nth_element(speeds.begin(), speeds.begin() + static_cast<std::ptrdiff_t>(speeds.size() / 2), speeds.end());
    const float v = speeds[speeds.size() / 2];
    return (v < lo * 0.6f) ? fallback : std::clamp(v, lo, hi);
}

void PlanCinematic(Cinematic& cin, const Scene& scene, const CharacterAsset& ch, CinematicNavMap& nav) {
    cin.spans.clear();
    cin.rootKeys.clear();
    ++cin.revision;
    if (cin.mode != CinematicMode::SemiAuto || !cin.clipSet || cin.actions.empty()) return;

    glm::vec3 lo(1e9f), hi(-1e9f);
    size_t timed = 0;
    for (const auto& a : cin.actions) {
        if (a.durationFrames <= 0.0f) break;
        lo = glm::min(lo, a.position);
        hi = glm::max(hi, a.position);
        ++timed;
    }
    if (timed == 0) return;
    if (timed > 1 && !nav.Covers(lo - glm::vec3(3.0f), hi + glm::vec3(3.0f))) {
        nav.Build(scene, lo - glm::vec3(16.0f), hi + glm::vec3(16.0f), std::clamp(ch.heightMeters, 0.8f, 3.0f));
    }

    TravelClips clips(cin, ch);
    CinematicNavMap::Abilities who;
    who.height = std::clamp(ch.heightMeters, 0.8f, 3.0f) * 0.96f;
    who.stepUp = std::max(ch.stepUpHeight, 0.3f) + 0.03f;
    who.canClimb = clips.FolderHas(CinematicMove::Climb);

    float frame = 1.0f, yaw = cin.actions.front().yaw, distance = 0.0f;
    for (size_t i = 0; i < timed; ++i) {
        CinematicAction& a = cin.actions[i];
        a.travelStartFrame = frame;
        a.travelSummary.clear();
        a.travelBlocked = false;
        if (i > 0) {
            const CinematicAction& prev = cin.actions[i - 1];
            const float direct = glm::length(a.position - prev.position);
            if (direct > 0.3f) {
                std::vector<CinematicNavMap::PathPoint> path;
                a.travelBlocked = !nav.FindPath(prev.position, a.position, who, path);
                std::vector<Leg> legs;
                if (a.travelBlocked) {
                    legs.push_back({CinematicMove::Walk, {prev.position, a.position}});
                } else {
                    // The grid points next to both actions are replaced by the exact placements
                    glm::vec3 at = prev.position;
                    for (size_t k = 1; k < path.size(); ++k) {
                        const bool lastPoint = (k + 1 == path.size());
                        const glm::vec3 p = (lastPoint && !IsLeap(path[k].move)) ? a.position : path[k].position;
                        if (IsLeap(path[k].move)) {
                            // Leaps start and land exactly on their edges
                            const glm::vec3 edge = path[k - 1].position;
                            if (glm::length(edge - at) > 0.02f) legs.push_back({CinematicMove::Walk, {at, edge}});
                            legs.push_back({path[k].move, {edge, path[k].position}});
                        } else if (legs.empty() || legs.back().move != path[k].move) {
                            legs.push_back({path[k].move, {at, p}});
                        } else {
                            legs.back().points.push_back(p);
                        }
                        at = p;
                    }
                    if (legs.empty() || glm::length(at - a.position) > 0.05f) legs.push_back({CinematicMove::Walk, {at, a.position}});
                }
                float ground = 0.0f;
                for (const Leg& l : legs) {
                    if (l.move == CinematicMove::Walk) ground += PathLength(l.points);
                }
                const bool run = clips.FolderHas(CinematicMove::Run) &&
                                 (ground > 9.0f || (!clips.FolderHas(CinematicMove::Walk) && !clips.FolderHas(CinematicMove::None)));
                TravelWriter writer(cin, ch, nav, yaw, distance);
                writer.frame = frame;
                std::vector<std::pair<CinematicMove, float>> summary;
                for (size_t l = 0; l < legs.size(); ++l) {
                    Leg& leg = legs[l];
                    if (leg.move == CinematicMove::Walk && run) leg.move = CinematicMove::Run;
                    int32_t clip = clips.Pick(leg.move);
                    const bool userClip = a.travelClip >= 0 && static_cast<size_t>(a.travelClip) < cin.clipSet->clips.size();
                    if (userClip && !IsLeap(leg.move)) clip = a.travelClip;
                    const float len = PathLength(leg.points);
                    if (!summary.empty() && summary.back().first == leg.move) summary.back().second += len;
                    else summary.emplace_back(leg.move, len);
                    if (clip < 0) continue;
                    if (IsLeap(leg.move)) {
                        writer.Leap(leg.points.front(), leg.points.back(), leg.move, clip);
                    } else {
                        writer.Ground(leg, clip, a.yaw, l + 1 == legs.size(), l + 1 < legs.size());
                    }
                }
                frame = writer.frame;
                for (const auto& [move, len] : summary) {
                    char text[64];
                    std::snprintf(text, sizeof(text), "%s%s %.1f m", a.travelSummary.empty() ? "" : " + ", CinematicMoveLabel(move), len);
                    a.travelSummary += text;
                }
            } else {
                a.travelSummary = "Sin desplazamiento";
            }
        }
        // The action itself: settles onto the exact placement while it fades in
        const float blend = (i == 0) ? 0.0f : cin.fps * 0.55f;
        a.startFrame = frame;
        const float endFrame = frame + std::max(a.durationFrames, 1.0f);
        if (!cin.spans.empty()) cin.spans.back().endFrame = frame;
        CinematicSpan s;
        s.clip = a.clip;
        s.startFrame = frame;
        s.endFrame = endFrame;
        s.blendFrames = std::min(blend, std::max(a.durationFrames, 1.0f));
        cin.spans.push_back(s);
        const float endYaw = yaw + WrapPi(a.yaw - yaw);
        if (i > 0) {
            const glm::vec3 p0 = cin.rootKeys.back().position;
            const float y0 = yaw;
            // Big turns on the spot take as long as a person needs (never longer than the action)
            const float turnFrames = std::abs(endYaw - y0) / 3.0f * cin.fps * 1.5f;
            const int steps = std::max(1, static_cast<int>(std::min(std::max(s.blendFrames, turnFrames), std::max(a.durationFrames, 1.0f))));
            for (int k = 1; k <= steps; ++k) {
                const float u = static_cast<float>(k) / static_cast<float>(steps);
                const float e = u * u * (3.0f - 2.0f * u);
                cin.rootKeys.push_back({frame + static_cast<float>(k), glm::mix(p0, a.position, e), glm::mix(y0, endYaw, e), distance});
            }
        } else {
            cin.rootKeys.push_back({frame, a.position, a.yaw, 0.0f});
        }
        yaw = endYaw;
        if (endFrame > cin.rootKeys.back().frame) cin.rootKeys.push_back({endFrame, a.position, yaw, distance});
        frame = endFrame;
    }
    cin.lengthFrames = std::max(frame, 2.0f);
}

} // namespace oge
