// Pestana NPCs: companero (importacion y comportamiento).
// Moved verbatim from src/ui/editor_ui.cpp during the Step 3 reorganisation (no behaviour change).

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
#include "ui/editor_ui_internal.hpp"

namespace oge {

using namespace ui_detail;

void EditorUI::DrawInspectorTabNpcs(InspectorTabContext& ctx) {
    [[maybe_unused]] Scene& scene = ctx.scene;
    [[maybe_unused]] SceneObject*& selectedObject = ctx.selectedObject;
    [[maybe_unused]] const OgreMaterialLibrary& materials = ctx.materials;
    [[maybe_unused]] const TextureManager& textures = ctx.textures;
    [[maybe_unused]] RenderMode& renderMode = ctx.renderMode;
    [[maybe_unused]] float& ogreBloomIntensity = ctx.ogreBloomIntensity;
    [[maybe_unused]] float& ogreBlurIntensity = ctx.ogreBlurIntensity;
    [[maybe_unused]] float& topY = ctx.topY;
    [[maybe_unused]] UIActions& actions = ctx.actions;

    [[maybe_unused]] auto hint = [](const char* text) {
        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
        ImGui::TextDisabled("%s", text);
        ImGui::PopTextWrapPos();
    };

    activeInspectorTabIdx_ = 8;
    ImGui::TextColored(ImVec4(0.45f, 0.96f, 0.65f, 1.0f), "NPCs - Compañero IA (Mixamo)");
    hint("Importa un personaje riggeado (Mixamo .fbx) y su carpeta de animaciones.");

    if (fbxImportBusy_) {
        ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.28f, 1.0f), "Importando FBX en segundo plano...");
    }

    SceneObject* npcObj = scene.FindNpcObject();
    CharacterAsset* npcChar = scene.FindNpcCharacterAsset();

    if (fbxImportBusy_) ImGui::BeginDisabled();
    if (ImGui::Button("Importar Compañero (.fbx)", ImVec2(-1.0f, 28.0f))) {
        actions.importNpcFbxRequested = true;
    }
    if (fbxImportBusy_) ImGui::EndDisabled();

    const bool disableNpcAnim = (npcChar == nullptr) || fbxImportBusy_;
    if (disableNpcAnim) ImGui::BeginDisabled();
    if (ImGui::Button("Importar Animaciones Compañero (.fbx)", ImVec2(-1.0f, 26.0f))) {
        actions.importNpcAnimationsFolderRequested = true;
    }
    if (disableNpcAnim) ImGui::EndDisabled();

    if (!npcObj || !npcChar) ImGui::BeginDisabled();
    if (ImGui::Button("Aplicar Físicas de Compañero", ImVec2(-1.0f, 26.0f))) {
        actions.applyNpcPhysicsRequested = true;
    }
    if (!npcObj || !npcChar) ImGui::EndDisabled();

    if (npcObj && npcChar) {
        ImGui::Separator();
        ImGui::Checkbox("Compañero Activo", &npcObj->npc.enabled);
        ImGui::TextColored(ImVec4(0.55f, 0.94f, 0.72f, 1.0f), "%s", npcChar->name.c_str());
        ImGui::TextDisabled("Huesos: %d | Clips: %d | Física: %s",
            static_cast<int>(npcChar->bones.size()),
            static_cast<int>(npcChar->animations.size()),
            npcChar->characterPhysicsApplied ? "Activa" : "Pendiente");
        ImGui::SetNextItemWidth(135.0f);
        ImGui::SliderFloat("Dist. Compañero", &npcObj->npc.followDistanceMeters, 1.2f, 6.0f, "%.1f m");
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
        hint("Importa X Bot.fbx u otra malla Mixamo para crear tu Compañero.");
    }
    ImGui::EndTabItem();
}

} // namespace oge
