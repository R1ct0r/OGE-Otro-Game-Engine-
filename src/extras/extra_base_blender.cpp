// "Base de Blender" of Extras Animados: making and reading the .blend (editor only, it needs Blender).

#include "extras/extra_base.hpp"

#include "core/paths.hpp"
#include "extras/extras_world.hpp"
#include "import/blend_importer.hpp"
#include "procgen/asset_base.hpp"
#include "procgen/asset_kit.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>

namespace oge {

namespace {

const char* kPartNames[5] = {"Hoja", "Mango", "Detalles", "Brillo", "Flecha"};
const char* kMaterialNames[8] = {"acero", "oro", "madera", "energía", "cristal", "sombra", "hueso", "neón"};

const char* kReadme = R"(BASE DE EXTRAS ANIMADOS DE OGE

Cada coleccion es un arma o un adorno que diste a alguna animacion. Guarda este archivo (Ctrl+S) y OGE se actualiza solo.

- EDITAR: cambia el modelo como quieras.
- REEMPLAZAR: borra el modelo de ejemplo y pon el tuyo en la coleccion.
- VARIOS: si dejas varios modelos en una coleccion, cada version (semilla) de la animacion usa uno.
- Si una coleccion queda vacia, OGE usa su modelo generado.
- Un modelo hecho de varias piezas: ponlas en una subcoleccion, o emparentadas a una principal.

COMO SE SOSTIENEN LAS ARMAS: el origen del objeto es el puno de la mano. +Z sale del puno hacia el pulgar
(la hoja de una espada apunta a +Z) y +X es hacia donde apuntan los dedos. Pistolas y garras siguen el antebrazo.
Los adornos de la cabeza miden la cabeza: 1 unidad = media cabeza, con el origen en su centro y el frente en -Y.
Las alas y los propulsores van en metros, desde la espalda.

MATERIALES: los materiales "OGE ..." siguen los colores del panel de OGE (cambian con el estilo y la variante).
Con tus propios materiales el modelo usa sus colores; un material con Emision brilla.
Los materiales con nodos complejos se convierten en color.

Este archivo es tuyo: puedes usarlo en otros proyectos con "Usar la base de otro proyecto".
)";

/// Folder that disappears when it is no longer needed.
struct ExtrasWork {
    std::filesystem::path path;
    ExtrasWork() {
        static std::atomic<int> count{0};
        path = std::filesystem::temp_directory_path() / ("oge_extras_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" + std::to_string(count++));
        std::error_code ec;
        std::filesystem::create_directories(path, ec);
    }
    ~ExtrasWork() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

std::string Num(float v) {
    char t[32];
    std::snprintf(t, sizeof(t), "%.4f", static_cast<double>(v));
    return t;
}

std::string Escape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        o += c;
    }
    return o;
}

} // namespace

bool WriteExtrasBaseTemplate(const std::map<std::string, ExtraSettings>& slots, const std::filesystem::path& dir, std::string* outError) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::ofstream bin(dir / "base.bin", std::ios::binary);
    size_t offset = 0;
    auto put = [&](const void* data, size_t n) {
        const size_t at = offset;
        bin.write(static_cast<const char*>(data), static_cast<std::streamsize>(n));
        offset += n;
        return at;
    };
    struct Corner {
        glm::vec3 pos, normal;
        glm::vec2 uv;
        glm::vec3 color;
        float wind;
    };
    static_assert(sizeof(Corner) == 48);
    std::string materials, list;
    std::map<std::string, int> materialOf;
    int materialCount = 0;
    bool firstSlot = true;
    for (const auto& [key, s] : slots) {
        bool weapon = false;
        int index = 0;
        if (!SplitExtrasKey(key, weapon, index)) continue;
        const ExtraShape shape = weapon ? BuildExtraWeapon(s) : BuildExtraOrnament(s);
        std::vector<Corner> v;
        std::vector<int32_t> mats;
        for (size_t t = 0; t + 2 < shape.verts.size(); t += 3) {
            const ExtraShapeVertex& q = shape.verts[t];
            const int part = std::clamp(static_cast<int>(q.part), 0, 4);
            const int edge = (shape.verts[t].edge + shape.verts[t + 1].edge + shape.verts[t + 2].edge) > 1.5f ? 1 : 0;
            const std::string role = "x" + std::to_string(part) + "." + std::to_string(edge) + "." + std::to_string(s.material);
            auto it = materialOf.find(role);
            if (it == materialOf.end()) {
                float glow = 0.0f;
                const glm::vec3 c = ExtraSurfaceColor(s, part == 4 ? ExtraPart::Grip : static_cast<ExtraPart>(part), static_cast<float>(edge), glow);
                const std::string name = std::string(kPartNames[part]) + (edge ? " (filo)" : "") + " - " + kMaterialNames[std::clamp(s.material, 0, 7)];
                materials += std::string(materialCount ? "," : "") + "{\"name\":\"OGE " + Escape(name) + "\",\"image\":-1,\"layer\":" + std::to_string(part) + ",\"role\":\"" + role +
                             "\",\"clip\":false,\"emit\":" + Num(glow > 0.05f ? glow * 2.0f : 0.0f) + ",\"preview\":[" + Num(c.x) + "," + Num(c.y) + "," + Num(c.z) + "]}";
                it = materialOf.emplace(role, materialCount++).first;
            }
            mats.push_back(it->second);
            for (size_t k = t; k < t + 3; ++k) v.push_back({shape.verts[k].pos, shape.verts[k].normal, glm::vec2(0.0f), glm::vec3(1.0f), 0.0f});
        }
        if (mats.empty()) continue;
        const size_t a = put(v.data(), v.size() * sizeof(Corner)), b = put(mats.data(), mats.size() * 4);
        const std::string name = Escape(ExtrasSlotName(key));
        list += std::string(firstSlot ? "" : ",") + "{\"group\":\"" + (weapon ? "Armas" : "Adornos") + "\",\"name\":\"" + name + "\",\"key\":\"" + key +
                "\",\"budget\":[6000,6000],\"objects\":[{\"name\":\"" + name + "\",\"variant\":0,\"smooth\":true,\"tris\":" + std::to_string(mats.size()) + ",\"off\":" + std::to_string(a) +
                ",\"mats\":" + std::to_string(b) + "}]}";
        firstSlot = false;
    }
    std::string readme;
    for (char c : std::string(kReadme)) {
        if (c == '\n') readme += "\\n";
        else readme += Escape(std::string(1, c));
    }
    std::ofstream json(dir / "base.json", std::ios::binary);
    json << "{\"title\":\"Base Extras\",\"bin\":\"base.bin\",\"readme\":\"" << readme << "\",\"images\":[],\"materials\":[" << materials << "],\"slots\":[" << list << "],\"textures\":[]}";
    json.close();
    bin.close();
    if (firstSlot) {
        if (outError) *outError = "Ninguna animación tiene armas ni adornos todavía.";
        return false;
    }
    if (!json || !bin) {
        if (outError) *outError = "No se pudieron escribir los archivos temporales de la base.";
        return false;
    }
    return true;
}

bool CreateExtrasBlenderBase(const std::map<std::string, ExtraSettings>& slots, const std::filesystem::path& blend, std::string* outError, const std::atomic<bool>* cancel) {
    const ExtrasWork work;
    if (!WriteExtrasBaseTemplate(slots, work.path, outError)) return false;
    const auto made = work.path / "base.blend";
    if (!RunBlenderScript("oge_base_bridge.py", {}, {L"create", work.path / "base.json", made}, 600, outError, cancel)) return false;
    std::error_code ec;
    std::filesystem::copy_file(made, blend, std::filesystem::copy_options::none, ec); // Fails if somebody made one meanwhile
    if (!ec) return true;
    if (outError) *outError = "No se pudo guardar la base de Blender junto al proyecto.";
    return false;
}

bool AddToExtrasBlenderBase(const std::map<std::string, ExtraSettings>& slots, const std::filesystem::path& blend, std::string* outError, const std::atomic<bool>* cancel) {
    const ExtrasWork work;
    if (!WriteExtrasBaseTemplate(slots, work.path, outError)) return false;
    const auto fresh = work.path / "nuevos.blend", merged = work.path / "unida.blend";
    if (!RunBlenderScript("oge_base_bridge.py", {}, {L"create", work.path / "base.json", fresh}, 600, outError, cancel)) return false;
    if (!RunBlenderScript("oge_base_bridge.py", blend, {L"merge", fresh, merged}, 600, outError, cancel)) return false;
    std::error_code ec;
    if (!std::filesystem::exists(merged, ec)) {
        if (outError) *outError = "Blender no pudo añadir los extras nuevos.";
        return false;
    }
    auto kept = blend;
    kept += "1"; // Like Blender does: "file.blend1"
    std::filesystem::copy_file(blend, kept, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        if (outError) *outError = "No se pudo guardar una copia de la base actual.";
        return false;
    }
    std::filesystem::copy_file(merged, blend, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        if (outError) *outError = "No se pudo actualizar la base. Cierra el archivo en Blender e inténtalo otra vez.";
        return false;
    }
    return true;
}

std::shared_ptr<const AssetBase> ReadExtrasBlenderBase(const std::filesystem::path& blend, std::string* outError, const std::atomic<bool>* cancel) {
    const ExtrasWork work;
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
        if (outError) *outError = "Blender no devolvió los modelos de la base.";
        return nullptr;
    }
    base->bytes.assign(std::istreambuf_iterator<char>(in), {});
    auto keysPath = out;
    keysPath += ".keys";
    std::ifstream keys(keysPath);
    for (std::string line; std::getline(keys, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        bool weapon = false;
        int index = 0;
        if (SplitExtrasKey(line, weapon, index)) base->keys.push_back(line);
    }
    return base;
}

} // namespace oge
