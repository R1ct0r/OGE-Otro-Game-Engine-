#include "ui/editor_ui.hpp"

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
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <unordered_set>

namespace oge {

namespace {

struct SocketLayout {
    int index = 0;
    const char* label = "";
    ImU32 color = IM_COL32(160, 175, 205, 255);
};

std::vector<SocketLayout> GetNodeInputs(OgreNodeType type, bool isEnvironmentGraph) {
    switch (type) {
    case OgreNodeType::Output:
        if (isEnvironmentGraph) {
            return {{0, "Entorno", IM_COL32(115, 175, 245, 255)}};
        }
        return {{0, "Superficie", IM_COL32(105, 210, 130, 255)}};
    case OgreNodeType::Base:
        return {
            {0, "Color",        IM_COL32(235, 200, 75, 255)},
            {1, "Alpha",        IM_COL32(190, 195, 205, 255)},
            {2, "Rugosidad",    IM_COL32(160, 165, 175, 255)},
            {3, "Normal",       IM_COL32(135, 135, 240, 255)},
            {4, "Hornear Luz",  IM_COL32(255, 178, 84, 255)},
        };
    case OgreNodeType::Emissive:
        return {{0, "Color / Video", IM_COL32(235, 200, 75, 255)}};
    default:
        return {};
    }
}

std::vector<SocketLayout> GetNodeOutputs(OgreNodeType type) {
    switch (type) {
    case OgreNodeType::Output:
        return {};
    case OgreNodeType::Environment:
        return {{0, "Entorno", IM_COL32(115, 175, 245, 255)}};
    case OgreNodeType::LightBaker:
        return {{0, "Luz Horneada", IM_COL32(255, 178, 84, 255)}};
    case OgreNodeType::TextureImage:
        return {
            {0, "Color", IM_COL32(235, 200, 75, 255)},
            {1, "Alpha", IM_COL32(190, 195, 205, 255)},
        };
    default:
        return {{0, "Material", IM_COL32(105, 210, 130, 255)}};
    }
}

ImU32 HeaderColorForNode(OgreNodeType type) {
    switch (type) {
    case OgreNodeType::Output:       return IM_COL32(135, 48, 52, 245);
    case OgreNodeType::Base:         return IM_COL32(52, 118, 78, 245);
    case OgreNodeType::Metal:        return IM_COL32(78, 98, 128, 245);
    case OgreNodeType::Glass:        return IM_COL32(62, 132, 148, 245);
    case OgreNodeType::Water:        return IM_COL32(42, 102, 152, 245);
    case OgreNodeType::Emissive:     return IM_COL32(158, 112, 42, 245);
    case OgreNodeType::Fur:          return IM_COL32(112, 84, 58, 245);
    case OgreNodeType::Volume:       return IM_COL32(96, 86, 140, 245);
    case OgreNodeType::Environment:  return IM_COL32(56, 94, 156, 245);
    case OgreNodeType::LightBaker:   return IM_COL32(168, 104, 38, 245);
    case OgreNodeType::TextureImage: return IM_COL32(136, 94, 44, 245);
    }
    return IM_COL32(70, 75, 88, 245);
}

glm::vec2 ComputeNodeBodySize(const OgreNode& node) {
    switch (node.type) {
    case OgreNodeType::Output:       return {165.0f, 84.0f};
    case OgreNodeType::Base:         return {235.0f, 368.0f};
    case OgreNodeType::Metal:        return {220.0f, 224.0f};
    case OgreNodeType::Glass:        return {220.0f, 152.0f};
    case OgreNodeType::Water:        return {228.0f, 212.0f};
    case OgreNodeType::Emissive:     return {225.0f, 178.0f};
    case OgreNodeType::Fur:          return {230.0f, 206.0f};
    case OgreNodeType::Volume:       return {220.0f, 152.0f};
    case OgreNodeType::Environment:  return {235.0f, 178.0f};
    case OgreNodeType::LightBaker:   return {215.0f, 112.0f};
    case OgreNodeType::TextureImage: return {205.0f, 102.0f};
    }
    return {190.0f, 110.0f};
}

} // namespace

bool EditorUI::Initialize(GLFWwindow* window) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;

    ApplyMinimalistStyle();

    if (!ImGui_ImplGlfw_InitForOpenGL(window, true)) {
        return false;
    }
    if (!ImGui_ImplOpenGL3_Init("#version 330 core")) {
        return false;
    }
    return true;
}

void EditorUI::Shutdown() {
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
}

void EditorUI::ApplyMinimalistStyle() {
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 8.0f;
    style.PopupRounding = 8.0f;
    style.FrameRounding = 5.0f;
    style.WindowBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.WindowPadding = ImVec2(12.0f, 8.0f);
    style.ItemSpacing = ImVec2(8.0f, 6.0f);

    ImVec4* colors = style.Colors;
    colors[ImGuiCol_WindowBg] = ImVec4(0.09f, 0.10f, 0.12f, 0.90f);
    colors[ImGuiCol_PopupBg] = ImVec4(0.11f, 0.12f, 0.15f, 0.97f);
    colors[ImGuiCol_Border] = ImVec4(1.0f, 1.0f, 1.0f, 0.10f);
    colors[ImGuiCol_Text] = ImVec4(0.92f, 0.93f, 0.95f, 1.0f);
    colors[ImGuiCol_TextDisabled] = ImVec4(0.56f, 0.59f, 0.65f, 1.0f);
    colors[ImGuiCol_Separator] = ImVec4(1.0f, 1.0f, 1.0f, 0.10f);
    colors[ImGuiCol_FrameBg] = ImVec4(0.16f, 0.18f, 0.22f, 0.95f);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.22f, 0.25f, 0.31f, 1.0f);
    colors[ImGuiCol_FrameBgActive] = ImVec4(0.26f, 0.34f, 0.48f, 1.0f);
    colors[ImGuiCol_Button] = ImVec4(0.18f, 0.20f, 0.25f, 0.92f);
    colors[ImGuiCol_ButtonHovered] = ImVec4(0.25f, 0.31f, 0.42f, 1.0f);
    colors[ImGuiCol_ButtonActive] = ImVec4(0.30f, 0.44f, 0.68f, 1.0f);
    colors[ImGuiCol_HeaderHovered] = ImVec4(0.24f, 0.38f, 0.62f, 0.55f);
    colors[ImGuiCol_HeaderActive] = ImVec4(0.28f, 0.46f, 0.75f, 0.75f);
}

bool EditorUI::WantCaptureMouse() const {
    return contextMenuOpen_ || mouseOverNodeEditor_ || ImGui::GetIO().WantCaptureMouse;
}

void EditorUI::ShowStatus(const std::string& message, bool isError) {
    toastText_ = message;
    toastIsError_ = isError;
    toastTimer_ = isError ? 6.0f : 3.2f;
}

void EditorUI::TriggerNodeGrab(OgreMaterialLibrary& materials, uint32_t activeMaterialId) {
    OgreMaterialGraph& graph = editingEnvironment_
        ? materials.GetEnvironmentGraph()
        : materials.GetOrCreateGraph(activeMaterialId);
    const OgreNode* sel = graph.FindNode(graph.selectedNodeId);
    if (!sel) return;
    nodeGrabActive_ = true;
    nodeGrabId_ = sel->id;
    nodeGrabOrigPos = sel->canvasPos;
    const ImVec2 mp = ImGui::GetIO().MousePos;
    nodeGrabMouseStart = glm::vec2(mp.x, mp.y);
}

void EditorUI::BeginFrame() {
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
}

void EditorUI::DrawRenderModeSwitch(RenderMode renderMode, UIActions& actions) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const bool isOgre = (renderMode == RenderMode::OGRE);

    ImGui::SetNextWindowPos(
        ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - 14.0f, viewport->WorkPos.y + 14.0f),
        ImGuiCond_Always,
        ImVec2(1.0f, 0.0f)
    );

    constexpr ImGuiWindowFlags kOverlayFlags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoMove;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 6.0f));
    if (ImGui::Begin("##OGE_RenderSwitch", nullptr, kOverlayFlags)) {
        if (isOgre) ImGui::TextDisabled("Normal");
        else ImGui::TextUnformatted("Normal");
        ImGui::SameLine(0.0f, 8.0f);

        const ImVec2 p = ImGui::GetCursorScreenPos();
        constexpr float kSwitchW = 38.0f;
        constexpr float kSwitchH = 19.0f;
        if (ImGui::InvisibleButton("##OGRE_Toggle", ImVec2(kSwitchW, kSwitchH))) {
            actions.toggleRenderModeRequested = true;
        }
        const bool hovered = ImGui::IsItemHovered();

        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImU32 trackCol = isOgre
            ? (hovered ? IM_COL32(82, 134, 245, 255) : IM_COL32(64, 114, 224, 255))
            : (hovered ? IM_COL32(78, 84, 98, 255) : IM_COL32(58, 62, 74, 255));
        draw->AddRectFilled(p, ImVec2(p.x + kSwitchW, p.y + kSwitchH), trackCol, kSwitchH * 0.5f);
        draw->AddRect(p, ImVec2(p.x + kSwitchW, p.y + kSwitchH), IM_COL32(255, 255, 255, 35), kSwitchH * 0.5f);

        const float knobR = (kSwitchH - 5.0f) * 0.5f;
        const float knobX = isOgre ? (p.x + kSwitchW - knobR - 3.0f) : (p.x + knobR + 3.0f);
        draw->AddCircleFilled(ImVec2(knobX, p.y + kSwitchH * 0.5f), knobR, IM_COL32(242, 245, 250, 255));

        ImGui::SameLine(0.0f, 8.0f);
        if (isOgre) ImGui::TextColored(ImVec4(0.45f, 0.72f, 1.0f, 1.0f), "OGRE");
        else ImGui::TextDisabled("OGRE");
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void EditorUI::DrawOgrePostFxPanel(float& bloomIntensity, float& blurIntensity) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();

    ImGui::SetNextWindowPos(
        ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - 14.0f, viewport->WorkPos.y + 56.0f),
        ImGuiCond_Always,
        ImVec2(1.0f, 0.0f)
    );
    ImGui::SetNextWindowSize(ImVec2(248.0f, 0.0f), ImGuiCond_Always);

    constexpr ImGuiWindowFlags kPanelFlags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoMove;

    if (ImGui::Begin("##OGE_OgrePostFx", nullptr, kPanelFlags)) {
        ImGui::TextColored(ImVec4(0.45f, 0.72f, 1.0f, 1.0f), "Efectos OGRE (PS2)");
        ImGui::Separator();
        ImGui::SetNextItemWidth(155.0f);
        ImGui::SliderFloat("Bloom", &bloomIntensity, 0.0f, 2.0f, "%.2f");
        ImGui::SetNextItemWidth(155.0f);
        ImGui::SliderFloat("Blur", &blurIntensity, 0.0f, 1.0f, "%.2f");
    }
    ImGui::End();
}

void EditorUI::DrawOutlinerPanel(
    const Scene& scene,
    const SceneObject* selectedObject,
    float leftX,
    float topY,
    UIActions& actions
) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float panelW = 248.0f;
    const float maxH = std::min(std::max(viewport->WorkSize.y - topY - 102.0f, 120.0f), 320.0f);

    ImGui::SetNextWindowPos(
        ImVec2(viewport->WorkPos.x + leftX + 14.0f, viewport->WorkPos.y + topY),
        ImGuiCond_Always
    );
    ImGui::SetNextWindowSizeConstraints(ImVec2(panelW, 34.0f), ImVec2(panelW, maxH));
    ImGui::SetNextWindowSize(ImVec2(panelW, 0.0f), ImGuiCond_Always);

    constexpr ImGuiWindowFlags kOutlinerFlags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings;

    if (ImGui::Begin("##OGE_OutlinerPanel", nullptr, kOutlinerFlags)) {
        ImGui::TextColored(ImVec4(0.75f, 0.86f, 1.0f, 1.0f), "Outliner");
        ImGui::SameLine();
        ImGui::TextDisabled("(%d)", static_cast<int>(scene.objects.size()));
        if (!scene.linkedBlendPath.empty()) {
            ImGui::SameLine(panelW - 82.0f);
            if (ImGui::SmallButton("Sync")) {
                actions.syncLinkedBlendRequested = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Sincronizacion automatica activa con:\n%s\n(Click para resincronizar ahora)", scene.linkedBlendPath.c_str());
            }
        } else {
            ImGui::SameLine(panelW - 142.0f);
            if (ImGui::SmallButton("Vincular .blend")) {
                actions.linkBlendFileRequested = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Selecciona el .blend original de Blender para sincronizar cambios automaticamente");
            }
        }
        ImGui::SameLine(panelW - 34.0f);
        if (ImGui::SmallButton(outlinerExpanded_ ? " - " : " + ")) {
            outlinerExpanded_ = !outlinerExpanded_;
        }

        if (outlinerExpanded_) {
            ImGui::SetNextItemWidth(-1.0f);
            ImGui::InputTextWithHint("##OutlinerFilter", "Filtrar...", outlinerFilter_, sizeof(outlinerFilter_));

            std::string filterLower(outlinerFilter_);
            for (char& ch : filterLower) {
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            auto matchesFilter = [&](const SceneObject& o) -> bool {
                if (filterLower.empty()) return true;
                std::string nameLower = o.name;
                for (char& ch : nameLower) {
                    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                }
                return nameLower.find(filterLower) != std::string::npos;
            };

            auto shapeTag = [](const SceneObject& o, const char*& tag, ImVec4& col) {
                switch (o.shape) {
                case ShapeType::Mesh:
                    tag = "[M]";
                    col = o.boge.enabled ? ImVec4(1.0f, 0.72f, 0.30f, 1.0f) : ImVec4(0.68f, 0.80f, 0.96f, 1.0f);
                    break;
                case ShapeType::Character:
                    tag = "[P]";
                    col = ImVec4(0.38f, 0.82f, 1.0f, 1.0f);
                    break;
                case ShapeType::Trigger:
                    if (o.trigger.action == TriggerActionType::WaterSwimVolume) {
                        tag = "[N]";
                        col = ImVec4(0.28f, 0.86f, 1.0f, 1.0f);
                    } else {
                        tag = "[T]";
                        col = ImVec4(0.38f, 0.92f, 0.56f, 1.0f);
                    }
                    break;
                case ShapeType::Light:
                    tag = "[L]";
                    col = ImVec4(1.0f, 0.82f, 0.34f, 1.0f);
                    break;
                case ShapeType::Audio:
                    tag = "[S]";
                    col = ImVec4(0.96f, 0.52f, 0.82f, 1.0f);
                    break;
                case ShapeType::Fluid:
                    tag = "[F]";
                    col = ImVec4(0.28f, 0.90f, 0.88f, 1.0f);
                    break;
                case ShapeType::GodRay:
                    tag = "[G]";
                    col = ImVec4(1.0f, 0.86f, 0.38f, 1.0f);
                    break;
                case ShapeType::Npc:
                    tag = "[C]";
                    col = ImVec4(0.45f, 0.96f, 0.65f, 1.0f);
                    break;
                case ShapeType::Curve:
                    tag = "[C]";
                    col = ImVec4(0.75f, 0.70f, 0.96f, 1.0f);
                    break;
                case ShapeType::Empty:
                    tag = "[E]";
                    col = ImVec4(0.65f, 0.65f, 0.70f, 1.0f);
                    break;
                default:
                    tag = (o.pegoType == PegoPhysicsType::WaterVolume) ? "[A]" : "[O]";
                    col = (o.pegoType == PegoPhysicsType::WaterVolume)
                        ? ImVec4(0.28f, 0.78f, 1.0f, 1.0f)
                        : ImVec4(0.84f, 0.86f, 0.90f, 1.0f);
                    break;
                }
            };

            const float childH = std::max(maxH - 68.0f, 70.0f);
            if (ImGui::BeginChild("##OGE_OutlinerTree", ImVec2(-1.0f, childH), false)) {
                std::unordered_set<uint32_t> presentIds;
                presentIds.reserve(scene.objects.size());
                for (const auto& o : scene.objects) {
                    presentIds.insert(o.id);
                }
                std::unordered_set<uint32_t> drawnIds;
                drawnIds.reserve(scene.objects.size());

                auto drawRow = [&](const SceneObject& o, int depth) {
                    const bool isSel = (selectedObject != nullptr && selectedObject->id == o.id);
                    const char* tag = "[O]";
                    ImVec4 col(0.85f, 0.85f, 0.85f, 1.0f);
                    shapeTag(o, tag, col);

                    ImGui::PushID(static_cast<int>(o.id));
                    if (depth > 0) {
                        ImGui::Indent(static_cast<float>(std::min(depth, 4)) * 10.0f);
                    }
                    ImGui::TextColored(col, "%s", tag);
                    ImGui::SameLine(0.0f, 5.0f);
                    if (isSel) {
                        ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0.95f, 0.56f, 0.14f, 0.42f));
                        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0.95f, 0.60f, 0.18f, 0.58f));
                    }
                    std::string label = o.name.empty() ? ("Objeto " + std::to_string(o.id)) : o.name;
                    if (o.boge.enabled) label += " [B]";
                    if (ImGui::Selectable(label.c_str(), isSel)) {
                        actions.selectObjectIdRequested = o.id;
                    }
                    if (isSel) {
                        ImGui::PopStyleColor(2);
                    }
                    if (depth > 0) {
                        ImGui::Unindent(static_cast<float>(std::min(depth, 4)) * 10.0f);
                    }
                    ImGui::PopID();
                };

                auto visitNode = [&](auto& self, const SceneObject& obj, int depth) -> void {
                    if (!drawnIds.insert(obj.id).second || depth > 8) return;
                    if (matchesFilter(obj)) {
                        drawRow(obj, depth);
                    }
                    for (const auto& child : scene.objects) {
                        if (child.parentId == obj.id) {
                            self(self, child, depth + 1);
                        }
                    }
                };

                if (filterLower.empty()) {
                    for (const auto& obj : scene.objects) {
                        if (obj.parentId == 0 || presentIds.count(obj.parentId) == 0) {
                            visitNode(visitNode, obj, 0);
                        }
                    }
                    for (const auto& obj : scene.objects) {
                        if (drawnIds.count(obj.id) == 0) {
                            visitNode(visitNode, obj, 0);
                        }
                    }
                } else {
                    for (const auto& obj : scene.objects) {
                        if (matchesFilter(obj)) {
                            drawRow(obj, 0);
                        }
                    }
                }
            }
            ImGui::EndChild();
        }
    }
    ImGui::End();
}

void EditorUI::DrawLightPropertiesPanel(SceneObject& lightObj, float topY) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();

    ImGui::SetNextWindowPos(
        ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - 360.0f, viewport->WorkPos.y + topY),
        ImGuiCond_Always,
        ImVec2(1.0f, 0.0f)
    );
    ImGui::SetNextWindowSize(ImVec2(248.0f, 0.0f), ImGuiCond_Always);

    constexpr ImGuiWindowFlags kPanelFlags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoMove;

    if (ImGui::Begin("##OGE_LightPanel", nullptr, kPanelFlags)) {
        ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.28f, 1.0f), "Luz: %s", lightObj.name.c_str());
        ImGui::Separator();

        const char* types[] = {"Punto (Point)", "Sol (Sun)", "Foco (Spot)", "Area"};
        int typeIdx = static_cast<int>(lightObj.light.type);
        ImGui::SetNextItemWidth(155.0f);
        if (ImGui::Combo("Tipo", &typeIdx, types, 4)) {
            lightObj.light.type = static_cast<LightType>(typeIdx);
        }

        ImGui::ColorEdit3("Color", &lightObj.light.color.x, ImGuiColorEditFlags_NoInputs);
        ImGui::SetNextItemWidth(155.0f);
        ImGui::DragFloat("Intensidad", &lightObj.light.intensity, 0.25f, 0.1f, 200.0f, "%.1f");

        if (lightObj.light.type != LightType::Sun) {
            ImGui::SetNextItemWidth(155.0f);
            ImGui::DragFloat("Alcance (m)", &lightObj.light.rangeMeters, 0.25f, 1.0f, 150.0f, "%.1f m");
        }
        if (lightObj.light.type == LightType::Spot) {
            ImGui::SetNextItemWidth(155.0f);
            ImGui::SliderFloat("Angulo", &lightObj.light.spotAngleDeg, 10.0f, 135.0f, "%.0f deg");
            ImGui::SetNextItemWidth(155.0f);
            ImGui::SliderFloat("Suavizado", &lightObj.light.spotBlend, 0.0f, 1.0f, "%.2f");
        }
        ImGui::Checkbox("Proyectar sombras", &lightObj.light.castShadows);

        ImGui::Separator();
        ImGui::TextDisabled("G: Mover | R: Rotar | I: Keyframe");
    }
    ImGui::End();
}

void EditorUI::Draw3DNavGizmo(const Camera& camera, float rightEdgeX, float topY, UIActions& actions) {
    constexpr float kSize = 108.0f;
    constexpr float kArmRadius = 35.0f;
    constexpr float kPosDiscR = 10.5f;
    constexpr float kNegDiscR = 7.5f;

    const float winX = std::max(rightEdgeX - kSize, 12.0f);
    ImGui::SetNextWindowPos(ImVec2(winX, topY), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(kSize, kSize), ImGuiCond_Always);

    constexpr ImGuiWindowFlags kGizmoFlags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoBackground |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoMove;

    if (ImGui::Begin("##OGE_NavGizmo3D", nullptr, kGizmoFlags)) {
        const ImVec2 winPos = ImGui::GetWindowPos();
        const ImVec2 center(winPos.x + kSize * 0.5f, winPos.y + kSize * 0.5f);

        ImGui::SetCursorScreenPos(winPos);
        ImGui::InvisibleButton("##OGE_NavGizmoCanvas", ImVec2(kSize, kSize));
        const bool areaHovered = ImGui::IsItemHovered();
        const bool areaActive = ImGui::IsItemActive();

        const glm::mat3 viewRot(camera.ViewMatrix());

        struct AxisHandle {
            int id = 0; // 0:+X, 1:-X, 2:+Y, 3:-Y, 4:+Z, 5:-Z
            bool positive = true;
            glm::vec3 worldDir{0.0f};
            glm::vec3 viewDir{0.0f};
            ImVec2 screenPos{0.0f, 0.0f};
            ImU32 fillCol = 0;
            ImU32 rimCol = 0;
            const char* label = "";
            const char* tip = "";
        };

        std::array<AxisHandle, 6> handles = {{
            {0, true,  { 1, 0, 0}, {}, {}, IM_COL32(236, 76, 98, 255),  IM_COL32(255, 130, 148, 255), "X",  "Eje +X (Vista Lateral Derecha / Clic repite: -X)"},
            {1, false, {-1, 0, 0}, {}, {}, IM_COL32(115, 38, 48, 220),  IM_COL32(236, 76, 98, 235),  "-X", "Eje -X (Vista Lateral Izquierda)"},
            {2, true,  { 0, 1, 0}, {}, {}, IM_COL32(116, 198, 70, 255), IM_COL32(162, 235, 118, 255), "Y",  "Eje +Y (Vista Trasera / Clic repite: -Y)"},
            {3, false, { 0,-1, 0}, {}, {}, IM_COL32(52, 94, 34, 220),   IM_COL32(116, 198, 70, 235), "-Y", "Eje -Y (Vista Frontal)"},
            {4, true,  { 0, 0, 1}, {}, {}, IM_COL32(64, 140, 240, 255), IM_COL32(128, 186, 255, 255), "Z",  "Eje +Z (Vista Cenital Superior / Clic repite: -Z)"},
            {5, false, { 0, 0,-1}, {}, {}, IM_COL32(34, 68, 122, 220),  IM_COL32(64, 140, 240, 235), "-Z", "Eje -Z (Vista Cenital Inferior)"}
        }};

        for (auto& h : handles) {
            h.viewDir = viewRot * h.worldDir;
            h.screenPos = ImVec2(center.x + h.viewDir.x * kArmRadius, center.y - h.viewDir.y * kArmRadius);
        }

        // Depth-sort back to front (smaller viewDir.z is farther away)
        std::sort(handles.begin(), handles.end(), [](const AxisHandle& a, const AxisHandle& b) {
            return a.viewDir.z < b.viewDir.z;
        });

        const ImVec2 mp = ImGui::GetIO().MousePos;
        int hoveredHandleId = -1;
        const char* hoveredTip = nullptr;
        if (areaHovered) {
            // Iterate front-to-back so the foreground handle wins when overlapping
            for (auto it = handles.rbegin(); it != handles.rend(); ++it) {
                const float rHit = (it->positive ? kPosDiscR : kNegDiscR) + 4.0f;
                const float dx = mp.x - it->screenPos.x;
                const float dy = mp.y - it->screenPos.y;
                if (dx * dx + dy * dy <= rHit * rHit) {
                    hoveredHandleId = it->id;
                    hoveredTip = it->tip;
                    break;
                }
            }
        }

        if (areaActive) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) {
                gizmoDragging_ = true;
                const ImVec2 d = ImGui::GetIO().MouseDelta;
                actions.gizmoOrbitDelta = glm::vec2(d.x, d.y);
            }
        }
        if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
            if (!gizmoDragging_ && areaHovered && hoveredHandleId >= 0) {
                actions.gizmoSnapAxis = hoveredHandleId;
            }
            gizmoDragging_ = false;
        }

        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (areaHovered || gizmoDragging_) {
            draw->AddCircleFilled(center, kArmRadius + kPosDiscR + 4.0f, IM_COL32(255, 255, 255, 28), 32);
            draw->AddCircle(center, kArmRadius + kPosDiscR + 4.0f, IM_COL32(255, 255, 255, 52), 32, 1.0f);
        } else {
            draw->AddCircleFilled(center, kArmRadius + kPosDiscR + 4.0f, IM_COL32(18, 22, 30, 82), 32);
        }

        // Draw arms and discs back-to-front
        for (const auto& h : handles) {
            const bool isHov = (h.id == hoveredHandleId);
            const float discR = (h.positive ? kPosDiscR : kNegDiscR) + (isHov ? 1.8f : 0.0f);
            if (h.positive) {
                draw->AddLine(center, h.screenPos, h.fillCol, isHov ? 2.8f : 2.2f);
            } else {
                draw->AddLine(center, h.screenPos, IM_COL32(180, 190, 205, 70), 1.2f);
            }
            draw->AddCircleFilled(h.screenPos, discR, isHov ? h.rimCol : h.fillCol, 20);
            draw->AddCircle(h.screenPos, discR, h.rimCol, 20, isHov ? 1.6f : 1.0f);

            if (h.positive || isHov) {
                const ImVec2 txtSz = ImGui::CalcTextSize(h.label);
                draw->AddText(
                    ImVec2(h.screenPos.x - txtSz.x * 0.5f, h.screenPos.y - txtSz.y * 0.5f),
                    h.positive ? IM_COL32(20, 22, 26, 255) : IM_COL32(245, 248, 255, 255),
                    h.label
                );
            }
        }

        if (hoveredTip) {
            ImGui::SetTooltip("%s", hoveredTip);
        }
    }
    ImGui::End();
}

void EditorUI::DrawPegoAndAudioPanel(
    Scene& scene,
    SceneObject* selectedObject,
    const OgreMaterialLibrary& materials,
    const TextureManager& textures,
    RenderMode renderMode,
    float& ogreBloomIntensity,
    float& ogreBlurIntensity,
    float topY,
    UIActions& actions
) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float panelW = 338.0f;
    const float maxH = std::max(viewport->WorkSize.y - topY - 102.0f, 180.0f);

    ImGui::SetNextWindowPos(
        ImVec2(viewport->WorkPos.x + viewport->WorkSize.x - 14.0f, viewport->WorkPos.y + topY),
        ImGuiCond_Always,
        ImVec2(1.0f, 0.0f)
    );
    ImGui::SetNextWindowSizeConstraints(ImVec2(panelW, 140.0f), ImVec2(panelW, maxH));
    ImGui::SetNextWindowSize(ImVec2(panelW, 0.0f), ImGuiCond_Always);

    constexpr ImGuiWindowFlags kPanelFlags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings;

    auto hint = [](const char* text) {
        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
        ImGui::TextDisabled("%s", text);
        ImGui::PopTextWrapPos();
    };

    if (ImGui::Begin("##OGE_PegoAudioPanel", nullptr, kPanelFlags)) {
        const ImVec2 winPos = ImGui::GetWindowPos();
        const ImVec2 winSz = ImGui::GetWindowSize();
        inspectorPanelMin_ = glm::vec2(winPos.x, winPos.y);
        inspectorPanelMax_ = glm::vec2(winPos.x + winSz.x, winPos.y + winSz.y);
        inspectorPanelBoundsValid_ = (winSz.x > 10.0f && winSz.y > 10.0f);

        auto tabFlagsFor = [&](int idx) -> ImGuiTabItemFlags {
            return (pendingInspectorTabSelectIdx_ == idx) ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
        };

        if (ImGui::BeginTabBar("##OGE_InspectorTabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
            if (ImGui::BeginTabItem("PEGO", nullptr, tabFlagsFor(0))) {
                activeInspectorTabIdx_ = 0;
                ImGui::TextColored(ImVec4(0.45f, 0.78f, 1.0f, 1.0f), "PEGO - Fisicas Globales");
                ImGui::SetNextItemWidth(135.0f);
                if (ImGui::DragFloat("Gravedad Z", &scene.pegoGlobal.gravityZ, 0.1f, -40.0f, 20.0f, "%.2f m/s2")) {
                    actions.globalGravityChanged = true;
                }
                if (ImGui::Button("Tierra")) { scene.pegoGlobal.gravityZ = -9.81f; actions.globalGravityChanged = true; }
                ImGui::SameLine();
                if (ImGui::Button("Luna")) { scene.pegoGlobal.gravityZ = -1.62f; actions.globalGravityChanged = true; }
                ImGui::SameLine();
                if (ImGui::Button("Cero")) { scene.pegoGlobal.gravityZ = 0.0f; actions.globalGravityChanged = true; }
                hint("Aceleracion vertical que atrae los cuerpos hacia el suelo.");

                const char* substepsLabels[] = {"60 Hz (Estandar)", "120 Hz (Alta)", "240 Hz (Maxima)"};
                int subIdx = (scene.pegoGlobal.solverSubsteps >= 4) ? 2 : (scene.pegoGlobal.solverSubsteps >= 2 ? 1 : 0);
                ImGui::SetNextItemWidth(150.0f);
                if (ImGui::Combo("Precision", &subIdx, substepsLabels, 3)) {
                    scene.pegoGlobal.solverSubsteps = (subIdx == 2) ? 4 : (subIdx == 1 ? 2 : 1);
                }
                hint("Sub-pasos de calculo; subelo si objetos rapidos atraviesan paredes.");

                ImGui::Checkbox("Simulacion Activa", &scene.pegoGlobal.simulationActive);
                ImGui::SameLine();
                if (ImGui::Button("Reiniciar")) {
                    actions.physicsRebuildRequested = true;
                }

                ImGui::Separator();

                if (!selectedObject) {
                    hint("Selecciona un objeto en el espacio 3D para asignarle fisicas Jolt, o usa Shift+A para agregar un Trigger.");
                } else if (selectedObject->shape == ShapeType::Light ||
                           selectedObject->shape == ShapeType::Audio ||
                           selectedObject->shape == ShapeType::Curve ||
                           selectedObject->shape == ShapeType::Empty) {
                    ImGui::TextColored(ImVec4(1.0f, 0.62f, 0.22f, 1.0f), "%s", selectedObject->name.c_str());
                    hint("Este tipo de objeto no usa cuerpo fisico PEGO.");
                } else if (selectedObject->shape == ShapeType::Trigger) {
                    ImGui::TextColored(ImVec4(0.32f, 0.92f, 0.56f, 1.0f), "Trigger: %s", selectedObject->name.c_str());
                    hint("Sensor sin colision solida: detecta cuando objetos o el personaje entran a su volumen.");

                    const char* trigActions[] = {
                        "Solo Detectar",
                        "Impulsar Arriba (Salto)",
                        "Zona Gravedad Cero",
                        "Teletransportar al Inicio",
                        "Activar Sonido (Audio)",
                        "Box de Nado (Agua)",
                        "Trigger Pared (Manos)",
                        "Trigger de Interaccion (F)",
                        "Iniciador de Animacion"
                    };
                    int actIdx = static_cast<int>(selectedObject->trigger.action);
                    ImGui::SetNextItemWidth(188.0f);
                    if (ImGui::Combo("Accion", &actIdx, trigActions, 9)) {
                        selectedObject->trigger.action = static_cast<TriggerActionType>(actIdx);
                    }
                    if (selectedObject->trigger.action == TriggerActionType::ImpulseUp) {
                        ImGui::SetNextItemWidth(155.0f);
                        ImGui::DragFloat("Impulso Z", &selectedObject->trigger.strength, 0.25f, 1.0f, 50.0f, "%.1f m/s");
                        hint("Velocidad vertical aplicada al objeto o personaje que entra en la zona.");
                    } else if (selectedObject->trigger.action == TriggerActionType::TriggerAudio) {
                        std::string previewAudio = "(Ninguno)";
                        for (const auto& ao : scene.objects) {
                            if (ao.shape == ShapeType::Audio && ao.id == selectedObject->trigger.targetAudioObjectId) {
                                previewAudio = ao.name;
                                break;
                            }
                        }
                        ImGui::SetNextItemWidth(175.0f);
                        if (ImGui::BeginCombo("Sonido", previewAudio.c_str())) {
                            for (auto& ao : scene.objects) {
                                if (ao.shape != ShapeType::Audio) continue;
                                const bool isSel = (ao.id == selectedObject->trigger.targetAudioObjectId);
                                if (ImGui::Selectable(ao.name.c_str(), isSel)) {
                                    selectedObject->trigger.targetAudioObjectId = ao.id;
                                    ao.audio.playOnTriggerOnly = true;
                                    ao.audio.linkedTriggerId = selectedObject->id;
                                    ao.audio.hasTriggeredOnce = false;
                                }
                            }
                            ImGui::EndCombo();
                        }
                        hint("Solo reproduce el audio vinculado al entrar en este Box Trigger (sin reiniciar audios ambiente).");
                    } else if (selectedObject->trigger.action == TriggerActionType::InteractCharacter) {
                        std::string previewTgt = "(Ninguno)";
                        for (const auto& cand : scene.objects) {
                            if (cand.id == selectedObject->trigger.targetObjectId && cand.id != selectedObject->id) {
                                previewTgt = cand.name;
                                break;
                            }
                        }
                        ImGui::SetNextItemWidth(175.0f);
                        ImGui::BeginDisabled(selectedObject->trigger.lockedToObject);
                        if (ImGui::BeginCombo("Objetivo (F)", previewTgt.c_str())) {
                            if (ImGui::Selectable("(Ninguno)", selectedObject->trigger.targetObjectId == 0)) {
                                selectedObject->trigger.targetObjectId = 0;
                            }
                            for (const auto& cand : scene.objects) {
                                if (cand.id == selectedObject->id || cand.shape == ShapeType::Trigger) continue;
                                if (ImGui::Selectable(cand.name.c_str(), cand.id == selectedObject->trigger.targetObjectId)) {
                                    selectedObject->trigger.targetObjectId = cand.id;
                                }
                            }
                            ImGui::EndCombo();
                        }
                        ImGui::EndDisabled();
                        int modeIdx = static_cast<int>(selectedObject->trigger.interactPlayMode);
                        const char* interactModes[] = {
                            "Reproducir",
                            "Reproducir y Reversa"
                        };
                        ImGui::SetNextItemWidth(175.0f);
                        if (ImGui::Combo("Modo Animacion", &modeIdx, interactModes, 2)) {
                            selectedObject->trigger.interactPlayMode = (modeIdx == 1)
                                ? TriggerInteractPlayMode::PlayAndReverse
                                : TriggerInteractPlayMode::PlayOnce;
                        }
                        if (selectedObject->trigger.interactPlayMode == TriggerInteractPlayMode::PlayOnce) {
                            ImGui::Checkbox("Alternar estado al pulsar F", &selectedObject->trigger.togglePlayOnInteract);
                        }

                        const bool hasTarget = (selectedObject->trigger.targetObjectId != 0);
                        if (selectedObject->trigger.lockedToObject && hasTarget) {
                            ImGui::TextColored(ImVec4(0.32f, 0.92f, 0.54f, 1.0f), "Fijado permanentemente a: %s", previewTgt.c_str());
                            ImGui::BeginDisabled(true);
                            ImGui::Button("Fijado a Objeto", ImVec2(175.0f, 24.0f));
                            ImGui::EndDisabled();
                            const SceneObject* tgtObj = scene.FindById(selectedObject->trigger.targetObjectId);
                            if (tgtObj != nullptr && materials.HasAnyVideoMaterial(tgtObj->materialId, tgtObj->materialSlots)) {
                                ImGui::Checkbox("Reproducir Video", &selectedObject->trigger.playVideoOnInteract);
                                hint("Reproduce en bucle los videos de los materiales de este objeto al pulsar F.");
                            }
                        } else {
                            ImGui::BeginDisabled(!hasTarget);
                            if (ImGui::Button("Fijar a Objeto", ImVec2(175.0f, 24.0f))) {
                                actions.lockTriggerToObjectRequested = true;
                                actions.targetLockTriggerId = selectedObject->id;
                            }
                            ImGui::EndDisabled();
                        }
                        hint("El objeto inicia pausado en Modo Prueba/Juego y reproduce su animacion al interactuar (F). 'Reproducir y Reversa' espera 1s tras salir y revierte al estado original. 'Fijar a Objeto' vincula para siempre este trigger al objeto y evita que Shift+S futuros lo muevan.");
                    } else if (selectedObject->trigger.action == TriggerActionType::AnimationTrigger) {
                        std::string previewAnim = "(Ninguna malla animada)";
                        for (const auto& cand : scene.objects) {
                            if (cand.id == selectedObject->trigger.targetObjectId) {
                                previewAnim = cand.name;
                                break;
                            }
                        }
                        int animatedCount = 0;
                        ImGui::SetNextItemWidth(185.0f);
                        if (ImGui::BeginCombo("Malla Animada", previewAnim.c_str())) {
                            if (ImGui::Selectable("(Ninguna)", selectedObject->trigger.targetObjectId == 0)) {
                                selectedObject->trigger.targetObjectId = 0;
                            }
                            for (const auto& cand : scene.objects) {
                                if (cand.id == selectedObject->id) continue;
                                const bool hasAnim = !cand.animationChannels.empty() || !cand.meshFrames.empty() ||
                                                     !cand.drivers.empty() || cand.kinematicBehavior != KinematicBehavior::None;
                                if (!hasAnim) continue;
                                ++animatedCount;
                                if (ImGui::Selectable(cand.name.c_str(), cand.id == selectedObject->trigger.targetObjectId)) {
                                    selectedObject->trigger.targetObjectId = cand.id;
                                }
                            }
                            ImGui::EndCombo();
                        }
                        if (animatedCount == 0 && selectedObject->trigger.targetObjectId == 0) {
                            hint("No hay mallas con animacion en la escena (importa o anade keyframes primero).");
                        }
                        ImGui::Checkbox("Reproducir en Bucle (Loop)", &selectedObject->trigger.animTriggerLoop);
                        hint("Iniciador automatico: entra al Box Trigger y reproduce la animacion sin pulsar ninguna tecla. Desmarca Bucle para reproducir una vez (inicio a fin).");
                    } else if (selectedObject->trigger.action == TriggerActionType::WaterSwimVolume) {
                        hint("Superficie superior = nivel del agua. El personaje flotara y nadara al sumergirse.");
                    } else if (selectedObject->trigger.action == TriggerActionType::WallTouchIK) {
                        if (selectedObject->trigger.lockedToObject && selectedObject->trigger.targetObjectId != 0) {
                            const SceneObject* tgt = scene.FindById(selectedObject->trigger.targetObjectId);
                            ImGui::TextColored(
                                ImVec4(0.32f, 0.92f, 0.54f, 1.0f),
                                "Fijado a: %s%s",
                                tgt ? tgt->name.c_str() : "(Objeto)",
                                selectedObject->trigger.matchTargetShape ? " [Forma copiada]" : ""
                            );
                        }
                        hint("Activa IK procedural de brazos/manos para tocar muros cercanos.");
                    }

                    ImGui::Text("Objetos dentro: %d", selectedObject->trigger.activeOverlapCount);
                    if (!selectedObject->trigger.lastEnteredName.empty()) {
                        ImGui::TextDisabled("Ultimo: %s", selectedObject->trigger.lastEnteredName.c_str());
                    }
                    hint("G: Mover | R: Rotar | S: Escalar | Shift+S sobre una malla mueve el Trigger a su centro de masa.");
                } else if (selectedObject->shape == ShapeType::GodRay) {
                    ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.36f, 1.0f), "GodRay Volumetrico: %s", selectedObject->name.c_str());
                    ImGui::ColorEdit3("Color Rayos", &selectedObject->godRay.color.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::SetNextItemWidth(145.0f);
                    ImGui::SliderFloat("Intensidad", &selectedObject->godRay.intensity, 0.05f, 2.5f, "%.2f");
                    ImGui::SetNextItemWidth(145.0f);
                    ImGui::SliderFloat("Densidad Haces", &selectedObject->godRay.beamDensity, 0.1f, 1.5f, "%.2f");
                    ImGui::SetNextItemWidth(145.0f);
                    ImGui::SliderFloat("Suavidad Bordes", &selectedObject->godRay.edgeSoftness, 0.10f, 0.95f, "%.2f");
                    ImGui::SetNextItemWidth(145.0f);
                    ImGui::SliderFloat("Polvo Flotante", &selectedObject->godRay.dustSpeed, 0.0f, 2.0f, "%.2f");
                    ImGui::Checkbox("Alinear con Sol/Luz", &selectedObject->godRay.alignToSunLight);
                    if (!selectedObject->godRay.alignToSunLight) {
                        ImGui::SetNextItemWidth(145.0f);
                        ImGui::SliderFloat("Inclinacion", &selectedObject->godRay.beamPitchDeg, 5.0f, 89.0f, "%.0f deg");
                        ImGui::SetNextItemWidth(145.0f);
                        ImGui::SliderFloat("Azimut", &selectedObject->godRay.beamYawDeg, -180.0f, 180.0f, "%.0f deg");
                    }
                    hint("Box Volumetrico PS2: usa G (mover), R (rotar), S (escalar) y Suprimir para eliminar.");
                } else {
                    ImGui::TextColored(ImVec4(1.0f, 0.62f, 0.22f, 1.0f), "Objeto: %s", selectedObject->name.c_str());

                    const char* physTypes[] = {
                        "Sin Fisicas",
                        "Rigido Estatico (Static)",
                        "Rigido Dinamico (Dynamic)",
                        "Rigido Cinematico (Kinematic)",
                        "Cuerpo Blando (Soft Body)",
                        "Articulado / Motor (Constraint)",
                        "Volumen de Agua (Flotacion)"
                    };
                    int pIdx = static_cast<int>(selectedObject->pegoType);
                    ImGui::SetNextItemWidth(190.0f);
                    if (ImGui::Combo("Fisica", &pIdx, physTypes, 7)) {
                        const PegoPhysicsType prevType = selectedObject->pegoType;
                        selectedObject->pegoType = static_cast<PegoPhysicsType>(pIdx);
                        selectedObject->pegoPreset = PegoPreset::Custom;
                        if (prevType == PegoPhysicsType::None || prevType == PegoPhysicsType::Static) {
                            selectedObject->initialPosition = selectedObject->position;
                            selectedObject->initialRotation = glm::normalize(selectedObject->rotation);
                        }
                        selectedObject->SyncMotionFromPegoType();
                        actions.physicsRebuildRequested = true;
                    }

                    const char* typeDesc = "El objeto no participa en colisiones ni gravedad.";
                    switch (selectedObject->pegoType) {
                    case PegoPhysicsType::None:            typeDesc = "Sin simulacion fisica (solo visual/animacion)."; break;
                    case PegoPhysicsType::Static:          typeDesc = "Inmovil; ideal para suelos, muros y escenarios."; break;
                    case PegoPhysicsType::Dynamic:         typeDesc = "Reacciona a gravedad, masa, empujes y choques."; break;
                    case PegoPhysicsType::Kinematic:       typeDesc = "Se mueve por trayectoria/codigo empujando dinamicos."; break;
                    case PegoPhysicsType::SoftBody:        typeDesc = "Malla deformable XPBD (telas, gelatina, inflables)."; break;
                    case PegoPhysicsType::ConstraintMotor: typeDesc = "Cuerpo unido mediante bisagra, piston o motor Jolt."; break;
                    case PegoPhysicsType::WaterVolume:     typeDesc = "Fluido Jolt: aplica flotabilidad, arrastre y nado a objetos y personaje."; break;
                    }
                    hint(typeDesc);

                    if (selectedObject->pegoType != PegoPhysicsType::None) {
                        const char* presetNames[] = {
                            "Personalizado", "Madera / Caja", "Metal Pesado", "Goma / Pelota",
                            "Hielo Resbaladizo", "Piedra / Concreto", "Plataforma Movil",
                            "Tela / Bandera", "Gelatina / Esponja", "Pelota Inflable",
                            "Cojin / Goma Blanda", "Puerta con Bisagra", "Molino Motorizado",
                            "Piston / Ascensor", "Pendulo / Cadena", "Union Fija / Soldada",
                            "Madera Flotante", "Agua Tranquila"
                        };
                        int preIdx = static_cast<int>(selectedObject->pegoPreset);
                        ImGui::SetNextItemWidth(190.0f);
                        if (ImGui::Combo("Preset", &preIdx, presetNames, 18)) {
                            const auto chosen = static_cast<PegoPreset>(preIdx);
                            if (chosen != PegoPreset::Custom) {
                                const PegoPhysicsType prevType = selectedObject->pegoType;
                                if (prevType == PegoPhysicsType::None || prevType == PegoPhysicsType::Static) {
                                    selectedObject->initialPosition = selectedObject->position;
                                    selectedObject->initialRotation = glm::normalize(selectedObject->rotation);
                                }
                                ApplyPegoPreset(*selectedObject, chosen);
                                actions.physicsRebuildRequested = true;
                            } else {
                                selectedObject->pegoPreset = PegoPreset::Custom;
                            }
                        }

                        if (selectedObject->pegoType != PegoPhysicsType::SoftBody &&
                            selectedObject->pegoType != PegoPhysicsType::WaterVolume) {
                            const char* colNames[] = {
                                "Automatico (Mas Preciso)",
                                "Caja (BoxShape)",
                                "Esfera (SphereShape)",
                                "Capsula (CapsuleShape)",
                                "Cilindro (CylinderShape)",
                                "Capsula Afilada (Tapered)",
                                "Envolvente Convexa (Hull)",
                                "Malla Exacta (Triangulos)"
                            };
                            int colIdx = static_cast<int>(selectedObject->collisionShape);
                            ImGui::SetNextItemWidth(190.0f);
                            if (ImGui::Combo("Colision", &colIdx, colNames, 8)) {
                                selectedObject->collisionShape = static_cast<PegoCollisionShape>(colIdx);
                                actions.physicsRebuildRequested = true;
                            }
                            hint("Automatico elige la forma Jolt mas fiel (Mesh exacta si es estatico o ConvexHull si es dinamico).");
                        }

                        ImGui::Separator();

                        if (selectedObject->pegoType == PegoPhysicsType::Dynamic ||
                            selectedObject->pegoType == PegoPhysicsType::ConstraintMotor) {
                            ImGui::SetNextItemWidth(135.0f);
                            if (ImGui::DragFloat("Masa (kg)", &selectedObject->material.massKg, 0.25f, 0.05f, 2000.0f, "%.2f kg")) {
                                selectedObject->pegoPreset = PegoPreset::Custom;
                                actions.physicsRebuildRequested = true;
                            }
                            hint("Peso real en kilogramos; define inercia y fuerza de impacto.");

                            ImGui::SetNextItemWidth(135.0f);
                            if (ImGui::SliderFloat("Gravedad x", &selectedObject->material.gravityFactor, 0.0f, 3.0f, "%.2f")) {
                                selectedObject->pegoPreset = PegoPreset::Custom;
                                actions.physicsRebuildRequested = true;
                            }
                            hint("Multiplicador individual de gravedad (0 = flota, 1 = normal).");

                            ImGui::SetNextItemWidth(135.0f);
                            if (ImGui::SliderFloat("Flotabilidad", &selectedObject->material.waterBuoyancyScale, 0.1f, 3.5f, "%.2f")) {
                                selectedObject->pegoPreset = PegoPreset::Custom;
                            }
                            hint(">1.0 hace que este objeto flote en volumenes de agua PEGO.");
                        }

                        if (selectedObject->pegoType == PegoPhysicsType::WaterVolume) {
                            ImGui::TextColored(ImVec4(0.32f, 0.82f, 1.0f, 1.0f), "Parametros de Agua (PEGO)");
                            ImGui::SetNextItemWidth(145.0f);
                            ImGui::SliderFloat("Flotacion Agua", &selectedObject->water.buoyancy, 0.2f, 4.0f, "%.2f");
                            ImGui::SetNextItemWidth(145.0f);
                            ImGui::SliderFloat("Arrastre Lineal", &selectedObject->water.linearDrag, 0.0f, 3.0f, "%.2f");
                            ImGui::SetNextItemWidth(145.0f);
                            ImGui::SliderFloat("Arrastre Angular", &selectedObject->water.angularDrag, 0.0f, 3.0f, "%.2f");
                            ImGui::SetNextItemWidth(165.0f);
                            ImGui::DragFloat3("Corriente (m/s)", &selectedObject->water.fluidVelocity.x, 0.1f, -15.0f, 15.0f, "%.1f");
                            hint("Cualquier cuerpo dinamico que caiga aqui flotara segun su densidad y la corriente.");
                        }

                        if (selectedObject->pegoType != PegoPhysicsType::SoftBody &&
                            selectedObject->pegoType != PegoPhysicsType::WaterVolume) {
                            ImGui::SetNextItemWidth(135.0f);
                            if (ImGui::SliderFloat("Friccion", &selectedObject->material.friction, 0.0f, 1.5f, "%.2f")) {
                                selectedObject->pegoPreset = PegoPreset::Custom;
                                actions.physicsRebuildRequested = true;
                            }
                            hint("Resistencia al deslizamiento al rozar otras superficies.");

                            ImGui::SetNextItemWidth(135.0f);
                            if (ImGui::SliderFloat("Rebote", &selectedObject->material.restitution, 0.0f, 1.0f, "%.2f")) {
                                selectedObject->pegoPreset = PegoPreset::Custom;
                                actions.physicsRebuildRequested = true;
                            }
                            hint("Restitucion elastica tras un choque (0 = seco, 1 = rebote total).");
                        }

                        if (selectedObject->pegoType == PegoPhysicsType::Dynamic ||
                            selectedObject->pegoType == PegoPhysicsType::ConstraintMotor) {
                            ImGui::SetNextItemWidth(135.0f);
                            if (ImGui::SliderFloat("Amort. Lineal", &selectedObject->material.linearDamping, 0.0f, 1.0f, "%.2f")) {
                                selectedObject->pegoPreset = PegoPreset::Custom;
                                actions.physicsRebuildRequested = true;
                            }
                            hint("Freno gradual del desplazamiento (resistencia del aire).");
                        }

                        if (selectedObject->pegoType == PegoPhysicsType::Kinematic) {
                            const char* kinModes[] = {"Ninguno", "Girar en Z", "Oscilar X", "Oscilar Y", "Oscilar Z"};
                            int km = static_cast<int>(selectedObject->kinematicBehavior);
                            ImGui::SetNextItemWidth(145.0f);
                            if (ImGui::Combo("Movimiento", &km, kinModes, 5)) {
                                selectedObject->kinematicBehavior = static_cast<KinematicBehavior>(km);
                                selectedObject->pegoPreset = PegoPreset::Custom;
                            }
                            ImGui::SetNextItemWidth(135.0f);
                            ImGui::DragFloat("Velocidad", &selectedObject->kinematicSpeed, 0.1f, -20.0f, 20.0f, "%.2f");
                            if (selectedObject->kinematicBehavior >= KinematicBehavior::OscillateX) {
                                ImGui::SetNextItemWidth(135.0f);
                                ImGui::DragFloat("Amplitud (m)", &selectedObject->kinematicAmplitude, 0.1f, 0.0f, 30.0f, "%.2f m");
                            }
                            hint("Define desplazamiento o giro continuo de plataformas cinematicas.");
                        }

                        if (selectedObject->pegoType == PegoPhysicsType::SoftBody) {
                            ImGui::TextColored(ImVec4(0.55f, 0.88f, 1.0f, 1.0f), "Cuerpo Blando (Soft Body)");
                            ImGui::SetNextItemWidth(135.0f);
                            if (ImGui::DragFloat("Presion", &selectedObject->softBody.pressure, 2.0f, 0.0f, 300.0f, "%.1f")) {
                                selectedObject->pegoPreset = PegoPreset::Custom;
                                actions.physicsRebuildRequested = true;
                            }
                            hint("Presion de aire interno (>0 mantiene el volumen como un globo).");

                            ImGui::SetNextItemWidth(135.0f);
                            if (ImGui::SliderFloat("Flexibilidad", &selectedObject->softBody.stiffness, 0.0001f, 0.05f, "%.4f")) {
                                selectedObject->pegoPreset = PegoPreset::Custom;
                                actions.physicsRebuildRequested = true;
                            }
                            hint("Compliance XPBD: mas bajo = mas rigido; mas alto = mas elastico.");

                            ImGui::SetNextItemWidth(135.0f);
                            if (ImGui::SliderFloat("Amort. Blando", &selectedObject->softBody.damping, 0.0f, 0.8f, "%.2f")) {
                                selectedObject->pegoPreset = PegoPreset::Custom;
                                actions.physicsRebuildRequested = true;
                            }
                            if (ImGui::Checkbox("Fijar borde superior", &selectedObject->softBody.fixTopEdge)) {
                                selectedObject->pegoPreset = PegoPreset::Custom;
                                actions.physicsRebuildRequested = true;
                            }
                            hint("Inmoviliza los vertices superiores (ideal para telas y banderas).");
                        }

                        if (selectedObject->pegoType == PegoPhysicsType::ConstraintMotor) {
                            ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.35f, 1.0f), "Constraint & Motor Jolt");
                            const char* jTypes[] = {"Fija (Fixed)", "Punto (Point)", "Bisagra (Hinge)", "Piston (Slider)", "Distancia", "Cono"};
                            int jt = static_cast<int>(selectedObject->physicsJoint.type);
                            ImGui::SetNextItemWidth(160.0f);
                            if (ImGui::Combo("Tipo Union", &jt, jTypes, 6)) {
                                selectedObject->physicsJoint.type = static_cast<PhysicsJointType>(jt);
                                selectedObject->pegoPreset = PegoPreset::Custom;
                                actions.physicsRebuildRequested = true;
                            }

                            std::string targetPreview = "Mundo (Ancla Fija)";
                            for (const auto& cand : scene.objects) {
                                if (cand.id == selectedObject->physicsJoint.connectedObjectId && cand.id != selectedObject->id) {
                                    targetPreview = cand.name;
                                    break;
                                }
                            }
                            ImGui::SetNextItemWidth(160.0f);
                            if (ImGui::BeginCombo("Conectar a", targetPreview.c_str())) {
                                if (ImGui::Selectable("Mundo (Ancla Fija)", selectedObject->physicsJoint.connectedObjectId == 0)) {
                                    selectedObject->physicsJoint.connectedObjectId = 0;
                                    actions.physicsRebuildRequested = true;
                                }
                                for (const auto& cand : scene.objects) {
                                    if (cand.id == selectedObject->id || !cand.physicsEnabled) continue;
                                    if (ImGui::Selectable(cand.name.c_str(), selectedObject->physicsJoint.connectedObjectId == cand.id)) {
                                        selectedObject->physicsJoint.connectedObjectId = cand.id;
                                        actions.physicsRebuildRequested = true;
                                    }
                                }
                                ImGui::EndCombo();
                            }

                            const char* axes[] = {"Eje X", "Eje Y", "Eje Z"};
                            ImGui::SetNextItemWidth(120.0f);
                            if (ImGui::Combo("Eje", &selectedObject->physicsJoint.axisIndex, axes, 3)) {
                                actions.physicsRebuildRequested = true;
                            }
                            if (ImGui::Checkbox("Limites", &selectedObject->physicsJoint.useLimits)) {
                                actions.physicsRebuildRequested = true;
                            }
                            if (selectedObject->physicsJoint.useLimits) {
                                ImGui::SetNextItemWidth(90.0f);
                                if (ImGui::DragFloat("Min", &selectedObject->physicsJoint.limitMin, 0.05f, -3.14f, 10.0f, "%.2f")) {
                                    actions.physicsRebuildRequested = true;
                                }
                                ImGui::SetNextItemWidth(90.0f);
                                if (ImGui::DragFloat("Max", &selectedObject->physicsJoint.limitMax, 0.05f, -3.14f, 20.0f, "%.2f")) {
                                    actions.physicsRebuildRequested = true;
                                }
                            }

                            if (selectedObject->physicsJoint.type == PhysicsJointType::Hinge ||
                                selectedObject->physicsJoint.type == PhysicsJointType::Slider) {
                                const char* mModes[] = {"Apagado", "Velocidad", "Posicion"};
                                int mm = static_cast<int>(selectedObject->physicsJoint.motorMode);
                                ImGui::SetNextItemWidth(140.0f);
                                if (ImGui::Combo("Motor", &mm, mModes, 3)) {
                                    selectedObject->physicsJoint.motorMode = static_cast<JointMotorMode>(mm);
                                    selectedObject->pegoPreset = PegoPreset::Custom;
                                    actions.physicsRebuildRequested = true;
                                }
                                if (selectedObject->physicsJoint.motorMode != JointMotorMode::Off) {
                                    ImGui::SetNextItemWidth(120.0f);
                                    if (ImGui::DragFloat("Objetivo", &selectedObject->physicsJoint.motorTarget, 0.1f, -30.0f, 30.0f, "%.2f")) {
                                        actions.physicsRebuildRequested = true;
                                    }
                                    ImGui::SetNextItemWidth(120.0f);
                                    if (ImGui::DragFloat("Fuerza Max", &selectedObject->physicsJoint.motorMaxForce, 5.0f, 1.0f, 5000.0f, "%.0f N")) {
                                        actions.physicsRebuildRequested = true;
                                    }
                                    hint("Impulsa la union hasta la velocidad o angulo/posicion objetivo.");
                                }
                            }
                        }
                    }
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Audio", nullptr, tabFlagsFor(1))) {
                activeInspectorTabIdx_ = 1;
                ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "Sistema de Audio 3D");
                hint("Crea objetos de sonido en el viewport (muevelos con G + X/Y/Z).");

                if (ImGui::Button("Sonido General", ImVec2(128.0f, 28.0f))) {
                    actions.addGeneralAudioRequested = true;
                }
                ImGui::SameLine();
                if (ImGui::Button("Sonido Localizado", ImVec2(134.0f, 28.0f))) {
                    actions.addLocalizedAudioRequested = true;
                }
                hint("General: mismo nivel siempre. Localizado: se atenua por distancia y mallas que lo tapan.");

                ImGui::Separator();

                // Always-visible selectable list of all Audio sources in the scene
                int audioCount = 0;
                for (const auto& ao : scene.objects) {
                    if (ao.shape == ShapeType::Audio) ++audioCount;
                }
                ImGui::TextDisabled("Fuentes de Audio (%d):", audioCount);
                if (ImGui::BeginChild("##OGE_AudioSourceList", ImVec2(-1.0f, 88.0f), true)) {
                    for (const auto& ao : scene.objects) {
                        if (ao.shape != ShapeType::Audio) continue;
                        const bool isSel = (selectedObject && selectedObject->id == ao.id);
                        const char* tag = (ao.audio.spatialMode == AudioSpatialMode::Localized) ? "[Local]" : "[Gen]";
                        std::string label = std::string(tag) + " " + ao.name;
                        if (ao.audio.playOnTriggerOnly) {
                            label += ao.audio.playOncePerTrigger ? " [Trigger 1x]" : " [Trigger]";
                        }
                        if (ImGui::Selectable(label.c_str(), isSel)) {
                            actions.selectObjectIdRequested = ao.id;
                        }
                    }
                    if (audioCount == 0) {
                        ImGui::TextDisabled("Sin fuentes. Crea una arriba.");
                    }
                }
                ImGui::EndChild();

                if (selectedObject && selectedObject->shape == ShapeType::Audio) {
                    ImGui::Separator();
                    const bool isLoc = (selectedObject->audio.spatialMode == AudioSpatialMode::Localized);
                    ImGui::TextColored(
                        isLoc ? ImVec4(1.0f, 0.52f, 0.84f, 1.0f) : ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                        "%s (%s)",
                        selectedObject->name.c_str(),
                        isLoc ? "Localizado" : "General"
                    );

                    const char* aModes[] = {"Sonido General", "Sonido Localizado"};
                    int am = static_cast<int>(selectedObject->audio.spatialMode);
                    ImGui::SetNextItemWidth(170.0f);
                    if (ImGui::Combo("Tipo", &am, aModes, 2)) {
                        selectedObject->audio.spatialMode = static_cast<AudioSpatialMode>(am);
                    }

                    if (ImGui::Button("Cargar Audio (.wav/.mp3/.ogg)")) {
                        actions.loadAudioFileRequested = true;
                    }
                    ImGui::TextDisabled("Clip: %s",
                        selectedObject->audio.fileName.empty() ? "Tono integrado (listo)" : selectedObject->audio.fileName.c_str());

                    ImGui::Checkbox("Reproducir", &selectedObject->audio.playing);
                    ImGui::SameLine();
                    ImGui::Checkbox("Loop", &selectedObject->audio.loop);

                    if (ImGui::Checkbox("Dependiente de Box Trigger", &selectedObject->audio.playOnTriggerOnly)) {
                        if (!selectedObject->audio.playOnTriggerOnly) {
                            selectedObject->audio.hasTriggeredOnce = false;
                        }
                    }
                    if (selectedObject->audio.playOnTriggerOnly) {
                        ImGui::Indent(10.0f);
                        ImGui::Checkbox("Sonar solo una vez", &selectedObject->audio.playOncePerTrigger);

                        std::string trigPreview = "(Ninguno)";
                        for (const auto& tObj : scene.objects) {
                            if (tObj.shape == ShapeType::Trigger && tObj.id == selectedObject->audio.linkedTriggerId) {
                                trigPreview = tObj.name;
                                break;
                            }
                        }
                        ImGui::SetNextItemWidth(135.0f);
                        if (ImGui::BeginCombo("##AudioTrigLink", trigPreview.c_str())) {
                            if (ImGui::Selectable("(Ninguno)", selectedObject->audio.linkedTriggerId == 0)) {
                                selectedObject->audio.linkedTriggerId = 0;
                            }
                            for (auto& tObj : scene.objects) {
                                if (tObj.shape != ShapeType::Trigger) continue;
                                const bool isCur = (tObj.id == selectedObject->audio.linkedTriggerId);
                                if (ImGui::Selectable(tObj.name.c_str(), isCur)) {
                                    selectedObject->audio.linkedTriggerId = tObj.id;
                                    tObj.trigger.action = TriggerActionType::TriggerAudio;
                                    tObj.trigger.targetAudioObjectId = selectedObject->id;
                                }
                            }
                            ImGui::EndCombo();
                        }
                        ImGui::SameLine();
                        const bool eyeActive = (audioEyedropperSourceId_ == selectedObject->id);
                        if (eyeActive) {
                            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.72f, 0.88f, 1.0f));
                        }
                        if (ImGui::Button(eyeActive ? "Eligiendo..." : "Cuentagotas")) {
                            actions.startAudioTriggerEyedropperRequested = true;
                            actions.eyedropperAudioObjId = selectedObject->id;
                        }
                        if (eyeActive) {
                            ImGui::PopStyleColor();
                        }
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("Cuentagotas: haz clic en un Box Trigger en el espacio 3D para vincularlo a este audio.");
                        }
                        ImGui::Unindent(10.0f);
                    } else {
                        hint("Audio independiente/ambiente: inicia normal en Modo Prueba/Juego y no se reinicia por triggers.");
                    }

                    ImGui::SetNextItemWidth(145.0f);
                    ImGui::SliderFloat("Volumen", &selectedObject->audio.volume, 0.0f, 2.0f, "%.2f");

                    if (isLoc) {
                        ImGui::SetNextItemWidth(135.0f);
                        ImGui::DragFloat("Dist. Min", &selectedObject->audio.minDistanceMeters, 0.1f, 0.2f, 30.0f, "%.1f m");
                        ImGui::SetNextItemWidth(135.0f);
                        ImGui::DragFloat("Dist. Max", &selectedObject->audio.maxDistanceMeters, 0.5f, 1.0f, 150.0f, "%.1f m");
                        ImGui::SetNextItemWidth(135.0f);
                        ImGui::SliderFloat("Oclusion", &selectedObject->audio.occlusionDamping, 0.0f, 1.0f, "%.2f");
                        hint("Cuanto atenua cada malla u obstaculo que bloquea el sonido.");
                        ImGui::Text("Nivel: %.0f%% | Obstaculos: %d",
                            selectedObject->audio.effectiveGain * 100.0f,
                            selectedObject->audio.occludingHits);
                    } else {
                        hint("Emite siempre a volumen constante sin atenuacion ni oclusion.");
                        ImGui::Text("Nivel: %.0f%%", selectedObject->audio.effectiveGain * 100.0f);
                    }
                } else if (audioCount > 0) {
                    hint("Selecciona una fuente de audio en la lista superior o en el espacio 3D.");
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Personaje", nullptr, tabFlagsFor(2))) {
                activeInspectorTabIdx_ = 2;
                ImGui::TextColored(ImVec4(0.98f, 0.72f, 0.34f, 1.0f), "ALS - Personaje y Animacion");
                hint("Importa tu .fbx con rig de Mixamo y manipulalo en 3D con G / R / S.");

                if (fbxImportBusy_) {
                    ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.28f, 1.0f), "Importando FBX en segundo plano...");
                }

                if (fbxImportBusy_) ImGui::BeginDisabled();
                if (ImGui::Button("Importar Personaje (.fbx)", ImVec2(-1.0f, 28.0f))) {
                    actions.importCharacterFbxRequested = true;
                }
                if (fbxImportBusy_) ImGui::EndDisabled();

                CharacterAsset* playableChar = scene.FindPlayableCharacterAsset();
                const bool hasChar = (playableChar != nullptr);
                const bool disableAnimImport = !hasChar || fbxImportBusy_;
                if (disableAnimImport) ImGui::BeginDisabled();
                if (ImGui::Button("Importar Animaciones (.fbx)", ImVec2(-1.0f, 28.0f))) {
                    actions.importAnimationsFolderRequested = true;
                }
                if (disableAnimImport) ImGui::EndDisabled();

                if (!hasChar) ImGui::BeginDisabled();
                if (ImGui::Button("Aplicar Fisicas de Personaje", ImVec2(-1.0f, 26.0f))) {
                    actions.applyCharacterPhysicsRequested = true;
                }
                if (ImGui::Button("Crear Camara 3ra Persona", ImVec2(-1.0f, 26.0f))) {
                    actions.createThirdPersonCameraRequested = true;
                }
                if (!hasChar) ImGui::EndDisabled();

                if (ImGui::Button("Crear Box de Nado", ImVec2(-1.0f, 26.0f))) {
                    actions.createSwimBoxRequested = true;
                }
                if (ImGui::Button("Crear Trigger Pared (Manos)", ImVec2(-1.0f, 26.0f))) {
                    actions.createWallTouchTriggerRequested = true;
                }

                ImGui::Separator();
                ImGui::Checkbox("Camera Culling (3ra Persona)", &scene.thirdPersonCamera.cameraCullingEnabled);
                hint("Activa el culling con margen anti-popping en Prueba (P) y Juego Exportado cuando la camara 3ra Persona esta activa.");
                if (scene.thirdPersonCamera.enabled && scene.thirdPersonCamera.cameraCullingEnabled) {
                    ImGui::SetNextItemWidth(130.0f);
                    ImGui::SliderFloat("Margen Popping", &scene.thirdPersonCamera.cullingMarginMeters, 1.5f, 10.0f, "%.1f m");
                }

                if (hasChar) {
                    CharacterAsset& ch = *playableChar;
                    ImGui::Separator();
                    ImGui::TextColored(ImVec4(0.55f, 0.90f, 0.62f, 1.0f), "%s", ch.name.c_str());
                    ImGui::TextDisabled("Huesos: %d | Vertices: %d | Clips: %d",
                        static_cast<int>(ch.bones.size()),
                        static_cast<int>(ch.bindVertices.size()),
                        static_cast<int>(ch.animations.size()));
                    ImGui::TextDisabled("Fisica Jolt: %s | 3ra Persona: %s",
                        ch.characterPhysicsApplied ? "Activa" : "Pendiente",
                        scene.thirdPersonCamera.enabled ? "Activa" : "Inactiva");

                    if (ImGui::CollapsingHeader("Movimiento y Procedural IK")) {
                        ImGui::SetNextItemWidth(130.0f);
                        ImGui::SliderFloat("Vel. Caminar", &ch.walkSpeed, 1.0f, 6.0f, "%.1f m/s");
                        ImGui::SetNextItemWidth(130.0f);
                        ImGui::SliderFloat("Vel. Correr", &ch.runSpeed, 3.0f, 12.0f, "%.1f m/s");
                        ImGui::SetNextItemWidth(130.0f);
                        ImGui::SliderFloat("Vel. Nado", &ch.swimSpeed, 1.0f, 6.0f, "%.1f m/s");
                        ImGui::SetNextItemWidth(130.0f);
                        ImGui::SliderFloat("Impulso Salto", &ch.jumpSpeed, 2.5f, 12.0f, "%.1f m/s");
                        ImGui::Checkbox("Foot IK (Desniveles)", &ch.enableFootIK);
                        ImGui::Checkbox("Hand IK (Paredes)", &ch.enableWallHandIK);

                        if (scene.thirdPersonCamera.enabled) {
                            ImGui::SetNextItemWidth(130.0f);
                            ImGui::SliderFloat("Dist. Camara", &scene.thirdPersonCamera.distanceMeters, 1.8f, 10.0f, "%.1f m");
                            ImGui::SetNextItemWidth(130.0f);
                            ImGui::SliderFloat("Altura Camara", &scene.thirdPersonCamera.heightOffsetMeters, 0.8f, 2.5f, "%.2f m");
                            ImGui::SetNextItemWidth(130.0f);
                            ImGui::SliderFloat("Desvio Hombro", &scene.thirdPersonCamera.shoulderOffsetMeters, -1.0f, 1.0f, "%.2f m");
                        }
                    }

                    ImGui::Separator();
                    ImGui::Text("Animaciones (%d):", static_cast<int>(ch.animations.size()));
                    if (capturingClipId_ != 0) {
                        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f), "Pulsa una tecla o combinacion (Esc cancela)...");
                        struct CapKey { ImGuiKey ik; int gk; const char* lbl; };
                        static constexpr CapKey kTable[] = {
                            {ImGuiKey_W, GLFW_KEY_W, "W"}, {ImGuiKey_A, GLFW_KEY_A, "A"},
                            {ImGuiKey_S, GLFW_KEY_S, "S"}, {ImGuiKey_D, GLFW_KEY_D, "D"},
                            {ImGuiKey_R, GLFW_KEY_R, "R"}, {ImGuiKey_F, GLFW_KEY_F, "F"},
                            {ImGuiKey_E, GLFW_KEY_E, "E"}, {ImGuiKey_Q, GLFW_KEY_Q, "Q"},
                            {ImGuiKey_C, GLFW_KEY_C, "C"}, {ImGuiKey_X, GLFW_KEY_X, "X"},
                            {ImGuiKey_Z, GLFW_KEY_Z, "Z"}, {ImGuiKey_V, GLFW_KEY_V, "V"},
                            {ImGuiKey_G, GLFW_KEY_G, "G"}, {ImGuiKey_T, GLFW_KEY_T, "T"},
                            {ImGuiKey_B, GLFW_KEY_B, "B"}, {ImGuiKey_Space, GLFW_KEY_SPACE, "Espacio"},
                            {ImGuiKey_1, GLFW_KEY_1, "1"}, {ImGuiKey_2, GLFW_KEY_2, "2"},
                            {ImGuiKey_3, GLFW_KEY_3, "3"}, {ImGuiKey_4, GLFW_KEY_4, "4"}
                        };
                        for (auto& clip : ch.animations) {
                            if (clip.id != capturingClipId_) continue;
                            const bool shHeld = ImGui::IsKeyDown(ImGuiKey_LeftShift) || ImGui::IsKeyDown(ImGuiKey_RightShift);
                            const bool ctHeld = ImGui::IsKeyDown(ImGuiKey_LeftCtrl) || ImGui::IsKeyDown(ImGuiKey_RightCtrl);
                            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                                capturingClipId_ = 0;
                            } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                                clip.binding.kind = InputTriggerKind::MouseRight;
                                clip.binding.primaryKey = 0;
                                clip.binding.modifierMask = 0;
                                clip.binding.displayLabel = "Click Derecho";
                                capturingClipId_ = 0;
                            } else {
                                for (const auto& ck : kTable) {
                                    if (ImGui::IsKeyPressed(ck.ik, false)) {
                                        clip.binding.kind = InputTriggerKind::Key;
                                        clip.binding.primaryKey = ck.gk;
                                        clip.binding.modifierMask = (shHeld ? 1 : 0) | (ctHeld ? 2 : 0);
                                        std::string lbl;
                                        if (ctHeld) lbl += "Ctrl + ";
                                        if (shHeld) lbl += "Shift + ";
                                        lbl += ck.lbl;
                                        clip.binding.displayLabel = lbl;
                                        capturingClipId_ = 0;
                                        break;
                                    }
                                }
                            }
                            break;
                        }
                    }

                    if (ImGui::BeginChild("##AnimList", ImVec2(0.0f, 165.0f), true)) {
                        for (auto& clip : ch.animations) {
                            ImGui::PushID(static_cast<int>(clip.id));
                            ImGui::Text("%s", clip.name.c_str());
                            ImGui::SameLine(145.0f);
                            const bool isCap = (capturingClipId_ == clip.id);
                            if (isCap) {
                                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.55f, 0.14f, 1.0f));
                            }
                            const char* btnTxt = isCap ? "..." : clip.binding.displayLabel.c_str();
                            if (ImGui::Button(btnTxt, ImVec2(115.0f, 20.0f))) {
                                capturingClipId_ = isCap ? 0 : clip.id;
                            }
                            if (isCap) ImGui::PopStyleColor();
                            ImGui::PopID();
                        }
                        if (ch.animations.empty()) {
                            hint("Usa 'Importar Animaciones (.fbx)' para cargar la carpeta de Mixamo.");
                        }
                    }
                    ImGui::EndChild();
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("Entorno", nullptr, tabFlagsFor(3))) {
                activeInspectorTabIdx_ = 3;
                ImGui::TextColored(ImVec4(0.45f, 0.88f, 0.98f, 1.0f), "Clima y Vegetacion PS2");

                // 1. PS2 Rain System
                if (scene.rain.enabled) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.48f, 0.72f, 1.0f));
                }
                if (ImGui::Button(scene.rain.enabled ? "Lluvia: ACTIVA" : "Lluvia", ImVec2(-1.0f, 28.0f))) {
                    scene.rain.enabled = !scene.rain.enabled;
                }
                if (scene.rain.enabled) {
                    ImGui::PopStyleColor();
                    ImGui::SetNextItemWidth(140.0f);
                    ImGui::SliderFloat("Intensidad", &scene.rain.intensity, 0.05f, 1.0f, "%.2f");
                    ImGui::SetNextItemWidth(140.0f);
                    ImGui::SliderFloat("Vel. Caida", &scene.rain.fallSpeed, 6.0f, 38.0f, "%.1f m/s");
                    ImGui::SetNextItemWidth(140.0f);
                    ImGui::DragFloat2("Viento X/Y", &scene.rain.windXY.x, 0.1f, -15.0f, 15.0f, "%.1f");
                    ImGui::SetNextItemWidth(140.0f);
                    ImGui::SliderFloat("Largo Gota PS2", &scene.rain.streakLengthMeters, 0.15f, 2.0f, "%.2f m");
                    ImGui::SetNextItemWidth(140.0f);
                    ImGui::SliderFloat("Salpicaduras", &scene.rain.splashIntensity, 0.0f, 1.0f, "%.2f");
                    ImGui::SetNextItemWidth(140.0f);
                    ImGui::SliderFloat("Niebla / Clima PS2", &scene.rain.fogInfluence, 0.0f, 1.0f, "%.2f");
                    ImGui::SetNextItemWidth(140.0f);
                    ImGui::SliderFloat("Brillo Humedo", &scene.rain.wetnessGloss, 0.0f, 1.0f, "%.2f");
                    ImGui::SetNextItemWidth(140.0f);
                    ImGui::SliderFloat("Opacidad Lluvia", &scene.rain.alpha, 0.10f, 0.95f, "%.2f");
                    ImGui::ColorEdit3("Tinte Lluvia", &scene.rain.color.x, ImGuiColorEditFlags_NoInputs);
                    hint("Efecto PS2 con estelas envolventes a camara, impactos en suelo y niebla atmosferica.");
                } else {
                    hint("Activa el sistema de lluvia retro estilo PlayStation 2 en la escena 3D.");
                }

                ImGui::Separator();

                // 2. Grass System (enabled only via "Crear Pasto" on a 3D Mesh object)
                ImGui::TextColored(ImVec4(0.52f, 0.92f, 0.45f, 1.0f), "Sistema de Pasto");
                SceneObject* grassTarget = nullptr;
                if (selectedObject && selectedObject->shape == ShapeType::Mesh && selectedObject->grass.enabled) {
                    grassTarget = selectedObject;
                } else {
                    for (auto& obj : scene.objects) {
                        if (obj.shape == ShapeType::Mesh && obj.grass.enabled) {
                            grassTarget = &obj;
                            break;
                        }
                    }
                }

                if (!grassTarget) {
                    hint("Selecciona una Malla 3D -> Clic derecho -> 'Crear Pasto' para habilitar este sistema.");
                } else {
                    GrassSystemData& gr = grassTarget->grass;
                    ImGui::Text("Malla: %s", grassTarget->name.c_str());
                    ImGui::TextDisabled("Tamano: %.1fx%.1fx%.1f m | Sup: %.1f m2",
                        gr.measuredDimensionsMeters.x,
                        gr.measuredDimensionsMeters.y,
                        gr.measuredDimensionsMeters.z,
                        gr.measuredSurfaceAreaSqM);
                    ImGui::TextDisabled("Sugerido: Alt %.2fm | Dens %.1f/m2 (%d briznas)",
                        gr.suggestedHeightMeters, gr.suggestedDensityPerSqM, gr.totalTuftCount);

                    if (grassPaintObjectId_ == grassTarget->id) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.65f, 0.30f, 1.0f));
                        if (ImGui::Button("Finalizar Pintado (Enter)", ImVec2(-1.0f, 28.0f))) {
                            actions.exitGrassPaintModeRequested = true;
                        }
                        ImGui::PopStyleColor();
                        hint("Click Izq sobre la malla para pintar | Click Der/Shift+Click para borrar | Enter termina.");
                    } else {
                        if (ImGui::Button("Pintar Zonas de Pasto", ImVec2(-1.0f, 28.0f))) {
                            actions.enterGrassPaintModeRequested = true;
                            actions.targetGrassObjId = grassTarget->id;
                        }
                    }

                    if (ImGui::Button("Limpiar Zonas Pintadas", ImVec2(-1.0f, 22.0f))) {
                        actions.clearGrassPaintRequested = true;
                        actions.targetGrassObjId = grassTarget->id;
                    }

                    ImGui::SetNextItemWidth(135.0f);
                    ImGui::SliderFloat("Radio Pincel", &gr.brushRadiusMeters, 0.25f, 8.0f, "%.2f m");
                    ImGui::SetNextItemWidth(135.0f);
                    if (ImGui::SliderFloat("Altura Pasto", &gr.heightMeters, 0.10f, 2.0f, "%.2f m")) {
                        gr.rebuildDirty = true;
                    }
                    ImGui::SetNextItemWidth(135.0f);
                    if (ImGui::SliderFloat("Densidad", &gr.densityPerSqM, 1.0f, 120.0f, "%.1f /m2")) {
                        gr.rebuildDirty = true;
                    }
                    ImGui::SetNextItemWidth(135.0f);
                    if (ImGui::SliderFloat("Ancho Brizna", &gr.bladeWidthMeters, 0.03f, 0.30f, "%.2f m")) {
                        gr.rebuildDirty = true;
                    }
                    ImGui::SetNextItemWidth(135.0f);
                    ImGui::SliderFloat("Viento Fuerza", &gr.windStrength, 0.0f, 1.5f, "%.2f");
                    ImGui::SetNextItemWidth(135.0f);
                    ImGui::SliderFloat("Viento Vel.", &gr.windSpeed, 0.2f, 6.0f, "%.1f");
                    ImGui::ColorEdit3("Color Base", &gr.baseColor.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::ColorEdit3("Color Punta", &gr.tipColor.x, ImGuiColorEditFlags_NoInputs);

                    if (ImGui::Checkbox("Object Culling", &gr.objectCullingEnabled)) {
                        gr.rebuildDirty = true;
                    }
                    hint("No dibuja pasto dentro ni detras de objetos solidos (con margen de seguridad anti-popping).");
                    if (gr.objectCullingEnabled) {
                        ImGui::SetNextItemWidth(135.0f);
                        ImGui::SliderFloat("Margen Culling", &gr.cullingMarginMeters, 0.4f, 4.0f, "%.2f m");
                    }
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("FEGO", nullptr, tabFlagsFor(4))) {
                activeInspectorTabIdx_ = 4;
                ImGui::TextColored(ImVec4(0.28f, 0.85f, 1.0f, 1.0f), "FEGO - Fluidos en Tiempo Real (PS2)");
                hint("Inspirado en Cell Fluids: dominio celular 2.5D + emisores, drenajes, fluido inicial y efectores.");

                ImGui::Checkbox("Simulacion FEGO Activa", &scene.fegoSimulationActive);
                if (ImGui::Button("Reiniciar / Recalcular Fluido", ImVec2(-1.0f, 24.0f))) {
                    actions.fegoRebuildRequested = true;
                }

                ImGui::Separator();
                ImGui::TextDisabled("Organizacion en Espacio 3D (G / R / S / Supr):");
                if (ImGui::Button("Agregar Contenedor FEGO", ImVec2(-1.0f, 25.0f))) {
                    actions.fegoAddContainerRequested = true;
                }
                if (ImGui::Button("Agregar Emisor (Inflow)", ImVec2(142.0f, 23.0f))) {
                    actions.fegoAddInflowRequested = true;
                }
                ImGui::SameLine();
                if (ImGui::Button("Drenaje (Outflow)", ImVec2(142.0f, 23.0f))) {
                    actions.fegoAddOutflowRequested = true;
                }
                if (ImGui::Button("Fluido Inicial", ImVec2(142.0f, 23.0f))) {
                    actions.fegoAddInitialRequested = true;
                }
                ImGui::SameLine();
                if (ImGui::Button("Efector / Obstaculo", ImVec2(142.0f, 23.0f))) {
                    actions.fegoAddEffectorRequested = true;
                }

                // Seguir Personaje (dynamic effector tracking the Character on real-time sims OR baked flowmaps)
                bool hasFollowCharEff = false;
                for (const auto& obj : scene.objects) {
                    if (obj.shape == ShapeType::Fluid && obj.fluid.role == FegoFluidRole::Effector && obj.fluid.followCharacter) {
                        hasFollowCharEff = true;
                        break;
                    }
                }
                if (hasFollowCharEff) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.42f, 1.0f));
                }
                if (ImGui::Button(hasFollowCharEff ? "Seguir Personaje (Activo)" : "Seguir Personaje", ImVec2(-1.0f, 25.0f))) {
                    actions.fegoFollowCharacterRequested = true;
                }
                if (hasFollowCharEff) {
                    ImGui::PopStyleColor();
                }
                hint("Asigna/vincula un efector al personaje para generar olas e interactuar con simulaciones o flowmaps.");
                int fluidInteractCount = 0;
                for (const auto& obj : scene.objects) {
                    if (obj.interactsWithFluid) ++fluidInteractCount;
                }
                ImGui::TextDisabled("Terrenos/Mallas activas con fluido: %d", fluidInteractCount);
                hint("Clic derecho en una malla/objeto 3D -> 'Interactua con Fluidos' para que su porcion dentro del box afecte al agua.");

                // Sub-volume parameters when an Inflow / Outflow / Initial / Effector is selected
                if (selectedObject && selectedObject->shape == ShapeType::Fluid &&
                    selectedObject->fluid.role != FegoFluidRole::Container) {
                    ImGui::Separator();
                    const char* roleName = "Emisor (Inflow)";
                    if (selectedObject->fluid.role == FegoFluidRole::Outflow) roleName = "Drenaje (Outflow)";
                    else if (selectedObject->fluid.role == FegoFluidRole::Initial) roleName = "Fluido Inicial";
                    else if (selectedObject->fluid.role == FegoFluidRole::Effector) roleName = "Efector";
                    ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.24f, 1.0f), "%s: %s", roleName, selectedObject->name.c_str());
                    if (selectedObject->fluid.role == FegoFluidRole::Inflow) {
                        ImGui::SetNextItemWidth(135.0f);
                        ImGui::SliderFloat("Caudal Emisor", &selectedObject->fluid.emitRateMetersPerSec, 0.05f, 5.0f, "%.2f m/s");
                        ImGui::SetNextItemWidth(165.0f);
                        ImGui::DragFloat2("Impulso XY", &selectedObject->fluid.inflowVelocity.x, 0.1f, -10.0f, 10.0f, "%.1f");
                    } else if (selectedObject->fluid.role == FegoFluidRole::Outflow) {
                        ImGui::SetNextItemWidth(135.0f);
                        ImGui::SliderFloat("Tasa Drenaje", &selectedObject->fluid.emitRateMetersPerSec, 0.05f, 8.0f, "%.2f m/s");
                    } else if (selectedObject->fluid.role == FegoFluidRole::Effector) {
                        ImGui::SetNextItemWidth(135.0f);
                        ImGui::SliderFloat("Fuerza Efector", &selectedObject->fluid.effectorStrength, 0.1f, 5.0f, "%.2f");
                        ImGui::Checkbox("Seguir al Personaje", &selectedObject->fluid.followCharacter);
                    }
                }

                // Active Fluid Container parameters
                SceneObject* activeCont = nullptr;
                if (selectedObject && selectedObject->shape == ShapeType::Fluid &&
                    selectedObject->fluid.role == FegoFluidRole::Container) {
                    activeCont = selectedObject;
                } else {
                    for (auto& obj : scene.objects) {
                        if (obj.shape == ShapeType::Fluid && obj.fluid.role == FegoFluidRole::Container) {
                            activeCont = &obj;
                            break;
                        }
                    }
                }

                if (activeCont) {
                    FegoFluidData& fd = activeCont->fluid;
                    ImGui::Separator();
                    ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.65f, 1.0f), "Contenedor: %s (%dx%d)",
                        activeCont->name.c_str(), fd.gridCellsX, fd.gridCellsY);

                    if (fd.bakedFlowmap) {
                        ImGui::TextColored(ImVec4(0.32f, 0.92f, 0.54f, 1.0f), "Flowmap Horneado (Infinito Activo)");
                        if (ImGui::Button("Re-Hornear Fluido", ImVec2(142.0f, 25.0f))) {
                            actions.fegoBakeFlowmapRequested = true;
                            actions.fegoTargetContainerId = activeCont->id;
                        }
                        ImGui::SameLine();
                        if (ImGui::Button("Volver a Tiempo Real", ImVec2(142.0f, 25.0f))) {
                            actions.fegoUnbakeFlowmapRequested = true;
                            actions.fegoTargetContainerId = activeCont->id;
                        }
                    } else {
                        if (ImGui::Button("Hornear Fluido (Flowmap)", ImVec2(-1.0f, 26.0f))) {
                            actions.fegoBakeFlowmapRequested = true;
                            actions.fegoTargetContainerId = activeCont->id;
                        }
                    }
                    hint("Hornea la simulacion actual como Flowmap continuo (cascadas, fuentes, rios infinitos) con soporte interactivo.");

                    const char* fegoPresets[] = {
                        "Agua PS2 (Rio / Olas)", "Lava PS2 (Emisiva)", "Petroleo / Lodo Viscoso", "Acido Retro", "Personalizado"
                    };
                    int fpIdx = static_cast<int>(fd.preset);
                    ImGui::SetNextItemWidth(195.0f);
                    if (ImGui::Combo("Preset PS2", &fpIdx, fegoPresets, 5)) {
                        const auto chosen = static_cast<FegoPs2Preset>(fpIdx);
                        if (chosen != FegoPs2Preset::Custom) {
                            ApplyFegoPreset(fd, chosen);
                        } else {
                            fd.preset = FegoPs2Preset::Custom;
                        }
                    }

                    const char* resLabels[] = {"PS2 Bajo (1.5x)", "PS2 Retro (3.0x)", "PS2 Detalle (5.0x)", "PS2 Alta Prec. (7.0x)"};
                    int resIdx = (fd.ps2Resolution < 2.2f) ? 0 : ((fd.ps2Resolution < 4.0f) ? 1 : ((fd.ps2Resolution < 6.0f) ? 2 : 3));
                    ImGui::SetNextItemWidth(195.0f);
                    if (ImGui::Combo("Calidad Malla", &resIdx, resLabels, 4)) {
                        const float resTable[4] = {1.5f, 3.0f, 5.0f, 7.0f};
                        fd.ps2Resolution = resTable[resIdx];
                        fd.resetRequested = true;
                    }

                    ImGui::SetNextItemWidth(135.0f);
                    if (ImGui::SliderFloat("Tamano X", &fd.sizeX, 2.0f, 40.0f, "%.1f m")) fd.resetRequested = true;
                    ImGui::SetNextItemWidth(135.0f);
                    if (ImGui::SliderFloat("Tamano Y", &fd.sizeY, 2.0f, 40.0f, "%.1f m")) fd.resetRequested = true;
                    ImGui::SetNextItemWidth(135.0f);
                    if (ImGui::SliderFloat("Prof. Max", &fd.maxDepth, 1.0f, 12.0f, "%.1f m")) fd.resetRequested = true;

                    ImGui::SetNextItemWidth(135.0f);
                    ImGui::SliderFloat("Escala Tiempo", &fd.timeScale, 0.1f, 2.5f, "%.2fx");
                    ImGui::SetNextItemWidth(135.0f);
                    if (ImGui::SliderFloat("Vel. Flujo", &fd.flowSpeed, 0.5f, 16.0f, "%.1f")) fd.preset = FegoPs2Preset::Custom;
                    ImGui::SetNextItemWidth(135.0f);
                    if (ImGui::SliderFloat("Amortiguacion", &fd.damping, 0.0f, 0.6f, "%.2f")) fd.preset = FegoPs2Preset::Custom;
                    ImGui::SetNextItemWidth(135.0f);
                    if (ImGui::SliderFloat("Viscosidad", &fd.velocitySmooth, 0.0f, 0.85f, "%.2f")) fd.preset = FegoPs2Preset::Custom;
                    ImGui::Checkbox("Rellenar Bordes (Fill Sides)", &fd.fillSides);

                    if (ImGui::CollapsingHeader("Apariencia, Espuma y Salpicaduras PS2")) {
                        ImGui::SliderFloat("Espuma Rate", &fd.foamRate, 0.0f, 2.0f, "%.2f");
                        ImGui::SliderFloat("Disolucion Espuma", &fd.foamDissolveSpeed, 0.1f, 2.5f, "%.2f");
                        ImGui::SliderFloat("Ondas Noise PS2", &fd.waveNoiseAmp, 0.0f, 0.15f, "%.3f");
                        ImGui::SliderFloat("Transparencia", &fd.alpha, 0.2f, 1.0f, "%.2f");
                        ImGui::SliderFloat("Emisivo (Lava)", &fd.emissiveBoost, 0.0f, 2.0f, "%.2f");
                        ImGui::ColorEdit3("Color Profundo", &fd.deepColor.x, ImGuiColorEditFlags_NoInputs);
                        ImGui::ColorEdit3("Color Somero", &fd.shallowColor.x, ImGuiColorEditFlags_NoInputs);
                        ImGui::ColorEdit3("Color Espuma", &fd.foamColor.x, ImGuiColorEditFlags_NoInputs);
                        ImGui::Checkbox("Salpicaduras PS2", &fd.enableSplashes);
                        if (fd.enableSplashes) {
                            ImGui::SliderFloat("Cant. Salpicaduras", &fd.splashRate, 0.05f, 1.5f, "%.2f");
                            ImGui::SliderFloat("Tamano Gota", &fd.splashScale, 0.04f, 0.35f, "%.2f m");
                            ImGui::SliderFloat("Impulso Salp.", &fd.splashVelocityScale, 0.2f, 2.5f, "%.2f");
                        }
                    }
                } else {
                    hint("Agrega un Contenedor FEGO para iniciar la simulacion de fluidos.");
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("BOGE", nullptr, tabFlagsFor(5))) {
                activeInspectorTabIdx_ = 5;
                ImGui::TextColored(ImVec4(1.0f, 0.56f, 0.24f, 1.0f), "BOGE - Destruccion (NVIDIA Blast)");
                hint("Fractura Voronoi real integrada con colisiones dinamicas de PEGO y acciones del personaje.");

                const bool eligibleForBoge = selectedObject && (
                    selectedObject->shape == ShapeType::Box ||
                    selectedObject->shape == ShapeType::Sphere ||
                    selectedObject->shape == ShapeType::Cylinder ||
                    selectedObject->shape == ShapeType::Capsule ||
                    selectedObject->shape == ShapeType::Mesh
                );

                if (!eligibleForBoge) ImGui::BeginDisabled();
                if (ImGui::Button("Convertir en Destructible", ImVec2(-1.0f, 28.0f))) {
                    actions.bogeConvertSelectedRequested = true;
                    actions.targetBogeObjId = selectedObject ? selectedObject->id : 0;
                }
                if (!eligibleForBoge) ImGui::EndDisabled();

                if (!eligibleForBoge) {
                    hint("Selecciona un objeto o conjunto de mallas 3D en la escena para hacerlo destructible.");
                } else if (selectedObject->boge.enabled) {
                    ImGui::TextColored(ImVec4(0.45f, 0.92f, 0.58f, 1.0f), "Destructible Activo: %s", selectedObject->name.c_str());
                    if (selectedObject->boge.detectedPartIslands > 1) {
                        ImGui::TextDisabled("Partes/mallas detectadas: %d", selectedObject->boge.detectedPartIslands);
                    }
                    if (ImGui::Button("Desactivar Destructible", ImVec2(-1.0f, 22.0f))) {
                        actions.bogeDisableSelectedRequested = true;
                        actions.targetBogeObjId = selectedObject->id;
                    }

                    ImGui::Separator();
                    const char* compLevels[] = {
                        "Alta (Voronoi Preciso - Defecto)",
                        "Media (Equilibrada)",
                        "Rapida (Ligera)",
                        "Personalizada"
                    };
                    int compIdx = static_cast<int>(selectedObject->boge.complexity);
                    ImGui::SetNextItemWidth(205.0f);
                    if (ImGui::Combo("Complejidad", &compIdx, compLevels, 4)) {
                        const auto chosen = static_cast<BogeComplexityLevel>(compIdx);
                        if (chosen != BogeComplexityLevel::Custom) {
                            ApplyBogeComplexityPreset(selectedObject->boge, chosen);
                        } else {
                            selectedObject->boge.complexity = BogeComplexityLevel::Custom;
                        }
                        actions.bogeRebuildRequested = true;
                        actions.targetBogeObjId = selectedObject->id;
                    }

                    ImGui::SetNextItemWidth(135.0f);
                    if (ImGui::SliderInt("Fragmentos", &selectedObject->boge.fragmentCount, 4, 64)) {
                        selectedObject->boge.complexity = BogeComplexityLevel::Custom;
                        actions.bogeRebuildRequested = true;
                        actions.targetBogeObjId = selectedObject->id;
                    }
                    ImGui::SetNextItemWidth(135.0f);
                    if (ImGui::SliderFloat("Resistencia", &selectedObject->boge.bondStrength, 5.0f, 1500.0f, "%.0f")) {
                        actions.bogeRebuildRequested = true;
                        actions.targetBogeObjId = selectedObject->id;
                    }
                    ImGui::SetNextItemWidth(135.0f);
                    ImGui::SliderFloat("Umbral PEGO", &selectedObject->boge.impactThreshold, 1.0f, 150.0f, "%.1f Ns");
                    hint("Impulso minimo de un objeto dinamico de PEGO para fracturar este objeto.");
                    ImGui::SetNextItemWidth(135.0f);
                    ImGui::SliderFloat("Radio Dano", &selectedObject->boge.damageRadiusMeters, 0.3f, 8.0f, "%.2f m");
                    ImGui::SetNextItemWidth(135.0f);
                    ImGui::SliderFloat("Dispersion", &selectedObject->boge.scatterImpulse, 0.0f, 20.0f, "%.1f");
                    ImGui::SetNextItemWidth(135.0f);
                    ImGui::SliderFloat("Masa Trozos", &selectedObject->boge.fragmentMassScale, 0.1f, 5.0f, "%.2fx");
                    if (ImGui::Checkbox("Anclar Base (Estructura)", &selectedObject->boge.supportAnchoredBase)) {
                        actions.bogeRebuildRequested = true;
                        actions.targetBogeObjId = selectedObject->id;
                    }
                    ImGui::Checkbox("Precalcular y Desvanecer Trozos", &selectedObject->boge.prebakedDebrisFadeOut);
                    hint("Si esta activo, calcula la trayectoria fisica exacta al romperse, desactiva las colisiones en vivo de las piezas y las desvanece suavemente al quedar quietas. Si esta desactivado, conservan colisiones fisicas normales.");
                    ImGui::ColorEdit3("Color Interior", &selectedObject->boge.interiorColor.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::SetNextItemWidth(120.0f);
                    if (ImGui::InputInt("Semilla", &selectedObject->boge.randomSeed)) {
                        actions.bogeRebuildRequested = true;
                        actions.targetBogeObjId = selectedObject->id;
                    }

                    ImGui::Separator();
                    ImGui::Text("Acciones que Destruyen:");
                    ImGui::SameLine();
                    if (ImGui::Button("+", ImVec2(26.0f, 20.0f))) {
                        ImGui::OpenPopup("##OGE_BogeAddActionPopup");
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Anadir accion del personaje que rompe este destructible.");
                    }

                    if (ImGui::BeginPopup("##OGE_BogeAddActionPopup")) {
                        auto addBogeAction = [&](CharacterAnimRole role, uint32_t clipId, const std::string& label) {
                            for (const auto& ex : selectedObject->boge.destroyActions) {
                                if (ex.role == role && ex.clipId == clipId) return;
                            }
                            selectedObject->boge.destroyActions.push_back({role, clipId, label});
                        };

                        const CharacterAnimRole baseRoles[] = {
                            CharacterAnimRole::AttackPrimary,
                            CharacterAnimRole::AttackSecondary,
                            CharacterAnimRole::AimShoot,
                            CharacterAnimRole::Interact,
                            CharacterAnimRole::Run,
                            CharacterAnimRole::Jump
                        };
                        for (CharacterAnimRole r : baseRoles) {
                            const std::string lbl = FormatCharacterActionLabel(r);
                            if (ImGui::MenuItem(lbl.c_str())) {
                                addBogeAction(r, 0, lbl);
                            }
                        }
                        if (!scene.characterAssets.empty() && !scene.characterAssets.front().animations.empty()) {
                            ImGui::Separator();
                            for (const auto& clip : scene.characterAssets.front().animations) {
                                if (clip.role == CharacterAnimRole::Idle || clip.role == CharacterAnimRole::Walk ||
                                    clip.role == CharacterAnimRole::Swim) {
                                    continue;
                                }
                                const std::string lbl = "[Anim] " + clip.name;
                                if (ImGui::MenuItem(lbl.c_str())) {
                                    addBogeAction(clip.role, clip.id, lbl);
                                }
                            }
                        }
                        ImGui::EndPopup();
                    }

                    if (ImGui::BeginChild("##OGE_BogeActionsList", ImVec2(-1.0f, 84.0f), true)) {
                        int removeIdx = -1;
                        for (size_t i = 0; i < selectedObject->boge.destroyActions.size(); ++i) {
                            const auto& act = selectedObject->boge.destroyActions[i];
                            ImGui::PushID(static_cast<int>(i));
                            if (ImGui::SmallButton("X")) {
                                removeIdx = static_cast<int>(i);
                            }
                            ImGui::SameLine();
                            ImGui::TextUnformatted(act.displayName.c_str());
                            ImGui::PopID();
                        }
                        if (removeIdx >= 0) {
                            selectedObject->boge.destroyActions.erase(
                                selectedObject->boge.destroyActions.begin() + removeIdx
                            );
                        }
                        if (selectedObject->boge.destroyActions.empty()) {
                            ImGui::TextDisabled("Lista vacia. Pulsa + para anadir acciones.");
                        }
                    }
                    ImGui::EndChild();
                } else {
                    hint("Pulsa 'Convertir en Destructible' para aplicar fractura Voronoi Blast (tambien interactua con objetos dinamicos de PEGO).");
                }
                ImGui::Separator();
                if (ImGui::Button("Cargar Escena Demo Destruccion", ImVec2(-1.0f, 24.0f))) {
                    actions.loadBogeDemoRequested = true;
                }
                hint("Abre una arena lista con muro rompible, esfera PEGO, ariete kinematico y choque mutuo (pulsa P).");
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("OGRE", nullptr, tabFlagsFor(6))) {
                activeInspectorTabIdx_ = 6;
                auto& og = scene.ogreSettings;
                ImGui::TextColored(ImVec4(0.45f, 0.78f, 1.0f, 1.0f), "OGRE Render Engine (PS2 EE+GS)");
                if (renderMode != RenderMode::OGRE) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.42f, 0.72f, 1.0f));
                    if (ImGui::Button("Activar Motor OGRE (PS2)", ImVec2(-1.0f, 24.0f))) {
                        actions.toggleRenderModeRequested = true;
                    }
                    ImGui::PopStyleColor();
                    hint("Cambia la vista de 'Normal' a 'OGRE' para visualizar todos los ajustes PS2 en tiempo real.");
                } else {
                    hint("Motor activo: Pipeline Graphics Synthesizer + Emotion Engine.");
                }

                ImGui::Separator();
                const char* presetLabels[] = {
                    "Personalizado",
                    "PS2 Clasico (Base)",
                    "Shadow of the Colossus (Bloom/Niebla)",
                    "God of War II (Contraste/Rim)",
                    "Gran Turismo 4 (480p/ClearCoat)",
                    "Metal Gear Solid 3 (Jungla/Grano)",
                    "Burnout 3 / Black (Velocity/Grit)",
                    "Tekken 5 (60fps/Piel Wrap)",
                    "Prince of Persia: Two Thrones (Arenas)"
                };
                int presetIdx = static_cast<int>(og.preset);
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::Combo("##OgreShowcasePreset", &presetIdx, presetLabels, 9)) {
                    const auto chosen = static_cast<OgreShowcasePreset>(presetIdx);
                    if (chosen != OgreShowcasePreset::Custom) {
                        ApplyOgreShowcasePreset(og, chosen);
                        ogreBloomIntensity = og.bloomIntensity;
                        ogreBlurIntensity = og.defocusBlur;
                        actions.ogreApplyTextureSettingsRequested = true;
                    } else {
                        og.preset = chosen;
                    }
                }
                hint("Perfil maestro inspirado en los juegos insignia de PS2.");

                auto markCustom = [&]() { og.preset = OgreShowcasePreset::Custom; };

                if (ImGui::CollapsingHeader("1. Graphics Synthesizer & CRT", ImGuiTreeNodeFlags_DefaultOpen)) {
                    const char* resModes[] = {
                        "512x448i (SotC / MGS3)",
                        "640x448i (NTSC Estandar)",
                        "640x448p (Progresivo GT4/T5)",
                        "800x448 (Widescreen)"
                    };
                    int rIdx = static_cast<int>(og.gsResolution);
                    ImGui::SetNextItemWidth(165.0f);
                    if (ImGui::Combo("Resolucion GS", &rIdx, resModes, 4)) {
                        og.gsResolution = static_cast<OgreGsResolutionMode>(rIdx);
                        markCustom();
                    }
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Scanlines CRT", &og.interlaceScanlines, 0.0f, 1.0f, "%.2f")) markCustom();
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Curvatura CRT", &og.crtCurvature, 0.0f, 0.35f, "%.2f")) markCustom();
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Chroma RCA", &og.rcaCompositeChroma, 0.0f, 0.60f, "%.2f")) markCustom();
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Dither Bayer", &og.gsDitherStrength, 0.0f, 1.0f, "%.2f")) markCustom();
                    if (ImGui::Checkbox("16-bit RGB555 GS", &og.gs16BitQuantize)) markCustom();
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Snap Vertices", &og.vertexSnapJitter, 0.0f, 1.0f, "%.2f")) markCustom();
                }

                if (ImGui::CollapsingHeader("2. Bloom & Motion Blur (PS2)", ImGuiTreeNodeFlags_DefaultOpen)) {
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Bloom PS2", &og.bloomIntensity, 0.0f, 2.0f, "%.2f")) {
                        ogreBloomIntensity = og.bloomIntensity;
                        markCustom();
                    }
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Umbral Bloom", &og.bloomThreshold, 0.25f, 1.25f, "%.2f")) markCustom();
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Calidez Bloom", &og.bloomTintWarmth, 0.0f, 1.0f, "%.2f")) markCustom();
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Defocus Blur", &og.defocusBlur, 0.0f, 1.0f, "%.2f")) {
                        ogreBlurIntensity = og.defocusBlur;
                        markCustom();
                    }
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Motion Blur", &og.motionBlurAmount, 0.0f, 0.90f, "%.2f")) markCustom();
                }

                if (ImGui::CollapsingHeader("3. Texturas & eDRAM 4 MB", ImGuiTreeNodeFlags_DefaultOpen)) {
                    const float usedMb = static_cast<float>(textures.GetTotalVramBytes()) / (1024.0f * 1024.0f);
                    const float budgetFrac = std::clamp(usedMb / 4.0f, 0.0f, 1.5f);
                    char vramBuf[64];
                    std::snprintf(vramBuf, sizeof(vramBuf), "%.2f / 4.00 MB GS eDRAM", usedMb);
                    if (usedMb > 4.0f) {
                        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.88f, 0.28f, 0.22f, 1.0f));
                    }
                    ImGui::ProgressBar(std::min(budgetFrac, 1.0f), ImVec2(-1.0f, 18.0f), vramBuf);
                    if (usedMb > 4.0f) {
                        ImGui::PopStyleColor();
                    }

                    const char* filtModes[] = {"Bilineal Mipmap", "Anisotropico (GT4/Black)", "Nearest Retro"};
                    int fIdx = static_cast<int>(og.textureFilter);
                    ImGui::SetNextItemWidth(165.0f);
                    if (ImGui::Combo("Filtrado", &fIdx, filtModes, 3)) {
                        og.textureFilter = static_cast<OgreTextureFilterMode>(fIdx);
                        actions.ogreApplyTextureSettingsRequested = true;
                        markCustom();
                    }
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Mip LOD Bias", &og.textureMipLodBias, -1.5f, 1.5f, "%.2f")) markCustom();
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Micro-Grano", &og.surfaceMicroGrit, 0.0f, 1.2f, "%.2f")) markCustom();
                    if (ImGui::Checkbox("Paleta CLUT Cuantizada", &og.clutPaletteQuantize)) {
                        actions.ogreApplyTextureSettingsRequested = true;
                        markCustom();
                    }
                    if (og.clutPaletteQuantize) {
                        ImGui::SetNextItemWidth(145.0f);
                        if (ImGui::SliderInt("Niveles CLUT", &og.clutColorLevels, 8, 64)) {
                            actions.ogreApplyTextureSettingsRequested = true;
                            markCustom();
                        }
                    }
                }

                if (ImGui::CollapsingHeader("4. Iluminacion, Niebla & Baking", ImGuiTreeNodeFlags_DefaultOpen)) {
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Exposicion", &og.exposure, 0.50f, 2.20f, "%.2f")) markCustom();
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Contraste EE", &og.shadowContrast, 0.70f, 1.80f, "%.2f")) markCustom();
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Rim Light", &og.rimLightIntensity, 0.0f, 1.50f, "%.2f")) markCustom();
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Clear Coat GT4", &og.globalClearCoat, 0.0f, 1.0f, "%.2f")) markCustom();
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Wrap Piel/Tela", &og.globalWrapDiffuse, 0.0f, 1.0f, "%.2f")) markCustom();

                    ImGui::Separator();
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Niebla Inicio", &og.fogStartMeters, 4.0f, 100.0f, "%.1f m")) markCustom();
                    ImGui::SetNextItemWidth(145.0f);
                    if (ImGui::SliderFloat("Densidad Niebla", &og.fogDensity, 0.0f, 2.0f, "%.2f")) markCustom();
                    if (ImGui::ColorEdit3("Color Niebla", &og.fogColor.x, ImGuiColorEditFlags_NoInputs)) markCustom();
                    if (ImGui::ColorEdit3("Grado Color", &og.colorGradeTint.x, ImGuiColorEditFlags_NoInputs)) markCustom();

                    ImGui::Separator();
                    ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.40f, 1.0f), "LightBaker PS2 (AO + Rebote)");
                    ImGui::SetNextItemWidth(145.0f);
                    ImGui::SliderFloat("AO Hemisferica", &og.bakeAoStrength, 0.0f, 1.0f, "%.2f");
                    ImGui::SetNextItemWidth(145.0f);
                    ImGui::SliderFloat("Rebote Indirecto", &og.bakeBounceIntensity, 0.0f, 1.0f, "%.2f");
                    ImGui::SetNextItemWidth(145.0f);
                    ImGui::SliderFloat("Penumbra Suave", &og.bakeSoftness, 0.0f, 1.0f, "%.2f");
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.68f, 0.44f, 0.16f, 1.0f));
                    if (ImGui::Button("Hornear Toda la Escena", ImVec2(-1.0f, 24.0f))) {
                        actions.ogreBakeAllSceneRequested = true;
                    }
                    ImGui::PopStyleColor();
                    hint("Precalcula AO hemisferica, penumbra 5-tap y radiosity bounce en las mallas.");
                }

                if (ImGui::CollapsingHeader("5. GodRays Volumetricos (PS2)", ImGuiTreeNodeFlags_DefaultOpen)) {
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.66f, 0.50f, 0.16f, 1.0f));
                    if (ImGui::Button("Anadir Box Volumetrico GodRay", ImVec2(-1.0f, 25.0f))) {
                        actions.addGodRayBoxRequested = true;
                    }
                    ImGui::PopStyleColor();
                    hint("Crea un volumen de haces volumetricos estilo PS2. Manipula con G / R / S y Suprimir.");
                    if (selectedObject && selectedObject->shape == ShapeType::GodRay) {
                        ImGui::Separator();
                        ImGui::TextColored(ImVec4(1.0f, 0.86f, 0.36f, 1.0f), "Activo: %s", selectedObject->name.c_str());
                        ImGui::ColorEdit3("Color##OGREGR", &selectedObject->godRay.color.x, ImGuiColorEditFlags_NoInputs);
                        ImGui::SetNextItemWidth(145.0f);
                        ImGui::SliderFloat("Intensidad##OGREGR", &selectedObject->godRay.intensity, 0.05f, 2.5f, "%.2f");
                        ImGui::SetNextItemWidth(145.0f);
                        ImGui::SliderFloat("Haces##OGREGR", &selectedObject->godRay.beamDensity, 0.1f, 1.5f, "%.2f");
                        ImGui::SetNextItemWidth(145.0f);
                        ImGui::SliderFloat("Suavidad##OGREGR", &selectedObject->godRay.edgeSoftness, 0.10f, 0.95f, "%.2f");
                    }
                }
                ImGui::EndTabItem();
            }

            if (ImGui::BeginTabItem("NPCs", nullptr, tabFlagsFor(7))) {
                activeInspectorTabIdx_ = 7;
                ImGui::TextColored(ImVec4(0.45f, 0.96f, 0.65f, 1.0f), "NPCs - Companero IA (Mixamo)");
                hint("Importa un personaje riggeado (Mixamo .fbx) y su carpeta de animaciones.");

                if (fbxImportBusy_) {
                    ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.28f, 1.0f), "Importando FBX en segundo plano...");
                }

                SceneObject* npcObj = scene.FindNpcObject();
                CharacterAsset* npcChar = scene.FindNpcCharacterAsset();

                if (fbxImportBusy_) ImGui::BeginDisabled();
                if (ImGui::Button("Importar Companero (.fbx)", ImVec2(-1.0f, 28.0f))) {
                    actions.importNpcFbxRequested = true;
                }
                if (fbxImportBusy_) ImGui::EndDisabled();

                const bool disableNpcAnim = (npcChar == nullptr) || fbxImportBusy_;
                if (disableNpcAnim) ImGui::BeginDisabled();
                if (ImGui::Button("Importar Animaciones Companero (.fbx)", ImVec2(-1.0f, 26.0f))) {
                    actions.importNpcAnimationsFolderRequested = true;
                }
                if (disableNpcAnim) ImGui::EndDisabled();

                if (!npcObj || !npcChar) ImGui::BeginDisabled();
                if (ImGui::Button("Aplicar Fisicas de Companero", ImVec2(-1.0f, 26.0f))) {
                    actions.applyNpcPhysicsRequested = true;
                }
                if (!npcObj || !npcChar) ImGui::EndDisabled();

                if (npcObj && npcChar) {
                    ImGui::Separator();
                    ImGui::Checkbox("Companero Activo", &npcObj->npc.enabled);
                    ImGui::TextColored(ImVec4(0.55f, 0.94f, 0.72f, 1.0f), "%s", npcChar->name.c_str());
                    ImGui::TextDisabled("Huesos: %d | Clips: %d | Fisica: %s",
                        static_cast<int>(npcChar->bones.size()),
                        static_cast<int>(npcChar->animations.size()),
                        npcChar->characterPhysicsApplied ? "Activa" : "Pendiente");
                    ImGui::SetNextItemWidth(135.0f);
                    ImGui::SliderFloat("Dist. Companero", &npcObj->npc.followDistanceMeters, 1.2f, 6.0f, "%.1f m");
                    ImGui::SetNextItemWidth(135.0f);
                    ImGui::SliderFloat("Vel. Caminar##NPC", &npcObj->npc.walkSpeed, 1.0f, 5.0f, "%.1f m/s");
                    ImGui::SetNextItemWidth(135.0f);
                    ImGui::SliderFloat("Vel. Correr##NPC", &npcObj->npc.runSpeed, 2.5f, 10.0f, "%.1f m/s");
                    ImGui::Checkbox("Foot IK##NPC", &npcChar->enableFootIK);
                    ImGui::Checkbox("Hand IK##NPC", &npcChar->enableWallHandIK);

                    if (!npcObj->npc.runtimeScheduleSummary.empty()) {
                        ImGui::Separator();
                        ImGui::TextDisabled("Plan IA (60%% seguir / 40%% extras):");
                        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
                        ImGui::TextUnformatted(npcObj->npc.runtimeScheduleSummary.c_str());
                        ImGui::PopTextWrapPos();
                    }
                    if (!npcObj->npc.runtimeStateLabel.empty()) {
                        ImGui::TextColored(ImVec4(0.45f, 0.90f, 1.0f, 1.0f), "Estado: %s", npcObj->npc.runtimeStateLabel.c_str());
                    }
                    if (!npcChar->animations.empty() && ImGui::CollapsingHeader("Clips Detectados (Mixamo)")) {
                        for (const auto& clip : npcChar->animations) {
                            ImGui::TextDisabled(" - %s (%d fr)", clip.name.c_str(), clip.frameCount);
                        }
                    }
                } else {
                    hint("Importa X Bot.fbx u otra malla Mixamo para crear tu Companero.");
                }
                ImGui::EndTabItem();
            }
            pendingInspectorTabSelectIdx_ = -1;
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
}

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

        const ImVec2 canvasP0 = ImGui::GetCursorScreenPos();
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const ImVec2 canvasP1(canvasP0.x + std::max(avail.x, 60.0f), canvasP0.y + std::max(avail.y, 60.0f));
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

        for (size_t ni = 0; ni < graph.nodes.size(); ++ni) {
            OgreNode& node = graph.nodes[ni];
            const glm::vec2 sz = ComputeNodeBodySize(node) * graph.zoom;
            const ImVec2 np0 = worldToScreen(node.canvasPos);
            const ImVec2 np1(np0.x + sz.x, np0.y + sz.y);

            const bool selected = (graph.selectedNodeId == node.id);

            // Node background & header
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
                ImGui::PushItemWidth(itemW);

                switch (node.type) {
                case OgreNodeType::Base: {
                    ImGui::ColorEdit3("Color", &node.baseColor.x, ImGuiColorEditFlags_NoInputs);
                    const char* aModes[] = {"Opaco", "Alpha Test", "Alpha Blend"};
                    int am = static_cast<int>(node.gsAlphaMode);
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
                    ImGui::ColorEdit3("Emision", &node.emissiveColor.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::SliderFloat("Intens.", &node.emissiveIntensity, 0.2f, 5.0f, "%.2f");
                    ImGui::SliderFloat("Pulso Hz", &node.emissivePulseHz, 0.0f, 4.0f, "%.2f");
                    if (ImGui::Button("Cargar Video / Img", ImVec2(itemW, 20.0f * graph.zoom))) {
                        actions.loadVideoForBaseRequested = true;
                        actions.targetVideoBaseNodeId = node.id;
                    }
                    break;
                case OgreNodeType::Fur:
                    ImGui::ColorEdit3("Raiz", &node.furRootColor.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::SameLine();
                    ImGui::ColorEdit3("Punta", &node.furTipColor.x, ImGuiColorEditFlags_NoInputs);
                    ImGui::SliderFloat("Largo", &node.furLengthMeters, 0.02f, 0.35f, "%.2fm");
                    ImGui::SliderFloat("Dens.", &node.furDensity, 8.0f, 64.0f, "%.0f");
                    ImGui::SliderInt("Capas", &node.furShellCount, 4, 16);
                    ImGui::SliderFloat("Caida", &node.furGravityDroop, 0.0f, 1.0f, "%.2f");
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
                ImGui::PopID();
            }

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

            if (selected && node.type != OgreNodeType::Output && ImGui::IsKeyPressed(ImGuiKey_Delete)) {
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

        draw->PopClipRect();

        // Bottom subtle Node Editor shortcuts hint
        ImGui::SetCursorScreenPos(ImVec2(canvasP0.x + 10.0f, canvasP1.y - 22.0f));
        ImGui::TextDisabled("Shift+A: Agregar Nodo | G: Mover Nodo | Ctrl+T (en Base/Emisivo): Texturas/Video | Rueda: Zoom/Pan");

        // Shift+A Add Material Node Popup
        if (openNodeAddMenu) {
            nodeMenuScreenPos = glm::vec2(mousePos.x, mousePos.y);
            ImGui::OpenPopup("OGRE_AddNodeMenu");
        }

        if (ImGui::BeginPopup("OGRE_AddNodeMenu")) {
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

bool EditorUI::DrawTimelineBar(Scene& scene, const SceneObject* selectedObject, float leftX, float width) {
    bool timelineChanged = false;
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    constexpr float kTimelineHeight = 68.0f;

    ImGui::SetNextWindowPos(
        ImVec2(leftX, viewport->WorkPos.y + viewport->WorkSize.y - kTimelineHeight),
        ImGuiCond_Always
    );
    ImGui::SetNextWindowSize(ImVec2(std::max(width, 200.0f), kTimelineHeight), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 6.0f));

    constexpr ImGuiWindowFlags kTimelineFlags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing;

    if (ImGui::Begin("##OGE_Timeline", nullptr, kTimelineFlags)) {
        auto& tl = scene.timeline;
        if (tl.frameEnd <= tl.frameStart) {
            tl.frameEnd = tl.frameStart + 100.0f;
        }

        if (ImGui::Button("|<", ImVec2(26.0f, 20.0f))) {
            tl.currentFrame = tl.frameStart;
            tl.isPlaying = false;
            timelineChanged = true;
        }
        ImGui::SameLine();
        if (ImGui::Button(tl.isPlaying ? "||" : ">", ImVec2(28.0f, 20.0f))) {
            tl.isPlaying = !tl.isPlaying;
        }
        ImGui::SameLine();
        if (ImGui::Button(">|", ImVec2(26.0f, 20.0f))) {
            tl.currentFrame = tl.frameEnd;
            tl.isPlaying = false;
            timelineChanged = true;
        }

        ImGui::SameLine(0.0f, 12.0f);
        ImGui::Text("Frame: %d", static_cast<int>(std::round(tl.currentFrame)));
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::TextDisabled("(%d..%d | %.0f fps)",
            static_cast<int>(std::round(tl.frameStart)),
            static_cast<int>(std::round(tl.frameEnd)),
            tl.fps
        );

        if (width > 680.0f) {
            ImGui::SameLine(0.0f, 16.0f);
            ImGui::TextDisabled(
                "Espacio: Play  |  P: Modo Prueba  |  Shift+A / Click Der: Menu  |  Ctrl+S: Guardar"
            );
        }

        const ImVec2 avail = ImGui::GetContentRegionAvail();
        const float trackW = std::max(avail.x, 120.0f);
        const float trackH = std::max(avail.y, 26.0f);
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        const ImVec2 p1(p0.x + trackW, p0.y + trackH);

        ImGui::InvisibleButton("##OGE_TimelineScrubber", ImVec2(trackW, trackH));
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();

        if (active || (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
            const float mx = ImGui::GetIO().MousePos.x;
            const float t = std::clamp((mx - p0.x) / trackW, 0.0f, 1.0f);
            tl.currentFrame = std::round(tl.frameStart + t * (tl.frameEnd - tl.frameStart));
            timelineChanged = true;
        }

        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(p0, p1, IM_COL32(20, 22, 27, 240), 4.0f);
        draw->AddRect(p0, p1, IM_COL32(255, 255, 255, 22), 4.0f);

        const float span = std::max(tl.frameEnd - tl.frameStart, 1.0f);
        const int totalFrames = static_cast<int>(std::ceil(span));
        const int majorStep = totalFrames > 300 ? 50 : (totalFrames > 120 ? 20 : 10);
        const int minorStep = std::max(1, majorStep / 5);

        const int startInt = static_cast<int>(std::ceil(tl.frameStart));
        const int endInt = static_cast<int>(std::floor(tl.frameEnd));

        for (int f = startInt; f <= endInt; f += minorStep) {
            const float x = p0.x + ((static_cast<float>(f) - tl.frameStart) / span) * trackW;
            const bool isMajor = ((f - startInt) % majorStep == 0) || (f == startInt);
            const float tickTop = isMajor ? p0.y + 2.0f : p0.y + trackH * 0.55f;
            draw->AddLine(
                ImVec2(x, tickTop),
                ImVec2(x, p1.y - 1.0f),
                isMajor ? IM_COL32(150, 158, 175, 110) : IM_COL32(110, 116, 130, 55)
            );
            if (isMajor && x + 22.0f < p1.x) {
                char label[16];
                std::snprintf(label, sizeof(label), "%d", f);
                draw->AddText(ImVec2(x + 3.0f, p0.y + 1.0f), IM_COL32(160, 168, 184, 185), label);
            }
        }

        std::unordered_set<int> sceneKeyFrames;
        std::unordered_set<int> selectedKeyFrames;
        for (const auto& obj : scene.objects) {
            const bool isSel = (selectedObject && obj.id == selectedObject->id);
            for (const auto& ch : obj.animationChannels) {
                for (const auto& kp : ch.keyframes) {
                    const int kf = static_cast<int>(std::round(kp.frame));
                    sceneKeyFrames.insert(kf);
                    if (isSel) selectedKeyFrames.insert(kf);
                }
            }
        }

        const float cy = p0.y + trackH * 0.68f;
        for (int kf : sceneKeyFrames) {
            if (kf < startInt || kf > endInt) continue;
            const float x = p0.x + ((static_cast<float>(kf) - tl.frameStart) / span) * trackW;
            const bool isSel = selectedKeyFrames.count(kf) > 0;
            const float r = isSel ? 4.2f : 3.2f;
            const ImU32 col = isSel ? IM_COL32(255, 198, 66, 255) : IM_COL32(196, 162, 74, 175);
            draw->AddQuadFilled(
                ImVec2(x, cy - r),
                ImVec2(x + r, cy),
                ImVec2(x, cy + r),
                ImVec2(x - r, cy),
                col
            );
        }

        const float playT = std::clamp((tl.currentFrame - tl.frameStart) / span, 0.0f, 1.0f);
        const float playX = p0.x + playT * trackW;
        draw->AddLine(ImVec2(playX, p0.y), ImVec2(playX, p1.y), IM_COL32(74, 148, 245, 255), 2.0f);

        char curBuf[16];
        std::snprintf(curBuf, sizeof(curBuf), "%d", static_cast<int>(std::round(tl.currentFrame)));
        const ImVec2 txtSize = ImGui::CalcTextSize(curBuf);
        const float badgeW = std::max(txtSize.x + 8.0f, 20.0f);
        draw->AddRectFilled(
            ImVec2(playX - badgeW * 0.5f, p0.y),
            ImVec2(playX + badgeW * 0.5f, p0.y + 15.0f),
            IM_COL32(62, 134, 235, 255),
            3.0f
        );
        draw->AddText(
            ImVec2(playX - txtSize.x * 0.5f, p0.y + 1.0f),
            IM_COL32(255, 255, 255, 255),
            curBuf
        );
    }
    ImGui::End();
    ImGui::PopStyleVar(2);

    return timelineChanged;
}

UIActions EditorUI::Draw(
    Scene& scene,
    SceneObject* selectedObject,
    OgreMaterialLibrary& materials,
    const TextureManager& textures,
    bool openContextMenu,
    bool openNodeAddMenu,
    double simulationTimeSec,
    const std::string& statusMessage,
    bool statusIsError,
    RenderMode renderMode,
    bool materialEditorOpen,
    bool playMode,
    float& ogreBloomIntensity,
    float& ogreBlurIntensity,
    float deltaTime,
    bool fbxImportBusy,
    bool uvEditMode,
    uint32_t grassPaintObjectId,
    const Camera* camera,
    uint32_t audioEyedropperSourceId,
    bool wireframeMode,
    uint32_t materialAssignObjectId,
    int materialAssignFaceCount,
    bool matAssignBoxActive,
    glm::vec2 matAssignBoxMin,
    glm::vec2 matAssignBoxMax
) {
    UIActions actions;
    fbxImportBusy_ = fbxImportBusy;
    grassPaintObjectId_ = grassPaintObjectId;
    audioEyedropperSourceId_ = audioEyedropperSourceId;
    const ImGuiViewport* viewport = ImGui::GetMainViewport();

    if (!statusMessage.empty()) {
        ShowStatus(statusMessage, statusIsError);
    } else if (toastTimer_ > 0.0f) {
        toastTimer_ -= deltaTime;
        if (toastTimer_ <= 0.0f) {
            toastText_.clear();
        }
    }

    if (deltaTime > 0.0001f && deltaTime < 1.0f) {
        fpsAccumSec_ += deltaTime;
        ++fpsFrameCount_;
        if (displayedFps_ <= 0.0f) {
            displayedFps_ = 1.0f / deltaTime;
            displayedFrameMs_ = deltaTime * 1000.0f;
        }
        if (fpsAccumSec_ >= 0.25f) {
            displayedFps_ = static_cast<float>(fpsFrameCount_) / fpsAccumSec_;
            displayedFrameMs_ = (fpsAccumSec_ * 1000.0f) / static_cast<float>(fpsFrameCount_);
            fpsAccumSec_ = 0.0f;
            fpsFrameCount_ = 0;
        }
    }

    auto drawFpsStat = [&]() {
        const ImVec4 col = (displayedFps_ >= 50.0f)
            ? ImVec4(0.45f, 0.88f, 0.56f, 1.0f)
            : ((displayedFps_ >= 25.0f)
                ? ImVec4(0.98f, 0.78f, 0.30f, 1.0f)
                : ImVec4(1.0f, 0.42f, 0.38f, 1.0f));
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        ImGui::TextColored(col, "%.0f FPS (%.1f ms)", displayedFps_, displayedFrameMs_);
    };

    constexpr ImGuiWindowFlags kOverlayFlags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoMove;

    if (playMode) {
        mouseOverNodeEditor_ = false;
        nodeGrabActive_ = false;
        contextMenuOpen_ = false;

        ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + 14.0f, viewport->WorkPos.y + 14.0f), ImGuiCond_Always);
        if (ImGui::Begin("##OGE_PlayModeBadge", nullptr, kOverlayFlags)) {
            ImGui::TextColored(ImVec4(0.45f, 0.88f, 0.56f, 1.0f), "MODO PRUEBA");
            drawFpsStat();
            ImGui::SameLine();
            ImGui::TextDisabled("|  ESC: Salir  |  WASD / Raton: Camara");
        }
        ImGui::End();
        return actions;
    }

    const float vpLeftX = materialEditorOpen
        ? (viewport->WorkPos.x + std::floor(viewport->WorkSize.x * 0.5f))
        : viewport->WorkPos.x;
    const float vpWidth = materialEditorOpen
        ? (viewport->WorkSize.x - std::floor(viewport->WorkSize.x * 0.5f))
        : viewport->WorkSize.x;

    if (materialEditorOpen) {
        DrawMaterialNodeEditor(scene, selectedObject, materials, textures, openNodeAddMenu, actions);
    } else {
        mouseOverNodeEditor_ = false;
        nodeGrabActive_ = false;
    }

    ImGui::SetNextWindowPos(ImVec2(vpLeftX + 14.0f, viewport->WorkPos.y + 14.0f), ImGuiCond_Always);
    if (ImGui::Begin("##OGE_Header", nullptr, kOverlayFlags)) {
        ImGui::TextUnformatted("OGE");
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        ImGui::Text("%s", scene.name.c_str());

        if (!materialEditorOpen) {
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            ImGui::TextDisabled("Sistema Metrico (1u = 1m)");
        }

        if (!scene.objects.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            ImGui::TextDisabled("t = %.1fs", simulationTimeSec);
        }

        drawFpsStat();

        if (selectedObject != nullptr) {
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            if (selectedObject->physicsEnabled && selectedObject->motion == MotionType::Dynamic) {
                ImGui::TextColored(
                    ImVec4(1.0f, 0.62f, 0.22f, 1.0f),
                    "%s (%.2f kg)",
                    selectedObject->name.c_str(),
                    selectedObject->material.massKg
                );
            } else {
                ImGui::TextColored(
                    ImVec4(1.0f, 0.62f, 0.22f, 1.0f),
                    "%s",
                    selectedObject->name.c_str()
                );
            }
            if (uvEditMode) {
                ImGui::SameLine();
                ImGui::TextDisabled("|");
                ImGui::SameLine();
                ImGui::TextColored(
                    ImVec4(0.32f, 0.88f, 1.0f, 1.0f),
                    "AJUSTE UV [G:Mover R:Rotar S:Escalar Tab:Salir] Off(%.2f,%.2f) Esc(%.2f,%.2f)",
                    selectedObject->uvOffset.x,
                    selectedObject->uvOffset.y,
                    selectedObject->uvScale.x,
                    selectedObject->uvScale.y
                );
            }
        }
        if (grassPaintObjectId_ != 0) {
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            ImGui::TextColored(
                ImVec4(0.42f, 0.96f, 0.48f, 1.0f),
                "PINTAR PASTO [Click Izq: Pintar | Click Der/Shift: Borrar | ENTER: Salir]"
            );
        }
        if (wireframeMode) {
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            ImGui::TextColored(
                ImVec4(1.0f, 0.72f, 0.28f, 1.0f),
                "WIREFRAME [H]"
            );
        }
        if (materialAssignObjectId != 0) {
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            ImGui::TextColored(
                ImVec4(1.0f, 0.62f, 0.22f, 1.0f),
                "ASIGNADOR MATERIALES [Q] (%d caras | Click/Caja: Selec | A: Todo | Shift: + | Ctrl: - | 1-9: Slot | Q: Salir)",
                materialAssignFaceCount
            );
        }
        if (audioEyedropperSourceId_ != 0) {
            ImGui::SameLine();
            ImGui::TextDisabled("|");
            ImGui::SameLine();
            ImGui::TextColored(
                ImVec4(0.32f, 0.88f, 1.0f, 1.0f),
                "CUENTAGOTAS AUDIO [Click Izq sobre Box Trigger en 3D | ESC: Cancelar]"
            );
        }
    }
    ImGui::End();

    DrawRenderModeSwitch(renderMode, actions);

    float sidePanelTopY = 56.0f;
    if (renderMode == RenderMode::OGRE) {
        DrawOgrePostFxPanel(ogreBloomIntensity, ogreBlurIntensity);
        sidePanelTopY = 148.0f;
    }

    if (selectedObject != nullptr && selectedObject->shape == ShapeType::Light) {
        DrawLightPropertiesPanel(*selectedObject, 56.0f);
    }

    // Always-visible independent Blender-style Outliner panel
    DrawOutlinerPanel(scene, selectedObject, vpLeftX - viewport->WorkPos.x, 56.0f, actions);

    // Always-visible tabbed PEGO, Audio, Entorno, Personaje, FEGO, BOGE & OGRE panel
    DrawPegoAndAudioPanel(scene, selectedObject, materials, textures, renderMode, ogreBloomIntensity, ogreBlurIntensity, sidePanelTopY, actions);

    if (matAssignBoxActive && materialAssignObjectId != 0) {
        const ImVec2 b0(viewport->WorkPos.x + matAssignBoxMin.x, viewport->WorkPos.y + matAssignBoxMin.y);
        const ImVec2 b1(viewport->WorkPos.x + matAssignBoxMax.x, viewport->WorkPos.y + matAssignBoxMax.y);
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        fg->AddRectFilled(b0, b1, IM_COL32(82, 162, 255, 42));
        fg->AddRect(b0, b1, IM_COL32(226, 238, 255, 225), 0.0f, 0, 1.4f);
    }

    // Blender-style 3D Navigation Axis Gizmo in top-right corner of the active 3D viewport
    if (camera != nullptr) {
        const float sideLeftX = viewport->WorkPos.x + viewport->WorkSize.x - 14.0f - 338.0f;
        const float lightLeftX = viewport->WorkPos.x + viewport->WorkSize.x - 360.0f - 248.0f;
        const float gizmoRightEdgeX = (selectedObject != nullptr && selectedObject->shape == ShapeType::Light)
            ? std::min(sideLeftX, lightLeftX) - 12.0f
            : (sideLeftX - 12.0f);
        Draw3DNavGizmo(*camera, std::max(gizmoRightEdgeX, vpLeftX + 118.0f), viewport->WorkPos.y + 56.0f, actions);
    }

    if (!toastText_.empty() && toastTimer_ > 0.0f) {
        ImGui::SetNextWindowPos(
            ImVec2(vpLeftX + vpWidth * 0.5f, viewport->WorkPos.y + 58.0f),
            ImGuiCond_Always,
            ImVec2(0.5f, 0.0f)
        );
        if (ImGui::Begin("##OGE_StatusToast", nullptr, kOverlayFlags)) {
            const ImVec4 col = toastIsError_
                ? ImVec4(1.0f, 0.42f, 0.38f, 1.0f)
                : ImVec4(0.45f, 0.88f, 0.56f, 1.0f);
            ImGui::TextColored(col, "%s", toastText_.c_str());
        }
        ImGui::End();
    }

    actions.timelineChanged = DrawTimelineBar(scene, selectedObject, vpLeftX, vpWidth);

    if (openContextMenu) {
        contextMenuForObject_ = (selectedObject != nullptr);
        contextMenuObjectName_ = selectedObject ? selectedObject->name : "";
        ImGui::OpenPopup("OGE_ContextMenu");
    }

    const bool isOgre = (renderMode == RenderMode::OGRE);
    bool hasFluidBox = false;
    for (const auto& scObj : scene.objects) {
        if (scObj.shape == ShapeType::Fluid && scObj.fluid.role == FegoFluidRole::Container) {
            hasFluidBox = true;
            break;
        }
    }

    ImGui::SetNextWindowSize(ImVec2(225.0f, 0.0f), ImGuiCond_Always);
    if (ImGui::BeginPopup("OGE_ContextMenu")) {
        contextMenuOpen_ = true;
        const bool hasMeshSelection = (selectedObject && selectedObject->shape == ShapeType::Mesh);
        if (contextMenuForObject_) {
            ImGui::TextColored(ImVec4(1.0f, 0.62f, 0.22f, 1.0f), "Objeto 3D: %s", contextMenuObjectName_.c_str());
            ImGui::Separator();
            if (hasMeshSelection) {
                if (ImGui::MenuItem("Crear Pasto")) {
                    actions.createGrassOnSelectedRequested = true;
                    actions.targetGrassObjId = selectedObject->id;
                }
            }
            if (ImGui::MenuItem("Asignar Trigger de Pared", nullptr, false, hasMeshSelection)) {
                if (hasMeshSelection) {
                    actions.assignWallTriggerToSelectedRequested = true;
                    actions.targetWallTriggerObjId = selectedObject->id;
                }
            }
            const bool isFluidInteractableObj = selectedObject && (
                selectedObject->shape == ShapeType::Mesh ||
                selectedObject->shape == ShapeType::Box ||
                selectedObject->shape == ShapeType::Sphere ||
                selectedObject->shape == ShapeType::Cylinder ||
                selectedObject->shape == ShapeType::Capsule
            );
            if (isFluidInteractableObj) {
                if (ImGui::MenuItem("Interactua con Fluidos", nullptr, selectedObject->interactsWithFluid, hasFluidBox)) {
                    actions.toggleInteractsWithFluidRequested = true;
                    actions.targetFluidInteractObjId = selectedObject->id;
                }
            }
            if (isOgre) {
                if (ImGui::MenuItem("Editar Material")) {
                    actions.openMaterialEditorRequested = true;
                }
            } else if (!selectedObject || (selectedObject->shape != ShapeType::Mesh && !isFluidInteractableObj)) {
                ImGui::Dummy(ImVec2(0.0f, 22.0f));
            }
        } else {
            ImGui::TextUnformatted("Escena 3D");
            ImGui::Separator();
            if (ImGui::MenuItem("Abrir Proyecto")) {
                actions.openProjectRequested = true;
            }
            if (ImGui::MenuItem("Importar escena 3D")) {
                actions.importSceneRequested = true;
            }
            if (!scene.linkedBlendPath.empty()) {
                if (ImGui::MenuItem("Sincronizar desde .blend")) {
                    actions.syncLinkedBlendRequested = true;
                }
                if (ImGui::MenuItem("Cambiar .blend vinculado...")) {
                    actions.linkBlendFileRequested = true;
                }
            } else {
                if (ImGui::MenuItem("Vincular archivo .blend...")) {
                    actions.linkBlendFileRequested = true;
                }
            }
            if (ImGui::MenuItem("Anadir Luz")) {
                actions.addLightRequested = true;
            }
            if (ImGui::MenuItem("Anadir Trigger (Zona)")) {
                actions.addTriggerRequested = true;
            }
            if (ImGui::MenuItem("Anadir Trigger de Interaccion (F)")) {
                actions.addInteractTriggerRequested = true;
            }
            if (ImGui::MenuItem("Asignar Trigger de Pared", nullptr, false, hasMeshSelection)) {
                if (hasMeshSelection) {
                    actions.assignWallTriggerToSelectedRequested = true;
                    actions.targetWallTriggerObjId = selectedObject->id;
                }
            }
            if (ImGui::MenuItem("Anadir Volumen de Agua")) {
                actions.addWaterVolumeRequested = true;
            }
            if (isOgre) {
                ImGui::Separator();
                if (ImGui::MenuItem("Editar Material")) {
                    actions.openMaterialEditorRequested = true;
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Exportar Juego")) {
                actions.exportGameRequested = true;
            }
        }
        ImGui::EndPopup();
    } else {
        contextMenuOpen_ = false;
    }

    return actions;
}

void EditorUI::EndFrame() {
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

bool EditorUI::WantCaptureKeyboard() const {
    if (capturingClipId_ != 0) return true;
    return ImGui::GetIO().WantTextInput;
}

bool EditorUI::IsAnyItemActive() const {
    return ImGui::IsAnyItemActive();
}

bool EditorUI::IsPointOverInspectorPanel(float mouseX, float mouseY) const {
    if (!inspectorPanelBoundsValid_) return false;
    return mouseX >= inspectorPanelMin_.x && mouseX <= inspectorPanelMax_.x &&
           mouseY >= inspectorPanelMin_.y && mouseY <= inspectorPanelMax_.y;
}

void EditorUI::ScrollInspectorTabs(float wheelYOffset) {
    if (std::abs(wheelYOffset) < 1e-3f) return;
    const int step = (wheelYOffset < 0.0f) ? 1 : -1;
    const int nextIdx = std::clamp(activeInspectorTabIdx_ + step, 0, kInspectorTabCount - 1);
    pendingInspectorTabSelectIdx_ = nextIdx;
}

} // namespace oge
