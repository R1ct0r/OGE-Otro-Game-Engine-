// Pestana Entorno: lluvia PS2 y sistema de pasto.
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

namespace oge {

using namespace ui_detail;

void EditorUI::DrawInspectorTabEnvironment(InspectorTabContext& ctx) {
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

    activeInspectorTabIdx_ = 3;
    ImGui::TextColored(ImVec4(0.45f, 0.88f, 0.98f, 1.0f), "Clima y Vegetación PS2");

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
        ImGui::SliderFloat("Vel. Caída", &scene.rain.fallSpeed, 6.0f, 38.0f, "%.1f m/s");
        ImGui::SetNextItemWidth(140.0f);
        ImGui::DragFloat2("Viento X/Y", &scene.rain.windXY.x, 0.1f, -15.0f, 15.0f, "%.1f");
        ImGui::SetNextItemWidth(140.0f);
        ImGui::SliderFloat("Largo Gota PS2", &scene.rain.streakLengthMeters, 0.15f, 2.0f, "%.2f m");
        ImGui::SetNextItemWidth(140.0f);
        ImGui::SliderFloat("Salpicaduras", &scene.rain.splashIntensity, 0.0f, 1.0f, "%.2f");
        ImGui::SetNextItemWidth(140.0f);
        ImGui::SliderFloat("Niebla / Clima PS2", &scene.rain.fogInfluence, 0.0f, 1.0f, "%.2f");
        ImGui::SetNextItemWidth(140.0f);
        ImGui::SliderFloat("Brillo Húmedo", &scene.rain.wetnessGloss, 0.0f, 1.0f, "%.2f");
        ImGui::SetNextItemWidth(140.0f);
        ImGui::SliderFloat("Opacidad Lluvia", &scene.rain.alpha, 0.10f, 0.95f, "%.2f");
        ImGui::ColorEdit3("Tinte Lluvia", &scene.rain.color.x, ImGuiColorEditFlags_NoInputs);
        hint("Efecto PS2 con estelas envolventes a cámara, impactos en suelo y niebla atmosférica.");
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
        ImGui::TextDisabled("Tamaño: %.1fx%.1fx%.1f m | Sup: %.1f m2",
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
        hint("No dibuja pasto dentro ni detrás de objetos sólidos (con margen de seguridad anti-popping).");
        if (gr.objectCullingEnabled) {
            ImGui::SetNextItemWidth(135.0f);
            ImGui::SliderFloat("Margen Culling", &gr.cullingMarginMeters, 0.4f, 4.0f, "%.2f m");
        }
        hint("El pasto se aparta solo al pasar el personaje, los NPC y los objetos dinamicos (cajas, pelotas).");
    }

    if (ImGui::CollapsingHeader("Demos Entorno", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (int i = 0; i < kEnvironmentDemoCount; ++i) {
            char label[96];
            std::snprintf(label, sizeof(label), "%d. %s##EnvDemo%d", i + 1, EnvironmentDemoTitle(i), i);
            if (ImGui::Button(label, ImVec2(-1.0f, 24.0f))) {
                actions.loadEnvironmentDemoIndex = i;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", EnvironmentDemoDescription(i));
            }
        }
        hint("Escenas de muestra de lluvia y pasto. Reemplazan la escena actual: guarda tu trabajo antes. Pulsa P para jugar.");
    }
    ImGui::EndTabItem();
}

} // namespace oge
