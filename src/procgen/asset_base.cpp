// The built-in style as plain data, for scripts/oge_base_bridge.py to turn into an editable .blend.

#include "procgen/asset_base.hpp"

#include "core/paths.hpp"
#include "import/blend_importer.hpp"
#include "procgen/asset_kit.hpp"
#include "procgen/city_build.hpp"
#include "procgen/terrain_generator.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <vector>

namespace oge {

namespace {

using V3 = glm::vec3;

const char* kTileNames[16] = {"Corteza", "Corteza de abedul", "Hojas grandes", "Agujas de pino", "Hojas pequeñas", "Pasto", "Helecho", "Flores",
                              "Juncos", "Roca", "Cactus", "Tablas", "Piedra de ruina", "Nenúfar", "Hongo", "Ramitas"};
const char* kGroundNames[kTerrainLayerCount] = {"Pasto del suelo", "Suelo de bosque", "Tierra", "Suelo de roca", "Arena", "Nieve", "Camino", "Barro"};
const char* kPlantNames[kTerrainAssetCount] = {"Roble", "Abedul", "Pino", "Sauce", "Acacia", "Árbol seco", "Cactus", "Roca grande", "Roca pequeña", "Roca alta", "Tronco caído", "Ruina", "Cartel de madera",
                                               "Arbusto", "Helecho", "Flor", "Junco", "Hongo", "Arbusto seco", "Nenúfar", "Pasto"};
const char* kCarNames[kCityVehicleCount] = {"Sedán", "Compacto", "Deportivo", "Muscle", "Todoterreno", "Pickup", "Furgoneta", "Taxi", "Policía", "Autobús", "Camión", "Clásico"};
const char* kPropNames[kCityPropCount] = {"Farola", "Farola de avenida", "Semáforo", "Banco", "Papelera", "Hidrante", "Buzón", "Cabina telefónica", "Periódicos", "Macetero", "Bolsas de basura", "Parada de autobús", "Fuente", "Palmera"};
const char* kBuildingNames[kCityBuildingCount] = {"Casa con jardín", "Casa humilde", "Departamentos", "Comercios", "Centro antiguo", "Rascacielos", "Hotel y casino", "Fábrica", "Escuela", "Hospital",
                                                  "Comisaría", "Bomberos", "Mercado", "Iglesia", "Gasolinera"};
const char* kLayerNames[kCtSigns] = {"Liso", "Asfalto", "Calle", "Avenida", "Paso de peatones", "Línea de alto", "Vereda", "Césped", "Adoquín", "Concreto", "Tierra", "Estacionamiento", "Cancha",
                                     "Techo plano", "Tejas oscuras", "Tejas rojas", "Tablones", "Estuco", "Ladrillo", "Chapa", "Panel", "Madera",
                                     "Fachada de casa", "Fachada de estuco", "Fachada ladrillo antiguo", "Fachada ladrillo", "Fachada departamentos", "Fachada oficinas", "Fachada cristal", "Fachada cristal oscuro",
                                     "Fachada ventanas corridas", "Fachada art deco", "Fachada fábrica", "Fachada victoriana",
                                     "Tienda", "Tienda ancha", "Persiana", "Vestíbulo", "Garaje", "Puerta", "Muelle de carga", "Reja", "Cerca blanca", "Toldo", "Agua", "Seto", "Hoja de palmera"};

std::string LayerName(int l) {
    if (l < kCtSigns) return kLayerNames[l];
    if (l < kCtBillboards) return "Letreros " + std::to_string(l - kCtSigns + 1);
    return "Carteles " + std::to_string(l - kCtBillboards + 1);
}

struct Corner {
    V3 pos, normal;
    glm::vec2 uv;
    V3 color;
    float wind;
};
static_assert(sizeof(Corner) == 48);

struct Writer {
    std::string json;
    std::ofstream bin;
    size_t offset = 0;
    std::string images, materials, slots, textures;
    int imageCount = 0, materialCount = 0;
    std::map<std::string, int> imageOf, materialOf;
    std::map<std::string, bool> holes;

    static std::string Num(float v) {
        char t[32];
        std::snprintf(t, sizeof(t), "%.4f", static_cast<double>(v));
        return t;
    }
    size_t Put(const void* data, size_t n) {
        const size_t at = offset;
        bin.write(static_cast<const char*>(data), static_cast<std::streamsize>(n));
        offset += n;
        return at;
    }

    int Image(const std::string& name, const std::function<std::vector<uint8_t>()>& paint, int size) {
        const auto it = imageOf.find(name);
        if (it != imageOf.end()) return it->second;
        const auto px = paint();
        bool cut = false;
        for (size_t i = 3; i < px.size(); i += 4) cut |= px[i] < 100;
        holes[name] = cut;
        images += std::string(imageCount ? "," : "") + "{\"name\":\"" + name + "\",\"w\":" + std::to_string(size) + ",\"h\":" + std::to_string(size) + ",\"off\":" + std::to_string(Put(px.data(), px.size())) + "}";
        return imageOf[name] = imageCount++;
    }
    int TileImage(int tile) {
        static const std::vector<uint8_t> atlas = PaintTerrainAtlas();
        return Image(kTileNames[tile], [&] {
            constexpr size_t n = static_cast<size_t>(kTerrainAtlasSize) / 4, row = static_cast<size_t>(kTerrainAtlasSize) * 4;
            std::vector<uint8_t> px;
            for (size_t y = 0; y < n; ++y) {
                const auto from = atlas.begin() + static_cast<std::ptrdiff_t>((static_cast<size_t>(tile / 4) * n + y) * row + static_cast<size_t>(tile % 4) * n * 4);
                px.insert(px.end(), from, from + static_cast<std::ptrdiff_t>(n * 4));
            }
            return px;
        }, kTerrainAtlasSize / 4);
    }
    int GroundImage(int layer) {
        return Image(kGroundNames[layer], [&] {
            const auto rgb = PaintTerrainGround(layer);
            std::vector<uint8_t> px;
            for (size_t i = 0; i + 2 < rgb.size(); i += 3) px.insert(px.end(), {rgb[i], rgb[i + 1], rgb[i + 2], uint8_t{255}});
            return px;
        }, kTerrainGroundSize);
    }
    int LayerImage(int layer) {
        return Image("Ciudad: " + LayerName(layer), [&] { return PaintCityLayer(layer); }, kCityTextureSize);
    }

    int Material(const std::string& name, int image, int layer, const std::string& role, bool clip, float emit, const V3* preview) {
        const std::string key = std::to_string(layer) + role;
        const auto it = materialOf.find(key);
        if (it != materialOf.end()) return it->second;
        materials += std::string(materialCount ? "," : "") + "{\"name\":\"OGE " + name + "\",\"image\":" + std::to_string(image) + ",\"layer\":" + std::to_string(layer) + ",\"role\":\"" + role + "\",\"clip\":" +
                     (clip ? "true" : "false") + ",\"emit\":" + Num(emit);
        if (preview) materials += ",\"preview\":[" + Num(preview->x) + "," + Num(preview->y) + "," + Num(preview->z) + "]";
        materials += "}";
        return materialOf[key] = materialCount++;
    }

    int PlantMaterial(int tile, int surface) {
        static const char* kNames[4] = {"", " (hojas)", " (hojas perennes)", " (color del suelo)"};
        static const V3 kPreview[4] = {V3(1.0f), V3(0.61f, 0.72f, 0.38f), V3(0.48f, 0.62f, 0.42f), V3(0.62f, 0.72f, 0.42f)}; // Colour that the season gives them
        const int image = TileImage(tile);
        return Material(std::string(kTileNames[tile]) + kNames[surface], image, tile, "s" + std::to_string(surface), holes[kTileNames[tile]], 0.0f, surface ? &kPreview[surface] : nullptr);
    }

    int CityMaterial(const CityVertex& q) {
        static const char* kNames[] = {"", "recorte", "letrero", "suelo", "planta", "neón", "agua", "hoja", "luz de semáforo", "pintura del auto", "vidrio polarizado", "faro", "luz de freno", "rueda delantera", "rueda trasera",
                                       "cromado", "sirena", "detalles", "piel", "camisa", "pantalón", "pelo", "manga", "antebrazo", "pierna", "zapato"};
        static const std::map<int, V3> kPreview = {{kCkPaint, {0.55f, 0.08f, 0.07f}}, {kCkTinted, {0.03f, 0.03f, 0.05f}}, {kCkSkin, {0.75f, 0.54f, 0.42f}}, {kCkForearm, {0.75f, 0.54f, 0.42f}}, {kCkShirt, {0.20f, 0.36f, 0.55f}},
                                                  {kCkArm, {0.20f, 0.36f, 0.55f}}, {kCkTrousers, {0.16f, 0.20f, 0.32f}}, {kCkLeg, {0.16f, 0.20f, 0.32f}}, {kCkHair, {0.14f, 0.09f, 0.06f}}, {kCkShoe, {0.12f, 0.12f, 0.12f}}};
        const int layer = q.misc[0], kind = q.misc[1], glow = q.misc[3];
        const bool textured = kind < kCkPaint && layer != kCtPlain;
        std::string name = textured ? LayerName(layer) : "";
        if (kNames[kind][0]) name += (name.empty() ? "" : " ") + (textured ? "(" + std::string(kNames[kind]) + ")" : std::string(kNames[kind]));
        if (name.empty()) name = "Color liso";
        const auto p = kPreview.find(kind);
        const float emit = kind == kCkNeon ? 1.5f : kind == kCkSign ? 0.4f : 0.0f;
        return Material(name, textured ? LayerImage(layer) : -1, layer, "k" + std::to_string(kind) + "." + std::to_string(glow), kind == kCkCutout || kind == kCkLeaf, emit, p == kPreview.end() ? nullptr : &p->second);
    }

    bool firstSlot = true, firstObject = true;
    void Slot(const std::string& group, const std::string& name, const std::string& key, int budget, int far_) {
        if (!firstSlot) slots += "]},";
        slots += "{\"group\":\"" + group + "\",\"name\":\"" + name + "\",\"key\":\"" + key + "\",\"budget\":[" + std::to_string(budget) + "," + std::to_string(far_) + "],\"objects\":[";
        firstSlot = false;
        firstObject = true;
    }
    void Object(const std::string& name, int variant, bool smooth, const std::vector<Corner>& v, const std::vector<int32_t>& mats) {
        const size_t a = Put(v.data(), v.size() * sizeof(Corner)), b = Put(mats.data(), mats.size() * 4);
        slots += std::string(firstObject ? "" : ",") + "{\"name\":\"" + name + "\",\"variant\":" + std::to_string(variant) + ",\"smooth\":" + (smooth ? "true" : "false") + ",\"tris\":" + std::to_string(mats.size()) +
                 ",\"off\":" + std::to_string(a) + ",\"mats\":" + std::to_string(b) + "}";
        firstObject = false;
    }

    void Plant(const std::string& group, TerrainAsset asset) {
        const int i = static_cast<int>(asset);
        const bool tree = asset <= TerrainAsset::Cactus;
        const int budget = tree ? 3000 : asset == TerrainAsset::Grass ? 60 : asset == TerrainAsset::Flower || asset == TerrainAsset::Reed || asset == TerrainAsset::Mushroom ? 150 : asset <= TerrainAsset::Signpost ? 900 : 400;
        Slot(group, kPlantNames[i], "plant/" + std::to_string(i), budget, tree ? 350 : budget);
        for (int variant = 0; variant < kTerrainAssetVariants; ++variant) {
            std::vector<Corner> v;
            std::vector<int32_t> mats;
            const auto& mesh = TerrainAssetLibrary::Instance().Get(asset, variant).near_;
            for (size_t t = 0; t + 2 < mesh.size(); t += 3) {
                glm::vec2 uv;
                // The tile comes from the middle: corners may touch the next one
                const int tile = TerrainAtlasTile((mesh[t].uv + mesh[t + 1].uv + mesh[t + 2].uv) / 3.0f, uv);
                mats.push_back(PlantMaterial(tile, static_cast<int>(mesh[t].surface + 0.5f)));
                for (size_t k = t; k < t + 3; ++k) {
                    const auto& q = mesh[k];
                    const glm::vec2 corner = glm::vec2(static_cast<float>(tile % 4), static_cast<float>(tile / 4)) * 0.25f, pad = TerrainAtlasUv(0, {0, 0}), end = TerrainAtlasUv(0, {1, 1});
                    v.push_back({q.pos, q.normal, (q.uv - corner - pad) / (end - pad), V3(q.shade), q.sway});
                }
            }
            Object(std::string(kPlantNames[i]) + " " + std::to_string(variant + 1), variant, true, v, mats);
        }
    }

    /// turned: looks at +x inside the engine.
    void City(const std::string& name, int variant, const std::vector<CityVertex>& mesh, bool turned) {
        std::vector<Corner> v;
        std::vector<int32_t> mats;
        auto point = [&](const V3& p) { return turned ? V3(p.y, -p.x, p.z) : p; };
        for (size_t i = 0; i + 3 < mesh.size(); i += 4) {
            const int m = CityMaterial(mesh[i]);
            for (const auto& tri : {std::array<size_t, 3>{0, 1, 2}, std::array<size_t, 3>{0, 2, 3}}) {
                const V3 &a = mesh[i + tri[0]].pos, &b = mesh[i + tri[1]].pos, &c = mesh[i + tri[2]].pos;
                if (glm::length(glm::cross(b - a, c - a)) < 1e-7f) continue;
                mats.push_back(m);
                for (size_t k : tri) {
                    const CityVertex& q = mesh[i + k];
                    const V3 color = V3(q.color[0], q.color[1], q.color[2]) / 128.0f * (0.42f + 0.58f * static_cast<float>(q.color[3]) / 255.0f);
                    v.push_back({point(q.pos), point(glm::normalize(V3(q.normal[0], q.normal[1], q.normal[2]) + V3(0, 0, 1e-4f))), q.uv, color, 0.0f});
                }
            }
        }
        Object(name, variant, turned, v, mats);
    }

    void Texture(const std::string& group, const std::string& name, const std::string& key, int image, bool clip) {
        textures += std::string(textures.empty() ? "" : ",") + "{\"group\":\"" + group + "\",\"name\":\"" + name + "\",\"key\":\"" + key + "\",\"image\":" + std::to_string(image) + ",\"clip\":" + (clip ? "true" : "false") + "}";
    }
};

} // namespace

bool WriteBaseTemplate(bool city, const std::filesystem::path& dir, std::string* outError) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    Writer w;
    w.bin.open(dir / "base.bin", std::ios::binary);
    if (!city) {
        for (int a = 0; a < kTerrainAssetCount; ++a) {
            const auto asset = static_cast<TerrainAsset>(a);
            w.Plant(asset <= TerrainAsset::Cactus ? "Árboles" : asset <= TerrainAsset::Signpost ? "Rocas y objetos" : "Plantas", asset);
        }
        for (int l = 0; l < kTerrainLayerCount; ++l) w.Texture("Texturas del suelo", kGroundNames[l], "ground/" + std::to_string(l), w.GroundImage(l), false);
        for (int t = 0; t < 16; ++t) {
            const int image = w.TileImage(t);
            w.Texture("Texturas de los modelos", std::string("Textura ") + kTileNames[t], "tile/" + std::to_string(t), image, w.holes[kTileNames[t]]);
        }
    } else {
        for (int i = 0; i < kCityBuildingCount; ++i) {
            const auto what = static_cast<CityBuilding>(i);
            const bool civic = what >= CityBuilding::School;
            w.Slot(civic ? "Edificios públicos" : "Edificios", kBuildingNames[i], "building/" + std::to_string(i), civic ? 9000 : 5000, 450);
            for (int v = 0; v < (civic ? 1 : 3); ++v) w.City(std::string(kBuildingNames[i]) + (civic ? "" : " " + std::to_string(v + 1)), v, CityBuildingSample(what, v), false);
        }
        for (int i = 0; i < kCityPropCount; ++i) {
            w.Slot("Mobiliario", kPropNames[i], "prop/" + std::to_string(i), 900, 200);
            w.City(kPropNames[i], 0, CityPropSample(static_cast<CityProp>(i)), false);
        }
        for (int i = 0; i < kCityVehicleCount; ++i) {
            w.Slot("Vehículos", kCarNames[i], "car/" + std::to_string(i), 4000, 450);
            w.City(kCarNames[i], 0, CityVehicleModelOf(static_cast<CityVehicle>(i)).mesh, true);
        }
        w.Slot("Personas", "Peatones", "person/0", 2500, 300);
        for (int i = 0; i < kCityPersonCount; ++i) w.City("Peatón " + std::to_string(i + 1), i, CityPersonModel(i), true);
        for (TerrainAsset a : {TerrainAsset::Oak, TerrainAsset::Birch, TerrainAsset::Bush, TerrainAsset::Flower}) w.Plant("Árboles y plantas", a);
        for (int l = kCtPlain + 1; l < kCityLayerCount; ++l) {
            const char* group = l < kCtRoofTar ? "Texturas del suelo" : l < kCtFHouse ? "Texturas de muros y techos" : l < kCtShop ? "Texturas de fachadas" : l < kCtFence ? "Texturas de plantas bajas" : l < kCtSigns ? "Otras texturas" : "Letreros y carteles";
            const int image = w.LayerImage(l);
            w.Texture(group, "Textura " + LayerName(l), "layer/" + std::to_string(l), image, l == kCtFence || l == kCtPicket || l == kCtPalm);
        }
    }
    w.slots += "]}";
    std::ofstream json(dir / "base.json", std::ios::binary);
    json << "{\"title\":\"" << (city ? "Base Ciudad" : "Base Terreno") << "\",\"bin\":\"base.bin\",\"images\":[" << w.images << "],\"materials\":[" << w.materials << "],\"slots\":[" << w.slots << "],\"textures\":[" << w.textures << "]}";
    json.close();
    w.bin.close();
    if (!json || !w.bin) {
        if (outError) *outError = "No se pudieron escribir los archivos temporales de la base.";
        return false;
    }
    return true;
}

int64_t FileStamp(const std::filesystem::path& file) {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(file, ec);
    return ec ? 0 : static_cast<int64_t>(t.time_since_epoch().count());
}

/// Folder that disappears when it is no longer needed.
struct WorkFolder {
    std::filesystem::path path;
    WorkFolder() {
        static std::atomic<int> count{0};
        path = std::filesystem::temp_directory_path() / ("oge_base_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" + std::to_string(count++));
        std::error_code ec;
        std::filesystem::create_directories(path, ec);
    }
    ~WorkFolder() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

bool CreateBlenderBase(bool city, const std::filesystem::path& blend, std::string* outError, const std::atomic<bool>* cancel) {
    const WorkFolder work;
    if (!WriteBaseTemplate(city, work.path, outError)) return false;
    const auto made = work.path / "base.blend";
    if (!RunBlenderScript("oge_base_bridge.py", {}, {L"create", work.path / "base.json", made}, 600, outError, cancel)) return false;
    std::error_code ec;
    std::filesystem::copy_file(made, blend, std::filesystem::copy_options::none, ec); // Fails if somebody made one meanwhile
    if (!ec) return true;
    if (outError) *outError = "No se pudo guardar la base de Blender junto al proyecto.";
    return false;
}

std::shared_ptr<const AssetBase> ReadBlenderBase(const std::filesystem::path& blend, std::string* outError, const std::atomic<bool>* cancel) {
    const WorkFolder work;
    auto base = std::make_shared<AssetBase>();
    base->stamp = FileStamp(blend);
    const auto out = work.path / "base.ogek";
    std::vector<std::filesystem::path> args{L"read", out};
    const auto converter = ProjectPath("addons/blender_materials/oge_addon.json"); // Addon: materials made with nodes
    std::error_code ec;
    if (std::filesystem::exists(converter, ec)) args.push_back(converter);
    if (!RunBlenderScript("oge_base_bridge.py", blend, args, 1200, outError, cancel)) return nullptr;
    std::ifstream in(out, std::ios::binary);
    if (!in) {
        if (outError) *outError = "Blender no devolvio los assets de la base.";
        return nullptr;
    }
    base->bytes.assign(std::istreambuf_iterator<char>(in), {});
    return base;
}

} // namespace oge
