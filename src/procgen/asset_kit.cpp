#include "procgen/asset_kit.hpp"

#include "procgen/city_build.hpp"
#include "procgen/terrain_noise.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stb_image.h>

namespace oge {

using namespace procgen;
using V2 = glm::vec2;
using V3 = glm::vec3;

namespace {

constexpr float kPersonHeight = 1.765f;

struct RawMaterial {
    std::string name, role;
    int layer = -1;             // >= 0: untouched material of the built-in style
    V3 color{1.0f};
    float emission = 0.0f;
    int image = -1;
};

struct RawLod {
    std::vector<float> v;       // 12 per corner: position, normal, uv, colour, wind (-1: not painted)
    std::vector<int32_t> mat;   // One per triangle
    size_t Corners() const { return v.size() / 12; }
    V3 Pos(size_t i) const { return {v[i * 12], v[i * 12 + 1], v[i * 12 + 2]}; }
};

struct RawModel {
    std::string name;
    RawLod lod[2];
};

struct RawSlot {
    std::string key;
    uint32_t originals = 0;     // Bit per built-in variant that is still there
    std::vector<RawModel> models;
};

struct RawBase {
    std::vector<AssetImage> images;
    std::vector<RawMaterial> materials;
    std::vector<RawSlot> slots;
    std::vector<std::pair<std::string, int>> textures;
    std::vector<std::string> messages;
};

struct Reader {
    const uint8_t* p;
    size_t left;
    bool ok = true;
    void Bytes(void* out, size_t n) {
        if (n == 0) return;
        if (!ok || n > left) {
            ok = false;
            std::memset(out, 0, n);
            return;
        }
        std::memcpy(out, p, n);
        p += n;
        left -= n;
    }
    template <typename T>
    T Pod() {
        T v{};
        Bytes(&v, sizeof(T));
        return v;
    }
    /// Number of things of at least that many bytes each.
    uint32_t Count(size_t each) {
        const uint32_t n = Pod<uint32_t>();
        if (n > left / each) ok = false;
        return ok ? n : 0;
    }
    std::string Text() {
        std::string s(Count(1), '\0');
        Bytes(s.data(), s.size());
        return s;
    }
};

bool Parse(const std::vector<uint8_t>& file, RawBase& out) {
    if (file.size() < 12 || std::memcmp(file.data(), "OGEK", 4) != 0) return false;
    uint32_t version = 0, size = 0;
    std::memcpy(&version, file.data() + 4, 4);
    std::memcpy(&size, file.data() + 8, 4);
    if (version != 1 || size > (1u << 30)) return false;
    std::vector<uint8_t> raw(size);
    if (stbi_zlib_decode_buffer(reinterpret_cast<char*>(raw.data()), static_cast<int>(size), reinterpret_cast<const char*>(file.data() + 12), static_cast<int>(file.size() - 12)) != static_cast<int>(size)) return false;
    Reader r{raw.data(), raw.size()};
    for (uint32_t i = 0, n = r.Count(16); i < n && r.ok; ++i) {
        AssetImage im;
        r.Pod<uint32_t>();
        r.Pod<uint32_t>();
        im.cut = r.Pod<uint32_t>() != 0;
        std::vector<uint8_t> png(r.Count(1));
        r.Bytes(png.data(), png.size());
        int channels = 0;
        stbi_set_flip_vertically_on_load_thread(0);
        if (uint8_t* px = stbi_load_from_memory(png.data(), static_cast<int>(png.size()), &im.w, &im.h, &channels, 4)) {
            im.px.assign(px, px + static_cast<size_t>(im.w) * static_cast<size_t>(im.h) * 4);
            stbi_image_free(px);
        } else {
            im.w = im.h = 1;
            im.px.assign(4, 255);
        }
        out.images.push_back(std::move(im));
    }
    for (uint32_t i = 0, n = r.Count(32); i < n && r.ok; ++i) {
        RawMaterial m;
        m.name = r.Text();
        m.role = r.Text();
        m.layer = r.Pod<int32_t>();
        m.color = r.Pod<V3>();
        m.emission = r.Pod<float>();
        m.image = r.Pod<int32_t>();
        if (m.image >= static_cast<int>(out.images.size())) m.image = -1;
        out.materials.push_back(std::move(m));
    }
    for (uint32_t i = 0, n = r.Count(12); i < n && r.ok; ++i) {
        RawSlot s;
        s.key = r.Text();
        s.originals = r.Pod<uint32_t>();
        for (uint32_t k = 0, models = r.Count(12); k < models && r.ok; ++k) {
            RawModel m;
            m.name = r.Text();
            for (RawLod& l : m.lod) {
                const uint32_t tris = r.Count(148);
                l.v.resize(static_cast<size_t>(tris) * 36);
                l.mat.resize(tris);
                r.Bytes(l.v.data(), l.v.size() * 4);
                r.Bytes(l.mat.data(), l.mat.size() * 4);
                for (float& f : l.v) {
                    if (!std::isfinite(f)) f = 0.0f;
                }
                for (int32_t& t : l.mat) {
                    if (t < 0 || t >= static_cast<int>(out.materials.size())) t = 0;
                }
            }
            if (!out.materials.empty() && !m.lod[0].mat.empty()) s.models.push_back(std::move(m));
        }
        out.slots.push_back(std::move(s));
    }
    for (uint32_t i = 0, n = r.Count(8); i < n && r.ok; ++i) {
        std::string key = r.Text();
        const uint32_t image = r.Pod<uint32_t>();
        if (image < out.images.size()) out.textures.emplace_back(std::move(key), static_cast<int>(image));
    }
    for (uint32_t i = 0, n = r.Count(4); i < n && r.ok; ++i) out.messages.push_back(r.Text());
    return r.ok;
}

struct Bounds {
    V3 lo{1e9f}, hi{-1e9f};
    void Add(const V3& p) {
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    V3 Size() const { return hi - lo; }
    V3 Mid() const { return (hi + lo) * 0.5f; }
};

Bounds BoundsOf(const std::vector<CityVertex>& v) {
    Bounds b;
    for (const auto& q : v) b.Add(q.pos);
    return b;
}

Bounds BoundsOf(const RawLod& l) {
    Bounds b;
    for (size_t i = 0; i < l.Corners(); ++i) b.Add(l.Pos(i));
    return b;
}

enum class Family { Prop, Building, Vehicle, Person };

struct Loader {
    AssetKit& kit;
    size_t side;                // 0 land, 1 city
    RawBase raw;
    std::vector<int> layerOf;   // Layer of every image (-1: not uploaded yet)

    void Say(std::string s) { kit.messages[side].push_back(std::move(s)); }

    int Layer(int image) {
        if (image < 0) return kOwnWhite;
        int& l = layerOf[static_cast<size_t>(image)];
        if (l < 0) {
            if (kit.layers.size() >= (side == 1 ? 127u : 250u)) {
                Say("Demasiadas texturas distintas: algunas se ven en blanco");
                return l = kOwnWhite;
            }
            l = static_cast<int>(kit.layers.size());
            kit.layers.push_back(raw.images[static_cast<size_t>(image)]);
        }
        return l;
    }

    /// Consecutive layers for an animated texture. frames ends as 1 when there is no room.
    int LayerRun(int image, int& frames) {
        if (image < 0 || image + frames > static_cast<int>(raw.images.size())) frames = 1;
        if (frames <= 1) return Layer(image);
        int& l = layerOf[static_cast<size_t>(image)];
        if (l < 0 && kit.layers.size() + static_cast<size_t>(frames) > 127u) {
            Say("Demasiadas texturas animadas: algunas se ven quietas");
            frames = 1;
            return Layer(image);
        }
        if (l < 0) {
            l = static_cast<int>(kit.layers.size());
            for (int i = 0; i < frames; ++i) kit.layers.push_back(raw.images[static_cast<size_t>(image + i)]);
            runs.push_back(l);
        } else if (std::find(runs.begin(), runs.end(), l) == runs.end()) {
            frames = 1;
        }
        return l;
    }
    std::vector<int> runs; // First layers of the animated textures

    /// Size, origin and resting point that make sense. ref: size of the built-in version. buried: least height under the ground.
    void Settle(RawModel& m, const V3& ref, bool keepOrigin, bool anySize, float buried = 0.0f) {
        const Bounds b = BoundsOf(m.lod[0]);
        const float size = std::max({b.Size().x, b.Size().y, b.Size().z, 1e-5f}), want = std::max({ref.x, ref.y, ref.z, 0.05f}), ratio = size / want;
        float k = 1.0f;
        if (anySize ? (size < 2.0f || size > 400.0f) : (ratio > 5.0f || ratio < 0.2f)) {
            k = want / size;
            char text[200];
            std::snprintf(text, sizeof(text), "'%.80s' mide %.2f m: OGE lo usa a %.2f m", m.name.c_str(), size, want);
            Say(text);
        }
        const float h = std::max(b.Size().z, 1e-5f);
        V3 from(0.0f);
        const bool good = b.lo.x <= 0.0f && b.lo.y <= 0.0f && b.hi.x >= 0.0f && b.hi.y >= 0.0f && b.lo.z > -0.35f * h && b.lo.z < 0.1f * h;
        if (!keepOrigin) {
            from = V3(V2(b.Mid()), b.lo.z);
        } else if (!good) { // Where it touches the ground
            Bounds foot;
            for (size_t i = 0; i < m.lod[0].Corners(); ++i) {
                const V3 p = m.lod[0].Pos(i);
                if (p.z < b.lo.z + 0.06f * h) foot.Add(p);
            }
            from = V3(V2(foot.Mid()), b.lo.z);
        }
        if (buried > 0.0f) from.z = std::max(from.z, b.lo.z + buried / k);
        for (RawLod& l : m.lod) {
            for (size_t i = 0; i < l.Corners(); ++i) {
                for (int c = 0; c < 3; ++c) {
                    float& x = l.v[i * 12 + static_cast<size_t>(c)];
                    x = (x - from[c]) * k;
                }
            }
        }
    }

    // ------------------------------------------------------------------------------------------------------- Plants

    std::vector<TerrainAssetVertex> PlantMesh(const RawLod& l, TerrainAsset asset, float height) {
        std::vector<TerrainAssetVertex> out;
        out.reserve(l.Corners());
        const bool tree = asset <= TerrainAsset::Cactus, soft = asset == TerrainAsset::Bush || asset == TerrainAsset::Fern || asset == TerrainAsset::Flower ||
                          asset == TerrainAsset::Reed || asset == TerrainAsset::Grass || asset == TerrainAsset::DryBush;
        const bool seasons = asset != TerrainAsset::Pine && asset != TerrainAsset::Cactus && asset != TerrainAsset::DeadTree;
        for (size_t i = 0; i < l.Corners(); ++i) {
            const float* v = &l.v[i * 12];
            const RawMaterial& m = raw.materials[static_cast<size_t>(l.mat[i / 3])];
            TerrainAssetVertex q;
            q.pos = {v[0], v[1], v[2]};
            q.normal = {v[3], v[4], v[5]};
            q.own = glm::vec4(v[8], v[9], v[10], -1.0f);
            if (m.layer >= 0) {
                q.uv = TerrainAtlasUv(std::min(m.layer, 15), glm::clamp(V2(v[6], v[7]), 0.0f, 1.0f));
                q.surface = m.role.size() > 1 ? static_cast<float>(std::clamp(m.role[1] - '0', 0, 3)) : 0.0f;
                q.sway = soft || q.surface > 0.5f ? 0.3f : 0.0f;
            } else {
                q.uv = {v[6], v[7]};
                q.own = glm::vec4(V3(q.own) * m.color, static_cast<float>(Layer(m.image)));
                const bool cut = m.image >= 0 && raw.images[static_cast<size_t>(m.image)].cut;
                const bool leaf = m.role == "leaf" || (cut && (tree || asset == TerrainAsset::Bush));
                if (asset == TerrainAsset::Grass || asset == TerrainAsset::Reed || asset == TerrainAsset::Fern) q.surface = static_cast<float>(TerrainSurface::OwnGrass);
                else if (leaf && seasons) q.surface = static_cast<float>(cut ? TerrainSurface::OwnCard : TerrainSurface::OwnLeaf);
                q.sway = soft || leaf ? 0.3f : 0.0f;
                q.glow = std::min(m.emission, 4.0f);
            }
            if (v[11] >= 0.0f) q.sway = v[11];
            if (soft && q.pos.z > 0.03f * height) q.sway = std::max(q.sway, 0.01f); // Everything in it bends together
            out.push_back(q);
        }
        return out;
    }

    TerrainAssetMesh Plant(RawModel& src, TerrainAsset asset) {
        const TerrainAssetMesh& native = TerrainAssetLibrary::Instance().Get(asset, 0);
        // Slopes would leave a gap under it
        const bool rock = asset == TerrainAsset::Boulder || asset == TerrainAsset::RockSmall || asset == TerrainAsset::RockTall;
        const float buried = rock ? native.height * 0.2f : asset <= TerrainAsset::Signpost ? std::min(0.2f, native.height * 0.1f) : 0.0f;
        Settle(src, V3(native.radius * 2.0f, native.radius * 2.0f, native.height), true, false, buried);
        TerrainAssetMesh m;
        const float top = BoundsOf(src.lod[0]).hi.z;
        m.near_ = PlantMesh(src.lod[0], asset, top);
        if (asset <= TerrainAsset::Cactus) m.far_ = PlantMesh(src.lod[1], asset, top);
        m.radius = m.height = 0.1f;
        for (const auto& v : m.near_) {
            m.radius = std::max(m.radius, glm::length(V2(v.pos)));
            m.height = std::max(m.height, v.pos.z);
        }
        if (native.trunkRadius > 0.0f) { // Trunk: what is not a leaf at the height of a person
            std::vector<float> r;
            float leaves = m.height;
            const float z0 = std::min(0.4f, m.height * 0.1f), z1 = std::max(std::min(1.8f, m.height * 0.4f), z0 + 0.1f);
            for (size_t i = 0; i + 2 < m.near_.size(); i += 3) {
                const V3 t[3] = {m.near_[i].pos, m.near_[i + 1].pos, m.near_[i + 2].pos};
                const float lo = std::min({t[0].z, t[1].z, t[2].z}), hi = std::max({t[0].z, t[1].z, t[2].z});
                if (m.near_[i].surface > 0.5f) {
                    leaves = std::min(leaves, lo);
                } else if (lo < z1 && hi > z0) {
                    for (const V3& p : t) {
                        if (p.z < z1 + 0.5f) r.push_back(glm::length(V2(p)));
                    }
                }
            }
            m.trunkRadius = native.trunkRadius;
            if (!r.empty()) {
                std::nth_element(r.begin(), r.begin() + static_cast<std::ptrdiff_t>(r.size() / 2), r.end());
                m.trunkRadius = std::clamp(r[r.size() / 2], 0.06f, std::max(m.radius * 0.6f, 0.07f));
            }
            m.trunkHeight = std::clamp(leaves, m.height * 0.35f, m.height);
        } else if (!native.hull.empty()) { // Extreme points: enough for a convex shape
            for (int i = 0; i < 40; ++i) {
                const float z = 1.0f - (2.0f * static_cast<float>(i) + 1.0f) / 40.0f, a = 2.399963f * static_cast<float>(i), w = std::sqrt(1.0f - z * z);
                const V3 d(std::cos(a) * w, std::sin(a) * w, z);
                const auto best = std::max_element(m.near_.begin(), m.near_.end(), [&](const auto& p, const auto& q) { return glm::dot(p.pos, d) < glm::dot(q.pos, d); });
                if (std::find(m.hull.begin(), m.hull.end(), best->pos) == m.hull.end()) m.hull.push_back(best->pos);
            }
        }
        return m;
    }

    // --------------------------------------------------------------------------------------------------------- City

    V3 Sample(const RawMaterial& m, const V2& uv) const {
        if (m.image < 0) return V3(1.0f);
        const AssetImage& im = raw.images[static_cast<size_t>(m.image)];
        const int x = std::clamp(static_cast<int>((uv.x - std::floor(uv.x)) * static_cast<float>(im.w)), 0, im.w - 1);
        const int y = std::clamp(static_cast<int>((uv.y - std::floor(uv.y)) * static_cast<float>(im.h)), 0, im.h - 1);
        const uint8_t* p = &im.px[(static_cast<size_t>(y) * static_cast<size_t>(im.w) + static_cast<size_t>(x)) * 4];
        return V3(p[0], p[1], p[2]) / 255.0f;
    }

    /// Cars and people look at +x inside the engine. Everything looks at -y in Blender.
    static V3 Turn(const V3& p, bool turned) { return turned ? V3(-p.y, p.x, p.z) : p; }

    std::vector<CityVertex> CityMesh(const RawLod& l, Family family) {
        const bool turned = family == Family::Vehicle || family == Family::Person, car = family == Family::Vehicle;
        std::vector<CityVertex> out;
        out.reserve(l.mat.size() * 4);
        for (size_t t = 0; t < l.mat.size(); ++t) {
            const RawMaterial& m = raw.materials[static_cast<size_t>(l.mat[t])];
            const V3 mid = (l.Pos(t * 3) + l.Pos(t * 3 + 1) + l.Pos(t * 3 + 2)) / 3.0f;
            int kind = kCkCutout, layer = kOwnLayer + kOwnWhite, glow = 0, frames = 0;
            bool plain = false;  // Its texture turns into a colour per vertex
            bool rooms = false;  // Windows with a light per room
            V3 tint = m.color;
            if (m.layer >= 0) {  // "k<kind>.<glow>"
                layer = std::min(m.layer, kCityLayerCount - 1);
                if (m.role.size() > 1) kind = std::clamp(std::atoi(m.role.c_str() + 1), 0, static_cast<int>(kCkShoe));
                const size_t dot = m.role.find('.');
                if (dot != std::string::npos) glow = std::clamp(std::atoi(m.role.c_str() + dot + 1), 0, 255);
            } else if (car && m.role == "wheel") {
                kind = kCkWheelFront;
                plain = true;
            } else if (car && m.role == "glass") {
                kind = kCkTinted;
            } else if (car && m.role == "paint") {
                kind = kCkPaint;
                tint = V3(1.0f);
            } else if (car && (m.role == "head" || m.role == "tail")) {
                kind = m.role == "head" ? kCkHeadlight : kCkTaillight;
                plain = true;
            } else if (family == Family::Person) {
                kind = kCkOwnBody;
                layer = kOwnLayer + Layer(m.image);
            } else if (m.role.rfind("anim:", 0) == 0) { // Blender nodes turned into an animated texture
                int tenths = 30, shiny = 0;
                frames = 1;
                if (std::sscanf(m.role.c_str(), "anim:%d:%d:%d", &frames, &tenths, &shiny) != 3) frames = 1;
                frames = std::clamp(frames, 1, 32);
                layer = kOwnLayer + LayerRun(m.image, frames);
                kind = shiny ? kCkWater : m.emission > 0.0f ? kCkSign : kCkCutout;
                glow = std::clamp(tenths, 1, 255);
                tint = V3(1.0f);
            } else if (m.role == "glass") {
                kind = kCkWall;
                layer = kOwnLayer + kOwnGlass;
                rooms = true;
            } else if (m.role == "water") {
                kind = kCkWater;
                layer = kCtWater;
                tint = V3(1.0f);
            } else {
                layer = kOwnLayer + Layer(m.image);
                if (m.emission > 0.0f) kind = m.image >= 0 ? kCkSign : kCkNeon;
            }
            V2 room(0.0f);
            if (rooms) { // The middle of the longest edge is the same for both halves of a pane
                V3 pane = mid;
                float longest = 0.0f;
                for (size_t k = 0; k < 3; ++k) {
                    const V3 a = l.Pos(t * 3 + k), b = l.Pos(t * 3 + (k + 1) % 3);
                    if (glm::distance(a, b) <= longest) continue;
                    longest = glm::distance(a, b);
                    pane = (a + b) * 0.5f;
                }
                room = V2(std::floor((pane.x + pane.y * 1.7f) / 2.4f + 0.013f) + 0.5f, std::floor(pane.z / 3.0f + 0.013f) + 0.5f) * 0.5f;
            }
            for (size_t k = 0; k < 4; ++k) {
                const float* v = &l.v[(t * 3 + std::min<size_t>(k, 2)) * 12];
                CityVertex q;
                q.pos = Turn({v[0], v[1], v[2]}, turned);
                const V3 n = Turn({v[3], v[4], v[5]}, turned);
                for (int c = 0; c < 3; ++c) q.normal[static_cast<size_t>(c)] = static_cast<int8_t>(std::clamp(n[c], -1.0f, 1.0f) * 127.0f);
                q.normal[3] = 0;
                q.uv = {v[6], v[7]};
                V3 col = tint * V3(v[8], v[9], v[10]);
                if (plain) col *= Sample(m, q.uv);
                if (rooms) q.uv = room;
                for (int c = 0; c < 3; ++c) q.color[static_cast<size_t>(c)] = static_cast<uint8_t>(std::clamp(col[c] * 128.0f + 0.5f, 0.0f, 255.0f));
                q.misc = {static_cast<uint8_t>(layer), static_cast<uint8_t>(kind), static_cast<uint8_t>(frames), static_cast<uint8_t>(glow)};
                if (kind == kCkHeadlight || kind == kCkTaillight || kind == kCkSiren) q.misc[2] = Turn(mid, turned).y > 0.0f ? 1 : 0;
                if (family == Family::Person) q.normal[3] = std::abs(q.pos.y) < 0.012f ? int8_t{0} : q.pos.y > 0.0f ? int8_t{127} : int8_t{-127};
                out.push_back(q);
            }
        }
        return out;
    }

    static bool IsWheel(const CityVertex& q) { return q.misc[1] == kCkWheelFront || q.misc[1] == kCkWheelRear; }

    CityVehicleModel Vehicle(RawModel& src, CityVehicle type) {
        const CityVehicleModel& native = CityVehicleModelOf(type);
        Settle(src, native.half * 2.0f, false, false);
        CityVehicleModel m;
        m.own = true;
        m.mesh = CityMesh(src.lod[0], Family::Vehicle);
        m.far_ = CityMesh(src.lod[1], Family::Vehicle);
        m.half = BoundsOf(m.mesh).Size() * 0.5f;
        m.wheelRadius = native.wheelRadius;
        m.wheelBase = m.half.x * 1.2f;
        // Axles: groups of wheel points along the car
        std::vector<float> xs, ends;
        for (const auto& q : m.mesh) {
            if (IsWheel(q)) xs.push_back(q.pos.x);
        }
        if (xs.empty()) {
            Say("'" + src.name + "': ninguna pieza se llama rueda / wheel, asi que no giran");
            return m;
        }
        std::sort(xs.begin(), xs.end());
        for (size_t i = 0; i < xs.size(); ++i) {
            if (i + 1 == xs.size() || xs[i + 1] - xs[i] > 0.15f) ends.push_back(xs[i] + 0.01f);
        }
        std::vector<Bounds> wheels(ends.size() * 2); // Two per axle
        auto wheelOf = [&](const V3& p) -> const Bounds& {
            const size_t a = static_cast<size_t>(std::lower_bound(ends.begin(), ends.end(), p.x) - ends.begin());
            return wheels[std::min(a, ends.size() - 1) * 2 + (p.y > 0.0f ? 1u : 0u)];
        };
        for (const auto& q : m.mesh) {
            if (IsWheel(q)) const_cast<Bounds&>(wheelOf(q.pos)).Add(q.pos);
        }
        float first = 1e9f, last = -1e9f, radius = 0.0f;
        for (const Bounds& w : wheels) {
            if (w.hi.x < w.lo.x) continue;
            first = std::min(first, w.Mid().x);
            last = std::max(last, w.Mid().x);
            radius = std::max(radius, w.Size().z * 0.5f);
        }
        if (last - first > 0.8f) m.wheelBase = last - first;
        m.wheelRadius = std::clamp(radius, 0.1f, 1.2f);
        for (auto* mesh : {&m.mesh, &m.far_}) {
            for (auto& q : *mesh) {
                if (!IsWheel(q)) continue;
                const Bounds& w = wheelOf(q.pos);
                if (w.hi.x < w.lo.x) continue;
                const V3 c = w.Mid();
                q.uv = {c.x, c.z};
                q.normal[3] = static_cast<int8_t>(std::clamp(c.y * 63.0f, -127.0f, 127.0f));
                q.misc[1] = static_cast<uint8_t>(c.x > (first + last) * 0.5f ? kCkWheelFront : kCkWheelRear);
            }
        }
        return m;
    }

    CityPersonShape Person(RawModel& src) {
        Settle(src, V3(0.5f, 0.5f, kPersonHeight), false, false);
        CityPersonShape p;
        p.own = true;
        p.mesh = CityMesh(src.lod[0], Family::Person);
        p.far_ = CityMesh(src.lod[1], Family::Person);
        const float h = std::max(BoundsOf(p.mesh).hi.z, 0.1f);
        p.size = h / kPersonHeight;
        // Arms away from the body (T or A pose) are lowered
        V3 hand(0.0f);
        for (const auto& q : p.mesh) {
            if (q.pos.z > 0.45f * h && std::abs(q.pos.y) > std::abs(hand.y)) hand = q.pos;
        }
        const float y0 = 0.11f * h, z0 = 0.80f * h, open = std::atan2(std::abs(hand.y) - y0, z0 - hand.z);
        const bool lower = std::abs(hand.y) > 0.26f * h && open > 0.35f;
        const V2 axis(std::sin(open), -std::cos(open));
        for (auto* mesh : {&p.mesh, &p.far_}) {
            for (auto& q : *mesh) {
                const float s = q.pos.y > 0.0f ? 1.0f : -1.0f;
                bool arm = std::abs(q.pos.y) > 0.135f * h && q.pos.z > 0.36f * h && q.pos.z < 0.86f * h;
                if (lower) {
                    const V2 r(std::abs(q.pos.y) - y0, q.pos.z - z0);
                    const float along = glm::dot(r, axis), off = std::abs(r.x * axis.y - r.y * axis.x);
                    arm = along > 0.0f && off < 0.11f * h;
                    if (arm) {
                        const float a = -(open - 0.10f) * Smooth(0.0f, 0.05f * h, along), c = std::cos(a), k = std::sin(a);
                        q.pos.y = s * (y0 + r.x * c - r.y * k);
                        q.pos.z = z0 + r.x * k + r.y * c;
                        const float ny = static_cast<float>(q.normal[1]) * s, nz = static_cast<float>(q.normal[2]);
                        q.normal[1] = static_cast<int8_t>(std::clamp(s * (ny * c - nz * k), -127.0f, 127.0f));
                        q.normal[2] = static_cast<int8_t>(std::clamp(ny * k + nz * c, -127.0f, 127.0f));
                    }
                }
                if (q.misc[1] != kCkOwnBody) continue;
                if (arm) q.misc[1] = kCkOwnArm;
                else if (q.pos.z < 0.521f * h) q.misc[1] = kCkOwnLeg;
            }
        }
        return p;
    }

    CityOwnModel Thing(RawModel& src, const V3& ref, Family family) {
        Settle(src, ref, family == Family::Prop, family == Family::Building);
        CityOwnModel m;
        m.near_ = CityMesh(src.lod[0], family);
        m.far_ = CityMesh(src.lod[1], family);
        const Bounds b = BoundsOf(m.near_);
        m.lo = b.lo;
        m.hi = b.hi;
        Bounds shine;
        for (const auto& q : m.near_) {
            if (q.misc[1] == kCkNeon || q.misc[1] == kCkSign) shine.Add(q.pos);
        }
        if (shine.hi.z > 0.0f) m.light = shine.Mid();
        for (auto* mesh : {&m.near_, &m.far_}) { // Red, amber or green?
            for (auto& q : *mesh) {
                if (q.misc[1] == kCkSignal) q.misc[3] = static_cast<uint8_t>(q.color[1] < 60 ? 0 : q.color[0] > 80 ? 1 : 2);
            }
        }
        return m;
    }

    void Run() {
        layerOf.assign(raw.images.size(), -1);
        kit.messages[side] = raw.messages;
        for (const auto& [key, image] : raw.textures) {
            if (kit.textures.emplace(key, raw.images[static_cast<size_t>(image)]).second) ++kit.ownTextures[side];
        }
        for (RawSlot& s : raw.slots) {
            const size_t slash = s.key.find('/');
            const std::string group = s.key.substr(0, slash);
            const size_t index = slash == std::string::npos ? 0 : static_cast<size_t>(std::max(std::atoi(s.key.c_str() + slash + 1), 0));
            uint32_t kept = 0;
            for (uint32_t k = 0; k < 4; ++k) kept += (s.originals >> k) & 1u;
            if (s.models.empty() && kept == 0) continue;
            kit.ownModels[side] += static_cast<int>(s.models.size());
            if (group == "plant" && index < static_cast<size_t>(kTerrainAssetCount)) {
                auto& meshes = kit.plants.meshes[index];
                auto& choice = side == 0 ? kit.plants.land[index] : kit.plants.city[index];
                choice.clear();
                for (int v = 0; v < kTerrainAssetVariants; ++v) {
                    if ((s.originals >> v) & 1u) choice.push_back(v);
                }
                for (RawModel& m : s.models) {
                    choice.push_back(static_cast<int>(meshes.size()));
                    meshes.push_back(Plant(m, static_cast<TerrainAsset>(index)));
                }
            } else if (group == "car" && index < kit.vehicles.size()) {
                auto& list = kit.vehicles[index];
                if (kept == 0) list.clear();
                for (RawModel& m : s.models) list.push_back(Vehicle(m, static_cast<CityVehicle>(index)));
            } else if (group == "person") {
                std::vector<CityPersonShape> list;
                for (size_t v = 0; v < kit.people.size(); ++v) {
                    if ((s.originals >> v) & 1u) list.push_back(kit.people[v]);
                }
                for (RawModel& m : s.models) list.push_back(Person(m));
                kit.people = std::move(list);
            } else if (group == "prop" && index < kit.props.size()) {
                kit.props[index].native = kept;
                const V3 ref = BoundsOf(CityPropSample(static_cast<CityProp>(index))).Size();
                for (RawModel& m : s.models) kit.props[index].own.push_back(Thing(m, ref, Family::Prop));
            } else if (group == "building" && index < kit.buildings.size()) {
                kit.buildings[index].native = kept;
                for (RawModel& m : s.models) kit.buildings[index].own.push_back(Thing(m, V3(12.0f), Family::Building));
            }
        }
    }
};

/// Colour under the holes, so their edges never turn dark in the distance.
void FillHoles(AssetImage& im) {
    uint64_t sum[3] = {}, n = 0;
    for (size_t i = 0; i < im.px.size(); i += 4) {
        if (im.px[i + 3] < 128) continue;
        for (size_t c = 0; c < 3; ++c) sum[c] += im.px[i + c];
        ++n;
    }
    if (n == 0) return;
    for (size_t i = 0; i < im.px.size(); i += 4) {
        if (im.px[i + 3] >= 16) continue;
        for (size_t c = 0; c < 3; ++c) im.px[i + c] = static_cast<uint8_t>(sum[c] / n);
    }
}

std::shared_ptr<const AssetKit> BuildKit(const std::shared_ptr<const AssetBase>& land, const std::shared_ptr<const AssetBase>& city) {
    static std::atomic<uint32_t> nextId{1};
    auto kit = std::make_shared<AssetKit>();
    kit->id = nextId++;
    kit->land = land;
    kit->city = city;
    kit->plants = TerrainAssetLibrary::Instance();
    for (size_t i = 0; i < kit->vehicles.size(); ++i) kit->vehicles[i].push_back(CityVehicleModelOf(static_cast<CityVehicle>(i)));
    for (int i = 0; i < kCityPersonCount; ++i) kit->people.push_back({CityPersonModel(i), {}, 1.0f, false});
    kit->layers.resize(static_cast<size_t>(kOwnFirst));
    for (auto& l : kit->layers) l.w = l.h = 1;
    kit->layers[kOwnGlass].px = {74, 88, 100, 0};
    kit->layers[kOwnWhite].px = {255, 255, 255, 255};
    for (size_t side : {size_t{1}, size_t{0}}) { // The city first: its vertices reach fewer layers
        const auto& base = side == 0 ? land : city;
        if (!base || base->bytes.empty()) continue;
        Loader l{*kit, side, {}, {}};
        if (Parse(base->bytes, l.raw)) l.Run();
        else l.Say("No se pudieron leer los assets guardados: se usa el estilo original");
    }
    for (const auto& l : kit->layers) {
        while (kit->layerSize < 512 && kit->layerSize < std::max(l.w, l.h)) kit->layerSize *= 2;
    }
    for (auto& l : kit->layers) {
        if (l.cut) FillHoles(l);
        l = l.Resized(kit->layerSize, kit->layerSize);
    }
    return kit;
}

} // namespace

AssetImage AssetImage::Resized(int nw, int nh) const {
    if (nw == w && nh == h) return *this;
    AssetImage o;
    o.w = nw;
    o.h = nh;
    o.cut = cut;
    o.px.resize(static_cast<size_t>(nw) * static_cast<size_t>(nh) * 4);
    auto at = [&](int x, int y, size_t c) {
        return static_cast<float>(px[(static_cast<size_t>((y % h + h) % h) * static_cast<size_t>(w) + static_cast<size_t>((x % w + w) % w)) * 4 + c]);
    };
    const float sx = static_cast<float>(w) / static_cast<float>(nw), sy = static_cast<float>(h) / static_cast<float>(nh);
    const int nx = std::max(static_cast<int>(sx), 1), ny = std::max(static_cast<int>(sy), 1);
    for (int y = 0; y < nh; ++y) {
        for (int x = 0; x < nw; ++x) {
            uint8_t* d = &o.px[(static_cast<size_t>(y) * static_cast<size_t>(nw) + static_cast<size_t>(x)) * 4];
            const float fx = (static_cast<float>(x) + 0.5f) * sx - 0.5f, fy = (static_cast<float>(y) + 0.5f) * sy - 0.5f;
            for (size_t c = 0; c < 4; ++c) {
                float v = 0.0f;
                if (nx > 1 || ny > 1) { // Average of everything below the pixel
                    const int x0 = static_cast<int>(static_cast<float>(x) * sx), y0 = static_cast<int>(static_cast<float>(y) * sy);
                    for (int j = 0; j < ny; ++j) {
                        for (int i = 0; i < nx; ++i) v += at(x0 + i, y0 + j, c);
                    }
                    v /= static_cast<float>(nx * ny);
                } else {
                    const int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
                    const float tx = fx - std::floor(fx), ty = fy - std::floor(fy);
                    v = Lerp(Lerp(at(x0, y0, c), at(x0 + 1, y0, c), tx), Lerp(at(x0, y0 + 1, c), at(x0 + 1, y0 + 1, c), tx), ty);
                }
                d[c] = static_cast<uint8_t>(v + 0.5f);
            }
        }
    }
    return o;
}

std::shared_ptr<const AssetKit> GetAssetKit(const std::shared_ptr<const AssetBase>& land, const std::shared_ptr<const AssetBase>& city) {
    static const std::shared_ptr<const AssetKit> native = BuildKit(nullptr, nullptr);
    auto empty = [](const std::shared_ptr<const AssetBase>& b) { return !b || b->bytes.empty(); };
    if (empty(land) && empty(city)) return native;
    static std::mutex mutex;
    static std::array<std::weak_ptr<const AssetKit>, 4> recent; // One may be getting ready while another is in use
    static size_t turn = 0;
    auto find = [&]() -> std::shared_ptr<const AssetKit> {
        for (const auto& r : recent) {
            if (auto k = r.lock(); k && k->land == land && k->city == city) return k;
        }
        return nullptr;
    };
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (auto k = find()) return k;
    }
    auto k = BuildKit(land, city);
    std::lock_guard<std::mutex> lock(mutex);
    if (auto other = find()) return other;
    size_t slot = turn++ % recent.size();
    for (size_t i = 0; i < recent.size(); ++i) {
        if (recent[i].expired()) slot = i;
    }
    recent[slot] = k;
    return k;
}

bool ReadBaseModels(const std::vector<uint8_t>& bytes, BaseModels& out) {
    RawBase raw;
    if (!Parse(bytes, raw)) return false;
    out = {};
    out.messages = raw.messages;
    for (const RawMaterial& m : raw.materials) out.materials.push_back({m.name, m.role, m.layer, m.emission});
    auto sample = [&](int image, float u, float v) {
        if (image < 0) return V3(1.0f);
        const AssetImage& im = raw.images[static_cast<size_t>(image)];
        if (im.w <= 0 || im.h <= 0 || im.px.size() < static_cast<size_t>(im.w) * static_cast<size_t>(im.h) * 4) return V3(1.0f);
        const int x = ((static_cast<int>(std::floor(u * static_cast<float>(im.w))) % im.w) + im.w) % im.w;
        const int y = ((static_cast<int>(std::floor(v * static_cast<float>(im.h))) % im.h) + im.h) % im.h;
        const uint8_t* p = &im.px[(static_cast<size_t>(y) * static_cast<size_t>(im.w) + static_cast<size_t>(x)) * 4];
        return V3(p[0], p[1], p[2]) / 255.0f;
    };
    for (RawSlot& s : raw.slots) {
        BaseOwnSlot o;
        o.key = s.key;
        o.originals = s.originals;
        for (RawModel& m : s.models) {
            BaseOwnModel b;
            b.name = m.name;
            const RawLod& l = m.lod[0];
            for (size_t i = 0; i < l.Corners(); ++i) {
                const float* q = &l.v[i * 12];
                const RawMaterial& mat = raw.materials[static_cast<size_t>(l.mat[i / 3])];
                b.pos.push_back(V3(q[0], q[1], q[2]));
                const V3 n(q[3], q[4], q[5]);
                b.normal.push_back(glm::length(n) > 1e-6f ? glm::normalize(n) : V3(0.0f, 0.0f, 1.0f));
                b.color.push_back(mat.color * V3(q[8], q[9], q[10]) * sample(mat.image, q[6], q[7]));
            }
            b.material = l.mat;
            if (!b.material.empty()) o.models.push_back(std::move(b));
        }
        out.slots.push_back(std::move(o));
    }
    return true;
}

const AssetKit& DefaultAssetKit() {
    static const std::shared_ptr<const AssetKit> kit = GetAssetKit(nullptr, nullptr);
    return *kit;
}

} // namespace oge
