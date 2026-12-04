// Asset library addon panel (PolyHaven) shown under the OGRE node canvas.
//  * Objects mode (material with a Base node): PolyHaven textures by category.
//  * Entorno mode: PolyHaven HDRIs (always 1k).
// Category tabs work like the inspector panel of the 3D view: Alt + wheel changes tab, the wheel
// scrolls the thumbnails smoothly. Drag a thumbnail onto the canvas (or double-click it) to apply.

#include "ui/editor_ui.hpp"

#include "addons/polyhaven_library.hpp"
#include "ui/editor_ui_internal.hpp"
#include "ui/ui_theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <imgui.h>
#include <imgui_internal.h>
#include <string>
#include <vector>

namespace oge {

using namespace ui_detail;

namespace {

std::string LowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

void DrawSpinner(ImDrawList* dl, ImVec2 c, float r, ImU32 col) {
    const float t = static_cast<float>(ImGui::GetTime()) * 6.0f;
    dl->PathClear();
    for (int i = 0; i <= 18; ++i) {
        const float a = t + static_cast<float>(i) / 18.0f * 4.4f;
        dl->PathLineTo(ImVec2(c.x + std::cos(a) * r, c.y + std::sin(a) * r));
    }
    dl->PathStroke(col, 0, 2.5f);
}

} // namespace

void EditorUI::DrawAssetLibraryPanel(float x, float y, float width, float height, UIActions& actions) {
    PolyHavenLibrary& lib = *assetLibrary_;
    const PhKind kind = editingEnvironment_ ? PhKind::Hdris : PhKind::Textures;
    const int k = static_cast<int>(kind);
    assetLibraryKindShown_ = k;
    lib.EnsureCatalog(kind);

    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.105f, 0.115f, 0.140f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 5.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 6.0f));
    ImGui::BeginChild("##AssetLibraryPanel", ImVec2(width, height), ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGuiIO& io = ImGui::GetIO();
    const bool panelHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);

    // ---- Header: name, kind, search ----
    ImGui::TextColored(ui::kAccentText, "PolyHaven");
    ImGui::SameLine();
    ImGui::TextDisabled(kind == PhKind::Hdris ? "HDRIs de entorno (1k)" : "Texturas para el nodo Base");
    if (lib.CatalogIsStale(kind)) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f), "(sin conexion: catalogo guardado)");
    }
    const float searchW = std::min(220.0f, width * 0.32f);
    ImGui::SameLine(std::max(ImGui::GetCursorPosX() + 8.0f, width - searchW - 16.0f));
    ImGui::SetNextItemWidth(searchW);
    ImGui::InputTextWithHint("##AssetLibSearch", kind == PhKind::Hdris ? "Buscar HDRI..." : "Buscar textura...",
                             assetLibrarySearch_[k], sizeof(assetLibrarySearch_[k]));

    const PhCatalogState cs = lib.CatalogState(kind);
    if (cs != PhCatalogState::Ready) {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const ImVec2 c0 = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (cs == PhCatalogState::Failed) {
            ImGui::Dummy(ImVec2(1.0f, avail.y * 0.25f));
            ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "No se pudo cargar la libreria de PolyHaven.");
            ImGui::TextDisabled("%s", lib.CatalogError(kind).c_str());
            if (ImGui::Button("Reintentar")) lib.RetryCatalog(kind);
        } else {
            DrawSpinner(dl, ImVec2(c0.x + avail.x * 0.5f - 90.0f, c0.y + avail.y * 0.45f), 9.0f, ui::kAccent);
            dl->AddText(ImVec2(c0.x + avail.x * 0.5f - 70.0f, c0.y + avail.y * 0.45f - 8.0f), IM_COL32(200, 210, 228, 255),
                        "Cargando la libreria de PolyHaven...");
        }
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
        return;
    }

    // ---- Category tabs (same behaviour as the inspector: Alt + wheel changes tab) ----
    const auto& cats = lib.Categories(kind);
    bool resetGridScroll = false;
    int activeIdx = 0;
    for (int i = 0; i < static_cast<int>(cats.size()); ++i) {
        if (cats[static_cast<size_t>(i)].key == assetLibraryCategory_[k]) { activeIdx = i; break; }
    }
    if (panelHovered && io.KeyAlt && std::abs(io.MouseWheel) > 0.01f && !cats.empty()) {
        const int step = (io.MouseWheel < 0.0f) ? 1 : -1;
        assetLibraryPendingTab_[k] = std::clamp(activeIdx + step, 0, static_cast<int>(cats.size()) - 1);
        io.MouseWheel = 0.0f;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10.0f, 5.0f));
    if (ImGui::BeginTabBar(kind == PhKind::Hdris ? "##AssetLibCatsHdri" : "##AssetLibCatsTex",
                           ImGuiTabBarFlags_FittingPolicyScroll | ImGuiTabBarFlags_NoTooltip)) {
        for (int i = 0; i < static_cast<int>(cats.size()); ++i) {
            const PhCategory& cat = cats[static_cast<size_t>(i)];
            char label[160];
            std::snprintf(label, sizeof(label), "%s (%d)###cat_%s", cat.label.c_str(), cat.count, cat.key.c_str());
            const ImGuiTabItemFlags f = (assetLibraryPendingTab_[k] == i) ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
            if (ImGui::BeginTabItem(label, nullptr, f)) {
                if (assetLibraryCategory_[k] != cat.key) {
                    assetLibraryCategory_[k] = cat.key;
                    resetGridScroll = true;
                }
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
    assetLibraryPendingTab_[k] = -1;
    ImGui::PopStyleVar();

    // ---- Filtered asset list ----
    const auto& assets = lib.Assets(kind);
    const std::string search = LowerAscii(assetLibrarySearch_[k]);
    std::vector<int> visible;
    visible.reserve(assets.size());
    for (int i = 0; i < static_cast<int>(assets.size()); ++i) {
        const PhAsset& a = assets[static_cast<size_t>(i)];
        if (!lib.AssetHasCategory(a, assetLibraryCategory_[k])) continue;
        if (!search.empty() && a.searchKey.find(search) == std::string::npos) continue;
        visible.push_back(i);
    }

    // ---- Thumbnail grid ----
    const bool hdri = (kind == PhKind::Hdris);
    const float thumbW = hdri ? 150.0f : 88.0f;
    const float thumbH = hdri ? 75.0f : 88.0f;
    const float cellW = thumbW + 10.0f;
    const float cellH = thumbH + 26.0f;
    const float footerH = ImGui::GetTextLineHeight() + 4.0f;
    const ImVec2 gridSize(ImGui::GetContentRegionAvail().x, std::max(40.0f, ImGui::GetContentRegionAvail().y - footerH));
    // Alt + wheel belongs to the category tabs, so the grid must not scroll with it
    ImGui::BeginChild(hdri ? "##AssetLibGridHdri" : "##AssetLibGridTex", gridSize, ImGuiChildFlags_None,
                      io.KeyAlt ? ImGuiWindowFlags_NoScrollWithMouse : ImGuiWindowFlags_None);
    if (resetGridScroll) ImGui::SetScrollY(0.0f);
    ui::SmoothScrollCurrentWindow();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int cols = std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + 4.0f) / cellW));
    const int rows = (static_cast<int>(visible.size()) + cols - 1) / cols;

    if (visible.empty()) {
        ImGui::Dummy(ImVec2(1.0f, 18.0f));
        ImGui::TextDisabled(search.empty() ? "Esta categoria esta vacia." : "Nada coincide con la busqueda.");
    }

    ImGuiListClipper clipper;
    clipper.Begin(rows, cellH);
    while (clipper.Step()) {
        for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
            for (int col = 0; col < cols; ++col) {
                const int vi = row * cols + col;
                if (vi >= static_cast<int>(visible.size())) break;
                const PhAsset& a = assets[static_cast<size_t>(visible[static_cast<size_t>(vi)])];
                if (col > 0) ImGui::SameLine(0.0f, 0.0f);
                ImGui::PushID(a.id.c_str());
                const ImVec2 cp = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##cell", ImVec2(cellW, cellH));
                const bool hovered = ImGui::IsItemHovered();
                const bool selected = (assetLibrarySelected_ == a.id);
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) assetLibrarySelected_ = a.id;

                const ImVec2 t0(cp.x + 5.0f, cp.y + 4.0f);
                const ImVec2 t1(t0.x + thumbW, t0.y + thumbH);
                const float hoverT = ui::Animate(ImGui::GetID("##hov"), hovered ? 1.0f : 0.0f, 16.0f, 0.0f);
                if (selected || hoverT > 0.01f) {
                    const ImU32 bg = selected ? IM_COL32(42, 72, 128, 255)
                                              : IM_COL32(52, 60, 78, static_cast<int>(200 * hoverT));
                    dl->AddRectFilled(ImVec2(cp.x + 1.0f, cp.y + 1.0f), ImVec2(cp.x + cellW - 1.0f, cp.y + cellH - 1.0f), bg, 6.0f);
                }
                const unsigned int tex = lib.Thumbnail(kind, a.id);
                if (tex != 0) {
                    dl->AddImageRounded(static_cast<ImTextureID>(static_cast<intptr_t>(tex)), t0, t1, ImVec2(0, 0), ImVec2(1, 1),
                                        IM_COL32_WHITE, 4.0f);
                } else {
                    dl->AddRectFilled(t0, t1, IM_COL32(36, 41, 52, 255), 4.0f);
                    DrawSpinner(dl, ImVec2((t0.x + t1.x) * 0.5f, (t0.y + t1.y) * 0.5f), 7.0f, IM_COL32(120, 140, 175, 200));
                }
                if (hovered) dl->AddRect(t0, t1, IM_COL32(110, 170, 255, 220), 4.0f, 0, 2.0f);
                if (lib.IsDownloaded(kind, a.id)) {
                    dl->AddCircleFilled(ImVec2(t1.x - 8.0f, t0.y + 8.0f), 5.0f, IM_COL32(70, 200, 120, 235));
                }
                const float prog = lib.PendingProgress(kind, a.id);
                if (prog >= 0.0f) {
                    dl->AddRectFilled(ImVec2(t0.x, t1.y - 7.0f), t1, IM_COL32(15, 18, 24, 220), 3.0f);
                    dl->AddRectFilled(ImVec2(t0.x, t1.y - 7.0f), ImVec2(t0.x + thumbW * std::clamp(prog, 0.04f, 1.0f), t1.y), ui::kAccent, 3.0f);
                }
                // Name (clipped to the cell)
                const ImVec4 clip(cp.x + 4.0f, t1.y, cp.x + cellW - 4.0f, cp.y + cellH);
                dl->AddText(nullptr, 0.0f, ImVec2(t0.x, t1.y + 4.0f), hovered || selected ? IM_COL32(235, 240, 250, 255) : IM_COL32(170, 180, 198, 255),
                            a.name.c_str(), nullptr, 0.0f, &clip);

                if (hovered && !ImGui::GetDragDropPayload()) {
                    ImGui::BeginTooltip();
                    ImGui::TextUnformatted(a.name.c_str());
                    std::string catLine;
                    for (size_t c = 0; c < a.categories.size() && c < 4; ++c) {
                        catLine += (c ? ", " : "") + lib.CategoryLabel(a.categories[c]);
                    }
                    if (!catLine.empty()) ImGui::TextDisabled("%s", catLine.c_str());
                    ImGui::TextDisabled(hdri ? "Arrastra al lienzo (o doble clic) para usarlo como cielo"
                                             : "Arrastra al lienzo (o doble clic): Color + Rugosidad + Normal al nodo Base");
                    if (lib.IsDownloaded(kind, a.id)) ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.6f, 1.0f), "Ya descargado (no usa internet)");
                    ImGui::EndTooltip();
                }

                if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoDisableHover)) {
                    AssetDragPayload payload;
                    payload.kind = k;
                    std::snprintf(payload.id, sizeof(payload.id), "%s", a.id.c_str());
                    std::snprintf(payload.name, sizeof(payload.name), "%s", a.name.c_str());
                    ImGui::SetDragDropPayload(kAssetDragPayloadType, &payload, sizeof(payload), ImGuiCond_Once);
                    if (tex != 0) {
                        ImGui::Image(static_cast<ImTextureID>(static_cast<intptr_t>(tex)), ImVec2(thumbW * 0.8f, thumbH * 0.8f));
                    }
                    ImGui::TextUnformatted(a.name.c_str());
                    ImGui::TextDisabled("Suelta sobre el lienzo de nodos");
                    ImGui::EndDragDropSource();
                }

                if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    actions.assetLibraryApplyRequested = true;
                    actions.assetLibraryKind = k;
                    actions.assetLibraryAssetId = a.id;
                    actions.assetLibraryAssetName = a.name;
                    actions.assetLibraryBaseNodeId = 0;
                    actions.assetLibraryHasCanvasPos = false;
                }
                ImGui::PopID();
            }
        }
    }
    clipper.End();
    ImGui::EndChild();

    // ---- Footer ----
    ImGui::TextDisabled("%d %s  |  Rueda: desplazar  |  Alt + Rueda: cambiar categoria  |  Arrastra al lienzo para %s",
                        static_cast<int>(visible.size()), hdri ? "HDRIs" : "texturas",
                        hdri ? "usarlo como cielo" : "conectarla al nodo Base");

    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

} // namespace oge
