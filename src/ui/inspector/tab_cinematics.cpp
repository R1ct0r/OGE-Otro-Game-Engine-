// Pestana Cinematicas: lista, cinematica inicial y boxes que las reproducen.

#include "ui/editor_ui.hpp"

#include <cstdio>
#include <imgui.h>
#include "ui/editor_ui_internal.hpp"
#include "ui/ui_theme.hpp"

namespace oge {

using namespace ui_detail;

void EditorUI::DrawInspectorTabCinematics(InspectorTabContext& ctx) {
    Scene& scene = ctx.scene;
    UIActions& actions = ctx.actions;
    auto hint = [](const char* text) {
        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
        ImGui::TextDisabled("%s", text);
        ImGui::PopTextWrapPos();
    };

    activeInspectorTabIdx_ = 9;
    ImGui::TextColored(ImVec4(1.0f, 0.84f, 0.30f, 1.0f), "Cinemáticas");
    if (ImGui::Button("Crear cinemática (C)", ImVec2(-1.0f, 28.0f))) actions.openCinematicMenuRequested = true;

    if (scene.cinematics.empty()) {
        hint("Todavía no hay cinemáticas en este proyecto.");
        ImGui::EndTabItem();
        return;
    }
    ImGui::Spacing();
    hint("Marca la casilla de la que inicia el juego.");
    if (!scene.FindCinematic(selectedCinematic_)) selectedCinematic_ = scene.cinematics.front().number;
    for (const auto& c : scene.cinematics) {
        ImGui::PushID(c.number);
        bool starts = (scene.startCinematicNumber == c.number);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.55f, 0.62f, 0.75f, 0.7f));
        const bool toggled = ImGui::Checkbox("##inicia", &starts);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        if (toggled) scene.startCinematicNumber = starts ? c.number : 0;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("El juego empieza con esta cinemática");
        ImGui::SameLine();
        char label[96];
        std::snprintf(label, sizeof(label), "Cinemática %d   %s · %.1f s%s", c.number, c.mode == CinematicMode::Manual ? "Manual" : "Semi-Auto",
                      c.lengthFrames / (c.fps > 1.0f ? c.fps : 24.0f), starts ? " · inicia el juego" : "");
        if (ImGui::Selectable(label, selectedCinematic_ == c.number)) selectedCinematic_ = c.number;
        ImGui::PopID();
    }

    ImGui::SeparatorText(("Cinemática " + std::to_string(selectedCinematic_)).c_str());
    if (ImGui::Button("Crear Box de Cinemática", ImVec2(-1.0f, 28.0f))) actions.createCinematicBoxNumber = selectedCinematic_;
    hint("Al entrar el personaje en el box, se reproduce esta cinemática.");
    for (auto& o : scene.objects) {
        if (o.shape != ShapeType::Trigger || o.trigger.action != TriggerActionType::PlayCinematic || o.trigger.cinematicNumber != selectedCinematic_) continue;
        ImGui::PushID(static_cast<int>(o.id));
        ImGui::BulletText("%s", o.name.c_str());
        ImGui::SameLine();
        ImGui::Checkbox("Solo una vez", &o.trigger.cinematicOnce);
        ImGui::PopID();
    }
    ImGui::Spacing();
    if (ImGui::Button("Editar", ImVec2(150.0f, 0.0f))) actions.editCinematicNumber = selectedCinematic_;
    ImGui::SameLine();
    if (ImGui::Button("Eliminar", ImVec2(-1.0f, 0.0f))) actions.deleteCinematicNumber = selectedCinematic_;
    ImGui::EndTabItem();
}

} // namespace oge
