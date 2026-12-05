// "Base de Blender" of Extras Animados. The .blend uses the same format as the generators' bases
// (scripts/oge_base_bridge.py), with one collection per weapon or adornment type.

#include "extras/extra_base.hpp"

#include "procgen/asset_kit.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <mutex>

namespace oge {

namespace {

const char* kWeaponNames[kExtraWeaponCount] = {"Ninguna", "Espada", "Mandoble", "Daga", "Katana", "Estoque", "Sable", "Hacha", "Martillo", "Lanza", "Guadaña", "Báculo", "Varita",
                                               "Arco", "Escudo", "Sable de energía", "Pistola", "Rifle", "Garras", "Abanico", "Paraguas", "Espada musical", "Orbe", "Bastón"};
const char* kOrnamentNames[7] = {"Ninguno", "Alas", "Halo", "Corona", "Cuernos", "Visor", "Propulsores"};
} // namespace

bool SplitExtrasKey(const std::string& key, bool& weapon, int& index) {
    const auto slash = key.find('/');
    if (slash == std::string::npos) return false;
    const std::string group = key.substr(0, slash);
    weapon = group == "weapon";
    if (!weapon && group != "ornament") return false;
    index = std::atoi(key.c_str() + slash + 1);
    return weapon ? index > 0 && index < kExtraWeaponCount : index > 0 && index < 7;
}


std::map<std::string, ExtraSettings> ExtrasBaseSlots(const std::vector<AnimExtra>& extras) {
    std::map<std::string, ExtraSettings> out;
    for (const AnimExtra& e : extras) {
        if (e.s.weapon > 0 && e.s.weapon < kExtraWeaponCount) out.emplace("weapon/" + std::to_string(e.s.weapon), e.s);
        if (e.s.ornament > 0 && e.s.ornament < 7) out.emplace("ornament/" + std::to_string(e.s.ornament), e.s);
    }
    return out;
}

std::string ExtrasSlotName(const std::string& key) {
    bool weapon = false;
    int i = 0;
    if (!SplitExtrasKey(key, weapon, i)) return key;
    return weapon ? kWeaponNames[i] : kOrnamentNames[i];
}

namespace {

std::shared_ptr<const ExtraKit> BuildExtraKit(const std::shared_ptr<const AssetBase>& base) {
    static std::atomic<uint32_t> nextId{1};
    auto kit = std::make_shared<ExtraKit>();
    kit->id = nextId++;
    kit->base = base;
    BaseModels models;
    if (!ReadBaseModels(base->bytes, models)) {
        kit->messages.push_back("No se pudieron leer los modelos guardados: se usan los generados");
        return kit;
    }
    kit->messages = models.messages;
    for (const BaseOwnSlot& s : models.slots) {
        bool weapon = false;
        int index = 0;
        if (!SplitExtrasKey(s.key, weapon, index)) continue;
        ExtraKit::Slot slot;
        slot.native = s.originals ? 1u : 0u;
        for (const BaseOwnModel& m : s.models) {
            ExtraShape shape;
            const size_t tris = m.material.size();
            shape.zMin = 1e9f;
            shape.zMax = -1e9f;
            for (size_t i = 0; i < m.pos.size() && i / 3 < tris; ++i) {
                const BaseMaterialInfo& mat = models.materials[static_cast<size_t>(std::clamp<int32_t>(m.material[i / 3], 0, static_cast<int32_t>(models.materials.size()) - 1))];
                ExtraShapeVertex v;
                v.pos = m.pos[i];
                v.normal = m.normal[i];
                v.piece = static_cast<uint16_t>(i / 3 * 8 / std::max<size_t>(tris, 1));
                int part = 0, edge = 0;
                if (mat.layer >= 0 && mat.role.size() >= 4 && mat.role[0] == 'x' && mat.role[2] == '.') {
                    part = mat.role[1] - '0';
                    edge = mat.role[3] == '1' ? 1 : 0;
                    v.part = static_cast<ExtraPart>(std::clamp(part, 0, 4));
                    v.edge = edge ? 1.0f : 0.0f;
                } else { // A material of the user: its colour and its light
                    v.hasOwn = true;
                    v.own = glm::clamp(m.color[i], glm::vec3(0.0f), glm::vec3(1.0f));
                    v.ownGlow = std::clamp(mat.emission, 0.0f, 4.0f) * 0.5f;
                    if (v.ownGlow > 0.05f) v.part = ExtraPart::Glow;
                }
                shape.zMin = std::min(shape.zMin, v.pos.z);
                shape.zMax = std::max(shape.zMax, v.pos.z);
                shape.verts.push_back(v);
            }
            if (shape.verts.empty()) continue;
            slot.own.push_back(std::move(shape));
            ++kit->models;
        }
        if (!slot.own.empty() || slot.native == 0) kit->slots[s.key] = std::move(slot);
    }
    return kit;
}

} // namespace

std::shared_ptr<const ExtraKit> GetExtraKit(const std::shared_ptr<const AssetBase>& base) {
    if (!base || base->bytes.empty()) return nullptr;
    static std::mutex mutex;
    static std::array<std::weak_ptr<const ExtraKit>, 3> recent;
    static size_t turn = 0;
    std::lock_guard<std::mutex> lock(mutex);
    for (const auto& r : recent) {
        if (auto k = r.lock(); k && k->base == base) return k;
    }
    auto k = BuildExtraKit(base);
    recent[turn++ % recent.size()] = k;
    return k;
}

ExtraShape MakeExtraShape(const ExtraKit* kit, bool weapon, const ExtraSettings& s) {
    ExtraShape built = weapon ? BuildExtraWeapon(s) : BuildExtraOrnament(s);
    const int index = weapon ? s.weapon : s.ornament;
    if (!kit || index <= 0) return built;
    const auto it = kit->slots.find((weapon ? "weapon/" : "ornament/") + std::to_string(index));
    if (it == kit->slots.end() || it->second.own.empty()) return built;
    const uint32_t n = it->second.native + static_cast<uint32_t>(it->second.own.size());
    const uint32_t k = static_cast<uint32_t>(std::max(s.seed, 1)) % n;
    if (k < it->second.native) return built;
    ExtraShape own = it->second.own[k - it->second.native];
    // Where the trail and the shots start follow the new length
    const float from = std::max(built.zMax, 1e-3f), to = std::max(own.zMax, 1e-3f), stretch = to / from;
    own.trailBase = built.trailBase;
    own.trailTip = glm::vec3(built.trailTip.x, built.trailTip.y, built.trailTip.z * stretch);
    own.muzzle = glm::vec3(built.muzzle.x, built.muzzle.y, built.muzzle.z * stretch);
    own.alongArm = built.alongArm;
    if (own.zMax <= own.zMin) own.zMax = own.zMin + 1.0f;
    return own;
}

} // namespace oge
