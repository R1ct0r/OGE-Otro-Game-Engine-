#include "ui/editor_ui.hpp"
#include "ui/editor_ui_internal.hpp"
#include "ui/ui_theme.hpp"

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

using namespace ui_detail;

bool EditorUI::Initialize(GLFWwindow* window) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();

    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;

    ui::LoadEditorFonts();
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
    ui::ApplyEditorTheme();
}

bool EditorUI::WantCaptureMouse() const {
    return contextMenuOpen_ || mouseOverNodeEditor_ || ImGui::GetIO().WantCaptureMouse;
}

void EditorUI::ShowStatus(const std::string& message, bool isError) {
    if (message != toastText_ || toastTimer_ <= 0.0f) {
        toastAge_ = 0.0f; // new message: play the slide/fade-in again
    }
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
    ui::CaptureWheelForSmoothScroll();
    ImGui::NewFrame();
}

void EditorUI::DrawRenderModeSwitch(RenderMode renderMode, UIActions& actions) {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float target = static_cast<float>(static_cast<int>(renderMode)) * 0.5f; // 0 NOGRE, 0.5 OGRE, 1 NOGE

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
        ui::DrawWindowShadow();
        // Each click moves to the next engine: NOGRE -> OGRE -> NOGE -> NOGRE
        const float posT = ui::Animate(ImGui::GetID("##OGRE_ToggleAnim"), target, 16.0f);
        const ImVec4 textOn = ImGui::GetStyleColorVec4(ImGuiCol_Text);
        const ImVec4 textOff = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
        auto lerpVec = [](const ImVec4& a, const ImVec4& b, float t) {
            return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
        };
        auto closeTo = [&](float at) { return std::clamp(1.0f - std::abs(posT - at) * 2.0f, 0.0f, 1.0f); };
        ImGui::TextColored(lerpVec(textOff, textOn, closeTo(0.0f)), "NOGRE");
        ImGui::SameLine(0.0f, 8.0f);

        const ImVec2 p = ImGui::GetCursorScreenPos();
        constexpr float kSwitchW = 52.0f;
        constexpr float kSwitchH = 19.0f;
        if (ImGui::InvisibleButton("##OGRE_Toggle", ImVec2(kSwitchW, kSwitchH))) {
            actions.toggleRenderModeRequested = true;
        }
        const bool hovered = ImGui::IsItemHovered();
        const float hoverT = ui::Animate(ImGui::GetID("##OGRE_ToggleHover"), hovered ? 1.0f : 0.0f, 20.0f);
        if (hovered) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImGui::SetTooltip("Motor de render: %s (clic para pasar al siguiente)", RenderModeName(renderMode));
        }

        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImU32 offCol = ui::LerpColor(IM_COL32(58, 62, 74, 255), IM_COL32(78, 84, 98, 255), hoverT);
        const ImU32 ogreCol = ui::LerpColor(IM_COL32(64, 114, 224, 255), IM_COL32(82, 134, 245, 255), hoverT);
        const ImU32 nogeCol = ui::LerpColor(IM_COL32(36, 150, 112, 255), IM_COL32(48, 172, 130, 255), hoverT);
        const ImU32 trackCol = posT < 0.5f ? ui::LerpColor(offCol, ogreCol, posT * 2.0f) : ui::LerpColor(ogreCol, nogeCol, (posT - 0.5f) * 2.0f);
        draw->AddRectFilled(p, ImVec2(p.x + kSwitchW, p.y + kSwitchH), trackCol, kSwitchH * 0.5f);
        draw->AddRect(p, ImVec2(p.x + kSwitchW, p.y + kSwitchH), IM_COL32(255, 255, 255, 35), kSwitchH * 0.5f);

        const float knobR = (kSwitchH - 5.0f) * 0.5f;
        const float knobOffX = p.x + knobR + 3.0f;
        const float knobOnX = p.x + kSwitchW - knobR - 3.0f;
        for (int i = 0; i < 3; ++i) { // The three stops
            const float x = knobOffX + (knobOnX - knobOffX) * static_cast<float>(i) * 0.5f;
            draw->AddCircleFilled(ImVec2(x, p.y + kSwitchH * 0.5f), 1.6f, IM_COL32(255, 255, 255, 70));
        }
        const float knobX = knobOffX + (knobOnX - knobOffX) * posT;
        draw->AddCircleFilled(ImVec2(knobX, p.y + kSwitchH * 0.5f + 1.0f), knobR, IM_COL32(0, 0, 0, 60));
        draw->AddCircleFilled(ImVec2(knobX, p.y + kSwitchH * 0.5f), knobR, IM_COL32(242, 245, 250, 255));

        ImGui::SameLine(0.0f, 8.0f);
        ImGui::TextColored(lerpVec(textOff, ImVec4(0.45f, 0.72f, 1.0f, 1.0f), closeTo(0.5f)), "OGRE");
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::TextColored(lerpVec(textOff, ImVec4(0.42f, 0.90f, 0.70f, 1.0f), closeTo(1.0f)), "NOGE");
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

    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ui::AppearFade("##OGE_OgrePostFx"));
    if (ImGui::Begin("##OGE_OgrePostFx", nullptr, kPanelFlags)) {
        ui::DrawWindowShadow();
        postFxPanelBottomY_ = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y - viewport->WorkPos.y;
        ImGui::TextColored(ImVec4(0.45f, 0.72f, 1.0f, 1.0f), "Efectos OGRE (PS2)");
        ImGui::Separator();
        ImGui::SetNextItemWidth(155.0f);
        ImGui::SliderFloat("Bloom", &bloomIntensity, 0.0f, 2.0f, "%.2f");
        ImGui::SetNextItemWidth(155.0f);
        ImGui::SliderFloat("Blur", &blurIntensity, 0.0f, 1.0f, "%.2f");
    }
    ImGui::End();
    ImGui::PopStyleVar();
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
        ui::DrawWindowShadow();
        ImGui::TextColored(ImVec4(0.75f, 0.86f, 1.0f, 1.0f), "Outliner");
        ImGui::SameLine();
        ImGui::TextDisabled("(%d)", static_cast<int>(scene.objects.size()));
        if (!scene.linkedBlendPath.empty()) {
            ImGui::SameLine(panelW - 82.0f);
            if (ImGui::SmallButton("Sync")) {
                actions.syncLinkedBlendRequested = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Sincronización automática activa con:\n%s\n(Click para resincronizar ahora)", scene.linkedBlendPath.c_str());
            }
        } else {
            ImGui::SameLine(panelW - 142.0f);
            if (ImGui::SmallButton("Vincular .blend")) {
                actions.linkBlendFileRequested = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Selecciona el .blend original de Blender para sincronizar cambios automáticamente");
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
                ui::SmoothScrollCurrentWindow();
                std::unordered_set<uint32_t> presentIds;
                presentIds.reserve(scene.objects.size());
                for (const auto& o : scene.objects) {
                    presentIds.insert(o.id);
                }
                std::unordered_set<uint32_t> drawnIds;
                drawnIds.reserve(scene.objects.size());

                auto drawRow = [&](const SceneObject& o, int depth) {
                    const bool isSel = (selectedObject != nullptr && selectedObject->id == o.id) ||
                                       std::find(multiSelection_.begin(), multiSelection_.end(), o.id) != multiSelection_.end();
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
                        actions.selectAddRequested = ImGui::GetIO().KeyShift || ImGui::GetIO().KeyCtrl;
                    }
                    if (ImGui::IsItemHovered() && multiSelection_.size() > 1 && isSel) ImGui::SetTooltip("Shift + clic: quitar de la selección");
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
    outlinerBottomY_ = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y - viewport->WorkPos.y;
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

    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ui::AppearFade("##OGE_LightPanel"));
    if (ImGui::Begin("##OGE_LightPanel", nullptr, kPanelFlags)) {
        ui::DrawWindowShadow();
        ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.28f, 1.0f), "Luz: %s", lightObj.name.c_str());
        ImGui::Separator();

        const char* types[] = {"Punto (Point)", "Sol (Sun)", "Foco (Spot)", "Área"};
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
            ImGui::SliderFloat("Ángulo", &lightObj.light.spotAngleDeg, 10.0f, 135.0f, "%.0f deg");
            ImGui::SetNextItemWidth(155.0f);
            ImGui::SliderFloat("Suavizado", &lightObj.light.spotBlend, 0.0f, 1.0f, "%.2f");
        }
        ImGui::Checkbox("Proyectar sombras", &lightObj.light.castShadows);

        ImGui::Separator();
        ImGui::TextDisabled("G: Mover | R: Rotar | I: Keyframe");
    }
    ImGui::End();
    ImGui::PopStyleVar();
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

    if (ImGui::Begin("##OGE_PegoAudioPanel", nullptr, kPanelFlags)) {
        ui::DrawWindowShadow();
        ui::SmoothScrollCurrentWindow();
        const ImVec2 winPos = ImGui::GetWindowPos();
        const ImVec2 winSz = ImGui::GetWindowSize();
        inspectorPanelMin_ = glm::vec2(winPos.x, winPos.y);
        inspectorPanelMax_ = glm::vec2(winPos.x + winSz.x, winPos.y + winSz.y);
        inspectorPanelBoundsValid_ = (winSz.x > 10.0f && winSz.y > 10.0f);

        auto tabFlagsFor = [&](int idx) -> ImGuiTabItemFlags {
            return (pendingInspectorTabSelectIdx_ == idx) ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
        };

        InspectorTabContext tabCtx{scene, selectedObject, materials, textures, renderMode,
                                   ogreBloomIntensity, ogreBlurIntensity, topY, actions};
        if (ImGui::BeginTabBar("##OGE_InspectorTabs", ImGuiTabBarFlags_FittingPolicyScroll)) {
            if (ImGui::BeginTabItem("PEGO", nullptr, tabFlagsFor(0))) {
                PushInspectorTabFade(0);
                DrawInspectorTabPego(tabCtx);
                ImGui::PopStyleVar();
            }

            if (ImGui::BeginTabItem("Audio", nullptr, tabFlagsFor(1))) {
                PushInspectorTabFade(1);
                DrawInspectorTabAudio(tabCtx);
                ImGui::PopStyleVar();
            }

            if (ImGui::BeginTabItem("Personaje", nullptr, tabFlagsFor(2))) {
                PushInspectorTabFade(2);
                DrawInspectorTabCharacter(tabCtx);
                ImGui::PopStyleVar();
            }

            if (ImGui::BeginTabItem("Entorno", nullptr, tabFlagsFor(3))) {
                PushInspectorTabFade(3);
                DrawInspectorTabEnvironment(tabCtx);
                ImGui::PopStyleVar();
            }

            if (ImGui::BeginTabItem("FEGO", nullptr, tabFlagsFor(4))) {
                PushInspectorTabFade(4);
                DrawInspectorTabFego(tabCtx);
                ImGui::PopStyleVar();
            }

            if (ImGui::BeginTabItem("BOGE", nullptr, tabFlagsFor(5))) {
                PushInspectorTabFade(5);
                DrawInspectorTabBoge(tabCtx);
                ImGui::PopStyleVar();
            }

            if (ImGui::BeginTabItem("ZEGO", nullptr, tabFlagsFor(6))) {
                PushInspectorTabFade(6);
                DrawInspectorTabZego(tabCtx);
                ImGui::PopStyleVar();
            }

            // The engine tab: OGRE's settings, or NOGE's while NOGE is active (same place, same id)
            const bool nogeTab = renderMode == RenderMode::NOGE;
            if (ImGui::BeginTabItem(nogeTab ? "NOGE###EngineTab" : "OGRE###EngineTab", nullptr, tabFlagsFor(7))) {
                PushInspectorTabFade(7);
                if (nogeTab) DrawInspectorTabNoge(tabCtx);
                else DrawInspectorTabOgre(tabCtx);
                ImGui::PopStyleVar();
            }

            if (ImGui::BeginTabItem("NPCs", nullptr, tabFlagsFor(8))) {
                PushInspectorTabFade(8);
                DrawInspectorTabNpcs(tabCtx);
                ImGui::PopStyleVar();
            }

            if (ImGui::BeginTabItem("Cinemáticas", nullptr, tabFlagsFor(9))) {
                PushInspectorTabFade(9);
                DrawInspectorTabCinematics(tabCtx);
                ImGui::PopStyleVar();
            }
            pendingInspectorTabSelectIdx_ = -1;
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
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
        ui::DrawWindowShadow();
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
                "Espacio: Play  |  P: Modo Prueba  |  Shift+A / Click Der: Menú  |  Ctrl+S: Guardar"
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
            ImVec2(playX + badgeW * 0.5f, p0.y + ImGui::GetFontSize() + 2.0f),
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
        ui::InlineDivider();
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
            ui::DrawWindowShadow();
            ImGui::TextColored(ImVec4(0.45f, 0.88f, 0.56f, 1.0f), "MODO PRUEBA");
            drawFpsStat();
            ui::InlineDivider();
            ImGui::TextDisabled("ESC: Salir");
            ui::InlineDivider();
            ImGui::TextDisabled("WASD / Ratón: Cámara");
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
        ui::DrawWindowShadow();
        ImGui::TextColored(ui::kAccentText, "OGE");
        ui::InlineDivider();
        ImGui::Text("%s", scene.name.c_str());

        if (!materialEditorOpen) {
            ui::InlineDivider();
            ImGui::TextDisabled("Sistema Métrico (1u = 1m)");
        }

        if (!scene.objects.empty()) {
            ui::InlineDivider();
            ImGui::TextDisabled("t = %.1fs", simulationTimeSec);
        }

        drawFpsStat();

        if (!viewportViewLabel_.empty()) {
            ui::InlineDivider();
            ImGui::TextColored(ImVec4(0.55f, 0.80f, 1.0f, 1.0f), "%s", viewportViewLabel_.c_str());
        }

        if (selectedObject != nullptr) {
            ui::InlineDivider();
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
                ui::InlineDivider();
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
            ui::InlineDivider();
            ImGui::TextColored(
                ImVec4(0.42f, 0.96f, 0.48f, 1.0f),
                "PINTAR PASTO [Click Izq: Pintar | Click Der/Shift: Borrar | ENTER: Salir]"
            );
        }
        if (wireframeMode) {
            ui::InlineDivider();
            ImGui::TextColored(
                ImVec4(1.0f, 0.72f, 0.28f, 1.0f),
                "WIREFRAME [H]"
            );
        }
        if (materialAssignObjectId != 0) {
            ui::InlineDivider();
            ImGui::TextColored(
                ImVec4(1.0f, 0.62f, 0.22f, 1.0f),
                "ASIGNADOR MATERIALES [Q] (%d caras | Click/Caja: Selec | A: Todo | Shift: + | Ctrl: - | 1-9: Slot | Q: Salir)",
                materialAssignFaceCount
            );
        }
        if (audioEyedropperSourceId_ != 0) {
            ui::InlineDivider();
            ImGui::TextColored(
                ImVec4(0.32f, 0.88f, 1.0f, 1.0f),
                "CUENTAGOTAS AUDIO [Click Izq sobre Box Trigger en 3D | ESC: Cancelar]"
            );
        }
    }
    ImGui::End();

    DrawRenderModeSwitch(renderMode, actions);

    float sidePanelTopTarget = 56.0f;
    if (renderMode == RenderMode::OGRE) {
        DrawOgrePostFxPanel(ogreBloomIntensity, ogreBlurIntensity);
        // Below the effects panel, whatever its real height is (font / theme changes can't overlap them).
        sidePanelTopTarget = std::max(148.0f, postFxPanelBottomY_ + 8.0f);
    }
    // Glide instead of jumping when the OGRE panel appears or disappears.
    const float sidePanelTopY = ui::Animate(ImGui::GetID("##OGE_SidePanelTop"), sidePanelTopTarget, 18.0f);

    if (selectedObject != nullptr && selectedObject->shape == ShapeType::Light) {
        DrawLightPropertiesPanel(*selectedObject, 56.0f);
    }

    // Always-visible independent Blender-style Outliner panel
    DrawOutlinerPanel(scene, selectedObject, vpLeftX - viewport->WorkPos.x, 56.0f, actions);
    DrawProceduralPanel(scene, selectedObject, vpLeftX - viewport->WorkPos.x, outlinerBottomY_ + 8.0f, actions);

    // Always-visible tabbed PEGO, Audio, Entorno, Personaje, FEGO, BOGE & OGRE panel
    DrawPegoAndAudioPanel(scene, selectedObject, materials, textures, renderMode, ogreBloomIntensity, ogreBlurIntensity, sidePanelTopY, actions);

    if (matAssignBoxActive) { // Faces in the Material Assigner, or objects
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
        toastAge_ += deltaTime;
        const float inT = ui::EaseOutCubic(toastAge_ / 0.22f);
        const float outT = std::clamp(toastTimer_ / 0.35f, 0.0f, 1.0f);
        ImGui::SetNextWindowPos(
            ImVec2(vpLeftX + vpWidth * 0.5f, viewport->WorkPos.y + 58.0f - (1.0f - inT) * 10.0f),
            ImGuiCond_Always,
            ImVec2(0.5f, 0.0f)
        );
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, inT * outT);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f, 8.0f));
        if (ImGui::Begin("##OGE_StatusToast", nullptr, kOverlayFlags)) {
            ui::DrawWindowShadow();
            const ImVec4 col = toastIsError_
                ? ImVec4(1.0f, 0.42f, 0.38f, 1.0f)
                : ImVec4(0.45f, 0.88f, 0.56f, 1.0f);
            // Coloured accent bar on the left edge of the notification.
            const ImVec2 wp = ImGui::GetWindowPos();
            const ImVec2 ws = ImGui::GetWindowSize();
            ImGui::GetWindowDrawList()->AddRectFilled(
                ImVec2(wp.x + 7.0f, wp.y + 7.0f), ImVec2(wp.x + 10.0f, wp.y + ws.y - 7.0f),
                ImGui::GetColorU32(col), 2.0f);
            ImGui::TextColored(col, "%s", toastText_.c_str());
        }
        ImGui::End();
        ImGui::PopStyleVar(2);
    }

    actions.timelineChanged = DrawTimelineBar(scene, selectedObject, vpLeftX, vpWidth);

    if (openContextMenu) {
        contextMenuForObject_ = (selectedObject != nullptr);
        contextMenuObjectName_ = selectedObject ? selectedObject->name : "";
        ImGui::OpenPopup("OGE_ContextMenu");
    }

    const bool isOgre = (renderMode != RenderMode::Normal); // OGRE and NOGE share the materials
    bool hasFluidBox = false;
    for (const auto& scObj : scene.objects) {
        if (scObj.shape == ShapeType::Fluid && scObj.fluid.role == FegoFluidRole::Container) {
            hasFluidBox = true;
            break;
        }
    }

    const bool contextMenuVisible = ImGui::IsPopupOpen("OGE_ContextMenu");
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, contextMenuVisible ? ui::AppearFade("OGE_ContextMenu", 0.12f) : 1.0f);
    ImGui::SetNextWindowSize(ImVec2(225.0f, 0.0f), ImGuiCond_Always);
    if (ImGui::BeginPopup("OGE_ContextMenu")) {
        ui::DrawWindowShadow();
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
                if (ImGui::MenuItem("Interactúa con Fluidos", nullptr, selectedObject->interactsWithFluid, hasFluidBox)) {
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
            if (ImGui::MenuItem("Añadir Luz")) {
                actions.addLightRequested = true;
            }
            if (ImGui::MenuItem("Añadir Trigger (Zona)")) {
                actions.addTriggerRequested = true;
            }
            if (ImGui::MenuItem("Añadir Trigger de Interacción (F)")) {
                actions.addInteractTriggerRequested = true;
            }
            if (ImGui::MenuItem("Asignar Trigger de Pared", nullptr, false, hasMeshSelection)) {
                if (hasMeshSelection) {
                    actions.assignWallTriggerToSelectedRequested = true;
                    actions.targetWallTriggerObjId = selectedObject->id;
                }
            }
            if (ImGui::MenuItem("Añadir Volumen de Agua")) {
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
    ImGui::PopStyleVar();

    return actions;
}

void EditorUI::PushInspectorTabFade(int tabIdx) {
    // Short fade + slide when the visible inspector tab changes. Paired with ImGui::PopStyleVar().
    if (tabIdx != tabFadeIdx_) {
        tabFadeIdx_ = tabIdx;
        tabFadeT_ = 0.0f;
    } else {
        tabFadeT_ += ImGui::GetIO().DeltaTime;
    }
    const float t = ui::EaseOutCubic(tabFadeT_ / 0.18f);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * (0.2f + 0.8f * t));
    if (t < 1.0f) {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (1.0f - t) * 6.0f);
    }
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
