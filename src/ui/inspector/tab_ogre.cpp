// Pestana OGRE: perfiles PS2, post-proceso, texturas, horneado y GodRays.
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

void EditorUI::DrawInspectorTabOgre(InspectorTabContext& ctx) {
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

    activeInspectorTabIdx_ = 7;
    auto& og = scene.ogreSettings;
    ImGui::TextColored(ImVec4(0.45f, 0.78f, 1.0f, 1.0f), "OGRE Render Engine (PS2 EE+GS)");
    if (renderMode != RenderMode::OGRE) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.42f, 0.72f, 1.0f));
        if (ImGui::Button("Activar Motor OGRE (PS2)", ImVec2(-1.0f, 24.0f))) {
            actions.renderModeRequest = static_cast<int>(RenderMode::OGRE);
        }
        ImGui::PopStyleColor();
        hint("Cambia la vista a 'OGRE' para visualizar todos los ajustes PS2 en tiempo real.");
    } else {
        hint("Motor activo: Pipeline Graphics Synthesizer + Emotion Engine.");
    }

    ImGui::Separator();
    const char* presetLabels[] = {
        "Personalizado",
        "PS2 Clásico (Base)",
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
            "640x448i (NTSC Estándar)",
            "640x448p (Progresivo GT4/T5)",
            "800x448 (Widescreen)"
        };
        int rIdx = static_cast<int>(og.gsResolution);
        ImGui::SetNextItemWidth(165.0f);
        if (ImGui::Combo("Resolución GS", &rIdx, resModes, 4)) {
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
        if (ImGui::SliderFloat("Snap Vértices", &og.vertexSnapJitter, 0.0f, 1.0f, "%.2f")) markCustom();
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

        const char* filtModes[] = {"Bilineal Mipmap", "Anisotrópico (GT4/Black)", "Nearest Retro"};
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

    if (ImGui::CollapsingHeader("4. Iluminación, Niebla & Baking", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::SetNextItemWidth(145.0f);
        if (ImGui::SliderFloat("Exposición", &og.exposure, 0.50f, 2.20f, "%.2f")) markCustom();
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
        ImGui::SetNextItemWidth(145.0f);
        if (ImGui::SliderFloat("Niebla Alcance", &og.fogRangeMeters, 5.0f, 300.0f, "%.0f m")) markCustom();
        if (ImGui::ColorEdit3("Color Niebla", &og.fogColor.x, ImGuiColorEditFlags_NoInputs)) markCustom();
        if (ImGui::ColorEdit3("Grado Color", &og.colorGradeTint.x, ImGuiColorEditFlags_NoInputs)) markCustom();

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.55f, 0.80f, 1.0f, 1.0f), "Ambiente Hemisférico (VU1)");
        if (ImGui::ColorEdit3("Cielo##OgreAmbSky", &og.ambientSkyColor.x, ImGuiColorEditFlags_NoInputs)) markCustom();
        ImGui::SameLine();
        if (ImGui::ColorEdit3("Suelo##OgreAmbGround", &og.ambientGroundColor.x, ImGuiColorEditFlags_NoInputs)) markCustom();
        hint("Luz de relleno que llega desde arriba (cielo) y desde abajo (rebote del suelo).");

        ImGui::Separator();
        ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.40f, 1.0f), "LightBaker PS2 (AO + Rebote)");
        ImGui::SetNextItemWidth(145.0f);
        ImGui::SliderFloat("AO Hemisférica", &og.bakeAoStrength, 0.0f, 1.0f, "%.2f");
        ImGui::SetNextItemWidth(145.0f);
        ImGui::SliderFloat("Rebote Indirecto", &og.bakeBounceIntensity, 0.0f, 1.0f, "%.2f");
        ImGui::SetNextItemWidth(145.0f);
        ImGui::SliderFloat("Penumbra Suave", &og.bakeSoftness, 0.0f, 1.0f, "%.2f");
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.68f, 0.44f, 0.16f, 1.0f));
        if (ImGui::Button("Hornear Toda la Escena", ImVec2(-1.0f, 24.0f))) {
            actions.ogreBakeAllSceneRequested = true;
        }
        ImGui::PopStyleColor();
        hint("Precalcula AO hemisférica, penumbra 5-tap y radiosity bounce en las mallas.");
    }

    if (ImGui::CollapsingHeader("Sombras en Tiempo Real", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::Checkbox("Activar sombras dinámicas", &og.realtimeShadows)) markCustom();
        if (og.realtimeShadows) {
            const char* resLabels[] = {"256 (PS2 crudo)", "512 (PS2)", "1024 (Nítido)", "2048 (Alta)"};
            int resIdx = og.shadowMapResolution <= 256 ? 0 : og.shadowMapResolution <= 512 ? 1 : og.shadowMapResolution <= 1024 ? 2 : 3;
            ImGui::SetNextItemWidth(145.0f);
            if (ImGui::Combo("Resolución##OgreShadowRes", &resIdx, resLabels, 4)) {
                og.shadowMapResolution = 256 << resIdx;
                markCustom();
            }
            ImGui::SetNextItemWidth(145.0f);
            if (ImGui::SliderFloat("Intensidad##OgreShadow", &og.shadowStrength, 0.0f, 1.0f, "%.2f")) markCustom();
            ImGui::SetNextItemWidth(145.0f);
            if (ImGui::SliderFloat("Suavidad##OgreShadow", &og.shadowSoftness, 0.0f, 1.0f, "%.2f")) markCustom();
            ImGui::SetNextItemWidth(145.0f);
            if (ImGui::SliderFloat("Alcance Sol##OgreShadow", &og.shadowDistanceMeters, 5.0f, 150.0f, "%.0f m")) markCustom();
        }
        hint("La primera luz Sol o Foco con 'Proyectar Sombras' genera la sombra. Los objetos con luz horneada ya tienen sus sombras precalculadas.");
    }

    if (ImGui::CollapsingHeader("5. GodRays Volumétricos (PS2)", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.66f, 0.50f, 0.16f, 1.0f));
        if (ImGui::Button("Añadir Box Volumétrico GodRay", ImVec2(-1.0f, 25.0f))) {
            actions.addGodRayBoxRequested = true;
        }
        ImGui::PopStyleColor();
        hint("Crea un volumen de haces volumétricos estilo PS2. Manipula con G / R / S y Suprimir.");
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
            ImGui::SetNextItemWidth(145.0f);
            ImGui::SliderFloat("Polvo##OGREGR", &selectedObject->godRay.dustSpeed, 0.0f, 1.5f, "%.2f");
            ImGui::Checkbox("Alinear al Sol##OGREGR", &selectedObject->godRay.alignToSunLight);
            if (!selectedObject->godRay.alignToSunLight) {
                ImGui::SetNextItemWidth(145.0f);
                ImGui::SliderFloat("Altura del haz##OGREGR", &selectedObject->godRay.beamPitchDeg, 5.0f, 89.0f, "%.0f°");
                ImGui::SetNextItemWidth(145.0f);
                ImGui::SliderFloat("Giro del haz##OGREGR", &selectedObject->godRay.beamYawDeg, -180.0f, 180.0f, "%.0f°");
            }
            hint("Los haces se cortan con las sombras del Sol que proyecta sombras (muros, ventanas, columnas) y se detienen al tocar la geometría.");
        }
    }
    ImGui::EndTabItem();
}

} // namespace oge
