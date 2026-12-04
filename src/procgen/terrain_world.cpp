#include "procgen/terrain_world.hpp"

#include "procgen/asset_kit.hpp"

#include "procgen/city_world.hpp"
#include "procgen/terrain_noise.hpp"
#include "scene/scene.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace oge {

using namespace procgen;

namespace {

constexpr int kSide = kTerrainQuads + 1;
std::atomic<uint32_t> gNextId{1};

struct BiomeLook {
    glm::vec3 ground;
    float layers[kTerrainLayerCount]; // grass, forest, dirt, rock, sand, snow, path, mud
    float trees, plants, rocks, grass;
    TerrainAsset treeA, treeB;
    float treeMix;                    // Share of treeB
    TerrainAsset plantList[4];
};

using A = TerrainAsset;
constexpr BiomeLook kLook[kTerrainBiomeCount] = {
    {{0.41f, 0.46f, 0.24f}, {1, 0, 0, 0, 0, 0, 0, 0}, 0.07f, 0.17f, 0.04f, 1.0f, A::Oak, A::Birch, 0.3f, {A::Flower, A::Flower, A::Bush, A::RockSmall}},
    {{0.30f, 0.37f, 0.19f}, {0.35f, 0.65f, 0, 0, 0, 0, 0, 0}, 0.58f, 0.36f, 0.06f, 0.75f, A::Oak, A::Birch, 0.35f, {A::Fern, A::Fern, A::Bush, A::Mushroom}},
    {{0.36f, 0.39f, 0.20f}, {0.35f, 0.2f, 0, 0, 0, 0, 0, 0.45f}, 0.27f, 0.32f, 0.03f, 0.7f, A::Willow, A::DeadTree, 0.25f, {A::Fern, A::Reed, A::Reed, A::Mushroom}},
    {{0.66f, 0.58f, 0.28f}, {0.85f, 0, 0.15f, 0, 0, 0, 0, 0}, 0.07f, 0.13f, 0.05f, 0.95f, A::Acacia, A::DeadTree, 0.12f, {A::DryBush, A::DryBush, A::Bush, A::RockSmall}},
    {{0.72f, 0.62f, 0.40f}, {0, 0, 0, 0, 1, 0, 0, 0}, 0.06f, 0.07f, 0.06f, 0.02f, A::Cactus, A::DeadTree, 0.15f, {A::DryBush, A::DryBush, A::RockSmall, A::RockSmall}},
    {{0.33f, 0.39f, 0.26f}, {0.45f, 0.55f, 0, 0, 0, 0, 0, 0}, 0.52f, 0.20f, 0.08f, 0.5f, A::Pine, A::Birch, 0.08f, {A::Fern, A::Mushroom, A::RockSmall, A::Fern}},
    {{0.52f, 0.56f, 0.46f}, {0.2f, 0, 0, 0, 0, 0.8f, 0, 0}, 0.07f, 0.07f, 0.08f, 0.1f, A::Pine, A::DeadTree, 0.3f, {A::RockSmall, A::RockSmall, A::DryBush, A::RockSmall}},
    {{0.47f, 0.49f, 0.30f}, {0.6f, 0, 0.1f, 0.3f, 0, 0, 0, 0}, 0.07f, 0.18f, 0.28f, 0.5f, A::Pine, A::DeadTree, 0.2f, {A::RockSmall, A::Flower, A::Bush, A::RockSmall}},
};

glm::vec3 LeafColor(TerrainAsset a) {
    switch (a) {
    case A::Oak: return {0.42f, 0.50f, 0.26f};
    case A::Birch: return {0.55f, 0.59f, 0.32f};
    case A::Pine: return {0.29f, 0.42f, 0.27f};
    case A::Willow: return {0.44f, 0.51f, 0.27f};
    case A::Acacia: return {0.55f, 0.58f, 0.26f};
    case A::Bush: return {0.40f, 0.47f, 0.26f};
    default: return {0.62f, 0.62f, 0.62f};
    }
}

int FloorDiv(float v, float size) { return static_cast<int>(std::floor(v / size)); }

float BoxDistance(const glm::vec2& p, const glm::vec2& lo, float size) {
    return glm::length(glm::max(glm::max(lo - p, p - lo - glm::vec2(size)), glm::vec2(0.0f)));
}

/// Height inside a grid quad cut along its (0,0)-(1,1) diagonal, like the drawn triangles.
float QuadHeight(float a, float b, float c, float d, float fx, float fy) {
    return fx >= fy ? a + fx * (b - a) + fy * (c - b) : a + fy * (d - a) + fx * (c - d);
}

} // namespace

void TerrainSurfaceAt(const TerrainSample& s, const glm::vec2& p, float slope, uint32_t seed, float outLayers[kTerrainLayerCount], glm::vec3& outTint) {
    for (int l = 0; l < kTerrainLayerCount; ++l) outLayers[l] = 0.0f;
    glm::vec3 tint(0.0f);
    for (size_t b = 0; b < kTerrainBiomeCount; ++b) {
        tint += kLook[b].ground * s.biome[b];
        for (int l = 0; l < kTerrainLayerCount; ++l) outLayers[l] += kLook[b].layers[l] * s.biome[b];
    }
    const float n = Noise(p / 14.0f, seed + 201u), wide = Noise(p / 61.0f, seed + 202u);
    outTint = tint * (1.0f + 0.10f * n + 0.10f * wide);
    auto blend = [&](int layer, float w) {
        w = Saturate(w);
        for (int l = 0; l < kTerrainLayerCount; ++l) outLayers[l] *= 1.0f - w;
        outLayers[layer] += w;
    };
    blend(kLayerDirt, 0.5f * Smooth(0.45f, 0.75f, n) * (1.0f - s.biome[static_cast<size_t>(TerrainBiome::Desert)]));
    blend(kLayerSnow, Smooth(0.16f, 0.06f, s.temperature + 0.03f * n));
    const float shoreBand = Smooth(2.6f, 0.6f, s.shore + 0.8f * n);
    const float swamp = s.biome[static_cast<size_t>(TerrainBiome::Swamp)];
    blend(kLayerSand, shoreBand * (1.0f - swamp));
    blend(kLayerMud, shoreBand * swamp);
    blend(kLayerRock, Smooth(0.62f, 1.05f, slope + 0.16f * n));
    blend(kLayerPath, s.path * Smooth(1.3f, 0.8f, slope));
}

// --------------------------------------------------------------------------------------------------------- Life cycle

TerrainWorld::TerrainWorld(const TerrainSettings& settings, std::shared_ptr<CityWorld> city, std::shared_ptr<const AssetKit> kit)
    : settings_(settings), applied_(settings), kit_(kit ? std::move(kit) : GetAssetKit(nullptr, nullptr)), city_(std::move(city)) {
    ClampTerrainSettings(settings_);
    generator_ = std::make_unique<TerrainGenerator>(settings_, city_ ? city_->SharedPlan() : nullptr);
    season_ = static_cast<float>(settings_.season);
    weather_[static_cast<size_t>(settings_.weather)] = 1.0f;
    UpdateAtmosphere(0.0f, false);
    const int n = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2, 2, 6);
    for (int i = 0; i < n; ++i) threads_.emplace_back([this] { Worker(); });
}

TerrainWorld::~TerrainWorld() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    for (auto& t : threads_) t.join();
}

void TerrainWorld::ApplyLook(const TerrainSettings& settings) {
    if (settings == applied_) return;
    applied_ = settings;
    settings_ = settings;
    weatherSlot_ = -1;
    ClampTerrainSettings(settings_);
}

uint64_t TerrainWorld::KeyOf(int kind, int level, int ix, int iy) {
    return (static_cast<uint64_t>(kind) << 62) | (static_cast<uint64_t>(level) << 58) |
           (static_cast<uint64_t>(static_cast<uint32_t>(ix) & 0x1FFFFFFFu) << 29) | static_cast<uint64_t>(static_cast<uint32_t>(iy) & 0x1FFFFFFFu);
}

void TerrainWorld::Worker() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (true) {
        wake_.wait(lock, [&] { return stop_ || !queue_.empty(); });
        if (stop_) return;
        const auto best = std::min_element(queue_.begin(), queue_.end(), [](const Job& a, const Job& b) { return a.priority < b.priority; });
        const Job job = *best;
        *best = queue_.back();
        queue_.pop_back();
        const bool exists = job.kind == kTile ? tileMap_.count(job.key) != 0 : cellMap_.count(job.key) != 0;
        if (exists || !running_.insert(job.key).second) continue;
        lock.unlock();
        Run(job);
        lock.lock();
    }
}

void TerrainWorld::Run(const Job& job) {
    std::shared_ptr<TerrainTile> tile;
    std::shared_ptr<TerrainCell> cell;
    if (job.kind == kTile) tile = BuildTile(job.level, job.ix, job.iy);
    else if (job.kind == kObjects) cell = BuildObjects(job.ix, job.iy);
    else cell = BuildGrass(job.ix, job.iy);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (tile) tileMap_[job.key] = {std::move(tile), frame_};
        if (cell) cellMap_[job.key] = {std::move(cell), frame_};
        running_.erase(job.key);
    }
    done_.notify_all();
}

bool TerrainWorld::Busy() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return !queue_.empty() || !running_.empty();
}

std::shared_ptr<const TerrainTile> TerrainWorld::Chunk(int ix, int iy, bool wait) {
    const Job job{KeyOf(kTile, 0, ix, iy), kTile, 0, ix, iy, 0.0f};
    std::unique_lock<std::mutex> lock(mutex_);
    while (true) {
        const auto it = tileMap_.find(job.key);
        if (it != tileMap_.end()) {
            it->second.lastUsed = frame_;
            return it->second.data;
        }
        if (!wait) {
            if (!running_.count(job.key)) {
                queue_.push_back(job);
                wake_.notify_one();
            }
            return nullptr;
        }
        if (running_.insert(job.key).second) {
            lock.unlock();
            Run(job);
            lock.lock();
        } else {
            done_.wait(lock);
        }
    }
}

std::shared_ptr<const TerrainCell> TerrainWorld::ChunkObjects(int ix, int iy, bool wait) {
    const Job job{KeyOf(kObjects, 0, ix, iy), kObjects, 0, ix, iy, 0.0f};
    std::unique_lock<std::mutex> lock(mutex_);
    while (true) {
        const auto it = cellMap_.find(job.key);
        if (it != cellMap_.end()) {
            it->second.lastUsed = frame_;
            return it->second.data;
        }
        if (!wait) {
            if (!running_.count(job.key)) {
                queue_.push_back(job);
                wake_.notify_one();
            }
            return nullptr;
        }
        if (running_.insert(job.key).second) {
            lock.unlock();
            Run(job);
            lock.lock();
        } else {
            done_.wait(lock);
        }
    }
}

// ----------------------------------------------------------------------------------------------------------- Streaming

int TerrainWorld::Inside(const glm::vec2& lo, float size) const {
    if (unbounded_) return 2;
    const float h = settings_.baseSizeMeters * 0.5f;
    if (lo.x >= h || lo.y >= h || lo.x + size <= -h || lo.y + size <= -h) return 0;
    return (lo.x >= -h && lo.y >= -h && lo.x + size <= h && lo.y + size <= h) ? 2 : 1;
}

bool TerrainWorld::Contains(const glm::vec2& p, bool playing) const {
    const float h = settings_.baseSizeMeters * 0.5f;
    return (playing && settings_.infinite) || (std::abs(p.x) <= h && std::abs(p.y) <= h);
}

void TerrainWorld::Request(int kind, int level, int ix, int iy, float priority) {
    wanted_.push_back({KeyOf(kind, level, ix, iy), kind, level, ix, iy, priority});
}

bool TerrainWorld::Ready(int level, int ix, int iy) {
    const float size = kTerrainChunk * static_cast<float>(1 << level);
    if (Inside(glm::vec2(static_cast<float>(ix), static_cast<float>(iy)) * size, size) != 2) return true;
    const auto it = tileMap_.find(KeyOf(kTile, level, ix, iy));
    if (it == tileMap_.end()) return false;
    it->second.lastUsed = frame_; // Needed, even if it is too far to be drawn
    return true;
}

void TerrainWorld::Select(int level, int ix, int iy, const glm::vec3& eye) {
    const float size = kTerrainChunk * static_cast<float>(1 << level);
    const glm::vec2 lo = glm::vec2(static_cast<float>(ix), static_cast<float>(iy)) * size;
    const int inside = Inside(lo, size);
    const float dist = BoxDistance(glm::vec2(eye), lo, size);
    if (inside == 0 || dist > settings_.viewDistance) return;
    if (level > 0 && (inside == 1 || dist < kTerrainSplit * size)) {
        bool ready = true;
        for (int k = 0; k < 4; ++k) {
            const int cx = ix * 2 + (k & 1), cy = iy * 2 + (k >> 1);
            if (Ready(level - 1, cx, cy)) continue;
            const float half = size * 0.5f;
            const float away = BoxDistance(glm::vec2(eye), glm::vec2(static_cast<float>(cx), static_cast<float>(cy)) * half, half);
            Request(kTile, level - 1, cx, cy, away);
            if (away <= settings_.viewDistance) ready = false;
        }
        // Ground already shown in detail never goes back to its far version because one piece is missing
        const uint64_t self = KeyOf(kTile, level, ix, iy);
        if (ready || inside == 1 || wasSplit_.count(self)) {
            split_.insert(self);
            for (int k = 0; k < 4; ++k) Select(level - 1, ix * 2 + (k & 1), iy * 2 + (k >> 1), eye);
            // The coarse version stays in memory: it fills in when walking back
            const auto it = tileMap_.find(self);
            if (it != tileMap_.end()) it->second.lastUsed = frame_;
            return;
        }
    }
    const uint64_t key = KeyOf(kTile, level, ix, iy);
    const auto it = tileMap_.find(key);
    if (it != tileMap_.end()) {
        it->second.lastUsed = frame_;
        tiles_.push_back(it->second.data);
    } else {
        Request(kTile, level, ix, iy, dist * 0.5f);
    }
}

void TerrainWorld::Update(const glm::vec3& eye, float timeSeconds, bool playing, const glm::vec3& look) {
    UpdateAtmosphere(timeSeconds, playing);
    if (city_) city_->Update(eye, look, std::min(settings_.viewDistance, atmosphere_.hazeEnd), lastDt_, playing);
    const int slot = playing && settings_.weatherAuto ? static_cast<int>(playClock_ / (settings_.weatherMinutes * 60.0f)) : -1;
    const bool choose = slot >= 0 && slot != weatherSlot_; // Once per period: another biome does not change it halfway
    weatherSlot_ = slot;
    if (choose) {
        const TerrainSample here = generator_->Sample(glm::vec2(eye));
        const float r = Hash01(slot, 17, generator_->Seed());
        const float dry = Smooth(0.35f, 0.15f, here.humidity);
        int w = r < 0.42f + 0.3f * dry ? 0 : r < 0.66f + 0.25f * dry ? 1 : r < 0.84f + 0.14f * dry ? 2 : r < 0.92f ? 3 : 4;
        if (slot == 0) w = settings_.weather;
        else if (w == 2 && here.temperature < 0.22f) w = static_cast<int>(TerrainWeather::Snow);
        settings_.weather = w;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    ++frame_;
    unbounded_ = playing && settings_.infinite;
    tiles_.clear();
    cells_.clear();
    grass_.clear();
    wanted_.clear();
    wasSplit_.swap(split_);
    split_.clear();
    const glm::vec2 e(eye);
    const float root = kTerrainChunk * static_cast<float>(1 << kTerrainMaxLevel);
    const float view = settings_.viewDistance;
    for (int y = FloorDiv(e.y - view, root); y <= FloorDiv(e.y + view, root); ++y) {
        for (int x = FloorDiv(e.x - view, root); x <= FloorDiv(e.x + view, root); ++x) Select(kTerrainMaxLevel, x, y, eye);
    }
    auto cells = [&](int kind, float size, float reach, float bias, std::vector<std::shared_ptr<const TerrainCell>>& out) {
        for (int y = FloorDiv(e.y - reach, size); y <= FloorDiv(e.y + reach, size); ++y) {
            for (int x = FloorDiv(e.x - reach, size); x <= FloorDiv(e.x + reach, size); ++x) {
                const glm::vec2 lo = glm::vec2(static_cast<float>(x), static_cast<float>(y)) * size;
                const float d = BoxDistance(e, lo, size);
                if (d > reach || Inside(lo, size) != 2) continue;
                const auto it = cellMap_.find(KeyOf(kind, 0, x, y));
                if (it != cellMap_.end()) {
                    it->second.lastUsed = frame_;
                    out.push_back(it->second.data);
                } else {
                    Request(kind, 0, x, y, d + bias);
                }
            }
        }
    };
    cells(kObjects, kTerrainChunk, settings_.treeDistance, 30.0f, cells_);
    if (settings_.grassDistance > 1.0f && settings_.grassDensity > 0.01f) cells(kGrass, kTerrainGrassCell, settings_.grassDistance, 10.0f, grass_);

    std::erase_if(wanted_, [&](const Job& j) { return running_.count(j.key) != 0; });
    queue_.swap(wanted_);
    if (!queue_.empty()) wake_.notify_all();
    if (frame_ % 240 == 0) {
        std::erase_if(tileMap_, [&](const auto& t) { return frame_ - t.second.lastUsed > 900; });
        std::erase_if(cellMap_, [&](const auto& t) { return frame_ - t.second.lastUsed > 900; });
    }
}

// ---------------------------------------------------------------------------------------------------------- Tile build

std::shared_ptr<TerrainTile> TerrainWorld::BuildTile(int level, int ix, int iy) const {
    const TerrainGenerator& g = *generator_;
    auto t = std::make_shared<TerrainTile>();
    t->id = gNextId++;
    t->level = level;
    t->ix = ix;
    t->iy = iy;
    t->size = kTerrainChunk * static_cast<float>(1 << level);
    t->origin = glm::vec2(static_cast<float>(ix), static_cast<float>(iy)) * t->size;
    const float step = t->size / static_cast<float>(kTerrainQuads);

    // Samples with a border of one, in blocks so each one only looks at the rivers and paths near it
    constexpr int kW = kSide + 2;
    std::vector<TerrainSample> s(static_cast<size_t>(kW * kW));
    const int block = std::max(4, 64 >> level);
    for (int by = 0; by < kW; by += block) {
        for (int bx = 0; bx < kW; bx += block) {
            const int ex = std::min(bx + block, kW), ey = std::min(by + block, kW);
            const auto ctx = g.Gather(t->origin + glm::vec2(static_cast<float>(bx - 1), static_cast<float>(by - 1)) * step,
                                      t->origin + glm::vec2(static_cast<float>(ex - 2), static_cast<float>(ey - 2)) * step);
            for (int y = by; y < ey; ++y) {
                for (int x = bx; x < ex; ++x) {
                    TerrainSample& q = s[static_cast<size_t>(y * kW + x)];
                    q = g.Sample(t->origin + glm::vec2(static_cast<float>(x - 1), static_cast<float>(y - 1)) * step, *ctx);
                    q.height -= q.cityDrop;
                }
            }
        }
    }
    auto at = [&](int x, int y) -> const TerrainSample& { return s[static_cast<size_t>((y + 1) * kW + x + 1)]; };

    t->minZ = 1e9f;
    t->maxZ = -1e9f;
    t->vertices.reserve(static_cast<size_t>(kSide * kSide + 4 * kSide));
    for (int y = 0; y < kSide; ++y) {
        for (int x = 0; x < kSide; ++x) {
            const TerrainSample& q = at(x, y);
            TerrainVertex v;
            const glm::vec2 p = t->origin + glm::vec2(static_cast<float>(x), static_cast<float>(y)) * step;
            v.pos = glm::vec3(p, q.height);
            const int ox = x & 1, oy = y & 1;
            v.coarseZ = (ox || oy) ? 0.5f * (at(x - ox, y - oy).height + at(x + ox, y + oy).height) : q.height;
            const glm::vec2 d((at(x + 1, y).height - at(x - 1, y).height) / (2.0f * step), (at(x, y + 1).height - at(x, y - 1).height) / (2.0f * step));
            const glm::vec3 n = glm::normalize(glm::vec3(-d, 1.0f));
            for (int k = 0; k < 3; ++k) v.normal[static_cast<size_t>(k)] = static_cast<int8_t>(n[k] * 127.0f);
            float layers[kTerrainLayerCount];
            glm::vec3 tint;
            TerrainSurfaceAt(q, p, glm::length(d), g.Seed(), layers, tint);
            for (size_t l = 0; l < kTerrainLayerCount; ++l) v.layers[l] = static_cast<uint8_t>(Saturate(layers[l]) * 255.0f + 0.5f);
            for (int k = 0; k < 3; ++k) v.tint[static_cast<size_t>(k)] = static_cast<uint8_t>(Saturate(tint[k]) * 255.0f + 0.5f);
            // Painted occlusion: hollows darker than crests
            const float curve = (at(x + 1, y).height + at(x - 1, y).height + at(x, y + 1).height + at(x, y - 1).height) * 0.25f - q.height;
            v.tint[3] = static_cast<uint8_t>(Saturate(0.86f - curve / step * 0.9f) * 255.0f);
            t->minZ = std::min(t->minZ, q.height);
            t->maxZ = std::max(t->maxZ, q.height);
            t->vertices.push_back(v);
        }
    }
    const float skirt = 1.0f + step * 2.5f;
    for (int e = 0; e < 4; ++e) { // Skirt: bottom, right, top, left
        for (int k = 0; k < kSide; ++k) {
            const int x = e == 0 || e == 2 ? k : (e == 1 ? kTerrainQuads : 0), y = e == 1 || e == 3 ? k : (e == 2 ? kTerrainQuads : 0);
            TerrainVertex v = t->vertices[static_cast<size_t>(y * kSide + x)];
            v.pos.z -= skirt;
            v.coarseZ -= skirt;
            t->vertices.push_back(v);
        }
    }

    // Water surface. Outside the shore it hides under the ground.
    std::vector<uint32_t> index(static_cast<size_t>(kSide * kSide), UINT32_MAX);
    auto vertex = [&](int x, int y, float fallback) {
        uint32_t& id = index[static_cast<size_t>(y * kSide + x)];
        if (id != UINT32_MAX) return id;
        id = static_cast<uint32_t>(t->water.size());
        const TerrainSample& q = at(x, y);
        TerrainWaterVertex v;
        const bool wet = q.UnderWater();
        float z = q.waterLevel > -1e8f && q.shore < 6.0f ? q.waterLevel : fallback;
        if (!wet && (level > 0 || q.waterLevel < -1e8f)) z = std::min(z, q.height - 0.1f);
        v.pos = glm::vec3(t->origin + glm::vec2(static_cast<float>(x), static_cast<float>(y)) * step, z);
        v.depth = std::max(z - q.height, 0.0f);
        v.flow = q.flow;
        const float gx = at(x + 1, y).waterLevel - at(x - 1, y).waterLevel, gy = at(x, y + 1).waterLevel - at(x, y - 1).waterLevel;
        v.foam = wet && std::abs(gx) + std::abs(gy) < 100.0f ? Smooth(0.12f, 0.9f, (std::abs(gx) + std::abs(gy)) / (2.0f * step)) : 0.0f;
        t->water.push_back(v);
        return id;
    };
    for (int y = 0; y < kTerrainQuads; ++y) {
        for (int x = 0; x < kTerrainQuads; ++x) {
            float lvl = -1e9f;
            for (int k = 0; k < 4; ++k) {
                const TerrainSample& q = at(x + (k & 1), y + (k >> 1));
                if (q.UnderWater()) lvl = std::max(lvl, q.waterLevel);
            }
            if (lvl < -1e8f) continue;
            const uint32_t a = vertex(x, y, lvl), b = vertex(x + 1, y, lvl), c = vertex(x + 1, y + 1, lvl), d = vertex(x, y + 1, lvl);
            for (uint32_t i : {a, b, c, a, c, d}) t->waterIndices.push_back(i);
            t->maxZ = std::max(t->maxZ, lvl);
        }
    }
    if (level == 0) {
        t->waterLevel.assign(static_cast<size_t>(kSide * kSide), -1e9f);
        t->swim.assign(static_cast<size_t>(kSide * kSide), 0);
        t->flow.assign(static_cast<size_t>(kSide * kSide), glm::vec2(0.0f));
        for (int y = 0; y < kSide; ++y) {
            for (int x = 0; x < kSide; ++x) {
                const TerrainSample& q = at(x, y);
                const size_t i = static_cast<size_t>(y * kSide + x);
                if (q.shore < 2.0f) t->waterLevel[i] = q.waterLevel;
                t->swim[i] = (q.UnderWater() && q.swimmable && generator_->Settings().swimBoxes) ? 1 : 0;
                t->flow[i] = q.flow;
            }
        }
        BuildSwimBoxes(*t);
    }
    return t;
}

void TerrainWorld::BuildSwimBoxes(TerrainTile& t) const {
    // Cells of 2 m joined into the largest rectangles with the same water height
    constexpr int kCells = kTerrainQuads / 2;
    struct C {
        float top = -1e9f, bottom = 1e9f;
        bool used = false;
    };
    std::vector<C> grid(static_cast<size_t>(kCells * kCells));
    for (int y = 0; y < kCells; ++y) {
        for (int x = 0; x < kCells; ++x) {
            C& c = grid[static_cast<size_t>(y * kCells + x)];
            for (int j = 0; j <= 2; ++j) {
                for (int i = 0; i <= 2; ++i) {
                    const size_t k = static_cast<size_t>((y * 2 + j) * kSide + x * 2 + i);
                    if (!t.swim[k]) continue;
                    c.top = std::max(c.top, t.waterLevel[k]);
                    c.bottom = std::min(c.bottom, t.vertices[k].pos.z);
                }
            }
            c.used = c.top < -1e8f;
        }
    }
    for (int y = 0; y < kCells; ++y) {
        for (int x = 0; x < kCells; ++x) {
            const C base = grid[static_cast<size_t>(y * kCells + x)];
            if (base.used) continue;
            auto fits = [&](int cx, int cy) {
                const C& c = grid[static_cast<size_t>(cy * kCells + cx)];
                return !c.used && std::abs(c.top - base.top) < 0.3f;
            };
            int w = 1, h = 1;
            while (x + w < kCells && fits(x + w, y)) ++w;
            for (bool ok = true; ok && y + h < kCells;) {
                for (int i = 0; i < w && ok; ++i) ok = fits(x + i, y + h);
                if (ok) ++h;
            }
            TerrainSwimBox b;
            b.lo = glm::vec3(t.origin + glm::vec2(static_cast<float>(x), static_cast<float>(y)) * 2.0f, 1e9f);
            b.hi = glm::vec3(t.origin + glm::vec2(static_cast<float>(x + w), static_cast<float>(y + h)) * 2.0f, -1e9f);
            for (int j = 0; j < h; ++j) {
                for (int i = 0; i < w; ++i) {
                    C& c = grid[static_cast<size_t>((y + j) * kCells + x + i)];
                    c.used = true;
                    b.lo.z = std::min(b.lo.z, c.bottom);
                    b.hi.z = std::max(b.hi.z, c.top);
                }
            }
            t.swimBoxes.push_back(b);
        }
    }
}

// --------------------------------------------------------------------------------------------------- Plants and objects

std::shared_ptr<TerrainCell> TerrainWorld::BuildObjects(int ix, int iy) const {
    const TerrainGenerator& g = *generator_;
    const uint32_t seed = g.Seed();
    auto cell = std::make_shared<TerrainCell>();
    cell->id = gNextId++;
    cell->ix = ix;
    cell->iy = iy;
    cell->minZ = 1e9f;
    cell->maxZ = -1e9f;
    const glm::vec2 lo = glm::vec2(static_cast<float>(ix), static_cast<float>(iy)) * kTerrainChunk;
    const auto ctx = g.Gather(lo - glm::vec2(3.0f), lo + glm::vec2(kTerrainChunk + 3.0f));
    Rng rng(Hash(ix, iy, seed + 301u));

    auto slopeAt = [&](const glm::vec2& p, float h) {
        return glm::length(glm::vec2(g.Sample(p + glm::vec2(1.0f, 0.0f), *ctx).height - h, g.Sample(p + glm::vec2(0.0f, 1.0f), *ctx).height - h));
    };
    auto place = [&](TerrainAsset a, const glm::vec3& p, float scale, float yaw, const glm::vec3& tint) {
        const auto& choice = kit_->plants.land[static_cast<size_t>(a)];
        const int variant = choice[static_cast<size_t>(rng.Int(static_cast<int>(choice.size())))];
        TerrainPropGroup* group = nullptr;
        for (auto& q : cell->groups) {
            if (q.asset == a && q.variant == variant) group = &q;
        }
        if (!group) group = &cell->groups.emplace_back(TerrainPropGroup{a, variant, {}});
        group->items.push_back({p, scale, yaw, tint});
        cell->minZ = std::min(cell->minZ, p.z);
        cell->maxZ = std::max(cell->maxZ, p.z + scale * kit_->plants.Get(a, variant).height);
    };
    auto leaf = [&](TerrainAsset a) { return LeafColor(a) * rng.Range(0.85f, 1.15f) + glm::vec3(rng.Range(-0.03f, 0.05f), 0.0f, 0.0f); };
    auto pickBiome = [&](const TerrainSample& s) { // Mixed at the borders, so biomes melt into each other
        float r = rng.F();
        for (size_t b = 0; b < kTerrainBiomeCount; ++b) {
            r -= s.biome[b];
            if (r <= 0.0f) return b;
        }
        return static_cast<size_t>(s.MainBiome());
    };
    auto scatter = [&](int n, auto&& fn) {
        const float step = kTerrainChunk / static_cast<float>(n);
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < n; ++x) {
                const float fx = rng.Range(0.1f, 0.9f), fy = rng.Range(0.1f, 0.9f), chance = rng.F();
                const glm::vec2 p = lo + glm::vec2(static_cast<float>(x) + fx, static_cast<float>(y) + fy) * step;
                if (glm::length(p) < generator_->Settings().startFlatRadius + 3.0f) continue;
                fn(p, chance);
            }
        }
    };

    scatter(13, [&](const glm::vec2& p, float chance) { // Trees
        if (chance > 0.75f * generator_->Settings().treeDensity) return;
        const TerrainSample s = g.Sample(p, *ctx);
        const size_t b = pickBiome(s);
        const BiomeLook& k = kLook[b];
        const float grove = Smooth(-0.35f, 0.45f, Noise(p / 52.0f, seed + 311u)) * 1.5f;
        if (chance > k.trees * grove * generator_->Settings().treeDensity) return;
        const bool swamp = b == static_cast<size_t>(TerrainBiome::Swamp);
        if (s.shore < (swamp ? -1.2f : 1.6f) || s.pathDist < 1.6f || slopeAt(p, s.height) > 0.75f) return;
        const TerrainAsset a = rng.F() < k.treeMix ? k.treeB : k.treeA;
        place(a, glm::vec3(p, s.height), rng.Range(0.8f, 1.3f), rng.Range(0.0f, 6.2831f), leaf(a));
    });
    scatter(7, [&](const glm::vec2& p, float chance) { // Rocks
        const TerrainSample s = g.Sample(p, *ctx);
        const size_t b = pickBiome(s);
        if (chance > kLook[b].rocks * generator_->Settings().rockDensity * 1.6f || s.pathDist < 2.4f || s.shore < -2.5f) return;
        const bool tall = (b == static_cast<size_t>(TerrainBiome::Highland) || b == static_cast<size_t>(TerrainBiome::Desert)) && rng.F() < 0.3f;
        const float scale = rng.Range(0.6f, 1.7f);
        place(tall ? A::RockTall : A::Boulder, glm::vec3(p, s.height - 0.12f * scale), scale, rng.Range(0.0f, 6.2831f), glm::vec3(rng.Range(0.88f, 1.06f)));
    });
    scatter(22, [&](const glm::vec2& p, float chance) { // Plants
        if (chance > 0.9f) return;
        const TerrainSample s = g.Sample(p, *ctx);
        const size_t b = pickBiome(s);
        float layers[kTerrainLayerCount];
        glm::vec3 ground;
        TerrainSurfaceAt(s, p, 0.0f, seed, layers, ground);
        const float desert = s.biome[static_cast<size_t>(TerrainBiome::Desert)];
        if (s.shore < 0.9f) {
            const float depth = s.waterLevel - s.height;
            if (desert < 0.5f && depth < 0.7f && chance < 0.4f * generator_->Settings().plantDensity && Noise(p / 13.0f, seed + 321u) > -0.1f && glm::length(s.flow) < 1.2f) {
                place(A::Reed, glm::vec3(p, s.height), rng.Range(0.8f, 1.3f), rng.Range(0.0f, 6.2831f), ground);
            } else if (desert < 0.5f && s.shore < -1.2f && glm::length(s.flow) < 0.05f && s.shore > -9.0f && s.waterLevel > g.SeaLevel() + 0.1f &&
                       chance < 0.13f * generator_->Settings().plantDensity) {
                place(A::Lily, glm::vec3(p, s.waterLevel), rng.Range(0.7f, 1.2f), rng.Range(0.0f, 6.2831f), glm::vec3(1.0f));
            }
            return;
        }
        const float patch = Smooth(-0.4f, 0.5f, Noise(p / 17.0f, seed + 331u)) * 1.7f;
        if (chance > kLook[b].plants * patch * generator_->Settings().plantDensity || s.pathDist < 0.5f) return;
        TerrainAsset a = kLook[b].plantList[rng.Int(4)];
        if (rng.F() < 0.03f && kLook[b].trees > 0.2f) a = A::Log;
        if ((a == A::RockSmall && generator_->Settings().rockDensity < 0.01f) || (a == A::Log && s.pathDist < 2.5f)) return;
        if (slopeAt(p, s.height) > 0.8f) return;
        const bool tinted = a == A::Fern || a == A::Reed;
        place(a, glm::vec3(p, s.height), rng.Range(0.75f, 1.35f), rng.Range(0.0f, 6.2831f), tinted ? ground : (a == A::Bush ? leaf(a) : glm::vec3(rng.Range(0.9f, 1.05f))));
    });

    // Meeting points of the paths and bridges
    if (generator_->Settings().paths) {
        std::vector<glm::ivec2> nodes;
        g.PathNodesIn(lo, lo + glm::vec2(kTerrainChunk), nodes);
        auto inside = [&](const glm::vec2& p) { return p.x >= lo.x && p.y >= lo.y && p.x < lo.x + kTerrainChunk && p.y < lo.y + kTerrainChunk; };
        if (generator_->Settings().landmarks) {
            for (const auto& n : nodes) {
                const TerrainPathNode node = g.PathNode(n.x, n.y);
                if (!node.valid || !inside(node.pos) || (n.x == 0 && n.y == 0)) continue;
                const float a0 = Hash01(n.x, n.y, seed + 341u) * 6.2831f;
                auto put = [&](TerrainAsset a, const glm::vec2& off, float scale, float yaw) {
                    const TerrainSample s = g.Sample(node.pos + off);
                    if (s.pathDist > 0.3f && s.shore > 0.5f) place(a, glm::vec3(node.pos + off, s.height), scale, yaw, glm::vec3(1.0f));
                };
                put(A::Signpost, glm::vec2(std::cos(a0), std::sin(a0)) * (generator_->Settings().pathWidth * 0.5f + 1.3f), 1.0f, a0);
                if (Hash01(n.x, n.y, seed + 342u) < 0.38f) {
                    for (int k = 0; k < 7; ++k) {
                        const float a = a0 + 0.8976f * static_cast<float>(k);
                        if (Hash01(n.x * 7 + k, n.y, seed + 343u) < 0.75f) put(A::Ruin, glm::vec2(std::cos(a), std::sin(a)) * 8.0f, 1.1f, a);
                    }
                }
            }
        }
        g.PathNodesIn(lo - glm::vec2(350.0f), lo + glm::vec2(kTerrainChunk + 350.0f), nodes);
        for (const auto& n : nodes) {
            for (int d = 0; d < 3; ++d) {
                const auto r = g.PathEdge(n.x, n.y, d);
                if (!r) continue;
                for (const auto& br : r->bridges) {
                    if (!inside(glm::vec2(br.a + br.b) * 0.5f) || (city_ && city_->Plan().Mask(glm::vec2(br.a + br.b) * 0.5f) > 0.2f)) continue;
                    cell->bridges.push_back(br);
                    BuildTerrainBridge(br, cell->bridgeMesh);
                    cell->minZ = std::min(cell->minZ, std::min(br.a.z, br.b.z) - 3.0f);
                    cell->maxZ = std::max(cell->maxZ, std::max(br.a.z, br.b.z) + 2.0f);
                }
            }
        }
    }
    return cell;
}

std::shared_ptr<TerrainCell> TerrainWorld::BuildGrass(int ix, int iy) const {
    const TerrainGenerator& g = *generator_;
    auto cell = std::make_shared<TerrainCell>();
    cell->id = gNextId++;
    cell->ix = ix;
    cell->iy = iy;
    cell->size = kTerrainGrassCell;
    cell->minZ = 1e9f;
    cell->maxZ = -1e9f;
    constexpr int kG = static_cast<int>(kTerrainGrassCell);
    const glm::vec2 lo = glm::vec2(static_cast<float>(ix), static_cast<float>(iy)) * kTerrainGrassCell;
    const auto ctx = g.Gather(lo, lo + glm::vec2(kTerrainGrassCell));
    std::vector<TerrainSample> s(static_cast<size_t>((kG + 1) * (kG + 1)));
    for (int y = 0; y <= kG; ++y) {
        for (int x = 0; x <= kG; ++x) s[static_cast<size_t>(y * (kG + 1) + x)] = g.Sample(lo + glm::vec2(static_cast<float>(x), static_cast<float>(y)), *ctx);
    }
    for (int v : kit_->plants.land[static_cast<size_t>(A::Grass)]) cell->groups.push_back({A::Grass, v, {}});
    Rng rng(Hash(ix, iy, g.Seed() + 401u));
    const int count = static_cast<int>(kTerrainGrassCell * kTerrainGrassCell * 2.6f * generator_->Settings().grassDensity);
    for (int i = 0; i < count; ++i) {
        const float px = rng.Range(0.0f, kTerrainGrassCell - 0.001f), py = rng.Range(0.0f, kTerrainGrassCell - 0.001f), chance = rng.F();
        const float scale = rng.Range(0.7f, 1.25f), yaw = rng.Range(0.0f, 6.2831f);
        const int x = static_cast<int>(px), y = static_cast<int>(py);
        const float fx = px - static_cast<float>(x), fy = py - static_cast<float>(y);
        auto q = [&](int dx, int dy) -> const TerrainSample& { return s[static_cast<size_t>((y + dy) * (kG + 1) + x + dx)]; };
        const TerrainSample& near_ = q(fx > 0.5f ? 1 : 0, fy > 0.5f ? 1 : 0);
        const float slope = glm::length(glm::vec2(q(1, 0).height - q(0, 0).height, q(0, 1).height - q(0, 0).height));
        const glm::vec2 p = lo + glm::vec2(px, py);
        float layers[kTerrainLayerCount];
        glm::vec3 tint;
        TerrainSurfaceAt(near_, p, slope, g.Seed(), layers, tint);
        float density = 0.0f;
        for (size_t b = 0; b < kTerrainBiomeCount; ++b) density += kLook[b].grass * near_.biome[b];
        density *= Saturate(1.0f - 1.6f * (layers[kLayerPath] + layers[kLayerRock] + layers[kLayerSand] + layers[kLayerDirt]) - layers[kLayerSnow]);
        if (chance > density || near_.shore < 0.5f) continue;
        const float h = QuadHeight(q(0, 0).height, q(1, 0).height, q(1, 1).height, q(0, 1).height, fx, fy);
        const float tall = 1.0f + 0.45f * Noise(p / 9.0f, g.Seed() + 411u);
        cell->groups[static_cast<size_t>(i) % cell->groups.size()].items.push_back({glm::vec3(p, h - 0.03f), scale * tall, yaw, tint});
        cell->minZ = std::min(cell->minZ, h);
        cell->maxZ = std::max(cell->maxZ, h + 1.5f);
    }
    return cell;
}

// ------------------------------------------------------------------------------------------------------------- Queries

std::shared_ptr<const TerrainTile> TerrainWorld::FindTile(int level, int ix, int iy) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = tileMap_.find(KeyOf(kTile, level, ix, iy));
    return it != tileMap_.end() ? it->second.data : nullptr;
}

float TerrainWorld::HeightAt(const glm::vec2& p) const {
    if (city_) {
        float in = 0.0f;
        const CityPlan& plan = city_->Plan();
        if (plan.Mask(p) >= 1.0f && plan.Covered(p, in)) return plan.StreetHeight(p) + (in > 0.0f ? kCityCurb : 0.0f);
    }
    const int ix = FloorDiv(p.x, kTerrainChunk), iy = FloorDiv(p.y, kTerrainChunk);
    const auto t = FindTile(0, ix, iy);
    if (!t) return generator_->Sample(p).height;
    const glm::vec2 q = glm::clamp(p - t->origin, glm::vec2(0.0f), glm::vec2(kTerrainChunk - 0.001f));
    const int x = static_cast<int>(q.x), y = static_cast<int>(q.y);
    return QuadHeight(t->Height(x, y), t->Height(x + 1, y), t->Height(x + 1, y + 1), t->Height(x, y + 1), q.x - static_cast<float>(x), q.y - static_cast<float>(y));
}

glm::vec3 TerrainWorld::NormalAt(const glm::vec2& p) const {
    constexpr float e = 0.4f;
    return glm::normalize(glm::vec3(HeightAt(p - glm::vec2(e, 0)) - HeightAt(p + glm::vec2(e, 0)), HeightAt(p - glm::vec2(0, e)) - HeightAt(p + glm::vec2(0, e)), 2.0f * e));
}

bool TerrainWorld::WaterAt(const glm::vec2& p, TerrainWaterInfo& out) const {
    const auto t = FindTile(0, FloorDiv(p.x, kTerrainChunk), FloorDiv(p.y, kTerrainChunk));
    if (!t) {
        const TerrainSample s = generator_->Sample(p);
        out = {s.waterLevel, s.flow, s.swimmable && settings_.swimBoxes};
        return s.UnderWater();
    }
    if (t->waterIndices.empty()) return false;
    const glm::vec2 q = glm::clamp(p - t->origin, glm::vec2(0.0f), glm::vec2(kTerrainChunk - 0.001f));
    const int x = static_cast<int>(q.x), y = static_cast<int>(q.y);
    const float fx = q.x - static_cast<float>(x), fy = q.y - static_cast<float>(y);
    float sum = 0.0f, level = 0.0f;
    out = {};
    for (int k = 0; k < 4; ++k) {
        const size_t i = static_cast<size_t>((y + (k >> 1)) * kSide + x + (k & 1));
        if (t->waterLevel[i] < -1e8f) continue;
        const float w = ((k & 1) ? fx : 1.0f - fx) * ((k >> 1) ? fy : 1.0f - fy) + 1e-5f;
        sum += w;
        level += w * t->waterLevel[i];
        out.flow += w * t->flow[i];
        out.swimmable = out.swimmable || t->swim[i];
    }
    if (sum <= 0.0f) return false;
    out.surfaceZ = level / sum;
    out.flow /= sum;
    return out.surfaceZ > HeightAt(p);
}

bool TerrainWorld::Raycast(const glm::vec3& origin, const glm::vec3& dir, float maxDistance, float& outDistance) const {
    float prev = 0.0f;
    if (origin.z < HeightAt(glm::vec2(origin))) return false;
    for (float t = 0.0f; t < maxDistance;) {
        const glm::vec3 p = origin + dir * t;
        const float gap = p.z - HeightAt(glm::vec2(p));
        if (gap <= 0.0f) {
            float a = prev, b = t;
            for (int i = 0; i < 16; ++i) {
                const float m = 0.5f * (a + b);
                const glm::vec3 q = origin + dir * m;
                (q.z > HeightAt(glm::vec2(q)) ? a : b) = m;
            }
            outDistance = b;
            return true;
        }
        prev = t;
        t += std::clamp(gap * 0.45f, 0.25f, 12.0f);
    }
    return false;
}

void TerrainWorld::CollectTriangles(const glm::vec2& lo, const glm::vec2& hi, std::vector<glm::vec3>& out, float step) const {
    const int x0 = FloorDiv(lo.x, step), y0 = FloorDiv(lo.y, step), x1 = FloorDiv(hi.x, step) + 1, y1 = FloorDiv(hi.y, step) + 1;
    const int w = x1 - x0 + 1;
    std::vector<glm::vec3> p;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const glm::vec2 q(static_cast<float>(x) * step, static_cast<float>(y) * step);
            p.emplace_back(q, HeightAt(q));
        }
    }
    for (int y = 0; y < y1 - y0; ++y) {
        for (int x = 0; x < x1 - x0; ++x) {
            const size_t i = static_cast<size_t>(y * w + x), n = static_cast<size_t>(w);
            for (size_t k : {i, i + 1, i + n + 1, i, i + n + 1, i + n}) out.push_back(p[k]);
        }
    }
}

// --------------------------------------------------------------------------------------------------- Season and weather

void TerrainWorld::UpdateAtmosphere(float timeSeconds, bool playing) {
    const float dt = lastTime_ >= 0.0f ? std::clamp(timeSeconds - lastTime_, 0.0f, 0.1f) : 0.0f;
    lastTime_ = timeSeconds;
    lastDt_ = dt;
    playClock_ = playing ? playClock_ + dt : 0.0f;
    if (!playing) settings_.weather = applied_.weather; // The automatic weather only exists in the game
    season_ = static_cast<float>(settings_.season);
    if (playing && settings_.seasonAuto) {
        const float t = playClock_ / (settings_.seasonMinutes * 60.0f);
        season_ = std::fmod(season_ + std::floor(t) + Smooth(0.7f, 1.0f, t - std::floor(t)), 4.0f); // Calm season, then a gradual change
    }
    const float rate = playing ? dt * 0.12f : 1.0f;
    for (size_t i = 0; i < weather_.size(); ++i) {
        const float target = static_cast<int>(i) == settings_.weather ? 1.0f : 0.0f;
        weather_[i] += std::clamp(target - weather_[i], -rate, rate);
    }

    std::array<float, 4> sw{};
    const int s0 = static_cast<int>(season_) & 3;
    const float sf = season_ - std::floor(season_);
    sw[static_cast<size_t>(s0)] = 1.0f - sf;
    sw[static_cast<size_t>((s0 + 1) & 3)] += sf;
    struct SeasonLook { glm::vec3 ground, leaf, light; float turn, loss, snow; };
    static const SeasonLook kSeason[4] = {
        {{1.02f, 1.10f, 0.94f}, {1.12f, 1.14f, 0.98f}, {1.00f, 1.00f, 0.98f}, 0.0f, 0.0f, 0.0f},
        {{1.00f, 1.00f, 1.00f}, {1.00f, 1.00f, 1.00f}, {1.04f, 1.01f, 0.94f}, 0.0f, 0.0f, 0.0f},
        {{1.16f, 0.94f, 0.76f}, {1.00f, 1.00f, 1.00f}, {1.04f, 0.97f, 0.86f}, 1.0f, 0.15f, 0.0f},
        {{0.96f, 0.92f, 0.90f}, {0.90f, 0.86f, 0.80f}, {0.92f, 0.96f, 1.06f}, 1.0f, 1.0f, 0.72f}};
    struct WeatherLook { glm::vec3 top, horizon, light; float cloud, rain, snowfall, wet, view, reach, veil; }; // view: part of the view distance, at least reach meters
    static const WeatherLook kWeather[kTerrainWeatherCount] = {
        {{0.24f, 0.44f, 0.72f}, {0.78f, 0.80f, 0.72f}, {1.00f, 1.00f, 1.00f}, 0.34f, 0.0f, 0.0f, 0.0f, 1.00f, 0.0f, 0.0f},
        {{0.42f, 0.50f, 0.60f}, {0.70f, 0.72f, 0.70f}, {0.84f, 0.86f, 0.90f}, 0.72f, 0.0f, 0.0f, 0.0f, 0.85f, 300.0f, 0.0f},
        {{0.34f, 0.39f, 0.45f}, {0.52f, 0.56f, 0.58f}, {0.66f, 0.70f, 0.76f}, 0.92f, 0.6f, 0.0f, 0.8f, 0.55f, 260.0f, 0.1f},
        {{0.18f, 0.21f, 0.27f}, {0.34f, 0.38f, 0.42f}, {0.48f, 0.53f, 0.62f}, 1.00f, 1.0f, 0.0f, 1.0f, 0.42f, 220.0f, 0.1f},
        {{0.60f, 0.64f, 0.66f}, {0.70f, 0.73f, 0.73f}, {0.80f, 0.83f, 0.86f}, 0.90f, 0.0f, 0.0f, 0.25f, 0.075f, 110.0f, 1.0f},
        {{0.58f, 0.63f, 0.70f}, {0.78f, 0.82f, 0.87f}, {0.82f, 0.87f, 0.95f}, 0.90f, 0.0f, 0.8f, 0.0f, 0.45f, 220.0f, 0.5f}};

    TerrainAtmosphere a;
    a.skyTop = a.skyHorizon = a.lightTint = a.groundTint = a.leafTint = glm::vec3(0.0f);
    a.cloud = 0.0f;
    glm::vec3 seasonLight(0.0f);
    for (size_t i = 0; i < 4; ++i) {
        a.groundTint += kSeason[i].ground * sw[i];
        a.leafTint += kSeason[i].leaf * sw[i];
        seasonLight += kSeason[i].light * sw[i];
        a.leafTurn += kSeason[i].turn * sw[i];
        a.leafLoss += kSeason[i].loss * sw[i];
        a.snow += kSeason[i].snow * sw[i];
    }
    float sum = 0.0f, view = 0.0f;
    for (float w : weather_) sum += Smooth(0.0f, 1.0f, w);
    for (size_t i = 0; i < weather_.size(); ++i) {
        const float w = Smooth(0.0f, 1.0f, weather_[i]) / std::max(sum, 1e-4f);
        a.skyTop += kWeather[i].top * w;
        a.skyHorizon += kWeather[i].horizon * w;
        a.lightTint += kWeather[i].light * w;
        a.cloud += kWeather[i].cloud * w;
        a.rain += kWeather[i].rain * w;
        a.snowfall += kWeather[i].snowfall * w;
        a.wet += kWeather[i].wet * w;
        a.veil += kWeather[i].veil * w;
        // Blended as a proportion: the fog closes in at an even pace
        view += std::log(std::min(std::max(settings_.viewDistance * kWeather[i].view, kWeather[i].reach), settings_.viewDistance)) * w;
    }
    a.snow = std::max(a.snow, 0.6f * a.snowfall);
    a.lightTint *= seasonLight;
    a.skyHorizon *= glm::mix(glm::vec3(1.0f), seasonLight, 0.7f);
    a.hazeEnd = std::exp(view) * 0.98f;
    a.hazeStart = a.hazeEnd * Lerp(0.6f, 0.02f, settings_.haze);
    a.wind = settings_.windStrength * (1.0f + a.rain);
    if (city_) { // The city has day and night
        const float h = city_->Hour();
        const float day = Smooth(5.4f, 7.6f, h) * Smooth(20.6f, 18.2f, h);
        const float gold = std::max(Smooth(1.5f, 0.0f, std::abs(h - 6.6f)), Smooth(1.7f, 0.0f, std::abs(h - 19.0f))) * (1.0f - 0.7f * a.cloud);
        a.night = 1.0f - day;
        a.dayTint = glm::mix(glm::vec3(0.34f, 0.37f, 0.56f), glm::vec3(1.0f), day) * glm::mix(glm::vec3(1.0f), glm::vec3(1.12f, 0.80f, 0.58f), gold);
        a.lightTint *= a.dayTint;
        a.skyTop = glm::mix(glm::vec3(0.020f, 0.030f, 0.075f) + a.skyTop * 0.03f, a.skyTop, day);
        a.skyHorizon = glm::mix(glm::vec3(0.105f, 0.095f, 0.135f) + a.skyHorizon * 0.05f, a.skyHorizon, day); // Glow of the city lights
        a.skyTop = glm::mix(a.skyTop, glm::vec3(0.34f, 0.26f, 0.40f), 0.45f * gold);
        a.skyHorizon = glm::mix(a.skyHorizon, glm::vec3(0.95f, 0.52f, 0.28f), 0.62f * gold);
    }
    atmosphere_ = a;
}

/// The ground around a city when there is no procedural terrain: calm countryside. Season, weather and view distances are shared.
static TerrainSettings GroundOf(const Scene& scene) {
    TerrainSettings t = scene.terrain;
    if (scene.city.enabled) {
        if (!t.enabled) {
            TerrainSettings calm;
            calm.seed = scene.city.seed;
            calm.hillHeight = 9.0f;
            calm.mountainAmount = calm.cliffAmount = calm.landmarkHills = 0.0f;
            calm.riverAmount = calm.seaAmount = calm.lakeSize = calm.pondAmount = 0.0f;
            calm.paths = false;
            double v[64] = {};
            int n = 0;
            VisitTerrainShape(calm, [&](auto& q) { v[n++] = static_cast<double>(q); });
            n = 0;
            VisitTerrainShape(t, [&](auto& q) { q = static_cast<std::decay_t<decltype(q)>>(v[n++]); });
            t.seed = calm.seed;
            t.infinite = true;
            t.baseSizeMeters = scene.city.sizeMeters + (scene.city.infinite ? 0.0f : 500.0f);
        } else {
            t.infinite = t.infinite || scene.city.infinite;
            t.baseSizeMeters = std::max(t.baseSizeMeters, scene.city.sizeMeters + 200.0f);
        }
    }
    t.enabled = true;
    ClampTerrainSettings(t);
    return t;
}

void SyncTerrain(Scene& scene) {
    if (!scene.terrain.enabled && !scene.city.enabled) {
        scene.terrainWorld.reset();
        return;
    }
    ClampTerrainSettings(scene.terrain);
    ClampCitySettings(scene.city);
    const TerrainSettings ground = GroundOf(scene);
    std::shared_ptr<CityWorld> city = scene.terrainWorld ? scene.terrainWorld->City() : nullptr;
    const auto kit = GetAssetKit(scene.landBase, scene.cityBase);
    const bool sameKit = scene.terrainWorld && &scene.terrainWorld->Kit() == kit.get();
    const bool sameCity = scene.city.enabled ? city && sameKit && SameCityShape(city->Plan().Settings(), scene.city) : !city;
    if (!sameCity) city = scene.city.enabled ? std::make_shared<CityWorld>(scene.city, kit) : nullptr;
    if (city) city->ApplyLive(scene.city);
    if (!scene.terrainWorld || !sameKit || !sameCity || !SameTerrainShape(scene.terrainWorld->Generator().Settings(), ground)) {
        scene.terrainWorld = std::make_shared<TerrainWorld>(ground, city, kit);
    } else {
        scene.terrainWorld->ApplyLook(ground);
    }
}

} // namespace oge
