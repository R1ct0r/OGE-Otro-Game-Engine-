// "Generadores Procedurales" panel, below the Outliner.

#include "ui/editor_ui.hpp"

#include "procgen/terrain_world.hpp"
#include "ui/editor_ui_internal.hpp"
#include "ui/ui_theme.hpp"
#include <algorithm>
#include <cfloat>
#include <imgui.h>

namespace oge {

namespace {

bool Slider(const char* label, float& v, float lo, float hi, const char* format, const char* help) {
    ImGui::SetNextItemWidth(104.0f);
    const bool changed = ImGui::SliderFloat(label, &v, lo, hi, format, ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", help);
    return changed;
}

/// 0..1 values shown as a percentage.
bool Percent(const char* label, float& v, float hi, const char* help) {
    float p = v * 100.0f;
    const bool changed = Slider(label, p, 0.0f, hi * 100.0f, "%.0f %%", help);
    if (changed) v = p / 100.0f;
    return changed;
}

} // namespace

void EditorUI::DrawProceduralPanel(Scene& scene, float leftX, float topY, UIActions& actions) {
    if (!(scene.terrain == terrainSeen_)) { // Another project, Ctrl+Z...
        terrainSeen_ = scene.terrain;
        terrainDraft_ = scene.terrain;
    }
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    constexpr float kPanelW = 248.0f;
    const float maxH = std::max(viewport->WorkSize.y - topY - 102.0f, 34.0f);
    ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + leftX + 14.0f, viewport->WorkPos.y + topY), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(kPanelW, 34.0f), ImVec2(kPanelW, maxH));
    ImGui::SetNextWindowSize(ImVec2(kPanelW, 0.0f), ImGuiCond_Always);
    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("##OGE_ProceduralPanel", nullptr, kFlags)) {
        ui::DrawWindowShadow();
        ImGui::TextColored(ImVec4(0.66f, 0.92f, 0.62f, 1.0f), "Generadores Procedurales");
        ImGui::SameLine(kPanelW - 34.0f);
        if (ImGui::SmallButton(proceduralExpanded_ ? " - " : " + ")) proceduralExpanded_ = !proceduralExpanded_;
        if (proceduralExpanded_) {
            TerrainSettings& d = terrainDraft_;
            const bool pending = !scene.terrain.enabled || !SameTerrainShape(d, scene.terrain) || d.baseSizeMeters != scene.terrain.baseSizeMeters;
            ImGui::PushStyleColor(ImGuiCol_Button, pending ? ImVec4(0.22f, 0.50f, 0.28f, 1.0f) : ImVec4(0.20f, 0.30f, 0.23f, 1.0f));
            bool generate = ImGui::Button("Generar Terreno", ImVec2(-1.0f, 30.0f));
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Crea el terreno con los parámetros de abajo.\nEn el juego sigue creciendo al caminar más allá del terreno base.");
            if (scene.terrain.enabled) {
                if (scene.terrainWorld && scene.terrainWorld->Busy()) ImGui::TextDisabled("Generando...");
                else if (pending) ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.42f, 1.0f), "Hay cambios sin generar");
            }

            ImGui::SetNextItemWidth(104.0f);
            ImGui::InputInt("##TerrainSeed", &d.seed, 0);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cada semilla es un mundo distinto. La misma semilla siempre da el mismo mundo.");
            ImGui::SameLine();
            if (ImGui::SmallButton("Otro mundo")) {
                d.seed = static_cast<int32_t>((static_cast<uint32_t>(d.seed) * 1103515245u + 12345u + static_cast<uint32_t>(ImGui::GetFrameCount())) % 1000000u);
                generate = true;
            }
            Slider("Terreno base", d.baseSizeMeters, 256.0f, 2048.0f, "%.0f m", "Lado del terreno que se ve en el editor");

            bool look = false; // Changes that need no regeneration
            look |= ImGui::Checkbox("Infinito en el juego", &d.infinite);

            if (ImGui::CollapsingHeader("Relieve")) {
                Slider("Colinas", d.hillHeight, 0.0f, 40.0f, "%.0f m", "Altura de las colinas");
                Percent("Montañas", d.mountainAmount, 1.0f, "Cuánto mundo ocupan las montañas");
                Slider("Altura##Mount", d.mountainHeight, 0.0f, 300.0f, "%.0f m", "Altura de las montañas");
                Slider("Escala", d.reliefScale, 0.5f, 2.0f, "%.2f", "Más grande: formas más amplias y suaves");
                Percent("Acantilados", d.cliffAmount, 1.0f, "Escalones naturales de roca");
                Percent("Cerros guía", d.landmarkHills, 1.0f, "Cerros que tapan la vista e invitan a explorar, como en Breath of the Wild");
                Slider("Zona de inicio", d.startFlatRadius, 4.0f, 40.0f, "%.0f m", "Radio llano en el centro, donde están tus objetos");
            }
            if (ImGui::CollapsingHeader("Biomas")) {
                Slider("Tamaño##Biome", d.biomeSize, 0.3f, 3.0f, "%.2f", "Extensión de cada bioma");
                static const char* kNames[kTerrainBiomeCount] = {"Pradera", "Bosque", "Pantano", "Sabana", "Desierto", "Taiga", "Tundra", "Tierras altas"};
                for (size_t i = 0; i < kTerrainBiomeCount; ++i) Percent(kNames[i], d.biomeAmount[i], 1.0f, "Presencia de este bioma (0 = no aparece)");
            }
            if (ImGui::CollapsingHeader("Agua")) {
                Percent("Ríos", d.riverAmount, 1.0f, "Cantidad de ríos");
                Slider("Ancho ríos", d.riverWidth, 0.5f, 2.5f, "%.2f", "Anchura de los ríos");
                Percent("Cascadas", d.waterfallAmount, 1.0f, "Cuánto del desnivel de los ríos cae en cascadas");
                Percent("Lagos", d.lakeSize, 1.6f, "Tamaño de los lagos");
                Percent("Estanques", d.pondAmount, 1.0f, "Cantidad de estanques");
                Percent("Mar", d.seaAmount, 1.0f, "Nivel del mar (0 = sin mar)");
                ImGui::Checkbox("Boxes de nado", &d.swimBoxes);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Se crean solas y se adaptan a la forma del agua");
                if (d.swimBoxes) {
                    Slider("Ancho mínimo", d.swimMinMeters, 2.0f, 60.0f, "%.0f m", "Un agua más angosta que esto no lleva box de nado: es poco profunda y se cruza caminando");
                    if (scene.terrainWorld) ImGui::Checkbox("Ver las boxes", &scene.terrainWorld->showSwimBoxes);
                }
            }
            if (ImGui::CollapsingHeader("Caminos")) {
                ImGui::Checkbox("Generar caminos", &d.paths);
                if (d.paths) {
                    Slider("Ancho##Path", d.pathWidth, 1.5f, 8.0f, "%.1f m", "Ancho de los caminos");
                    Percent("Cantidad##Path", d.pathDensity, 1.0f, "Más cantidad: cruces más cercanos entre sí");
                    ImGui::Checkbox("Carteles y ruinas", &d.landmarks);
                }
            }
            if (ImGui::CollapsingHeader("Vegetación y rocas")) {
                Percent("Árboles", d.treeDensity, 2.0f, "Cantidad de árboles");
                Percent("Plantas", d.plantDensity, 2.0f, "Arbustos, flores, helechos, juncos...");
                Percent("Rocas", d.rockDensity, 2.0f, "Cantidad de rocas");
                Percent("Pasto", d.grassDensity, 2.0f, "Cantidad de pasto");
                look |= Percent("Alto del pasto", d.grassHeight, 2.0f, "Altura del pasto");
            }
            if (ImGui::CollapsingHeader("Estación y clima")) {
                ImGui::SetNextItemWidth(104.0f);
                look |= ImGui::Combo("Estación", &d.season, "Primavera\0Verano\0Otoño\0Invierno\0");
                look |= ImGui::Checkbox("Cambia sola en el juego##Season", &d.seasonAuto);
                if (d.seasonAuto) look |= Slider("Duración##Season", d.seasonMinutes, 0.5f, 120.0f, "%.1f min", "Minutos de juego de cada estación");
                ImGui::SetNextItemWidth(104.0f);
                look |= ImGui::Combo("Clima", &d.weather, "Despejado\0Nublado\0Lluvia\0Tormenta\0Niebla\0Nieve\0");
                look |= ImGui::Checkbox("Cambia solo en el juego##Weather", &d.weatherAuto);
                if (d.weatherAuto) look |= Slider("Duración##Weather", d.weatherMinutes, 0.5f, 60.0f, "%.1f min", "Minutos de juego de cada clima");
                look |= Percent("Bruma", d.haze, 1.0f, "Bruma suave a lo lejos");
                look |= Percent("Viento", d.windStrength, 1.0f, "Movimiento de árboles y pasto");
            }
            if (ImGui::CollapsingHeader("Rendimiento")) {
                look |= Slider("Vista", d.viewDistance, 300.0f, 2500.0f, "%.0f m", "Hasta dónde se ve el terreno");
                look |= Slider("Vista árboles", d.treeDistance, 120.0f, 800.0f, "%.0f m", "Hasta dónde se ven los árboles");
                look |= Slider("Vista pasto", d.grassDistance, 0.0f, 100.0f, "%.0f m", "Hasta dónde se ve el pasto");
            }

            if (look && scene.terrain.enabled) {
                // Everything except the shape goes straight to the scene
                TerrainSettings now = d;
                TerrainSettings shape = scene.terrain;
                float values[64] = {};
                int n = 0;
                VisitTerrainShape(shape, [&](auto& v) { values[n++] = static_cast<float>(v); });
                const int32_t seed = shape.seed;
                n = 0;
                VisitTerrainShape(now, [&](auto& v) { v = static_cast<std::remove_reference_t<decltype(v)>>(values[n++]); });
                now.seed = seed;
                now.baseSizeMeters = scene.terrain.baseSizeMeters;
                scene.terrain = now;
                terrainSeen_ = now;
            }
            if (generate) {
                d.enabled = true;
                ClampTerrainSettings(d);
                scene.terrain = d;
                terrainSeen_ = d;
                actions.physicsRebuildRequested = true;
            }
            if (scene.terrain.enabled) {
                ImGui::Spacing();
                if (ImGui::Button("Quitar Terreno", ImVec2(-1.0f, 0.0f))) {
                    scene.terrain.enabled = false;
                    d.enabled = false;
                    terrainSeen_ = scene.terrain;
                    actions.physicsRebuildRequested = true;
                }
            }
        }
    }
    ImGui::End();
}

} // namespace oge
