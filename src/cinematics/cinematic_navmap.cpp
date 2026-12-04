#include "cinematics/cinematic_planner.hpp"
#include "procgen/asset_kit.hpp"
#include "procgen/terrain_world.hpp"

#include "animation/scene_evaluator.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <queue>

namespace oge {

namespace {

constexpr float kInf = 1e9f;
constexpr int kDirX[8] = {1, 0, -1, 0, 1, -1, -1, 1};
constexpr int kDirY[8] = {0, 1, 0, -1, 1, 1, -1, -1};

bool IsSolidForCinematics(const SceneObject& o) {
    switch (o.shape) {
    case ShapeType::Curve:
    case ShapeType::Empty:
    case ShapeType::Trigger:
    case ShapeType::Light:
    case ShapeType::Audio:
    case ShapeType::Fluid:
    case ShapeType::GodRay:
    case ShapeType::Character:
    case ShapeType::Npc:
        return false;
    default:
        break;
    }
    return o.pegoType != PegoPhysicsType::WaterVolume && !o.zego.enabled;
}

/// Keeps the part of a convex polygon with sign * p[axis] <= sign * limit.
void ClipPolygon(std::vector<glm::vec3>& poly, int axis, float limit, float sign, std::vector<glm::vec3>& tmp) {
    tmp.clear();
    for (size_t i = 0; i < poly.size(); ++i) {
        const glm::vec3& a = poly[i];
        const glm::vec3& b = poly[(i + 1) % poly.size()];
        const float da = sign * (limit - a[axis]);
        const float db = sign * (limit - b[axis]);
        if (da >= 0.0f) tmp.push_back(a);
        if ((da > 0.0f && db < 0.0f) || (da < 0.0f && db > 0.0f)) tmp.push_back(a + (b - a) * (da / (da - db)));
    }
    poly.swap(tmp);
}

/// Height of the triangle at (x, y); false when the point is outside it.
bool TriangleHeight(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec2& p, float& z) {
    const glm::vec2 v0 = glm::vec2(b) - glm::vec2(a), v1 = glm::vec2(c) - glm::vec2(a), v2 = p - glm::vec2(a);
    const float den = v0.x * v1.y - v1.x * v0.y;
    if (std::abs(den) < 1e-9f) return false;
    const float v = (v2.x * v1.y - v1.x * v2.y) / den;
    const float w = (v0.x * v2.y - v2.x * v0.y) / den;
    if (v < -1e-3f || w < -1e-3f || v + w > 1.001f) return false;
    z = a.z + v * (b.z - a.z) + w * (c.z - a.z);
    return true;
}

} // namespace

void CinematicNavMap::Clear() {
    nx_ = ny_ = 0;
    tris_.clear();
    cellTris_.clear();
    solids_.clear();
    nodeStart_.clear();
    nodes_.clear();
    waters_.clear();
}

glm::vec2 CinematicNavMap::CellCenter(uint32_t cell) const {
    const int x = static_cast<int>(cell) % nx_, y = static_cast<int>(cell) / nx_;
    return glm::vec2(min_) + (glm::vec2(x, y) + 0.5f) * cell_;
}

bool CinematicNavMap::Covers(const glm::vec3& lo, const glm::vec3& hi) const {
    return nx_ > 0 && lo.x >= min_.x && lo.y >= min_.y && hi.x <= max_.x && hi.y <= max_.y;
}

float CinematicNavMap::WaterSurface(const glm::vec3& p) const {
    float best = -kInf;
    for (const Water& w : waters_) {
        // Below the surface and above the bottom of the volume
        const glm::vec3 probe(p.x, p.y, std::clamp(p.z + 0.1f, w.center.z - w.half.z, w.surfaceZ - 0.02f));
        const glm::vec3 l = w.invRotation * (probe - w.center);
        if (std::abs(l.x) <= w.half.x && std::abs(l.y) <= w.half.y && std::abs(l.z) <= w.half.z + 0.05f && p.z < w.surfaceZ) {
            best = std::max(best, w.surfaceZ);
        }
    }
    return best;
}

void CinematicNavMap::Build(const Scene& scene, const glm::vec3& boundsMin, const glm::vec3& boundsMax, float characterHeight) {
    Clear();
    min_ = boundsMin;
    max_ = boundsMax;
    const float extent = std::max(max_.x - min_.x, max_.y - min_.y);
    cell_ = std::max(0.2f, extent / 420.0f);
    nx_ = std::max(1, static_cast<int>(std::ceil((max_.x - min_.x) / cell_)));
    ny_ = std::max(1, static_cast<int>(std::ceil((max_.y - min_.y) / cell_)));
    max_.x = min_.x + static_cast<float>(nx_) * cell_;
    max_.y = min_.y + static_cast<float>(ny_) * cell_;
    swimDepth_ = std::clamp(characterHeight * 0.68f, 1.02f, 1.48f);
    const size_t cells = static_cast<size_t>(nx_) * static_cast<size_t>(ny_);
    struct Span {
        float lo, hi;
        bool walk;
    };
    std::vector<std::vector<Span>> spans(cells);
    cellTris_.resize(cells);

    auto addTriangles = [&](const std::vector<glm::vec3>& local, bool closed) {
        std::vector<std::pair<uint32_t, Span>> fill;
        std::vector<glm::vec3> row, poly, tmp;
        for (size_t i = 0; i + 2 < local.size(); i += 3) {
            const Triangle t{local[i], local[i + 1], local[i + 2]};
            const glm::vec3 lo = glm::min(t.a, glm::min(t.b, t.c)), hi = glm::max(t.a, glm::max(t.b, t.c));
            if (hi.x < min_.x || hi.y < min_.y || lo.x > max_.x || lo.y > max_.y) continue;
            const glm::vec3 n = glm::cross(t.b - t.a, t.c - t.a);
            const float nl = glm::length(n);
            const float up = (nl > 1e-12f) ? n.z / nl : 0.0f;
            // Mesh normals may be flipped by accident in Blender: both sides count as floor
            const bool walk = (closed ? up : std::abs(up)) > 0.64f; // Up to 50 degrees
            const uint32_t triId = static_cast<uint32_t>(tris_.size());
            tris_.push_back(t);
            const int y0 = std::clamp(static_cast<int>(std::floor((lo.y - min_.y) / cell_)), 0, ny_ - 1);
            const int y1 = std::clamp(static_cast<int>(std::floor((hi.y - min_.y) / cell_)), 0, ny_ - 1);
            for (int y = y0; y <= y1; ++y) {
                row = {t.a, t.b, t.c};
                ClipPolygon(row, 1, min_.y + static_cast<float>(y) * cell_, -1.0f, tmp);
                ClipPolygon(row, 1, min_.y + static_cast<float>(y + 1) * cell_, 1.0f, tmp);
                if (row.empty()) continue;
                float rx0 = kInf, rx1 = -kInf;
                for (const auto& p : row) {
                    rx0 = std::min(rx0, p.x);
                    rx1 = std::max(rx1, p.x);
                }
                if (rx1 < min_.x || rx0 > max_.x) continue;
                const int x0 = std::clamp(static_cast<int>(std::floor((rx0 - min_.x) / cell_)), 0, nx_ - 1);
                const int x1 = std::clamp(static_cast<int>(std::floor((rx1 - min_.x) / cell_)), 0, nx_ - 1);
                for (int x = x0; x <= x1; ++x) {
                    poly = row;
                    ClipPolygon(poly, 0, min_.x + static_cast<float>(x) * cell_, -1.0f, tmp);
                    ClipPolygon(poly, 0, min_.x + static_cast<float>(x + 1) * cell_, 1.0f, tmp);
                    if (poly.empty()) continue;
                    Span s{kInf, -kInf, walk};
                    for (const auto& p : poly) {
                        s.lo = std::min(s.lo, p.z);
                        s.hi = std::max(s.hi, p.z);
                    }
                    const uint32_t c = static_cast<uint32_t>(y * nx_ + x);
                    if (walk) cellTris_[c].push_back(triId);
                    if (closed) fill.emplace_back(c, s);
                    else spans[c].push_back(s);
                }
            }
        }
        if (closed) {
            std::sort(fill.begin(), fill.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (size_t i = 0; i < fill.size();) {
                Span merged = fill[i].second;
                size_t j = i + 1;
                for (; j < fill.size() && fill[j].first == fill[i].first; ++j) {
                    const Span& s = fill[j].second;
                    if (s.hi > merged.hi + 0.01f) merged.walk = s.walk;
                    else if (s.hi > merged.hi - 0.01f) merged.walk = merged.walk || s.walk;
                    merged.lo = std::min(merged.lo, s.lo);
                    merged.hi = std::max(merged.hi, s.hi);
                }
                spans[fill[i].first].push_back(merged);
                i = j;
            }
        }
    };

    for (const auto& obj : scene.objects) {
        if (obj.pegoType == PegoPhysicsType::WaterVolume ||
            (obj.shape == ShapeType::Trigger && obj.trigger.action == TriggerActionType::WaterSwimVolume)) {
            Water w;
            w.center = obj.position;
            w.invRotation = glm::inverse(glm::normalize(obj.rotation));
            w.half = glm::abs(obj.halfExtents * obj.scale);
            const glm::mat3 r = glm::mat3_cast(glm::normalize(obj.rotation));
            w.surfaceZ = obj.position.z + std::abs(r[0].z) * w.half.x + std::abs(r[1].z) * w.half.y + std::abs(r[2].z) * w.half.z;
            waters_.push_back(w);
            continue;
        }
        if (!IsSolidForCinematics(obj)) continue;
        std::vector<MeshVertex> local;
        BuildObjectLocalTriangles(scene, obj, local);
        const glm::quat q = glm::normalize(obj.rotation);
        const bool closed = (obj.shape != ShapeType::Mesh); // Primitives are solid inside
        std::vector<glm::vec3> world;
        world.reserve(local.size());
        for (const auto& v : local) world.push_back(obj.position + q * (obj.scale * v.position));
        addTriangles(world, closed);
    }

    if (scene.terrainWorld) {
        TerrainWorld& tw = *scene.terrainWorld;
        std::vector<glm::vec3> ground;
        tw.CollectTriangles(glm::vec2(min_), glm::vec2(max_), ground);
        addTriangles(ground, false);
        auto chunk = [](float v) { return static_cast<int>(std::floor(v / kTerrainChunk)); };
        for (int cy = chunk(min_.y); cy <= chunk(max_.y); ++cy) {
            for (int cx = chunk(min_.x); cx <= chunk(max_.x); ++cx) {
                for (const auto& b : tw.Chunk(cx, cy, true)->swimBoxes) {
                    waters_.push_back({(b.lo + b.hi) * 0.5f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), (b.hi - b.lo) * 0.5f, b.hi.z});
                }
                const auto objects = tw.ChunkObjects(cx, cy, true);
                for (const auto& b : objects->bridges) {
                    const glm::vec2 d = glm::normalize(glm::vec2(b.b - b.a));
                    const glm::vec3 side(glm::vec2(-d.y, d.x) * (b.width * 0.5f), 0.0f);
                    addTriangles({b.a - side, b.b - side, b.b + side, b.a - side, b.b + side, b.a + side}, false);
                }
                for (const auto& g : objects->groups) { // Trunks and rocks are walked around
                    const TerrainAssetMesh& m = tw.Kit().plants.Get(g.asset, g.variant);
                    if (m.trunkRadius <= 0.0f && m.hull.empty()) continue;
                    for (const auto& it : g.items) {
                        const float r = (m.trunkRadius > 0.0f ? m.trunkRadius : m.radius) * it.scale;
                        const float h = (m.trunkRadius > 0.0f ? m.trunkHeight : m.height) * it.scale;
                        const glm::ivec2 c0 = glm::ivec2(glm::floor((glm::vec2(it.pos) - r - glm::vec2(min_)) / cell_));
                        const glm::ivec2 c1 = glm::ivec2(glm::floor((glm::vec2(it.pos) + r - glm::vec2(min_)) / cell_));
                        for (int y = std::max(c0.y, 0); y <= std::min(c1.y, ny_ - 1); ++y) {
                            for (int x = std::max(c0.x, 0); x <= std::min(c1.x, nx_ - 1); ++x) {
                                spans[static_cast<size_t>(y * nx_ + x)].push_back({it.pos.z - 0.6f, it.pos.z + h, false});
                            }
                        }
                    }
                }
            }
        }
    }

    solids_.resize(cells);
    nodeStart_.assign(cells + 1, 0);
    for (size_t c = 0; c < cells; ++c) {
        nodeStart_[c] = static_cast<uint32_t>(nodes_.size());
        auto& sp = spans[c];
        std::sort(sp.begin(), sp.end(), [](const Span& a, const Span& b) { return a.lo < b.lo; });
        std::vector<Span> merged;
        for (const Span& s : sp) {
            if (!merged.empty() && s.lo <= merged.back().hi + 0.05f) {
                Span& m = merged.back();
                if (s.hi > m.hi + 0.02f) m.walk = s.walk;
                else if (s.hi > m.hi - 0.02f) m.walk = m.walk || s.walk;
                m.hi = std::max(m.hi, s.hi);
            } else {
                merged.push_back(s);
            }
        }
        for (size_t i = 0; i < merged.size(); ++i) {
            solids_[c].emplace_back(merged[i].lo, merged[i].hi);
            if (!merged[i].walk) continue;
            Node n;
            n.cell = static_cast<uint32_t>(c);
            n.z = merged[i].hi;
            // Exact height at the middle of the cell (a slope's cell top is a little higher)
            const glm::vec2 mid = CellCenter(n.cell);
            float best = -kInf;
            for (uint32_t ti : cellTris_[c]) {
                float z = 0.0f;
                if (TriangleHeight(tris_[ti].a, tris_[ti].b, tris_[ti].c, mid, z) && z <= n.z + 0.01f && z > n.z - 0.45f) best = std::max(best, z);
            }
            if (best > -kInf) n.z = best;
            n.clearance = (i + 1 < merged.size()) ? merged[i + 1].lo - n.z : 99.0f;
            if (n.clearance < 0.6f) continue;
            const float surf = WaterSurface(glm::vec3(mid, n.z));
            if (surf - n.z > swimDepth_) {
                n.swim = true;
                n.clearance = std::max(n.clearance - (surf - swimDepth_ - n.z), 0.0f);
                n.z = surf - swimDepth_;
            }
            nodes_.push_back(n);
        }
    }
    nodeStart_[cells] = static_cast<uint32_t>(nodes_.size());

    // Keep a body's width away from walls and edges when there is room
    for (Node& n : nodes_) {
        const int x = static_cast<int>(n.cell) % nx_, y = static_cast<int>(n.cell) / nx_;
        for (int ring = 1; ring <= 2 && n.wallPenalty == 0.0f; ++ring) {
            for (int d = 0; d < 8; ++d) {
                const int ax = x + kDirX[d] * ring, ay = y + kDirY[d] * ring;
                if (ax < 0 || ay < 0 || ax >= nx_ || ay >= ny_) continue;
                const size_t c = static_cast<size_t>(ay * nx_ + ax);
                bool ok = false;
                for (uint32_t i = nodeStart_[c]; i < nodeStart_[c + 1] && !ok; ++i) {
                    ok = std::abs(nodes_[i].z - n.z) <= 0.45f * static_cast<float>(ring) && nodes_[i].clearance > 0.9f;
                }
                if (!ok) {
                    n.wallPenalty = (ring == 1) ? 3.0f : 1.2f;
                    break;
                }
            }
        }
    }
}

int CinematicNavMap::FindNode(const glm::vec3& p, float radius) const {
    if (nx_ == 0) return -1;
    const int r = static_cast<int>(std::ceil(radius / cell_));
    const int cx = static_cast<int>(std::floor((p.x - min_.x) / cell_)), cy = static_cast<int>(std::floor((p.y - min_.y) / cell_));
    int best = -1;
    float bestScore = kInf;
    for (int y = std::max(cy - r, 0); y <= std::min(cy + r, ny_ - 1); ++y) {
        for (int x = std::max(cx - r, 0); x <= std::min(cx + r, nx_ - 1); ++x) {
            const size_t c = static_cast<size_t>(y * nx_ + x);
            for (uint32_t i = nodeStart_[c]; i < nodeStart_[c + 1]; ++i) {
                const float dz = std::abs(nodes_[i].z - p.z);
                const float dxy = glm::length(CellCenter(static_cast<uint32_t>(c)) - glm::vec2(p));
                if (dz > (nodes_[i].swim ? 2.5f : 1.4f) || dxy > radius + cell_) continue;
                const float score = dxy + dz * 1.5f + (nodes_[i].clearance < 1.2f ? 0.6f : 0.0f);
                if (score < bestScore) {
                    bestScore = score;
                    best = static_cast<int>(i);
                }
            }
        }
    }
    return best;
}

bool CinematicNavMap::GroundAt(const glm::vec3& p, float up, float down, float& outZ) const {
    const int x = static_cast<int>(std::floor((p.x - min_.x) / cell_)), y = static_cast<int>(std::floor((p.y - min_.y) / cell_));
    if (nx_ == 0 || x < 0 || y < 0 || x >= nx_ || y >= ny_) return false;
    float best = -kInf;
    for (uint32_t ti : cellTris_[static_cast<size_t>(y * nx_ + x)]) {
        float z = 0.0f;
        if (TriangleHeight(tris_[ti].a, tris_[ti].b, tris_[ti].c, glm::vec2(p), z) && z <= p.z + up && z >= p.z - down) best = std::max(best, z);
    }
    if (best <= -kInf) return false;
    const float surf = WaterSurface(glm::vec3(p.x, p.y, best));
    outZ = (surf - best > swimDepth_) ? surf - swimDepth_ : best;
    return true;
}

bool CinematicNavMap::WalkLine(int from, int to, const Abilities& who) const {
    const Node& a = nodes_[static_cast<size_t>(from)];
    const Node& b = nodes_[static_cast<size_t>(to)];
    const glm::vec2 pa = CellCenter(a.cell), pb = CellCenter(b.cell);
    const float len = glm::length(pb - pa);
    const int steps = std::max(1, static_cast<int>(std::ceil(len / (cell_ * 0.5f))));
    float z = a.z;
    const float allowed = std::max(1.2f, std::min(a.wallPenalty, b.wallPenalty));
    for (int i = 1; i <= steps; ++i) {
        const glm::vec2 p = glm::mix(pa, pb, static_cast<float>(i) / static_cast<float>(steps));
        const int x = std::clamp(static_cast<int>((p.x - min_.x) / cell_), 0, nx_ - 1);
        const int y = std::clamp(static_cast<int>((p.y - min_.y) / cell_), 0, ny_ - 1);
        const size_t c = static_cast<size_t>(y * nx_ + x);
        bool ok = false;
        for (uint32_t k = nodeStart_[c]; k < nodeStart_[c + 1]; ++k) {
            const Node& n = nodes_[k];
            if (std::abs(n.z - z) > who.stepUp || n.swim != a.swim || (n.clearance < who.height) != (a.clearance < who.height)) continue;
            if (n.wallPenalty > allowed && len > cell_ * 1.6f) continue;
            z = n.z;
            ok = true;
            break;
        }
        if (!ok) return false;
    }
    return std::abs(z - b.z) < 0.05f;
}

bool CinematicNavMap::FindPath(const glm::vec3& from, const glm::vec3& to, const Abilities& who, std::vector<PathPoint>& outPath) const {
    outPath.clear();
    const int start = FindNode(from, 1.3f), goal = FindNode(to, 1.3f);
    if (start < 0 || goal < 0) return false;
    struct Came {
        float g = kInf;
        int prev = -1;
        CinematicMove move = CinematicMove::Walk;
        bool closed = false;
    };
    std::vector<Came> came(nodes_.size());
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    const glm::vec2 goalXY = CellCenter(nodes_[static_cast<size_t>(goal)].cell);
    auto heuristic = [&](int n) { return glm::length(CellCenter(nodes_[static_cast<size_t>(n)].cell) - goalXY); };
    came[static_cast<size_t>(start)].g = 0.0f;
    open.emplace(heuristic(start), start);
    auto relax = [&](int cur, int next, float cost, CinematicMove move) {
        Came& c = came[static_cast<size_t>(next)];
        const float g = came[static_cast<size_t>(cur)].g + cost;
        if (c.closed || g >= c.g) return;
        c.g = g;
        c.prev = cur;
        c.move = move;
        open.emplace(g + heuristic(next), next);
    };
    constexpr float kMinClear = 0.75f;
    const float crouchUnder = who.height;
    while (!open.empty()) {
        const int cur = open.top().second;
        open.pop();
        Came& cc = came[static_cast<size_t>(cur)];
        if (cc.closed) continue;
        cc.closed = true;
        if (cur == goal) break;
        const Node& n = nodes_[static_cast<size_t>(cur)];
        const int x = static_cast<int>(n.cell) % nx_, y = static_cast<int>(n.cell) / nx_;
        auto stepNode = [&](int ax, int ay) {
            if (ax < 0 || ay < 0 || ax >= nx_ || ay >= ny_) return -1;
            const size_t c = static_cast<size_t>(ay * nx_ + ax);
            for (uint32_t i = nodeStart_[c]; i < nodeStart_[c + 1]; ++i) {
                if (std::abs(nodes_[i].z - n.z) <= who.stepUp && nodes_[i].clearance >= kMinClear) return static_cast<int>(i);
            }
            return -1;
        };
        for (int d = 0; d < 8; ++d) {
            const int ax = x + kDirX[d], ay = y + kDirY[d];
            if (ax < 0 || ay < 0 || ax >= nx_ || ay >= ny_) continue;
            const bool diag = d >= 4;
            if (diag && (stepNode(ax, y) < 0 || stepNode(x, ay) < 0)) continue; // Do not cut corners
            const float len = cell_ * (diag ? 1.41421f : 1.0f);
            const size_t c = static_cast<size_t>(ay * nx_ + ax);
            bool hasStep = false;
            for (uint32_t i = nodeStart_[c]; i < nodeStart_[c + 1]; ++i) {
                const Node& m = nodes_[i];
                const float dz = m.z - n.z;
                // Free height shared by both cells, so nobody walks through a wall or a low beam
                const float room = std::min(n.z + n.clearance, m.z + m.clearance) - std::max(n.z, m.z);
                if (room < kMinClear) continue;
                const int next = static_cast<int>(i);
                if (n.swim || m.swim) {
                    if (dz > 1.9f || dz < -4.0f) continue;
                    hasStep = true;
                    relax(cur, next, len * (1.7f + m.wallPenalty * 0.3f) + (std::abs(dz) > who.stepUp ? 0.8f : 0.0f), CinematicMove::Swim);
                } else if (std::abs(dz) <= who.stepUp) {
                    hasStep = true;
                    const bool low = m.clearance < crouchUnder;
                    const bool veryLow = m.clearance < who.height * 0.62f;
                    const float k = 1.0f + m.wallPenalty + std::abs(dz) * 0.6f + (veryLow ? 2.5f : (low ? 1.2f : 0.0f));
                    relax(cur, next, len * k, veryLow ? CinematicMove::Crawl : (low ? CinematicMove::Crouch : CinematicMove::Walk));
                } else if (diag) {
                    continue;
                } else if (dz > 0.0f && dz <= 1.35f) {
                    relax(cur, next, 5.0f + dz * 3.0f, CinematicMove::Jump);
                } else if (dz > 0.0f && who.canClimb && dz <= 8.0f) {
                    relax(cur, next, 7.0f + dz * 4.0f, CinematicMove::Climb);
                } else if (dz < 0.0f && dz >= -4.0f) {
                    relax(cur, next, 4.0f - dz * 2.0f, dz < -1.35f ? CinematicMove::Fall : CinematicMove::Jump);
                }
            }
            if (hasStep || n.swim) continue;
            // Nothing to step on ahead: jump across the gap if there is somewhere to land
            const int reach = static_cast<int>(3.2f / len);
            for (int k = 2; k <= reach; ++k) {
                const int bx = x + kDirX[d] * k, by = y + kDirY[d] * k;
                if (bx < 0 || by < 0 || bx >= nx_ || by >= ny_) break;
                const size_t bc = static_cast<size_t>(by * nx_ + bx);
                bool blocked = false;
                for (const glm::vec2& s : solids_[bc]) blocked = blocked || (s.y > n.z + 0.95f && s.x < n.z + who.height + 0.3f);
                if (blocked) break;
                bool landed = false;
                for (uint32_t i = nodeStart_[bc]; i < nodeStart_[bc + 1]; ++i) {
                    const float dz = nodes_[i].z - n.z;
                    if (dz < -1.6f || dz > 0.9f || nodes_[i].clearance < who.height || nodes_[i].swim) continue;
                    relax(cur, static_cast<int>(i), 6.0f + len * static_cast<float>(k) * 2.0f, CinematicMove::Jump);
                    landed = true;
                }
                if (landed && k >= 3) break;
            }
        }
    }
    if (!came[static_cast<size_t>(goal)].closed) return false;

    std::vector<int> chain;
    for (int n = goal; n >= 0; n = came[static_cast<size_t>(n)].prev) chain.push_back(n);
    std::reverse(chain.begin(), chain.end());
    // Straighten the staircase pattern of the grid wherever there is a clear line
    auto push = [&](int n, CinematicMove move) {
        const Node& node = nodes_[static_cast<size_t>(n)];
        outPath.push_back({glm::vec3(CellCenter(node.cell), node.z), move});
    };
    push(chain.front(), CinematicMove::Walk);
    for (size_t i = 0; i + 1 < chain.size();) {
        const CinematicMove move = came[static_cast<size_t>(chain[i + 1])].move;
        size_t j = i + 1;
        if (move != CinematicMove::Jump && move != CinematicMove::Fall && move != CinematicMove::Climb) {
            for (size_t k = i + 2; k < chain.size() && came[static_cast<size_t>(chain[k])].move == move; ++k) {
                if (WalkLine(chain[i], chain[k], who)) j = k;
                else if (k > j + 24) break;
            }
        }
        push(chain[j], move);
        i = j;
    }
    return true;
}

} // namespace oge
