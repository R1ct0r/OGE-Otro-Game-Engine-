// OGRE material node editor (Objetos / Entorno graphs, materials manager header, slots).
// Moved verbatim from src/ui/editor_ui.cpp during the Step 3 reorganisation (no behaviour change).

#include "ui/editor_ui.hpp"

#include "addons/polyhaven_library.hpp"
#include "physics/boge_world.hpp"
#include "physics/fego_fluid.hpp"
#include "physics/physics_world.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <unordered_set>
#include "ui/editor_ui_internal.hpp"
#include "ui/ui_theme.hpp"

namespace oge {

using namespace ui_detail;

void EditorUI::DrawMaterialNodeEditor(
    const Scene& scene,
    const SceneObject* selectedObject,
    OgreMaterialLibrary& materials,
    const TextureManager& textures,
    bool openNodeAddMenu,
    UIActions& actions
) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float halfW = std::floor(viewport->WorkSize.x * 0.5f);
    const float fullH = viewport->WorkSize.y;

    const bool hasSelectableObj = (!editingEnvironment_ && selectedObject != nullptr && selectedObject->shape != ShapeType::Light);
    if (hasSelectableObj) {
        if (selectedObject->id != lastSelectedSlotObjId_) {
            activeMaterialSlot_ = 0;
            lastSelectedSlotObjId_ = selectedObject->id;
        }
        const int slotCount = std::max(1, std::min(9, static_cast<int>(selectedObject->materialSlots.size())));
        activeMaterialSlot_ = std::clamp(activeMaterialSlot_, 0, slotCount - 1);
    } else {
        activeMaterialSlot_ = 0;
        lastSelectedSlotObjId_ = 0;
    }
    actions.activeMaterialSlotIdx = activeMaterialSlot_;

    const uint32_t activeMatId = hasSelectableObj
        ? selectedObject->GetSlotMaterialId(static_cast<size_t>(activeMaterialSlot_))
        : 1;
    actions.targetMaterialId = activeMatId;
    actions.editingEnvironment = editingEnvironment_;
    OgreMaterialGraph& graph = editingEnvironment_
        ? materials.GetEnvironmentGraph()
        : materials.GetOrCreateGraph(activeMatId);

    ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x, viewport->WorkPos.y), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(halfW, fullH), ImGuiCond_Always);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 8.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.085f, 0.092f, 0.112f, 1.0f));

    constexpr ImGuiWindowFlags kEditorFlags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    if (ImGui::Begin("##OGE_MaterialNodeEditor", nullptr, kEditorFlags)) {
        ImGuiIO& io = ImGui::GetIO();

        // Top bar: title + [Objetos / Entorno] switch + "X" close button on top-right
        ImGui::TextColored(ImVec4(0.45f, 0.72f, 1.0f, 1.0f), "Nodos OGRE");
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        if (editingEnvironment_) {
            ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f), "Entorno 3D");
        } else if (selectedObject && selectedObject->shape != ShapeType::Light) {
            ImGui::Text("%s", selectedObject->name.c_str());
        } else {
            ImGui::TextDisabled("Objeto");
        }

        // Small switch between Objetos and Entorno right next to the "X" button
        constexpr float kCloseW = 24.0f;
        constexpr float kSwitchBlockW = 162.0f;
        ImGui::SameLine(std::max(halfW - kCloseW - kSwitchBlockW - 22.0f, 210.0f));
        if (editingEnvironment_) ImGui::TextDisabled("Objetos");
        else ImGui::TextUnformatted("Objetos");
        ImGui::SameLine(0.0f, 6.0f);

        const ImVec2 swP = ImGui::GetCursorScreenPos();
        constexpr float kSwW = 34.0f;
        constexpr float kSwH = 18.0f;
        if (ImGui::InvisibleButton("##NodeModeSwitch", ImVec2(kSwW, kSwH))) {
            editingEnvironment_ = !editingEnvironment_;
            nodeGrabActive_ = false;
            linkingActive_ = false;
        }
        const bool swHov = ImGui::IsItemHovered();
        ImDrawList* hdrDraw = ImGui::GetWindowDrawList();
        const ImU32 swTrack = editingEnvironment_
            ? (swHov ? IM_COL32(72, 146, 232, 255) : IM_COL32(54, 122, 206, 255))
            : (swHov ? IM_COL32(78, 126, 98, 255) : IM_COL32(58, 102, 78, 255));
        hdrDraw->AddRectFilled(swP, ImVec2(swP.x + kSwW, swP.y + kSwH), swTrack, kSwH * 0.5f);
        const float swR = (kSwH - 4.0f) * 0.5f;
        const float swKnobX = editingEnvironment_ ? (swP.x + kSwW - swR - 2.0f) : (swP.x + swR + 2.0f);
        hdrDraw->AddCircleFilled(ImVec2(swKnobX, swP.y + kSwH * 0.5f), swR, IM_COL32(242, 245, 250, 255));

        ImGui::SameLine(0.0f, 6.0f);
        if (editingEnvironment_) ImGui::TextColored(ImVec4(0.48f, 0.78f, 1.0f, 1.0f), "Entorno");
        else ImGui::TextDisabled("Entorno");

        ImGui::SameLine(std::max(halfW - kCloseW - 14.0f, 380.0f));
        if (ImGui::Button("X", ImVec2(kCloseW, 22.0f))) {
            nodeGrabActive_ = false;
            actions.closeMaterialEditorRequested = true;
        }

        // Blender-style Material Manager Bar (dropdown list, rename, + New, Duplicate)
        if (!editingEnvironment_) {
            if (hasSelectableObj) {
                const int slotCount = std::max(1, std::min(9, static_cast<int>(selectedObject->materialSlots.size())));
                ImGui::TextDisabled("Slots:");
                for (int si = 0; si < slotCount; ++si) {
                    ImGui::SameLine(0.0f, 4.0f);
                    const uint32_t sMatId = selectedObject->GetSlotMaterialId(static_cast<size_t>(si));
                    const EvaluatedOgreSurface sEv = materials.EvaluateSurface(sMatId);
                    const bool isCur = (si == activeMaterialSlot_);
                    char sLbl[32];
                    std::snprintf(sLbl, sizeof(sLbl), "%d%s##SlotBtn_%d", si + 1, sEv.hasVideo ? "*" : "", si);
                    if (isCur) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.54f, 0.88f, 1.0f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.32f, 0.62f, 0.95f, 1.0f));
                    }
                    if (ImGui::SmallButton(sLbl)) {
                        activeMaterialSlot_ = si;
                        actions.activeMaterialSlotIdx = si;
                    }
                    if (isCur) ImGui::PopStyleColor(2);
                    if (ImGui::IsItemHovered()) {
                        const OgreMaterialGraph* sg = materials.FindGraph(sMatId);
                        ImGui::SetTooltip(
                            "Slot %d: %s%s\n(Pulsa Q en 3D para seleccionar caras y tecla %d para asignar)",
                            si + 1,
                            sg ? sg->name.c_str() : "Material",
                            sEv.hasVideo ? " [VIDEO]" : "",
                            si + 1
                        );
                    }
                }
                if (slotCount < 9) {
                    ImGui::SameLine(0.0f, 6.0f);
                    if (ImGui::SmallButton("+##AddMatSlot")) {
                        actions.addMaterialSlotRequested = true;
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Agregar nuevo slot de material (max 9)");
                    }
                }
                if (slotCount > 1) {
                    ImGui::SameLine(0.0f, 3.0f);
                    if (ImGui::SmallButton("-##RemMatSlot")) {
                        actions.removeMaterialSlotRequested = true;
                        actions.removeMaterialSlotIdx = (activeMaterialSlot_ > 0) ? activeMaterialSlot_ : (slotCount - 1);
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Quitar el slot de material seleccionado");
                    }
                }
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::TextDisabled("(Tecla Q en 3D: Asignar caras)");
            }

            int usageCount = 0;
            for (const auto& so : scene.objects) {
                if (so.shape == ShapeType::Light) continue;
                bool uses = (so.materialId == activeMatId);
                for (uint32_t sid : so.materialSlots) {
                    if (sid == activeMatId) uses = true;
                }
                if (uses) ++usageCount;
            }

            const char* canAssignHint = (selectedObject && selectedObject->shape != ShapeType::Light)
                ? "Desplegar lista de materiales existentes para asignar al objeto seleccionado"
                : "Lista de materiales existentes (selecciona una malla u objeto para reasignar)";

            const std::string dropLabel = std::string("v Materiales (") + std::to_string(materials.Graphs().size()) + ")";
            if (ImGui::Button(dropLabel.c_str(), ImVec2(138.0f, 22.0f))) {
                ImGui::OpenPopup("##OGE_MaterialManagerPopup");
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", canAssignHint);
            }

            if (ImGui::BeginPopup("##OGE_MaterialManagerPopup")) {
                ui::DrawWindowShadow();
                static char matFilter[64] = {};
                ImGui::TextColored(ImVec4(0.45f, 0.78f, 1.0f, 1.0f), "Gestor de Materiales OGRE");
                ImGui::SetNextItemWidth(260.0f);
                ImGui::InputTextWithHint("##MatSearchFilter", "Buscar material...", matFilter, sizeof(matFilter));
                ImGui::Separator();

                std::string fLow(matFilter);
                for (char& ch : fLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

                std::vector<uint32_t> sortedMatIds;
                sortedMatIds.reserve(materials.Graphs().size());
                for (const auto& [mid, _g] : materials.Graphs()) {
                    sortedMatIds.push_back(mid);
                }
                std::sort(sortedMatIds.begin(), sortedMatIds.end());

                auto surfaceTagFor = [](const EvaluatedOgreSurface& s) -> const char* {
                    if (!s.hasCustomSurface) return "Por defecto";
                    switch (s.surfaceType) {
                    case OgreNodeType::Base:     return "Base";
                    case OgreNodeType::Metal:    return "Metal";
                    case OgreNodeType::Glass:    return "Vidrio";
                    case OgreNodeType::Water:    return "Agua";
                    case OgreNodeType::Emissive: return "Emisivo";
                    case OgreNodeType::Fur:      return "Pelaje";
                    case OgreNodeType::Volume:   return "Volumen";
                    default:                     return "Personalizado";
                    }
                };

                const bool canAssignToObj = (selectedObject != nullptr && selectedObject->shape != ShapeType::Light);
                if (!canAssignToObj) {
                    ImGui::TextDisabled("Selecciona un objeto en 3D para asignarle un material.");
                }

                for (uint32_t mid : sortedMatIds) {
                    const OgreMaterialGraph* gPtr = materials.FindGraph(mid);
                    if (!gPtr) continue;
                    std::string nLow = gPtr->name;
                    for (char& ch : nLow) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    if (!fLow.empty() && nLow.find(fLow) == std::string::npos) continue;

                    int objUsers = 0;
                    for (const auto& so : scene.objects) {
                        if (so.shape == ShapeType::Light) continue;
                        bool u = (so.materialId == mid);
                        for (uint32_t sid : so.materialSlots) {
                            if (sid == mid) u = true;
                        }
                        if (u) ++objUsers;
                    }
                    const EvaluatedOgreSurface ev = materials.EvaluateSurface(mid);

                    ImGui::PushID(static_cast<int>(mid));
                    ImGui::ColorButton(
                        "##MatSwatch",
                        ImVec4(ev.color.r, ev.color.g, ev.color.b, 1.0f),
                        ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoPicker | ImGuiColorEditFlags_NoBorder,
                        ImVec2(14.0f, 14.0f)
                    );
                    ImGui::SameLine();

                    char rowText[192];
                    std::snprintf(
                        rowText,
                        sizeof(rowText),
                        "%s  [%s | %d %s]",
                        gPtr->name.c_str(),
                        surfaceTagFor(ev),
                        objUsers,
                        (objUsers == 1) ? "obj" : "objs"
                    );
                    if (ImGui::Selectable(
                            rowText,
                            mid == activeMatId,
                            canAssignToObj ? ImGuiSelectableFlags_AllowOverlap : (ImGuiSelectableFlags_Disabled | ImGuiSelectableFlags_AllowOverlap),
                            ImVec2(238.0f, 18.0f)
                        )) {
                        if (canAssignToObj && mid != activeMatId) {
                            actions.assignMaterialIdRequested = mid;
                        }
                        ImGui::CloseCurrentPopup();
                    }
                    if (materials.Graphs().size() > 1) {
                        ImGui::SameLine(0.0f, 8.0f);
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.56f, 0.20f, 0.20f, 0.85f));
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.76f, 0.25f, 0.25f, 1.0f));
                        if (ImGui::SmallButton("-##DelMatRow")) {
                            actions.deleteMaterialIdRequested = mid;
                        }
                        ImGui::PopStyleColor(2);
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("Eliminar material '%s'", gPtr->name.c_str());
                        }
                    }
                    ImGui::PopID();
                }
                ImGui::EndPopup();
            }

            ImGui::SameLine();
            const float availBarW = std::max(halfW - 24.0f, 360.0f);
            const float nameW = std::clamp(availBarW - 355.0f, 110.0f, 240.0f);
            char matNameBuf[96] = {};
            std::snprintf(matNameBuf, sizeof(matNameBuf), "%s", graph.name.c_str());
            ImGui::SetNextItemWidth(nameW);
            if (ImGui::InputText("##OgreMatNameEdit", matNameBuf, sizeof(matNameBuf))) {
                graph.name = matNameBuf;
            }
            if (ImGui::IsItemDeactivatedAfterEdit() && graph.name.empty()) {
                graph.name = "Material #" + std::to_string(graph.id);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Nombre del material activo (ID #%u)", graph.id);
            }

            ImGui::SameLine();
            if (ImGui::Button("+ Nuevo", ImVec2(64.0f, 22.0f))) {
                actions.createNewMaterialRequested = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Crear un material nuevo independiente para el objeto activo");
            }

            ImGui::SameLine();
            if (ImGui::Button("Duplicar", ImVec2(64.0f, 22.0f))) {
                actions.duplicateMaterialRequested = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Duplicar este material (con todos sus nodos) y asignarlo al objeto activo");
            }

            ImGui::SameLine();
            ImGui::TextDisabled("(%d %s)", usageCount, (usageCount == 1) ? "obj" : "objs");
        }
        ImGui::Separator();

        // Asset library addon (PolyHaven): Base materials show textures, the Entorno graph shows HDRIs
        const bool showAssetLibrary = assetLibrary_ != nullptr &&
            (editingEnvironment_ || (hasSelectableObj && graph.HasNodeOfType(OgreNodeType::Base)));
        assetLibraryVisible_ = showAssetLibrary;
        const float assetLibH = showAssetLibrary ? std::clamp(std::floor(fullH * 0.27f), 215.0f, 300.0f) : 0.0f;
        const float assetLibGap = showAssetLibrary ? 6.0f : 0.0f;

        const ImVec2 canvasP0 = ImGui::GetCursorScreenPos();
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const ImVec2 canvasP1(canvasP0.x + std::max(avail.x, 60.0f),
                              canvasP0.y + std::max(avail.y - assetLibH - assetLibGap, 60.0f));
        const ImVec2 mousePos = io.MousePos;
        mouseOverNodeEditor_ = (mousePos.x >= viewport->WorkPos.x && mousePos.x <= viewport->WorkPos.x + halfW &&
                                mousePos.y >= viewport->WorkPos.y && mousePos.y <= viewport->WorkPos.y + fullH);

        const bool inCanvas = (mousePos.x >= canvasP0.x && mousePos.x <= canvasP1.x &&
                               mousePos.y >= canvasP0.y && mousePos.y <= canvasP1.y);

        // Middle-mouse pan & wheel zoom on canvas
        if (inCanvas && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
            nodePanActive_ = true;
            nodePanLastMouse = glm::vec2(mousePos.x, mousePos.y);
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            nodePanActive_ = false;
        }
        if (nodePanActive_) {
            const glm::vec2 cur(mousePos.x, mousePos.y);
            const glm::vec2 delta = cur - nodePanLastMouse;
            nodePanLastMouse = cur;
            graph.panOffset += delta / graph.zoom;
        }
        if (inCanvas && std::abs(io.MouseWheel) > 0.01f) {
            const float oldZoom = graph.zoom;
            const float newZoom = std::clamp(oldZoom * std::pow(1.12f, io.MouseWheel), 0.45f, 1.85f);
            const glm::vec2 canvasMouse(mousePos.x - canvasP0.x, mousePos.y - canvasP0.y);
            const glm::vec2 worldBefore = canvasMouse / oldZoom - graph.panOffset;
            graph.zoom = newZoom;
            graph.panOffset = (canvasMouse / newZoom) - worldBefore;
        }

        // G grab handling for selected node
        if (nodeGrabActive_) {
            if (OgreNode* grabbed = graph.FindNode(nodeGrabId_)) {
                const glm::vec2 deltaScreen(mousePos.x - nodeGrabMouseStart.x, mousePos.y - nodeGrabMouseStart.y);
                grabbed->canvasPos = nodeGrabOrigPos + deltaScreen / graph.zoom;

                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) || ImGui::IsKeyPressed(ImGuiKey_Enter)) {
                    nodeGrabActive_ = false;
                } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                    grabbed->canvasPos = nodeGrabOrigPos;
                    nodeGrabActive_ = false;
                }
            } else {
                nodeGrabActive_ = false;
            }
        }

        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(canvasP0, canvasP1, IM_COL32(20, 22, 27, 255), 4.0f);
        draw->AddRect(canvasP0, canvasP1, IM_COL32(255, 255, 255, 20), 4.0f);
        draw->PushClipRect(canvasP0, canvasP1, true);

        // Pan/zoomed dotted Blender-style background grid
        const float gridStep = 28.0f * graph.zoom;
        if (gridStep >= 8.0f) {
            const float offX = std::fmod(graph.panOffset.x * graph.zoom, gridStep);
            const float offY = std::fmod(graph.panOffset.y * graph.zoom, gridStep);
            for (float x = canvasP0.x + (offX < 0 ? offX + gridStep : offX); x < canvasP1.x; x += gridStep) {
                for (float y = canvasP0.y + (offY < 0 ? offY + gridStep : offY); y < canvasP1.y; y += gridStep) {
                    draw->AddCircleFilled(ImVec2(x, y), 1.2f, IM_COL32(120, 128, 148, 75));
                }
            }
        }

        auto worldToScreen = [&](const glm::vec2& p) -> ImVec2 {
            return ImVec2(
                canvasP0.x + (p.x + graph.panOffset.x) * graph.zoom,
                canvasP0.y + (p.y + graph.panOffset.y) * graph.zoom
            );
        };
        auto screenToWorld = [&](const ImVec2& s) -> glm::vec2 {
            return glm::vec2(
                (s.x - canvasP0.x) / graph.zoom - graph.panOffset.x,
                (s.y - canvasP0.y) / graph.zoom - graph.panOffset.y
            );
        };

        // Precompute socket screen positions for links & hit testing
        struct SocketPos {
            uint32_t nodeId = 0;
            int socketIdx = 0;
            bool isOutput = false;
            ImVec2 pos{};
            ImU32 color = 0;
        };
        std::vector<SocketPos> allSockets;

        const float headerH = 24.0f * graph.zoom;
        const float sockStartOff = 36.0f * graph.zoom;
        const float sockStep = 20.0f * graph.zoom;

        for (const auto& node : graph.nodes) {
            const glm::vec2 sz = ComputeNodeBodySize(node) * graph.zoom;
            const ImVec2 np0 = worldToScreen(node.canvasPos);
            const auto ins = GetNodeInputs(node.type, editingEnvironment_);
            const auto outs = GetNodeOutputs(node.type);

            for (size_t i = 0; i < ins.size(); ++i) {
                allSockets.push_back({
                    node.id, ins[i].index, false,
                    ImVec2(np0.x, np0.y + sockStartOff + static_cast<float>(i) * sockStep),
                    ins[i].color
                });
            }
            for (size_t i = 0; i < outs.size(); ++i) {
                allSockets.push_back({
                    node.id, outs[i].index, true,
                    ImVec2(np0.x + sz.x, np0.y + sockStartOff + static_cast<float>(i) * sockStep),
                    outs[i].color
                });
            }
        }

        auto findSocketPos = [&](uint32_t nodeId, int idx, bool isOutput, ImVec2& outPos, ImU32& outCol) -> bool {
            for (const auto& sp : allSockets) {
                if (sp.nodeId == nodeId && sp.socketIdx == idx && sp.isOutput == isOutput) {
                    outPos = sp.pos;
                    outCol = sp.color;
                    return true;
                }
            }
            return false;
        };

        // Draw Bezier links
        for (const auto& link : graph.links) {
            ImVec2 pA{}, pB{};
            ImU32 colA = IM_COL32(180, 190, 210, 255), colB = colA;
            if (findSocketPos(link.fromNodeId, link.fromSocket, true, pA, colA) &&
                findSocketPos(link.toNodeId, link.toSocket, false, pB, colB)) {
                const float tang = std::max(45.0f * graph.zoom, std::abs(pB.x - pA.x) * 0.45f);
                draw->AddBezierCubic(
                    pA, ImVec2(pA.x + tang, pA.y), ImVec2(pB.x - tang, pB.y), pB,
                    colA, 2.5f * graph.zoom
                );
            }
        }

        if (linkingActive_) {
            ImVec2 pA{};
            ImU32 col = IM_COL32(235, 200, 90, 255);
            if (findSocketPos(linkFromNodeId_, linkFromSocket_, linkFromIsOutput_, pA, col)) {
                const float dir = linkFromIsOutput_ ? 1.0f : -1.0f;
                const float tang = 55.0f * graph.zoom * dir;
                draw->AddBezierCubic(
                    pA, ImVec2(pA.x + tang, pA.y), ImVec2(mousePos.x - tang, mousePos.y), mousePos,
                    col, 2.2f * graph.zoom
                );
            }
        }

        // Draw Nodes (cards + sockets + embedded ImGui controls)
        bool clickedAnyNode = false;
        bool clickedAnySocket = false;
        uint32_t nodeToDelete = 0;

        ImGui::SetWindowFontScale(std::clamp(graph.zoom, 0.72f, 1.25f));

        // Each card is drawn in two layers: contents first (channel 1), then the card background
        // (channel 0) sized to the real height of those contents, so controls never spill out.
        ImDrawListSplitter cardSplitter;

        for (size_t ni = 0; ni < graph.nodes.size(); ++ni) {
            OgreNode& node = graph.nodes[ni];
            const glm::vec2 sz = ComputeNodeBodySize(node) * graph.zoom;
            const ImVec2 np0 = worldToScreen(node.canvasPos);
            ImVec2 np1(np0.x + sz.x, np0.y + sz.y);

            const bool selected = (graph.selectedNodeId == node.id);

            cardSplitter.Split(draw, 2);
            cardSplitter.SetCurrentChannel(draw, 1);

            draw->AddText(
                ImVec2(np0.x + 8.0f * graph.zoom, np0.y + 4.0f * graph.zoom),
                IM_COL32(245, 247, 250, 255),
                node.title.c_str()
            );

            // Sockets & labels
            const auto ins = GetNodeInputs(node.type, editingEnvironment_);
            const auto outs = GetNodeOutputs(node.type);
            const float sockR = 5.2f * graph.zoom;

            for (size_t i = 0; i < ins.size(); ++i) {
                const ImVec2 sp(np0.x, np0.y + sockStartOff + static_cast<float>(i) * sockStep);
                draw->AddCircleFilled(sp, sockR, ins[i].color);
                draw->AddCircle(sp, sockR, IM_COL32(15, 17, 21, 255), 0, 1.4f);
                draw->AddText(
                    ImVec2(sp.x + 9.0f * graph.zoom, sp.y - 7.0f * graph.zoom),
                    IM_COL32(205, 210, 222, 235),
                    ins[i].label
                );
            }
            for (size_t i = 0; i < outs.size(); ++i) {
                const ImVec2 sp(np1.x, np0.y + sockStartOff + static_cast<float>(i) * sockStep);
                draw->AddCircleFilled(sp, sockR, outs[i].color);
                draw->AddCircle(sp, sockR, IM_COL32(15, 17, 21, 255), 0, 1.4f);
                const ImVec2 lblSz = ImGui::CalcTextSize(outs[i].label);
                draw->AddText(
                    ImVec2(sp.x - lblSz.x - 9.0f * graph.zoom, sp.y - 7.0f * graph.zoom),
                    IM_COL32(205, 210, 222, 235),
                    outs[i].label
                );
            }

            // Embedded controls inside node card (skip if outside clip rect)
            const float socketsMaxY = sockStartOff + static_cast<float>(std::max(ins.size(), outs.size())) * sockStep + 4.0f * graph.zoom;
            if (np1.x > canvasP0.x && np0.x < canvasP1.x && np1.y > canvasP0.y && np0.y < canvasP1.y) {
                ImGui::PushID(static_cast<int>(node.id));
                ImGui::SetCursorScreenPos(ImVec2(np0.x + 10.0f * graph.zoom, np0.y + socketsMaxY));
                ImGui::BeginGroup();
                const float itemW = std::max(sz.x - 22.0f * graph.zoom, 60.0f);
                // Sliders leave room for their label (longest: "Micro Grano") so it stays inside the card.
                const float labelReserve = ImGui::CalcTextSize("Micro Grano").x + ImGui::GetStyle().ItemInnerSpacing.x;
                ImGui::PushItemWidth(std::max(itemW - labelReserve, 50.0f));

                switch (node.type) {
                case OgreNodeType::Base: {
                    ImGui::ColorEdit3("Color", &node.baseColor.x, ImGuiColorEditFlags_NoInputs);
                    const char* aModes[] = {"Opaco", "Alpha Test", "Alpha Blend"};
                    int am = static_cast<int>(node.gsAlphaMode);
                    ImGui::SetNextItemWidth(itemW);
                    if (ImGui::Combo("##AlphaM", &am, aModes, 3)) node.gsAlphaMode = static_cast<GsAlphaMode>(am);
                    ImGui::SliderFloat("Alpha", &node.alpha, 0.0f, 1.0f, "%.2f");
                    ImGui::SliderFloat("Rugos.", &node.roughness, 0.05f, 1.0f, "%.2f");
                    ImGui::SliderFloat("Spec GS", &node.gsSpecular, 0.0f, 1.2f, "%.2f");
                    ImGui::SliderFloat("Normal", &node.normalStrength, 0.0f, 2.0f, "%.2f");
                    ImGui::SliderFloat("Clear Coat", &node.clearCoat, 0.0f, 1.2f, "%.2f");
                    ImGui::SliderFloat("Rim Luz", &node.rimBoost, 0.0f, 1.2f, "%.2f");
                    ImGui::SliderFloat("Wrap Piel", &node.wrapDiffuse, 0.0f, 1.0f, "%.2f");
                    ImGui::SliderFloat("Micro Grano", &node.detailGrit, 0.0f, 1.2f, "%.2f");
                    if (ImGui::Button("Cargar Video / Img", ImVec2(itemW, 20.0f * graph.zoom))) {
                        actions.loadVideoForBaseRequested = true;
                        actions.targetVideoBaseNodeId = node.id;
                    }
                    break;
                }
                case OgreNodeType::Metal:
                    ImGui::ColorEdit3("Color", &node.baseColor.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::SliderFloat("Metal", &node.metallic, 0.0f, 1.0f, "%.2f");
                    ImGui::SliderFloat("Cromo", &node.envReflection, 0.0f, 1.5f, "%.2f");
                    ImGui::SliderFloat("Rugos.", &node.roughness, 0.05f, 1.0f, "%.2f");
                    ImGui::SliderFloat("Aniso", &node.anisotropy, 0.0f, 1.0f, "%.2f");
                    ImGui::SliderFloat("Clear Coat", &node.clearCoat, 0.0f, 1.2f, "%.2f");
                    ImGui::SliderFloat("Rim Luz", &node.rimBoost, 0.0f, 1.2f, "%.2f");
                    ImGui::SliderFloat("Micro Grano", &node.detailGrit, 0.0f, 1.2f, "%.2f");
                    break;
                case OgreNodeType::Glass:
                    ImGui::ColorEdit3("Tinte", &node.baseColor.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::SliderFloat("Opac.", &node.glassOpacity, 0.05f, 0.85f, "%.2f");
                    ImGui::SliderFloat("Fresnel", &node.glassFresnel, 0.0f, 1.5f, "%.2f");
                    ImGui::SliderFloat("IOR", &node.glassIor, 1.0f, 2.4f, "%.2f");
                    break;
                case OgreNodeType::Water:
                    ImGui::ColorEdit3("Prof.", &node.waterDeepColor.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::SameLine();
                    ImGui::ColorEdit3("Sup.", &node.waterShallowColor.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::SliderFloat("Vel.", &node.waveSpeed, 0.0f, 4.0f, "%.2f");
                    ImGui::SliderFloat("Escala", &node.waveScale, 0.3f, 8.0f, "%.2f");
                    ImGui::SliderFloat("Olas", &node.waveAmplitude, 0.0f, 1.2f, "%.2f");
                    ImGui::SliderFloat("Alpha", &node.alpha, 0.1f, 0.98f, "%.2f");
                    ImGui::SliderFloat("Brillo", &node.gsSpecular, 0.0f, 1.5f, "%.2f");
                    break;
                case OgreNodeType::Emissive:
                    ImGui::ColorEdit3("Emisión", &node.emissiveColor.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::SliderFloat("Intens.", &node.emissiveIntensity, 0.2f, 5.0f, "%.2f");
                    ImGui::SliderFloat("Pulso Hz", &node.emissivePulseHz, 0.0f, 4.0f, "%.2f");
                    if (ImGui::Button("Cargar Video / Img", ImVec2(itemW, 20.0f * graph.zoom))) {
                        actions.loadVideoForBaseRequested = true;
                        actions.targetVideoBaseNodeId = node.id;
                    }
                    break;
                case OgreNodeType::Fur:
                    ImGui::ColorEdit3("Raíz", &node.furRootColor.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::SameLine();
                    ImGui::ColorEdit3("Punta", &node.furTipColor.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::SliderFloat("Largo", &node.furLengthMeters, 0.02f, 0.35f, "%.2fm");
                    ImGui::SliderFloat("Dens.", &node.furDensity, 8.0f, 64.0f, "%.0f");
                    ImGui::SliderInt("Capas", &node.furShellCount, 4, 16);
                    ImGui::SliderFloat("Caída", &node.furGravityDroop, 0.0f, 1.0f, "%.2f");
                    break;
                case OgreNodeType::Volume:
                    ImGui::ColorEdit3("Color", &node.volumeColor.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::SliderFloat("Dens.", &node.volumeDensity, 0.05f, 2.5f, "%.2f");
                    ImGui::SliderFloat("Suave", &node.volumeSoftness, 0.3f, 3.0f, "%.2f");
                    ImGui::SliderFloat("Turb.", &node.volumeTurbulence, 0.0f, 1.0f, "%.2f");
                    break;
                case OgreNodeType::Environment:
                    if (ImGui::Button("Cargar EXR / HDR / Img", ImVec2(itemW, 20.0f * graph.zoom))) {
                        actions.loadEnvImageRequested = true;
                        actions.targetEnvNodeId = node.id;
                    }
                    if (!node.envImageName.empty()) {
                        const LoadedTexture* et = textures.FindTexture(node.envTextureId);
                        if (et) {
                            ImGui::TextDisabled("%s (%dx%d PS2)%s", node.envImageName.c_str(), et->width, et->height, node.envIsSimilHdri ? " [Simil]" : "");
                        } else {
                            ImGui::TextDisabled("%s", node.envImageName.c_str());
                        }
                    }
                    ImGui::SliderFloat("Expos.", &node.envExposure, 0.2f, 4.0f, "%.2f");
                    ImGui::SliderFloat("Boost", &node.envSimilBoost, 1.0f, 10.0f, "%.1f");
                    ImGui::SliderFloat("Rot Z", &node.envRotationDeg, 0.0f, 360.0f, "%.0f");
                    break;
                case OgreNodeType::LightBaker:
                    if (ImGui::Button("Hornear Luces", ImVec2(itemW, 22.0f * graph.zoom))) {
                        actions.bakeLightsRequested = true;
                    }
                    if (node.bakedReady) {
                        ImGui::TextDisabled("%d verts | %d luces", node.bakedVertexCount, node.bakedLightCount);
                    } else {
                        ImGui::TextDisabled("Listo para hornear");
                    }
                    break;
                case OgreNodeType::TextureImage: {
                    const LoadedTexture* tex = textures.FindTexture(node.textureId);
                    if (tex && tex->isVideo) {
                        ImGui::TextColored(
                            ImVec4(0.45f, 0.90f, 1.0f, 1.0f),
                            "[VIDEO] %s (%dx%d | %.0ffps)",
                            tex->displayName.c_str(),
                            tex->width,
                            tex->height,
                            tex->videoFps
                        );
                    } else if (tex) {
                        ImGui::TextDisabled("%s (%dx%d PS2)", tex->displayName.c_str(), tex->width, tex->height);
                    } else {
                        ImGui::TextDisabled("Sin imagen / video");
                    }
                    break;
                }
                case OgreNodeType::Output:
                    break;
                }

                ImGui::PopItemWidth();
                ImGui::EndGroup();
                np1.y = std::max(np1.y, ImGui::GetItemRectMax().y + 8.0f * graph.zoom);
                ImGui::PopID();
            }

            // Node background & header (under the contents drawn above)
            cardSplitter.SetCurrentChannel(draw, 0);
            draw->AddRectFilled(ImVec2(np0.x + 2.0f, np0.y + 4.0f), ImVec2(np1.x + 2.0f, np1.y + 5.0f),
                                IM_COL32(0, 0, 0, 70), 7.0f * graph.zoom);
            draw->AddRectFilled(np0, np1, IM_COL32(32, 35, 43, 245), 6.0f * graph.zoom);
            draw->AddRectFilled(
                np0, ImVec2(np1.x, np0.y + headerH),
                HeaderColorForNode(node.type), 6.0f * graph.zoom, ImDrawFlags_RoundCornersTop
            );
            draw->AddRect(
                np0, np1,
                selected ? IM_COL32(255, 165, 62, 255) : IM_COL32(255, 255, 255, 34),
                6.0f * graph.zoom, 0, selected ? 2.2f : 1.0f
            );
            cardSplitter.Merge(draw);

            // Hit test sockets & node selection on left mouse click
            if (inCanvas && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !nodeGrabActive_) {
                for (const auto& sp : allSockets) {
                    if (sp.nodeId != node.id) continue;
                    const float dx = mousePos.x - sp.pos.x;
                    const float dy = mousePos.y - sp.pos.y;
                    if (dx * dx + dy * dy <= (11.0f * graph.zoom) * (11.0f * graph.zoom)) {
                        clickedAnySocket = true;
                        linkingActive_ = true;
                        linkFromNodeId_ = sp.nodeId;
                        linkFromSocket_ = sp.socketIdx;
                        linkFromIsOutput_ = sp.isOutput;
                        break;
                    }
                }
                if (!clickedAnySocket &&
                    mousePos.x >= np0.x && mousePos.x <= np1.x &&
                    mousePos.y >= np0.y && mousePos.y <= np1.y) {
                    graph.selectedNodeId = node.id;
                    clickedAnyNode = true;
                }
            }

            if (selected && node.type != OgreNodeType::Output && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete)) {
                nodeToDelete = node.id;
            }
        }

        ImGui::SetWindowFontScale(1.0f);

        if (nodeToDelete != 0) {
            graph.RemoveNode(nodeToDelete);
        }

        // Complete wire connection on mouse release
        if (linkingActive_ && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            bool connected = false;
            for (const auto& sp : allSockets) {
                if (sp.isOutput == linkFromIsOutput_ || sp.nodeId == linkFromNodeId_) continue;
                const float dx = mousePos.x - sp.pos.x;
                const float dy = mousePos.y - sp.pos.y;
                if (dx * dx + dy * dy <= (13.0f * graph.zoom) * (13.0f * graph.zoom)) {
                    const uint32_t outNode = linkFromIsOutput_ ? linkFromNodeId_ : sp.nodeId;
                    const int outSock = linkFromIsOutput_ ? linkFromSocket_ : sp.socketIdx;
                    const uint32_t inNode = linkFromIsOutput_ ? sp.nodeId : linkFromNodeId_;
                    const int inSock = linkFromIsOutput_ ? sp.socketIdx : linkFromSocket_;
                    graph.AddOrReplaceLink(outNode, outSock, inNode, inSock);
                    connected = true;

                    const OgreNode* srcNode = graph.FindNode(outNode);
                    if (srcNode && srcNode->type == OgreNodeType::LightBaker) {
                        actions.bakeLightsRequested = true;
                    }
                    break;
                }
            }
            if (!connected && !linkFromIsOutput_) {
                graph.RemoveLinksToInput(linkFromNodeId_, linkFromSocket_);
            }
            linkingActive_ = false;
        }

        // Click on empty canvas deselects node
        if (inCanvas && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
            !clickedAnyNode && !clickedAnySocket && !nodeGrabActive_ && !ImGui::IsAnyItemHovered()) {
            graph.selectedNodeId = 0;
        }

        // Asset library: drop target (whole canvas) + downloads in progress drawn where they will land
        if (showAssetLibrary) {
            const ImGuiPayload* dragPayload = ImGui::GetDragDropPayload();
            if (dragPayload && dragPayload->IsDataType(kAssetDragPayloadType) &&
                dragPayload->DataSize == static_cast<int>(sizeof(AssetDragPayload))) {
                AssetDragPayload info;
                std::memcpy(&info, dragPayload->Data, sizeof(info));
                const float pulse = 0.55f + 0.45f * std::sin(static_cast<float>(ImGui::GetTime()) * 6.0f);
                draw->AddRect(ImVec2(canvasP0.x + 2.0f, canvasP0.y + 2.0f), ImVec2(canvasP1.x - 2.0f, canvasP1.y - 2.0f),
                              IM_COL32(76, 141, 255, static_cast<int>(90 + 110 * (inCanvas ? pulse : 0.3f))), 5.0f, 0, 2.0f);
                uint32_t targetNodeId = 0;
                if (info.kind == 1) {
                    for (const auto& n : graph.nodes) {
                        if (n.type == OgreNodeType::Environment) { targetNodeId = n.id; break; }
                    }
                } else {
                    for (const auto& n : graph.nodes) {
                        if (n.type != OgreNodeType::Base) continue;
                        const ImVec2 np0 = worldToScreen(n.canvasPos);
                        const glm::vec2 sz = ComputeNodeBodySize(n) * graph.zoom;
                        if (mousePos.x >= np0.x && mousePos.x <= np0.x + sz.x && mousePos.y >= np0.y && mousePos.y <= np0.y + sz.y) {
                            targetNodeId = n.id;
                        }
                    }
                    if (targetNodeId == 0) targetNodeId = FindPreferredBaseNode(graph);
                }
                if (const OgreNode* tn = graph.FindNode(targetNodeId); tn && inCanvas) {
                    const ImVec2 np0 = worldToScreen(tn->canvasPos);
                    const glm::vec2 sz = ComputeNodeBodySize(*tn) * graph.zoom;
                    draw->AddRect(ImVec2(np0.x - 4.0f, np0.y - 4.0f), ImVec2(np0.x + sz.x + 4.0f, np0.y + sz.y + 4.0f),
                                  IM_COL32(110, 175, 255, static_cast<int>(140 + 110 * pulse)), 8.0f, 0, 3.0f);
                    const char* hint = (info.kind == 1) ? "Soltar: usar como cielo (HDRI 1k)" : "Soltar: conectar a este nodo Base";
                    const ImVec2 ts = ImGui::CalcTextSize(hint);
                    const ImVec2 hp(np0.x + (sz.x - ts.x) * 0.5f, np0.y - ts.y - 12.0f);
                    draw->AddRectFilled(ImVec2(hp.x - 8.0f, hp.y - 4.0f), ImVec2(hp.x + ts.x + 8.0f, hp.y + ts.y + 4.0f), IM_COL32(28, 52, 96, 235), 5.0f);
                    draw->AddText(hp, IM_COL32(235, 242, 255, 255), hint);
                }
            }
            if (ImGui::BeginDragDropTargetCustom(ImRect(canvasP0, canvasP1), ImGui::GetID("##AssetLibraryCanvasDrop"))) {
                if (const ImGuiPayload* dropped = ImGui::AcceptDragDropPayload(kAssetDragPayloadType)) {
                    if (dropped->DataSize == static_cast<int>(sizeof(AssetDragPayload))) {
                        AssetDragPayload info;
                        std::memcpy(&info, dropped->Data, sizeof(info));
                        info.id[sizeof(info.id) - 1] = '\0';
                        info.name[sizeof(info.name) - 1] = '\0';
                        uint32_t dropBase = 0;
                        if (info.kind == 0) {
                            for (const auto& n : graph.nodes) {
                                if (n.type != OgreNodeType::Base) continue;
                                const ImVec2 np0 = worldToScreen(n.canvasPos);
                                const glm::vec2 sz = ComputeNodeBodySize(n) * graph.zoom;
                                if (mousePos.x >= np0.x && mousePos.x <= np0.x + sz.x && mousePos.y >= np0.y && mousePos.y <= np0.y + sz.y) {
                                    dropBase = n.id;
                                }
                            }
                        }
                        actions.assetLibraryApplyRequested = true;
                        actions.assetLibraryKind = info.kind;
                        actions.assetLibraryAssetId = info.id;
                        actions.assetLibraryAssetName = info.name;
                        actions.assetLibraryBaseNodeId = dropBase;
                        actions.assetLibraryCanvasPos = screenToWorld(mousePos);
                        actions.assetLibraryHasCanvasPos = true;
                    }
                }
                ImGui::EndDragDropTarget();
            }

            for (const auto& pend : assetLibrary_->Pending()) {
                if (pend.target.environment != editingEnvironment_) continue;
                if (!editingEnvironment_ && pend.target.materialId != activeMatId) continue;
                ImVec2 cardPos(canvasP0.x + 24.0f, canvasP0.y + 24.0f);
                if (pend.target.hasCanvasPos) {
                    cardPos = worldToScreen(glm::vec2(pend.target.canvasX, pend.target.canvasY));
                }
                const float cw = 210.0f;
                const float chh = 50.0f;
                cardPos.x -= cw * 0.5f;
                cardPos.y -= chh * 0.5f;
                draw->AddRectFilled(cardPos, ImVec2(cardPos.x + cw, cardPos.y + chh), IM_COL32(24, 30, 42, 240), 6.0f);
                draw->AddRect(cardPos, ImVec2(cardPos.x + cw, cardPos.y + chh), IM_COL32(76, 141, 255, 200), 6.0f, 0, 1.5f);
                const std::string label = "Descargando " + pend.assetName;
                draw->AddText(ImVec2(cardPos.x + 10.0f, cardPos.y + 7.0f), IM_COL32(225, 232, 245, 255), label.c_str());
                const ImVec2 b0(cardPos.x + 10.0f, cardPos.y + chh - 16.0f);
                const ImVec2 b1(cardPos.x + cw - 10.0f, cardPos.y + chh - 9.0f);
                draw->AddRectFilled(b0, b1, IM_COL32(50, 58, 74, 255), 3.0f);
                const float pr = std::clamp(pend.progress, 0.03f, 1.0f);
                draw->AddRectFilled(b0, ImVec2(b0.x + (b1.x - b0.x) * pr, b1.y), ui::kAccent, 3.0f);
            }
        }

        draw->PopClipRect();

        // Bottom subtle Node Editor shortcuts hint
        ImGui::SetCursorScreenPos(ImVec2(canvasP0.x + 10.0f, canvasP1.y - 22.0f));
        ImGui::TextDisabled("Shift+A: Agregar Nodo | G: Mover Nodo | Ctrl+T (en Base/Emisivo): Texturas/Video | Rueda: Zoom/Pan");

        if (showAssetLibrary) {
            DrawAssetLibraryPanel(canvasP0.x, canvasP1.y + assetLibGap, canvasP1.x - canvasP0.x, assetLibH, actions);
        }

        // Shift+A Add Material Node Popup
        if (openNodeAddMenu) {
            nodeMenuScreenPos = glm::vec2(mousePos.x, mousePos.y);
            ImGui::OpenPopup("OGRE_AddNodeMenu");
        }

        if (ImGui::BeginPopup("OGRE_AddNodeMenu")) {
            ui::DrawWindowShadow();
            const glm::vec2 spawnPos = screenToWorld(ImVec2(nodeMenuScreenPos.x, nodeMenuScreenPos.y));

            if (editingEnvironment_) {
                ImGui::TextUnformatted("Material de Entorno 3D");
                ImGui::Separator();
                if (ImGui::MenuItem("Entorno")) {
                    const uint32_t newId = graph.AddNode(OgreNodeType::Environment, spawnPos);
                    graph.selectedNodeId = newId;
                    for (const auto& n : graph.nodes) {
                        if (n.type == OgreNodeType::Output) {
                            graph.AddOrReplaceLink(newId, 0, n.id, 0);
                            break;
                        }
                    }
                }
            } else {
                ImGui::TextUnformatted("Agregar Material OGRE");
                ImGui::Separator();

                auto addSurfaceNode = [&](const char* label, OgreNodeType type) {
                    if (ImGui::MenuItem(label)) {
                        const uint32_t newId = graph.AddNode(type, spawnPos);
                        graph.selectedNodeId = newId;
                        for (const auto& n : graph.nodes) {
                            if (n.type == OgreNodeType::Output) {
                                bool hasSurf = false;
                                for (const auto& l : graph.links) {
                                    if (l.toNodeId == n.id && l.toSocket == 0) hasSurf = true;
                                }
                                if (!hasSurf) {
                                    graph.AddOrReplaceLink(newId, 0, n.id, 0);
                                }
                                break;
                            }
                        }
                    }
                };

                addSurfaceNode("Base", OgreNodeType::Base);
                addSurfaceNode("Metal", OgreNodeType::Metal);
                addSurfaceNode("Vidrio", OgreNodeType::Glass);
                addSurfaceNode("Agua", OgreNodeType::Water);
                addSurfaceNode("Emisivos", OgreNodeType::Emissive);
                addSurfaceNode("Pelaje", OgreNodeType::Fur);
                addSurfaceNode("Volumen", OgreNodeType::Volume);
                ImGui::Separator();
                if (ImGui::MenuItem("Video (Material Base)")) {
                    uint32_t targetBaseId = 0;
                    for (const auto& n : graph.nodes) {
                        if (n.type == OgreNodeType::Base) {
                            targetBaseId = n.id;
                            break;
                        }
                    }
                    if (targetBaseId == 0) {
                        targetBaseId = graph.AddNode(OgreNodeType::Base, spawnPos);
                        for (const auto& n : graph.nodes) {
                            if (n.type == OgreNodeType::Output) {
                                graph.AddOrReplaceLink(targetBaseId, 0, n.id, 0);
                                break;
                            }
                        }
                    }
                    actions.loadVideoForBaseRequested = true;
                    actions.targetVideoBaseNodeId = targetBaseId;
                }
                if (ImGui::MenuItem("Video (Material Emisivo)")) {
                    uint32_t targetEmitId = 0;
                    for (const auto& n : graph.nodes) {
                        if (n.type == OgreNodeType::Emissive) {
                            targetEmitId = n.id;
                            break;
                        }
                    }
                    if (targetEmitId == 0) {
                        targetEmitId = graph.AddNode(OgreNodeType::Emissive, spawnPos);
                        for (const auto& n : graph.nodes) {
                            if (n.type == OgreNodeType::Output) {
                                graph.AddOrReplaceLink(targetEmitId, 0, n.id, 0);
                                break;
                            }
                        }
                    }
                    actions.loadVideoForBaseRequested = true;
                    actions.targetVideoBaseNodeId = targetEmitId;
                }

                // Horneador de Luces ONLY appears if there is a Base node AND lights in the 3D scene
                if (graph.HasNodeOfType(OgreNodeType::Base) && scene.HasAnyLights()) {
                    ImGui::Separator();
                    if (ImGui::MenuItem("Horneador de Luces")) {
                        const uint32_t bakerId = graph.AddNode(OgreNodeType::LightBaker, spawnPos);
                        graph.selectedNodeId = bakerId;
                        for (const auto& n : graph.nodes) {
                            if (n.type == OgreNodeType::Base) {
                                graph.AddOrReplaceLink(bakerId, 0, n.id, 4);
                                actions.bakeLightsRequested = true;
                                break;
                            }
                        }
                    }
                }
            }

            ImGui::EndPopup();
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
}

} // namespace oge
