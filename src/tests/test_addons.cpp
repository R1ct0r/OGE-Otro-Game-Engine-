// Addons self-test (--verify-addons [demo.oge]):
//   * ZIP reader (stored + deflate, CRC, unsafe paths) and JSON reader.
//   * Installing the shipped addons/polyhaven_library.zip (validation, upgrade keeps the cache,
//     malicious / broken zips are rejected without writing anything).
//   * PolyHaven (needs internet; OMITIDA when offline): catalogs with Spanish categories, a texture
//     downloads ONLY the maps the Base node uses (Color, Rugosidad, Normal [+Alpha]) at 1k,
//     an HDRI downloads its 1k .hdr, the second request is served from the cache.
//   * Editor flow: an asset "dropped" on the canvas is downloaded in the background, its maps are
//     connected to the right Base sockets, an HDRI goes to the Entorno node, and saving the project
//     copies the files into "textures_<proyecto>". With a path argument the demo scene is written.

#include "tests/self_tests.hpp"

#include "addons/addon_manager.hpp"
#include "addons/json_lite.hpp"
#include "addons/polyhaven_library.hpp"
#include "addons/zip_archive.hpp"
#include "core/gl_loader.hpp"
#include "core/paths.hpp"
#include "editor/editor_ui_actions.hpp"
#include "tests/test_report.hpp"

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace oge_editor {
namespace {

namespace fs = std::filesystem;

int g_fail = 0;

void Check(bool ok, const std::string& what) {
    std::cout << (ok ? "  [OK]    " : "  [FALLO] ") << what << "\n";
    if (!ok) ++g_fail;
}

std::vector<uint8_t> Bytes(const std::string& s) { return std::vector<uint8_t>(s.begin(), s.end()); }

void WriteBytes(const fs::path& p, const std::vector<uint8_t>& b) {
    std::ofstream o(p, std::ios::binary);
    o.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

void ZipTest() {
    std::cout << "[Addons] Lector ZIP\n";
    const std::vector<uint8_t> zipBytes = oge::BuildStoredZip({
        {"oge_addon.json", Bytes("{\"id\":\"x\"}")},
        {"carpeta/datos.txt", Bytes("hola OGE")},
    });
    oge::ZipArchive z;
    std::string err;
    Check(z.OpenMemory(zipBytes, &err) && z.Entries().size() == 2, "Abre un .zip (2 entradas)");
    std::vector<uint8_t> out;
    const oge::ZipEntry* e = z.Find("carpeta/datos.txt");
    Check(e && z.Extract(*e, out, &err) && std::string(out.begin(), out.end()) == "hola OGE", "Extrae el contenido exacto (CRC correcto)");

    std::vector<uint8_t> broken = zipBytes;
    broken[30 + 14 + 2] ^= 0x5A; // Corrupt a byte of the first file's data
    oge::ZipArchive zb;
    const bool opened = zb.OpenMemory(broken, &err);
    const oge::ZipEntry* eb = opened ? zb.Find("oge_addon.json") : nullptr;
    Check(opened && eb && !zb.Extract(*eb, out, &err), "Detecta datos danados (CRC)");
    Check(!zb.OpenMemory(Bytes("esto no es un zip"), &err), "Rechaza un archivo que no es .zip");

    Check(oge::IsSafeZipEntryName("a/b/c.json"), "Ruta normal permitida");
    Check(!oge::IsSafeZipEntryName("../fuera.txt") && !oge::IsSafeZipEntryName("a/../../b") &&
          !oge::IsSafeZipEntryName("C:/Windows/x") && !oge::IsSafeZipEntryName("/abs"),
          "Rutas que escapan de la carpeta rechazadas");

    // Deflate: the shipped addon .zip is made with PowerShell (Deflate)
    const fs::path shipped = oge::ProjectPath("addons/polyhaven_library.zip");
    oge::ZipArchive zs;
    if (zs.Open(oge::PathToUtf8(shipped), &err)) {
        const oge::ZipEntry* m = zs.Find(oge::kAddonManifestName);
        bool deflated = false;
        for (const auto& x : zs.Entries()) deflated = deflated || x.method == 8;
        Check(m && zs.Extract(*m, out, &err) && !out.empty(), "Descomprime (Deflate) el addon incluido");
        Check(deflated, "El addon incluido usa compresion Deflate");
    } else {
        Check(false, "Abrir addons/polyhaven_library.zip: " + err);
    }
}

void JsonTest() {
    std::cout << "[Addons] Lector JSON\n";
    oge::JsonValue v;
    std::string err;
    const bool ok = oge::ParseJson(
        "{\"a\": [1, 2.5, -3e2, true, false, null], \"s\": \"Pa\\u00f1o \\\"x\\\" \\ud83d\\ude00\", \"o\": {\"k\": \"v\"}}", v, &err);
    Check(ok && v.IsObject(), "Objeto JSON valido");
    const oge::JsonValue* a = v.Get("a");
    Check(a && a->IsArray() && a->items.size() == 6 && a->items[2].number == -300.0, "Numeros y listas");
    Check(v.GetString("s") == "Pa\xC3\xB1o \"x\" \xF0\x9F\x98\x80", "Texto con acentos y emoji (\\u escapes)");
    Check(v.Get("o") && v.Get("o")->GetString("k") == "v", "Objetos anidados");
    Check(!oge::ParseJson("{\"a\": [1, 2}", v, &err) && !err.empty(), "JSON roto rechazado con motivo");
}

void InstallTest(const fs::path& root) {
    std::cout << "[Addons] Instalacion desde .zip\n";
    std::error_code ec;
    oge::AddonManager mgr;
    mgr.SetRoot(root);
    const std::string shipped = oge::ProjectPathUtf8("addons/polyhaven_library.zip");

    oge::AddonInstallResult r = mgr.InstallFromZip(shipped);
    Check(r.ok && r.addonId == "polyhaven_library", "Instala polyhaven_library.zip: " + r.message);
    const oge::InstalledAddon* a = mgr.Find("polyhaven_library");
    Check(a && a->supported && a->kind == "asset_library" && a->provider == "polyhaven", "Tipo de addon reconocido (libreria PolyHaven)");
    Check(fs::exists(root / "polyhaven_library" / "oge_addon.json", ec), "Archivos copiados a addons/polyhaven_library");

    // Survives a restart: a new manager finds it by scanning
    oge::AddonManager again;
    again.SetRoot(root);
    Check(again.Scan() >= 1 && again.FindByKind("asset_library", "polyhaven") != nullptr, "Queda activo al reiniciar (se carga al escanear)");

    // Upgrade keeps downloads
    fs::create_directories(root / "polyhaven_library" / "cache", ec);
    WriteBytes(root / "polyhaven_library" / "cache" / "marca.txt", Bytes("cache"));
    r = mgr.InstallFromZip(shipped);
    Check(r.ok && r.upgraded && fs::exists(root / "polyhaven_library" / "cache" / "marca.txt", ec),
          "Reinstalar/actualizar conserva las descargas (cache)");
    fs::remove(root / "polyhaven_library" / "cache" / "marca.txt", ec);

    // Broken / malicious zips
    const fs::path tmp = root / ".pruebas";
    fs::create_directories(tmp, ec);
    WriteBytes(tmp / "sin_manifiesto.zip", oge::BuildStoredZip({{"leeme.txt", Bytes("hola")}}));
    r = mgr.InstallFromZip(oge::PathToUtf8(tmp / "sin_manifiesto.zip"));
    Check(!r.ok, "Rechaza un .zip sin oge_addon.json");
    WriteBytes(tmp / "malicioso.zip", oge::BuildStoredZip({
        {"oge_addon.json", Bytes("{\"id\":\"malo\",\"kind\":\"asset_library\",\"provider\":\"polyhaven\"}")},
        {"../../escapado.txt", Bytes("x")},
    }));
    r = mgr.InstallFromZip(oge::PathToUtf8(tmp / "malicioso.zip"));
    Check(!r.ok && !fs::exists(root / "malo", ec) && !fs::exists(root.parent_path() / "escapado.txt", ec),
          "Rechaza rutas peligrosas sin escribir nada");
    WriteBytes(tmp / "id_malo.zip", oge::BuildStoredZip({{"oge_addon.json", Bytes("{\"id\":\"..\\\\windows\"}")}}));
    Check(!mgr.InstallFromZip(oge::PathToUtf8(tmp / "id_malo.zip")).ok, "Rechaza un id de addon invalido");
    WriteBytes(tmp / "en_carpeta.zip", oge::BuildStoredZip({
        {"mi_addon/oge_addon.json", Bytes("{\"id\":\"prueba_carpeta\",\"name\":\"Prueba\",\"kind\":\"otro\"}")},
        {"mi_addon/datos/a.txt", Bytes("a")},
    }));
    r = mgr.InstallFromZip(oge::PathToUtf8(tmp / "en_carpeta.zip"));
    Check(r.ok && fs::exists(root / "prueba_carpeta" / "datos" / "a.txt", ec), "Acepta el addon dentro de una carpeta del .zip");
    Check(mgr.Find("prueba_carpeta") && !mgr.Find("prueba_carpeta")->supported, "Tipo desconocido: instalado pero marcado como no compatible");
    fs::remove_all(root / "prueba_carpeta", ec);
    fs::remove_all(tmp, ec);
    mgr.Scan();
}

bool WaitFinished(AppState& st, double timeoutSec) {
    const auto t0 = std::chrono::steady_clock::now();
    oge::UIActions none;
    double lt = 0.0;
    while (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < timeoutSec) {
        if (st.assetLibrary->Pending().empty()) {
            HandleAddonActions(nullptr, st, none, 0.016f, lt); // Applies what finished
            if (st.assetLibrary->Pending().empty()) return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    return false;
}

const oge::OgreNode* SourceOf(const oge::OgreMaterialGraph& g, uint32_t toNode, int socket) {
    for (const auto& l : g.links) {
        if (l.toNodeId == toNode && l.toSocket == socket) return g.FindNode(l.fromNodeId);
    }
    return nullptr;
}

void AddPrimitive(oge::Scene& scene, uint32_t id, const std::string& name, oge::ShapeType shape, const glm::vec3& pos,
                  const glm::vec3& half) {
    oge::SceneObject o;
    o.id = id;
    o.materialId = id;
    o.name = name;
    o.shape = shape;
    o.motion = oge::MotionType::Static;
    o.physicsEnabled = true;
    o.halfExtents = half;
    o.color = glm::vec3(0.8f);
    o.initialColor = o.color;
    o.InferPegoTypeFromLegacy();
    o.initialPosition = o.localPosition = o.position = pos;
    scene.objects.push_back(std::move(o));
}

void PolyHavenTest(const fs::path& root, const std::string& savePath) {
    std::cout << "[Addons] PolyHaven (internet)\n";
    oge::AddonManager mgr;
    mgr.SetRoot(root);
    mgr.Scan();
    const oge::InstalledAddon* addon = mgr.FindByKind("asset_library", "polyhaven");
    if (!addon) {
        Check(false, "Addon PolyHaven instalado para la prueba");
        return;
    }

    std::string err;
    {
        oge::PolyHavenLibrary lib(*addon, 1);
        if (!lib.LoadCatalogBlocking(oge::PhKind::Textures, &err)) {
            oge::test::Skip("PolyHaven en linea", "sin conexion: " + err);
            if (!savePath.empty()) Check(false, "La demo necesita internet para descargar de PolyHaven");
            return;
        }
        const auto& cats = lib.Categories(oge::PhKind::Textures);
        const auto& assets = lib.Assets(oge::PhKind::Textures);
        Check(assets.size() > 200, "Catalogo de texturas: " + std::to_string(assets.size()) + " materiales");
        bool hasWood = false;
        for (const auto& c : cats) hasWood = hasWood || (c.key == "wood" && c.label == "Madera");
        Check(!cats.empty() && cats[0].key == "all" && cats[0].label == "Todas" && hasWood,
              "Categorias en pestanas (Todas primero, nombres en espanol: " + std::to_string(cats.size()) + ")");

        std::vector<oge::PhFile> files;
        const auto t0 = std::chrono::steady_clock::now();
        const bool got = lib.DownloadBlocking(oge::PhKind::Textures, "red_brick_03", files, &err);
        const double s1 = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        bool hasColor = false, hasRough = false, hasNormal = false, onlyBase = true, all1k = true;
        for (const auto& f : files) {
            hasColor = hasColor || f.role == oge::PhMapRole::Color;
            hasRough = hasRough || f.role == oge::PhMapRole::Roughness;
            hasNormal = hasNormal || f.role == oge::PhMapRole::Normal;
            onlyBase = onlyBase && f.role != oge::PhMapRole::Hdri;
            all1k = all1k && f.path.find("_1k.") != std::string::npos;
        }
        Check(got && hasColor && hasRough && hasNormal && onlyBase && files.size() <= 4,
              "Textura: solo los mapas del nodo Base (" + std::to_string(files.size()) + " archivos, " + std::to_string(s1).substr(0, 4) + " s) " + err);
        Check(all1k, "Texturas en 1k");
        bool normalIsGl = false;
        for (const auto& f : files) {
            if (f.role == oge::PhMapRole::Normal) normalIsGl = f.path.find("nor_gl") != std::string::npos;
        }
        Check(normalIsGl, "Mapa normal en convencion OpenGL (nor_gl)");

        const auto t1 = std::chrono::steady_clock::now();
        std::vector<oge::PhFile> again;
        lib.DownloadBlocking(oge::PhKind::Textures, "red_brick_03", again, &err);
        const double s2 = std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
        Check(again.size() == files.size() && s2 < 0.25, "Segunda vez sale de la cache (" + std::to_string(s2 * 1000.0).substr(0, 5) + " ms, sin internet)");

        const bool hdrCat = lib.LoadCatalogBlocking(oge::PhKind::Hdris, &err);
        Check(hdrCat && lib.Assets(oge::PhKind::Hdris).size() > 200,
              "Catalogo de HDRIs: " + std::to_string(lib.Assets(oge::PhKind::Hdris).size()));
        std::vector<oge::PhFile> hdr;
        const bool gotHdr = lib.DownloadBlocking(oge::PhKind::Hdris, "kloppenheim_02_puresky", hdr, &err);
        Check(gotHdr && hdr.size() == 1 && hdr[0].role == oge::PhMapRole::Hdri && hdr[0].path.find("_1k.hdr") != std::string::npos,
              "HDRI: un solo archivo .hdr en 1k " + err);
        lib.Shutdown();
    }

    // ---- Editor flow (needs an OpenGL context for the textures) ----
    std::cout << "[Addons] Flujo del editor: soltar en el lienzo -> nodo Base / Entorno -> guardar\n";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* win = glfwCreateWindow(64, 64, "OGE_AddonsTest", nullptr, nullptr);
    if (!win) {
        Check(false, "Contexto OpenGL para la prueba del editor");
        return;
    }
    glfwMakeContextCurrent(win);
    oge::LoadOpenGLFunctions();
    {
        auto stPtr = std::make_unique<AppState>();
        AppState& st = *stPtr;
        st.addons.SetRoot(root);
        st.addons.Scan();
        st.assetLibrary = std::make_unique<oge::PolyHavenLibrary>(*st.addons.FindByKind("asset_library", "polyhaven"));

        // Scene: floor, brick wall, wooden crate, metal pedestal, fabric ball (each with its own Base material)
        st.scene.name = "Addon PolyHaven - Texturas y Cielo";
        struct Item { const char* name; oge::ShapeType shape; glm::vec3 pos; glm::vec3 half; const char* asset; const char* assetName; };
        const Item items[] = {
            {"Suelo (Laminate Floor 02)", oge::ShapeType::Box, {0.0f, 0.0f, -0.1f}, {4.0f, 4.0f, 0.1f}, "laminate_floor_02", "Laminate Floor 02"},
            {"Muro (Red Brick 03)", oge::ShapeType::Box, {0.0f, 2.6f, 1.5f}, {3.0f, 0.25f, 1.5f}, "red_brick_03", "Red Brick 03"},
            {"Caja (Wood Table 001)", oge::ShapeType::Box, {-1.7f, 0.0f, 0.6f}, {0.6f, 0.6f, 0.6f}, "wood_table_001", "Wood Table 001"},
            {"Pedestal (Metal Plate)", oge::ShapeType::Cylinder, {1.6f, 0.2f, 0.5f}, {0.55f, 0.55f, 0.5f}, "metal_plate", "Metal Plate"},
            {"Esfera (Fabric Pattern 07)", oge::ShapeType::Sphere, {1.6f, 0.2f, 1.55f}, {0.55f, 0.55f, 0.55f}, "fabric_pattern_07", "Fabric Pattern 07"},
        };
        uint32_t id = 1;
        for (const auto& it : items) {
            AddPrimitive(st.scene, id, it.name, it.shape, it.pos, it.half);
            oge::OgreMaterialGraph& g = st.materials.GetOrCreateGraph(id);
            g.name = std::string("PolyHaven - ") + it.assetName;
            uint32_t outId = 0;
            for (const auto& n : g.nodes) {
                if (n.type == oge::OgreNodeType::Output) outId = n.id;
            }
            const uint32_t baseId = g.AddNode(oge::OgreNodeType::Base, {-60.0f, 120.0f});
            g.AddOrReplaceLink(baseId, 0, outId, 0);
            ++id;
        }
        {
            oge::SceneObject sun;
            sun.id = id;
            sun.materialId = id;
            sun.name = "Sol";
            sun.shape = oge::ShapeType::Light;
            sun.motion = oge::MotionType::Static;
            sun.physicsEnabled = false;
            sun.light.type = oge::LightType::Sun;
            sun.light.intensity = 2.6f;
            sun.light.color = glm::vec3(1.0f, 0.96f, 0.9f);
            sun.light.castShadows = true;
            sun.initialPosition = sun.localPosition = sun.position = glm::vec3(6.0f, -5.0f, 10.0f);
            sun.initialRotation = sun.localRotation = sun.rotation =
                glm::angleAxis(glm::radians(-45.0f), glm::normalize(glm::vec3(1.0f, 0.5f, 0.0f)));
            st.scene.objects.push_back(std::move(sun));
        }
        st.scene.cameraTarget = glm::vec3(0.0f, 0.6f, 0.9f);
        st.scene.cameraDistance = 11.0f;
        st.scene.cameraYaw = -1.2f;
        st.scene.cameraPitch = 0.16f;
        st.renderMode = oge::RenderMode::OGRE;

        // An asset "dropped" on the canvas of each material (async download + apply)
        oge::UIActions act;
        double lt = 0.0;
        for (uint32_t i = 0; i < 5; ++i) {
            act = oge::UIActions{};
            act.assetLibraryApplyRequested = true;
            act.assetLibraryKind = 0;
            act.assetLibraryAssetId = items[i].asset;
            act.assetLibraryAssetName = items[i].assetName;
            act.targetMaterialId = i + 1;
            act.assetLibraryHasCanvasPos = true;
            act.assetLibraryCanvasPos = glm::vec2(-320.0f, 120.0f);
            HandleAddonActions(nullptr, st, act, 0.016f, lt);
        }
        act = oge::UIActions{};
        act.assetLibraryApplyRequested = true;
        act.assetLibraryKind = 1;
        act.assetLibraryAssetId = "kloppenheim_02_puresky";
        act.assetLibraryAssetName = "Kloppenheim 02 (Pure Sky)";
        HandleAddonActions(nullptr, st, act, 0.016f, lt);
        const bool done = WaitFinished(st, 180.0);
        Check(done, "Descargas en segundo plano terminadas");

        int connectedMaterials = 0;
        for (uint32_t m = 1; m <= 5; ++m) {
            const oge::OgreMaterialGraph* g = st.materials.FindGraph(m);
            uint32_t baseId = 0;
            for (const auto& n : g->nodes) {
                if (n.type == oge::OgreNodeType::Base) baseId = n.id;
            }
            const oge::OgreNode* c = SourceOf(*g, baseId, 0);
            const oge::OgreNode* r = SourceOf(*g, baseId, 2);
            const oge::OgreNode* n = SourceOf(*g, baseId, 3);
            const bool ok = c && r && n && c->type == oge::OgreNodeType::TextureImage && c->textureId != 0 &&
                            r->textureId != 0 && n->textureId != 0;
            const oge::EvaluatedOgreSurface surf = st.materials.EvaluateSurface(m);
            if (ok && surf.colorTexId != 0 && surf.roughnessTexId != 0 && surf.normalTexId != 0) ++connectedMaterials;
        }
        Check(connectedMaterials == 5, "Color, Rugosidad y Normal conectados al nodo Base (" + std::to_string(connectedMaterials) + "/5 materiales)");
        const oge::EvaluatedOgreEnvironment env = st.materials.EvaluateEnvironment();
        Check(env.active && env.envTextureId != 0, "HDRI conectado al nodo Entorno (cielo activo)");

        // Dropping a second texture on the same Base replaces the previous one (no duplicated nodes)
        const size_t nodesBefore = st.materials.FindGraph(3)->nodes.size();
        act = oge::UIActions{};
        act.assetLibraryApplyRequested = true;
        act.assetLibraryAssetId = "plywood";
        act.assetLibraryAssetName = "Plywood";
        act.targetMaterialId = 3;
        HandleAddonActions(nullptr, st, act, 0.016f, lt);
        WaitFinished(st, 120.0);
        act.assetLibraryAssetId = "wood_table_001";
        act.assetLibraryAssetName = "Wood Table 001";
        HandleAddonActions(nullptr, st, act, 0.016f, lt);
        WaitFinished(st, 120.0);
        Check(st.materials.FindGraph(3)->nodes.size() == nodesBefore, "Reemplazar la textura no deja nodos sueltos");

        // Saving links the files to the project: <carpeta>/textures_<proyecto>/
        const bool writeDemo = !savePath.empty();
        const fs::path ogePath = writeDemo ? fs::path(std::u8string(savePath.begin(), savePath.end()))
                                           : root / ".proyecto_prueba" / "mi_proyecto.oge";
        std::error_code ec;
        fs::create_directories(ogePath.parent_path(), ec);
        const fs::path texDir = ProjectTexturesDir(oge::PathToUtf8(ogePath));
        fs::remove_all(texDir, ec);
        st.activeOgeFilePath = oge::PathToUtf8(ogePath);
        st.requestSaveProject = true;
        HandleProjectActions(nullptr, st, oge::UIActions{}, 0.016f, lt);
        int filesInFolder = 0;
        bool hasHdr = false;
        for (const auto& e : fs::directory_iterator(texDir, ec)) {
            ++filesInFolder;
            hasHdr = hasHdr || e.path().extension() == ".hdr";
        }
        Check(fs::exists(ogePath, ec) && filesInFolder == 16 && hasHdr,
              "Al guardar se copian a " + oge::PathToUtf8(texDir.filename()) + " (" + std::to_string(filesInFolder) + " archivos)");
        bool linked = true;
        auto checkGraph = [&](const oge::OgreMaterialGraph& g) {
            for (const auto& n : g.nodes) {
                const uint32_t tid = (n.type == oge::OgreNodeType::TextureImage) ? n.textureId
                                   : (n.type == oge::OgreNodeType::Environment ? n.envTextureId : 0u);
                const oge::LoadedTexture* t = tid ? st.textures.FindTexture(tid) : nullptr;
                if (!t) continue;
                const fs::path sp(std::u8string(t->sourcePath.begin(), t->sourcePath.end()));
                if (st.assetLibrary->IsInCache(sp) || sp.parent_path().filename() != texDir.filename()) linked = false;
            }
        };
        for (const auto& [mid, g] : st.materials.Graphs()) checkGraph(g);
        checkGraph(st.materials.GetEnvironmentGraph());
        Check(linked, "Las texturas del proyecto apuntan a su carpeta (no a la cache del addon)");

        // Re-open: everything is inside the .oge
        oge::GameBundle loaded;
        std::string loadErr;
        const bool reloaded = oge::LoadOgeProject(oge::PathToUtf8(ogePath), loaded, &loadErr);
        Check(reloaded && loaded.materials.Graphs().size() >= 5 && loaded.packedTextures.size() >= 16,
              "El proyecto guardado reabre con sus materiales y texturas " + loadErr);
        const oge::EvaluatedOgreEnvironment env2 = loaded.materials.EvaluateEnvironment();
        bool hdriPacked = false;
        for (const auto& t : loaded.packedTextures) {
            if (t.id == env2.envTextureId) hdriPacked = t.isHdri && !t.rgba32fPixels.empty();
        }
        Check(env2.active && hdriPacked, "El cielo HDRI se guarda y vuelve al reabrir (id " + std::to_string(env2.envTextureId) + ")");
        if (!writeDemo) {
            fs::remove_all(ogePath.parent_path(), ec);
        } else {
            std::cout << "[Addons] Demo guardada: " << oge::PathToUtf8(ogePath) << "\n";
        }
        ShutdownAddons(st);
        st.textures.Shutdown();
    }
    glfwDestroyWindow(win);
}

} // namespace

int RunAddonsSelfTest(const std::string& savePath) {
    g_fail = 0;
    std::cout << "[OGE] Addons (instalacion .zip + libreria PolyHaven)\n";
    if (!glfwInit()) {
        std::cerr << "[OGE] GLFW no inicia\n";
        return 1;
    }
    ZipTest();
    JsonTest();
    // Persistent test folder: reinstalling each run also exercises the upgrade path, and the
    // download cache survives so the internet is only used the first time.
    const fs::path root = oge::ProjectPath("build/test_addons");
    InstallTest(root);
    PolyHavenTest(root, savePath);
    glfwTerminate();
    std::cout << (g_fail == 0 ? "[OGE] Addons OK\n" : "[OGE] Addons con fallos: " + std::to_string(g_fail) + "\n");
    return g_fail == 0 ? 0 : 1;
}

} // namespace oge_editor
