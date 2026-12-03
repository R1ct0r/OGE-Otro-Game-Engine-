// Pestana Personaje: importacion FBX, animaciones, atajos, fisicas y camara.
// Moved verbatim from src/ui/editor_ui.cpp during the Step 3 reorganisation (no behaviour change).

#include "ui/editor_ui.hpp"

#include "physics/boge_world.hpp"
#include "physics/fego_fluid.hpp"
#include "physics/physics_world.hpp"
#include "scene/pego_demo_scenes.hpp"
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
#include "ui/ui_theme.hpp"

namespace oge {

using namespace ui_detail;

void EditorUI::DrawInspectorTabCharacter(InspectorTabContext& ctx) {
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

    activeInspectorTabIdx_ = 2;
    ImGui::TextColored(ImVec4(0.98f, 0.72f, 0.34f, 1.0f), "ALS - Personaje y Animación");
    hint("Importa tu .fbx con rig de Mixamo y manipúlalo en 3D con G / R / S.");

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
    if (ImGui::Button("Aplicar Físicas de Personaje", ImVec2(-1.0f, 26.0f))) {
        actions.applyCharacterPhysicsRequested = true;
    }
    if (ImGui::Button("Crear Cámara 3ra Persona", ImVec2(-1.0f, 26.0f))) {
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
    hint("Activa el culling con margen anti-popping en Prueba (P) y Juego Exportado cuando la cámara 3ra Persona está activa.");
    if (scene.thirdPersonCamera.enabled && scene.thirdPersonCamera.cameraCullingEnabled) {
        ImGui::SetNextItemWidth(130.0f);
        ImGui::SliderFloat("Margen Popping", &scene.thirdPersonCamera.cullingMarginMeters, 1.5f, 10.0f, "%.1f m");
    }

    if (hasChar) {
        CharacterAsset& ch = *playableChar;
        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.55f, 0.90f, 0.62f, 1.0f), "%s", ch.name.c_str());
        ImGui::TextDisabled("Huesos: %d | Vértices: %d | Clips: %d",
            static_cast<int>(ch.bones.size()),
            static_cast<int>(ch.bindVertices.size()),
            static_cast<int>(ch.animations.size()));
        ImGui::TextDisabled("Física Jolt: %s | 3ra Persona: %s",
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
                ImGui::SliderFloat("Dist. Cámara", &scene.thirdPersonCamera.distanceMeters, 1.8f, 10.0f, "%.1f m");
                ImGui::SetNextItemWidth(130.0f);
                ImGui::SliderFloat("Altura Cámara", &scene.thirdPersonCamera.heightOffsetMeters, 0.8f, 2.5f, "%.2f m");
                ImGui::SetNextItemWidth(130.0f);
                ImGui::SliderFloat("Desvio Hombro", &scene.thirdPersonCamera.shoulderOffsetMeters, -1.0f, 1.0f, "%.2f m");
            }
        }

        ImGui::Separator();
        ImGui::Text("Animaciones (%d):", static_cast<int>(ch.animations.size()));
        if (capturingClipId_ != 0) {
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f), "Pulsa una tecla o combinación (Esc cancela)...");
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
            ui::SmoothScrollCurrentWindow();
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

    if (ImGui::CollapsingHeader("Demos Personaje", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (int i = 0; i < kCharacterDemoCount; ++i) {
            char label[96];
            std::snprintf(label, sizeof(label), "%d. %s##CharDemo%d", i + 1, CharacterDemoTitle(i), i);
            if (ImGui::Button(label, ImVec2(-1.0f, 24.0f))) {
                actions.loadCharacterDemoIndex = i;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", CharacterDemoDescription(i));
            }
        }
        hint("Escenas para probar el personaje y el companero NPC. Reemplazan la escena actual: guarda tu trabajo antes. Pulsa P para jugar.");
    }
    ImGui::EndTabItem();
}

} // namespace oge
