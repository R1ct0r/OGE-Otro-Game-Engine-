// Pestana FEGO: fluidos en tiempo real, flowmaps y efectores.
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

void EditorUI::DrawInspectorTabFego(InspectorTabContext& ctx) {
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

    activeInspectorTabIdx_ = 4;
    ImGui::TextColored(ImVec4(0.28f, 0.85f, 1.0f, 1.0f), "FEGO - Fluidos en Tiempo Real (PS2)");
    hint("Inspirado en Cell Fluids: dominio celular 2.5D + emisores, drenajes, fluido inicial y efectores.");

    ImGui::Checkbox("Simulación FEGO Activa", &scene.fegoSimulationActive);
    if (ImGui::Button("Reiniciar / Recalcular Fluido", ImVec2(-1.0f, 24.0f))) {
        actions.fegoRebuildRequested = true;
    }

    ImGui::Separator();
    ImGui::TextDisabled("Organización en Espacio 3D (G / R / S / Supr):");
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
    if (ImGui::Button("Efector / Obstáculo", ImVec2(142.0f, 23.0f))) {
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
    hint("Clic derecho en una malla/objeto 3D -> 'Interactúa con Fluidos' para que su porción dentro del box afecte al agua.");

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
        hint("Hornea la simulación actual como Flowmap continuo (cascadas, fuentes, ríos infinitos) con soporte interactivo.");

        const char* fegoPresets[] = {
            "Agua PS2 (Río / Olas)", "Lava PS2 (Emisiva)", "Petróleo / Lodo Viscoso", "Ácido Retro", "Personalizado"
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
        if (ImGui::SliderFloat("Tamaño X", &fd.sizeX, 2.0f, 40.0f, "%.1f m")) fd.resetRequested = true;
        ImGui::SetNextItemWidth(135.0f);
        if (ImGui::SliderFloat("Tamaño Y", &fd.sizeY, 2.0f, 40.0f, "%.1f m")) fd.resetRequested = true;
        ImGui::SetNextItemWidth(135.0f);
        if (ImGui::SliderFloat("Prof. Max", &fd.maxDepth, 1.0f, 12.0f, "%.1f m")) fd.resetRequested = true;

        ImGui::SetNextItemWidth(135.0f);
        ImGui::SliderFloat("Escala Tiempo", &fd.timeScale, 0.1f, 2.5f, "%.2fx");
        ImGui::SetNextItemWidth(135.0f);
        if (ImGui::SliderFloat("Vel. Flujo", &fd.flowSpeed, 0.5f, 16.0f, "%.1f")) fd.preset = FegoPs2Preset::Custom;
        ImGui::SetNextItemWidth(135.0f);
        if (ImGui::SliderFloat("Amortiguación", &fd.damping, 0.0f, 0.6f, "%.2f")) fd.preset = FegoPs2Preset::Custom;
        ImGui::SetNextItemWidth(135.0f);
        if (ImGui::SliderFloat("Viscosidad", &fd.velocitySmooth, 0.0f, 0.85f, "%.2f")) fd.preset = FegoPs2Preset::Custom;
        ImGui::Checkbox("Rellenar Bordes (Fill Sides)", &fd.fillSides);

        if (ImGui::CollapsingHeader("Apariencia, Espuma y Salpicaduras PS2")) {
            ImGui::SliderFloat("Espuma Rate", &fd.foamRate, 0.0f, 2.0f, "%.2f");
            ImGui::SliderFloat("Disolución Espuma", &fd.foamDissolveSpeed, 0.1f, 2.5f, "%.2f");
            ImGui::SliderFloat("Ondas Noise PS2", &fd.waveNoiseAmp, 0.0f, 0.15f, "%.3f");
            ImGui::SliderFloat("Transparencia", &fd.alpha, 0.2f, 1.0f, "%.2f");
            ImGui::SliderFloat("Emisivo (Lava)", &fd.emissiveBoost, 0.0f, 2.0f, "%.2f");
            ImGui::ColorEdit3("Color Profundo", &fd.deepColor.x, ImGuiColorEditFlags_NoInputs);
            ImGui::ColorEdit3("Color Somero", &fd.shallowColor.x, ImGuiColorEditFlags_NoInputs);
            ImGui::ColorEdit3("Color Espuma", &fd.foamColor.x, ImGuiColorEditFlags_NoInputs);
            ImGui::Checkbox("Salpicaduras PS2", &fd.enableSplashes);
            if (fd.enableSplashes) {
                ImGui::SliderFloat("Cant. Salpicaduras", &fd.splashRate, 0.05f, 1.5f, "%.2f");
                ImGui::SliderFloat("Tamaño Gota", &fd.splashScale, 0.04f, 0.35f, "%.2f m");
                ImGui::SliderFloat("Impulso Salp.", &fd.splashVelocityScale, 0.2f, 2.5f, "%.2f");
            }
        }
    } else {
        hint("Agrega un Contenedor FEGO para iniciar la simulación de fluidos.");
    }
    ImGui::EndTabItem();
}

} // namespace oge
