// Pestana BOGE: destruccion con NVIDIA Blast.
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
#include "ui/ui_theme.hpp"

namespace oge {

using namespace ui_detail;

void EditorUI::DrawInspectorTabBoge(InspectorTabContext& ctx) {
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

    activeInspectorTabIdx_ = 5;
    ImGui::TextColored(ImVec4(1.0f, 0.56f, 0.24f, 1.0f), "BOGE - Destrucción (NVIDIA Blast)");
    hint("Fractura Voronoi real integrada con colisiones dinámicas de PEGO y acciones del personaje.");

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
            "Rápida (Ligera)",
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
        hint("Impulso mínimo de un objeto dinámico de PEGO para fracturar este objeto.");
        ImGui::SetNextItemWidth(135.0f);
        ImGui::SliderFloat("Radio Daño", &selectedObject->boge.damageRadiusMeters, 0.3f, 8.0f, "%.2f m");
        ImGui::SetNextItemWidth(135.0f);
        ImGui::SliderFloat("Dispersión", &selectedObject->boge.scatterImpulse, 0.0f, 20.0f, "%.1f");
        ImGui::SetNextItemWidth(135.0f);
        ImGui::SliderFloat("Masa Trozos", &selectedObject->boge.fragmentMassScale, 0.1f, 5.0f, "%.2fx");
        if (ImGui::Checkbox("Anclar Base (Estructura)", &selectedObject->boge.supportAnchoredBase)) {
            actions.bogeRebuildRequested = true;
            actions.targetBogeObjId = selectedObject->id;
        }
        ImGui::Checkbox("Precalcular y Desvanecer Trozos", &selectedObject->boge.prebakedDebrisFadeOut);
        hint("Si está activo, calcula la trayectoria física exacta al romperse, desactiva las colisiones en vivo de las piezas y las desvanece suavemente al quedar quietas. Si está desactivado, conservan colisiones físicas normales.");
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
            ImGui::SetTooltip("Añadir acción del personaje que rompe este destructible.");
        }

        if (ImGui::BeginPopup("##OGE_BogeAddActionPopup")) {
            ui::DrawWindowShadow();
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
            ui::SmoothScrollCurrentWindow();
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
                ImGui::TextDisabled("Lista vacía. Pulsa + para añadir acciones.");
            }
        }
        ImGui::EndChild();
    } else {
        hint("Pulsa 'Convertir en Destructible' para aplicar fractura Voronoi Blast (también interactúa con objetos dinámicos de PEGO).");
    }
    ImGui::Separator();
    if (ImGui::Button("Cargar Escena Demo Destrucción", ImVec2(-1.0f, 24.0f))) {
        actions.loadBogeDemoRequested = true;
    }
    hint("Abre una arena lista con muro rompible, esfera PEGO, ariete cinemático y choque mutuo (pulsa P).");
    ImGui::EndTabItem();
}

} // namespace oge
