// Pestaña NOGE: parámetros del tercer motor de render. Ocupa el sitio de la pestaña OGRE mientras NOGE está activo.

#include "ui/editor_ui.hpp"

#include <cstdio>
#include <imgui.h>
#include "ui/editor_ui_internal.hpp"

namespace oge {

using namespace ui_detail;

void EditorUI::DrawInspectorTabNoge(InspectorTabContext& ctx) {
    Scene& scene = ctx.scene;
    UIActions& actions = ctx.actions;
    auto hint = [](const char* text) {
        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
        ImGui::TextDisabled("%s", text);
        ImGui::PopTextWrapPos();
    };

    activeInspectorTabIdx_ = 7;
    NogeSettings& s = scene.noge;
    ImGui::TextColored(ImVec4(0.42f, 0.90f, 0.70f, 1.0f), "NOGE Render Engine (moderno)");
    if (ctx.renderMode != RenderMode::NOGE) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.52f, 0.40f, 1.0f));
        if (ImGui::Button("Activar Motor NOGE", ImVec2(-1.0f, 24.0f))) actions.renderModeRequest = static_cast<int>(RenderMode::NOGE);
        ImGui::PopStyleColor();
    } else {
        char line[128];
        if (nogeGpuMs > 0.0f) std::snprintf(line, sizeof(line), "Resolución 3D: %d%%   GPU: %.1f ms", static_cast<int>(nogeScale * 100.0f + 0.5f), nogeGpuMs);
        else std::snprintf(line, sizeof(line), "Resolución 3D: %d%%", static_cast<int>(nogeScale * 100.0f + 0.5f));
        hint(line);
    }
    hint("Luz física por píxel, sombras suaves, oclusión ambiental, aire y niebla baja que se aparta al pasar. "
         "Usa los mismos materiales y luces que OGRE.");
    ImGui::Separator();

    const char* presets[] = {"Personalizado", "Bosque (día)", "Mazmorra", "Atardecer", "Noche"};
    int preset = s.preset;
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::Combo("##NogePreset", &preset, presets, IM_ARRAYSIZE(presets))) {
        if (preset == 0) s.preset = 0;
        else ApplyNogePreset(s, static_cast<NogePreset>(preset));
    }
    hint("Aspecto de partida. Cualquier cambio de abajo lo pasa a 'Personalizado'.");

    bool changed = false;
    auto slider = [&](const char* label, float& v, float lo, float hi, const char* fmt = "%.2f") {
        ImGui::SetNextItemWidth(145.0f);
        if (ImGui::SliderFloat(label, &v, lo, hi, fmt)) changed = true;
    };
    auto check = [&](const char* label, int32_t& v) {
        bool b = v != 0;
        if (ImGui::Checkbox(label, &b)) {
            v = b ? 1 : 0;
            changed = true;
        }
    };

    if (ImGui::CollapsingHeader("1. Imagen y rendimiento", ImGuiTreeNodeFlags_DefaultOpen)) {
        check("Resolución automática (60 fps)", s.autoResolution);
        slider("Resolución máxima", s.renderScale, 0.5f, 1.0f, "%.2f");
        if (s.autoResolution) slider("Resolución mínima", s.minScale, 0.5f, 1.0f, "%.2f");
        slider("Nitidez", s.sharpen, 0.0f, 1.0f);
        check("Suavizado de bordes", s.antialias);
        hint("Si un fotograma tarda demasiado, NOGE dibuja el 3D algo más pequeño y lo reescala con nitidez.");
    }
    if (ImGui::CollapsingHeader("2. Luz y sombras", ImGuiTreeNodeFlags_DefaultOpen)) {
        slider("Exposición", s.exposure, 0.2f, 4.0f);
        slider("Fuerza del sol", s.sunStrength, 0.0f, 4.0f);
        slider("Luz del cielo", s.skyLight, 0.0f, 3.0f);
        slider("Brillos", s.specular, 0.0f, 3.0f);
        slider("Oclusión ambiental", s.ambientOcclusion, 0.0f, 1.5f);
        slider("Radio de oclusión (m)", s.aoRadius, 0.1f, 3.0f);
        slider("Suavidad de sombras", s.shadowSoftness, 0.0f, 1.0f);
        slider("Distancia de sombras (m)", s.shadowDistance, 10.0f, 300.0f, "%.0f");
        const char* res[] = {"1024", "2048", "4096"};
        int ri = s.shadowResolution >= 4096 ? 2 : s.shadowResolution >= 2048 ? 1 : 0;
        ImGui::SetNextItemWidth(145.0f);
        if (ImGui::Combo("Calidad de sombras", &ri, res, 3)) {
            s.shadowResolution = ri == 2 ? 4096 : ri == 1 ? 2048 : 1024;
            changed = true;
        }
        slider("Personajes de muñeco", s.dollShading, 0.0f, 1.0f);
        hint("Personajes y PNJ: luz suave que los envuelve y un borde de luz, como figuras pintadas.");
    }
    if (ImGui::CollapsingHeader("3. Atmósfera", ImGuiTreeNodeFlags_DefaultOpen)) {
        slider("Aire (lejanía)", s.atmosphere, 0.0f, 3.0f);
        slider("Distancia del aire (m)", s.hazeDistance, 20.0f, 3000.0f, "%.0f");
        slider("Niebla baja", s.lowFog, 0.0f, 1.0f);
        slider("Altura de la niebla (m)", s.lowFogHeight, 0.2f, 6.0f);
        slider("Reacción al pasar", s.lowFogReact, 0.0f, 2.0f);
        ImGui::SetNextItemWidth(145.0f);
        if (ImGui::ColorEdit3("Color de la niebla", &s.lowFogColor.x, ImGuiColorEditFlags_NoInputs)) changed = true;
        hint("La niebla baja se aparta de los personajes y objetos que la cruzan y vuelve poco a poco.");
    }
    if (ImGui::CollapsingHeader("4. Color", ImGuiTreeNodeFlags_DefaultOpen)) {
        slider("Bloom", s.bloom, 0.0f, 2.0f);
        slider("Umbral del bloom", s.bloomThreshold, 0.2f, 1.0f);
        slider("Saturación", s.saturation, 0.0f, 2.0f);
        slider("Contraste", s.contrast, 0.5f, 1.6f);
        slider("Calidez", s.warmth, -1.0f, 1.0f);
        slider("Viñeta", s.vignette, 0.0f, 1.0f);
    }
    if (changed) {
        ClampNogeSettings(s);
        s.preset = static_cast<int32_t>(NogePreset::Custom);
    }
    if (ImGui::Button("Valores de fábrica", ImVec2(-1.0f, 0.0f))) s = NogeSettings{};
    ImGui::EndTabItem();
}

} // namespace oge
