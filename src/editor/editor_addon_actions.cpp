// Addons: install from a dropped .zip, keep the asset library (PolyHaven) running and apply what the
// user drags from it onto the node canvas (textures -> Base node, HDRI -> Entorno).

#include "editor/editor_ui_actions.hpp"

#include "addons/polyhaven_library.hpp"
#include "ui/editor_ui_internal.hpp"

#include <algorithm>
#include <filesystem>
#include <system_error>
#include <unordered_set>

namespace oge_editor {

namespace fs = std::filesystem;

namespace {

fs::path U8Path(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string LowerExt(const fs::path& p) {
    std::string e = p.extension().string();
    for (char& c : e) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return e;
}

void StartAssetLibrary(AppState& state) {
    if (state.assetLibrary) {
        state.assetLibrary->Shutdown();
        state.assetLibrary.reset();
    }
    if (const oge::InstalledAddon* a = state.addons.FindByKind("asset_library", "polyhaven")) {
        state.assetLibrary = std::make_unique<oge::PolyHavenLibrary>(*a);
    }
    state.ui.SetAssetLibrary(state.assetLibrary.get());
}

// Copies a downloaded file into "<project folder>/textures_<project>/" when the project has been
// saved; otherwise the cache path is used and the copy happens on the first save.
std::string LinkFileToProject(const AppState& state, const std::string& cachePathUtf8) {
    if (state.activeOgeFilePath.empty()) return cachePathUtf8;
    const fs::path dir = ProjectTexturesDir(state.activeOgeFilePath);
    const fs::path src = U8Path(cachePathUtf8);
    const fs::path dst = dir / src.filename();
    std::error_code ec;
    fs::create_directories(dir, ec);
    const bool same = fs::exists(dst, ec) && fs::file_size(dst, ec) == fs::file_size(src, ec);
    if (!same) {
        fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
        if (ec) return cachePathUtf8;
    }
    return oge::PathToUtf8(dst);
}

void ApplyHdri(AppState& state, const oge::PhFinished& f) {
    const oge::PhFile* file = nullptr;
    for (const auto& x : f.files) {
        if (x.role == oge::PhMapRole::Hdri) file = &x;
    }
    if (!file) {
        state.statusMessage = "PolyHaven: el HDRI '" + f.assetName + "' no trajo ningun archivo.";
        state.statusIsError = true;
        return;
    }
    state.PushCurrentUndoSnapshot("HDRI PolyHaven: " + f.assetName, false);
    oge::OgreMaterialGraph& graph = state.materials.GetEnvironmentGraph();

    uint32_t outputId = 0;
    glm::vec2 outputPos(260.0f, 140.0f);
    for (const auto& n : graph.nodes) {
        if (n.type == oge::OgreNodeType::Output) { outputId = n.id; outputPos = n.canvasPos; break; }
    }
    uint32_t envId = 0;
    for (const auto& l : graph.links) {
        if (l.toNodeId == outputId && l.toSocket == 0) {
            const oge::OgreNode* src = graph.FindNode(l.fromNodeId);
            if (src && src->type == oge::OgreNodeType::Environment) envId = src->id;
        }
    }
    if (envId == 0) {
        for (const auto& n : graph.nodes) {
            if (n.type == oge::OgreNodeType::Environment) { envId = n.id; break; }
        }
    }
    if (envId == 0) {
        const glm::vec2 pos = f.target.hasCanvasPos ? glm::vec2(f.target.canvasX, f.target.canvasY) - glm::vec2(95.0f, 40.0f)
                                                    : outputPos + glm::vec2(-290.0f, 0.0f);
        envId = graph.AddNode(oge::OgreNodeType::Environment, pos);
    }
    if (outputId != 0) graph.AddOrReplaceLink(envId, 0, outputId, 0);

    oge::OgreNode* env = graph.FindNode(envId);
    const std::string path = LinkFileToProject(state, file->path);
    bool convertedLdr = false;
    std::string err;
    const uint32_t texId = state.textures.LoadEnvironmentHdri(path, env ? env->envSimilBoost : 3.5f, &convertedLdr, &err);
    if (texId == 0 || !env) {
        state.statusMessage = "PolyHaven: no se pudo cargar el HDRI. " + err;
        state.statusIsError = true;
        return;
    }
    env->envTextureId = texId;
    env->envImageName = oge::PathToUtf8(U8Path(path).filename());
    env->envIsSimilHdri = convertedLdr;
    graph.selectedNodeId = envId;
    state.statusMessage = "PolyHaven: cielo '" + f.assetName + "' (HDRI 1k) aplicado al Entorno";
    state.statusIsError = false;
}

void ApplyTextures(AppState& state, const oge::PhFinished& f) {
    if (!state.materials.FindGraph(f.target.materialId)) {
        state.statusMessage = "PolyHaven: el material ya no existe; la textura quedo descargada para usarla despues.";
        state.statusIsError = true;
        return;
    }
    state.PushCurrentUndoSnapshot("Textura PolyHaven: " + f.assetName, false);
    oge::OgreMaterialGraph& graph = state.materials.GetOrCreateGraph(f.target.materialId);

    uint32_t baseId = 0;
    if (const oge::OgreNode* n = graph.FindNode(f.target.baseNodeId); n && n->type == oge::OgreNodeType::Base) {
        baseId = n->id;
    } else {
        baseId = oge::ui_detail::FindPreferredBaseNode(graph);
    }
    if (baseId == 0) {
        // No Base node any more: create one connected to the output
        uint32_t outputId = 0;
        glm::vec2 outputPos(260.0f, 140.0f);
        for (const auto& n : graph.nodes) {
            if (n.type == oge::OgreNodeType::Output) { outputId = n.id; outputPos = n.canvasPos; break; }
        }
        baseId = graph.AddNode(oge::OgreNodeType::Base, outputPos + glm::vec2(-300.0f, 0.0f));
        if (outputId != 0) graph.AddOrReplaceLink(baseId, 0, outputId, 0);
    }
    const glm::vec2 basePos = graph.FindNode(baseId)->canvasPos;

    std::vector<uint32_t> replacedNodes;
    std::string mapsList;
    int placed = 0;
    bool colorConnected = false;
    const oge::PhMapRole order[] = {oge::PhMapRole::Color, oge::PhMapRole::Alpha, oge::PhMapRole::Roughness, oge::PhMapRole::Normal};
    for (const oge::PhMapRole role : order) {
        const oge::PhFile* file = nullptr;
        for (const auto& x : f.files) {
            if (x.role == role) file = &x;
        }
        if (!file) continue;
        const int socket = static_cast<int>(role); // Base inputs: 0 Color, 1 Alpha, 2 Rugosidad, 3 Normal
        const std::string path = LinkFileToProject(state, file->path);
        const uint32_t texId = state.textures.ImportTextureWithRole(path, static_cast<oge::TextureSlotRole>(socket));
        if (texId == 0) continue;

        for (const auto& l : graph.links) {
            if (l.toNodeId == baseId && l.toSocket == socket) {
                const oge::OgreNode* old = graph.FindNode(l.fromNodeId);
                if (old && old->type == oge::OgreNodeType::TextureImage) replacedNodes.push_back(old->id);
            }
        }
        const uint32_t texNode = graph.AddNode(oge::OgreNodeType::TextureImage,
                                               basePos + glm::vec2(-265.0f, static_cast<float>(placed) * 112.0f));
        if (oge::OgreNode* tn = graph.FindNode(texNode)) {
            tn->textureId = texId;
            tn->textureName = f.assetName;
            tn->title = std::string("Textura ") + oge::PhMapRoleLabel(role);
        }
        graph.AddOrReplaceLink(texNode, 0, baseId, socket);
        if (role == oge::PhMapRole::Color) colorConnected = true;
        mapsList += (placed ? ", " : "") + std::string(oge::PhMapRoleLabel(role));
        ++placed;
    }

    // Texture nodes that were replaced and are no longer used anywhere are removed
    for (const uint32_t id : replacedNodes) {
        const bool stillUsed = std::any_of(graph.links.begin(), graph.links.end(), [&](const oge::OgreNodeLink& l) {
            return l.fromNodeId == id;
        });
        if (!stillUsed) graph.RemoveNode(id);
    }

    if (placed == 0) {
        state.statusMessage = "PolyHaven: no se pudieron cargar las imagenes de '" + f.assetName + "'.";
        state.statusIsError = true;
        return;
    }
    if (colorConnected) {
        if (oge::OgreNode* base = graph.FindNode(baseId)) {
            base->baseColor = glm::vec3(1.0f); // Show the texture's own colors (the Base color tints it)
        }
    }
    graph.selectedNodeId = baseId;
    // The new texture nodes sit to the left of the Base node: slide the canvas so they are in view
    float minX = basePos.x;
    for (const auto& n : graph.nodes) minX = std::min(minX, n.canvasPos.x);
    if (minX + graph.panOffset.x < 20.0f) graph.panOffset.x = 20.0f - minX;
    state.statusMessage = "PolyHaven: '" + f.assetName + "' conectado al nodo Base (" + mapsList + ")";
    state.statusIsError = false;
}

} // namespace

fs::path ProjectTexturesDir(const std::string& ogeFilePathUtf8) {
    const fs::path p = U8Path(ogeFilePathUtf8);
    return p.parent_path() / (L"textures_" + p.stem().wstring());
}

void InitAddons(AppState& state) {
    state.addons.SetRoot(oge::ProjectPath("addons"));
    state.addons.Scan();
    StartAssetLibrary(state);
}

void ShutdownAddons(AppState& state) {
    state.ui.SetAssetLibrary(nullptr);
    if (state.assetLibrary) {
        state.assetLibrary->Shutdown();
        state.assetLibrary.reset();
    }
}

int SyncAssetLibraryTexturesToProject(AppState& state, const std::string& ogeFilePathUtf8) {
    if (ogeFilePathUtf8.empty()) return 0;
    const fs::path dir = ProjectTexturesDir(ogeFilePathUtf8);
    // Only what the materials / environment really use (a replaced texture is not copied)
    std::unordered_set<uint32_t> used;
    auto collect = [&](const oge::OgreMaterialGraph& g) {
        for (const auto& n : g.nodes) {
            if (n.type == oge::OgreNodeType::TextureImage && n.textureId != 0) used.insert(n.textureId);
            if (n.type == oge::OgreNodeType::Environment && n.envTextureId != 0) used.insert(n.envTextureId);
        }
    };
    for (const auto& [mid, g] : state.materials.Graphs()) collect(g);
    collect(state.materials.GetEnvironmentGraph());

    std::vector<std::pair<uint32_t, fs::path>> toCopy;
    for (const auto& [id, t] : state.textures.Textures()) {
        if (t.sourcePath.empty() || used.count(id) == 0) continue;
        const fs::path src = U8Path(t.sourcePath);
        std::error_code ec;
        if (!fs::exists(src, ec)) continue;
        const bool fromLibrary = state.assetLibrary && state.assetLibrary->IsInCache(src);
        // Saved elsewhere ("Guardar como"): files of another project's textures_ folder follow the project
        const std::wstring parentName = src.parent_path().filename().wstring();
        const bool fromOtherProject = parentName.rfind(L"textures_", 0) == 0 &&
                                      fs::weakly_canonical(src.parent_path(), ec) != fs::weakly_canonical(dir, ec);
        if (fromLibrary || fromOtherProject) toCopy.emplace_back(id, src);
    }
    int copied = 0;
    for (const auto& [id, src] : toCopy) {
        std::error_code ec;
        fs::create_directories(dir, ec);
        const fs::path dst = dir / src.filename();
        if (!(fs::exists(dst, ec) && fs::file_size(dst, ec) == fs::file_size(src, ec))) {
            fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
            if (ec) continue;
        }
        state.textures.SetTextureSourcePath(id, oge::PathToUtf8(dst));
        ++copied;
    }
    return copied;
}

void HandleAddonActions(GLFWwindow* window, AppState& state, const oge::UIActions& actions, float dt, double& lastTime) {
    (void)window; (void)dt; (void)lastTime;

    // .zip dropped on the window -> install the addon (active from now on, also after restarting OGE)
    if (!state.droppedFiles.empty()) {
        std::vector<std::string> files;
        files.swap(state.droppedFiles);
        for (const std::string& path : files) {
            const std::string ext = LowerExt(U8Path(path));
            if (ext != ".zip") {
                state.statusMessage = "Para instalar un addon arrastra su archivo .zip sobre el espacio 3D.";
                state.statusIsError = true;
                continue;
            }
            // The library's worker threads use the addon folder: stop them while installing
            ShutdownAddons(state);
            const oge::AddonInstallResult res = state.addons.InstallFromZip(path);
            StartAssetLibrary(state);
            state.statusMessage = res.message;
            state.statusIsError = !res.ok;
            if (res.ok && state.assetLibrary && res.addonId == state.addons.FindByKind("asset_library", "polyhaven")->id) {
                state.statusMessage += " | Abre el editor de nodos (material con nodo Base o modo Entorno) para usarlo.";
            }
        }
    }

    if (!state.assetLibrary) return;

    if (actions.assetLibraryApplyRequested && !actions.assetLibraryAssetId.empty()) {
        oge::PhApplyTarget target;
        target.environment = (actions.assetLibraryKind == 1);
        target.materialId = actions.targetMaterialId;
        target.baseNodeId = actions.assetLibraryBaseNodeId;
        target.hasCanvasPos = actions.assetLibraryHasCanvasPos;
        target.canvasX = actions.assetLibraryCanvasPos.x;
        target.canvasY = actions.assetLibraryCanvasPos.y;
        const oge::PhKind kind = target.environment ? oge::PhKind::Hdris : oge::PhKind::Textures;
        if (state.assetLibrary->PendingProgress(kind, actions.assetLibraryAssetId) < 0.0f) {
            state.assetLibrary->RequestApply(kind, actions.assetLibraryAssetId, actions.assetLibraryAssetName, target);
            if (!state.assetLibrary->IsDownloaded(kind, actions.assetLibraryAssetId)) {
                state.statusMessage = "PolyHaven: descargando '" + actions.assetLibraryAssetName + "'...";
                state.statusIsError = false;
            }
        }
    }

    state.assetLibrary->Update();
    for (const oge::PhFinished& f : state.assetLibrary->TakeFinished()) {
        if (!f.ok) {
            state.statusMessage = "PolyHaven: no se pudo descargar '" + f.assetName + "'. " + f.error;
            state.statusIsError = true;
            continue;
        }
        if (f.target.environment) ApplyHdri(state, f);
        else ApplyTextures(state, f);
    }
}

} // namespace oge_editor
