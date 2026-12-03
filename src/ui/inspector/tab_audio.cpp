// Pestana Audio: fuentes de sonido general / localizado y vinculos con triggers.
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

void EditorUI::DrawInspectorTabAudio(InspectorTabContext& ctx) {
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

    activeInspectorTabIdx_ = 1;
    ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "Sistema de Audio 3D");
    hint("Crea objetos de sonido en el viewport (muévelos con G + X/Y/Z).");

    if (ImGui::Button("Sonido General", ImVec2(128.0f, 28.0f))) {
        actions.addGeneralAudioRequested = true;
    }
    ImGui::SameLine();
    if (ImGui::Button("Sonido Localizado", ImVec2(134.0f, 28.0f))) {
        actions.addLocalizedAudioRequested = true;
    }
    hint("General: mismo nivel siempre. Localizado: se atenúa por distancia y mallas que lo tapan.");

    ImGui::Separator();

    // Always-visible selectable list of all Audio sources in the scene
    int audioCount = 0;
    for (const auto& ao : scene.objects) {
        if (ao.shape == ShapeType::Audio) ++audioCount;
    }
    ImGui::TextDisabled("Fuentes de Audio (%d):", audioCount);
    if (ImGui::BeginChild("##OGE_AudioSourceList", ImVec2(-1.0f, 88.0f), true)) {
        ui::SmoothScrollCurrentWindow();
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
            ImGui::SliderFloat("Oclusión", &selectedObject->audio.occlusionDamping, 0.0f, 1.0f, "%.2f");
            hint("Cuánto atenúa cada malla u obstáculo que bloquea el sonido. Tras un muro además se oye apagado (sin agudos).");
            ImGui::Text("Nivel: %.0f%% | Obstáculos: %d",
                selectedObject->audio.effectiveGain * 100.0f,
                selectedObject->audio.occludingHits);
            if (selectedObject->audio.occludingHits > 0) {
                ImGui::Text("Apagado por muros: agudos hasta %.0f Hz", selectedObject->audio.muffleCutoffHz);
            }
        } else {
            hint("Emite siempre a volumen constante sin atenuación ni oclusión.");
            ImGui::Text("Nivel: %.0f%%", selectedObject->audio.effectiveGain * 100.0f);
        }
    } else if (audioCount > 0) {
        hint("Selecciona una fuente de audio en la lista superior o en el espacio 3D.");
    }

    if (ImGui::CollapsingHeader("Demos Sonido", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (int i = 0; i < kSoundDemoCount; ++i) {
            char label[96];
            std::snprintf(label, sizeof(label), "%d. %s##SoundDemo%d", i + 1, SoundDemoTitle(i), i);
            if (ImGui::Button(label, ImVec2(-1.0f, 24.0f))) {
                actions.loadSoundDemoIndex = i;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", SoundDemoDescription(i));
            }
        }
        hint("Escena de muestra de sonido. Reemplaza la escena actual: guarda tu trabajo antes. Pulsa P para jugar.");
    }
    ImGui::EndTabItem();
}

} // namespace oge
