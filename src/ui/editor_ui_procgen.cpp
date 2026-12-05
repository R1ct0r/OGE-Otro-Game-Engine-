// "Generadores Procedurales" panel, below the Outliner.

#include "ui/editor_ui.hpp"

#include "procgen/city_world.hpp"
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

/// Season, weather and views are the same for the terrain and the city.
bool ClimateControls(TerrainSettings& d) {
    bool look = false;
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
    return look;
}

bool ViewControls(TerrainSettings& d) {
    bool look = false;
    look |= Slider("Vista", d.viewDistance, 300.0f, 2500.0f, "%.0f m", "Hasta dónde se ve el terreno");
    look |= Slider("Vista árboles", d.treeDistance, 120.0f, 800.0f, "%.0f m", "Hasta dónde se ven los árboles");
    look |= Slider("Vista pasto", d.grassDistance, 0.0f, 100.0f, "%.0f m", "Hasta dónde se ve el pasto");
    return look;
}

void BaseControls(const BlenderBaseStatus& s, bool city, UIActions& actions) {
    if (!ImGui::CollapsingHeader("Base de Blender", ImGuiTreeNodeFlags_DefaultOpen)) return;
    ImGui::PushTextWrapPos(0.0f);
    if (!s.saved) {
        ImGui::TextDisabled("Guarda el proyecto (Ctrl+S) y aquí aparecerá un archivo de Blender con todos los modelos y texturas, para que pongas los tuyos.");
        ImGui::PopTextWrapPos();
        return;
    }
    if (s.busy) {
        ImGui::TextDisabled("%s", s.creating ? "Creando el archivo de Blender..." : "Leyendo tus cambios...");
    } else if (s.own) {
        ImGui::TextColored(ImVec4(0.66f, 0.92f, 0.62f, 1.0f), "Tu estilo: %d modelos, %d texturas", s.models, s.textures);
    } else {
        ImGui::TextDisabled("Estilo original");
    }
    if (!s.error.empty()) ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "%s", s.error.c_str());
    if (s.own && !s.exists && !s.busy) ImGui::TextDisabled("Falta su archivo de Blender. Tu estilo sigue guardado en el proyecto.");
    ImGui::PopTextWrapPos();
    auto ask = [&](BlenderBaseAction a) {
        actions.blenderBaseRequest = a;
        actions.blenderBaseCity = city;
    };
    ImGui::BeginDisabled(s.busy);
    if (s.exists || !s.own) {
        if (ImGui::Button("Abrir en Blender", ImVec2(-1.0f, 0.0f))) ask(BlenderBaseAction::Open);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\nEdita los modelos o pon los tuyos en cada colección.\nAl guardar en Blender, OGE se actualiza solo.", s.file.c_str());
    }
    if (s.exists) {
        if (ImGui::SmallButton("Actualizar")) ask(BlenderBaseAction::Refresh);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Vuelve a leer el archivo de Blender ahora");
    }
    if (s.own) {
        if (s.exists) ImGui::SameLine();
        if (ImGui::SmallButton("Estilo original")) ask(BlenderBaseAction::Restore);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", s.exists ? "Vuelve al estilo de OGE con un archivo nuevo.\nEl tuyo se conserva en la misma carpeta." : "Vuelve al estilo de OGE (Ctrl+Z para deshacer)");
    }
    ImGui::EndDisabled();
    if (!s.notes.empty() && ImGui::TreeNode("##Notes", "Avisos (%d)", static_cast<int>(s.notes.size()))) {
        ImGui::PushTextWrapPos(0.0f);
        for (const auto& n : s.notes) ImGui::TextDisabled("%s", n.c_str());
        ImGui::PopTextWrapPos();
        ImGui::TreePop();
    }
}

} // namespace

/// Everything except the shape goes straight to the scene.
void EditorUI::ApplyTerrainLook(Scene& scene) {
    if (!scene.terrain.enabled && !scene.city.enabled) return;
    // Everything except the shape goes straight to the scene
    TerrainSettings now = terrainDraft_;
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

void EditorUI::DrawCityTab(Scene& scene, UIActions& actions) {
    if (!(scene.city == citySeen_)) { // Another project, Ctrl+Z...
        citySeen_ = scene.city;
        cityDraft_ = scene.city;
    }
    CitySettings& d = cityDraft_;
    const bool pending = !scene.city.enabled || !SameCityShape(d, scene.city);
    ImGui::PushStyleColor(ImGuiCol_Button, pending ? ImVec4(0.22f, 0.42f, 0.58f, 1.0f) : ImVec4(0.20f, 0.27f, 0.33f, 1.0f));
    bool generate = ImGui::Button("Generar Ciudad", ImVec2(-1.0f, 30.0f));
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Crea la ciudad con los parámetros de abajo.\nLos autos y los peatones aparecen al jugar (P).");
    if (scene.city.enabled) {
        if (scene.terrainWorld && scene.terrainWorld->City() && scene.terrainWorld->City()->Busy()) ImGui::TextDisabled("Generando...");
        else if (pending) ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.42f, 1.0f), "Hay cambios sin generar");
    }
    ImGui::SetNextItemWidth(150.0f);
    int kind = d.kind;
    if (ImGui::Combo("Tipo", &kind, "Suburbio tranquilo\0Pueblo\0Ciudad mediana\0Gran ciudad moderna\0Ciudad de neón\0Puerto industrial\0A medida\0")) ApplyCityKind(d, static_cast<CityKind>(kind));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cada tipo mezcla barrios distintos. Puedes retocarlos abajo.");
    ImGui::SetNextItemWidth(104.0f);
    ImGui::InputInt("##CitySeed", &d.seed, 0);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("La misma semilla siempre da la misma ciudad.");
    ImGui::SameLine();
    if (ImGui::SmallButton("Otra ciudad")) {
        d.seed = static_cast<int32_t>((static_cast<uint32_t>(d.seed) * 1103515245u + 12345u + static_cast<uint32_t>(ImGui::GetFrameCount())) % 1000000u);
        generate = true;
    }
    Slider("Tamaño", d.sizeMeters, 300.0f, 2000.0f, "%.0f m", "Más grande: centro más amplio y barrios más extensos");
    ImGui::Checkbox("Ciudad sin fin", &d.infinite);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Desactivado: la ciudad termina y la rodea el terreno");

    if (scene.city.enabled) BaseControls(baseStatus[1], true, actions);
    if (ImGui::CollapsingHeader("Barrios")) {
        static const char* kNames[kCityDistrictCount] = {"Suburbio", "Popular", "Residencial", "Comercial", "Centro antiguo", "Centro moderno", "Industrial", "Hoteles y neón"};
        for (size_t i = 0; i < kCityDistrictCount; ++i) {
            if (Percent(kNames[i], d.districtAmount[i], 1.0f, "Presencia de este barrio (0 = no aparece)")) d.kind = static_cast<int32_t>(CityKind::Custom);
        }
    }
    if (ImGui::CollapsingHeader("Calles y edificios")) {
        Slider("Manzanas", d.blockSize, 76.0f, 130.0f, "%.0f m", "Lado de cada manzana");
        ImGui::SetNextItemWidth(104.0f);
        ImGui::SliderInt("Avenidas", &d.avenueEvery, 2, 8, "cada %d", ImGuiSliderFlags_AlwaysClamp);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Cada cuántas calles hay una avenida");
        Percent("Curvas", d.curves, 1.0f, "Calles menos rectas");
        Percent("Cuestas", d.hills, 1.0f, "Desnivel de las calles");
        Percent("Peatonales", d.promenades, 1.0f, "Calles convertidas en paseo, sin autos");
        Percent("Altura##City", d.buildingHeight, 2.0f, "Altura de los edificios");
        Percent("Parques", d.parks, 2.0f, "Cantidad de parques y plazas");
        Percent("Árboles##City", d.trees, 2.0f, "Árboles de las calles y jardines");
        Percent("Mobiliario", d.furniture, 2.0f, "Bancos, papeleras, paradas, hidrantes...");
        Percent("Estacionados", d.parkedCars, 1.0f, "Autos estacionados");
    }
    bool live = false; // Changes that need no regeneration
    if (ImGui::CollapsingHeader("Tráfico y peatones", ImGuiTreeNodeFlags_DefaultOpen)) {
        live |= Percent("Autos", d.traffic, 2.0f, "Cantidad de autos que circulan");
        live |= Percent("Velocidad", d.trafficSpeed, 2.0f, "Velocidad de los autos");
        live |= Percent("Peatones", d.pedestrians, 2.0f, "Cantidad de peatones");
        live |= ImGui::Checkbox("Semáforos", &d.trafficLights);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Desactivado: quedan en amarillo intermitente y los autos se ceden el paso");
        if (d.trafficLights) live |= Slider("Luz verde", d.greenSeconds, 4.0f, 30.0f, "%.0f s", "Segundos de luz verde");
    }
    if (ImGui::CollapsingHeader("Día y noche", ImGuiTreeNodeFlags_DefaultOpen)) {
        live |= Slider("Hora", d.hour, 0.0f, 23.9f, "%.1f h", "Hora del día");
        live |= ImGui::Checkbox("El tiempo pasa en el juego", &d.hourAuto);
        if (d.hourAuto) live |= Slider("Día completo", d.dayMinutes, 1.0f, 120.0f, "%.0f min", "Minutos de juego que dura un día");
        live |= Percent("Luces", d.nightLights, 2.0f, "Intensidad de las luces de noche");
    }
    bool look = false;
    if (ImGui::CollapsingHeader("Estación y clima")) look |= ClimateControls(terrainDraft_);
    if (ImGui::CollapsingHeader("Rendimiento")) look |= ViewControls(terrainDraft_);
    if (look) ApplyTerrainLook(scene);

    if (live && scene.city.enabled) {
        CitySettings& c = scene.city;
        c.traffic = d.traffic;
        c.trafficSpeed = d.trafficSpeed;
        c.pedestrians = d.pedestrians;
        c.trafficLights = d.trafficLights;
        c.greenSeconds = d.greenSeconds;
        c.hour = d.hour;
        c.hourAuto = d.hourAuto;
        c.dayMinutes = d.dayMinutes;
        c.nightLights = d.nightLights;
        citySeen_ = c;
    }
    if (generate) {
        d.enabled = true;
        ClampCitySettings(d);
        scene.city = citySeen_ = d;
        actions.physicsRebuildRequested = true;
    }
    if (scene.city.enabled) {
        ImGui::Spacing();
        if (ImGui::Button("Quitar Ciudad", ImVec2(-1.0f, 0.0f))) {
            scene.city.enabled = d.enabled = false;
            citySeen_ = scene.city;
            actions.physicsRebuildRequested = true;
        }
    }
}

void EditorUI::DrawProceduralPanel(Scene& scene, const SceneObject* selected, float leftX, float topY, UIActions& actions) {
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
        const ImVec2 tabPadding(4.0f, ImGui::GetStyle().FramePadding.y); // Narrow enough for the three of them
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, tabPadding);
        const bool tabs = proceduralExpanded_ && ImGui::BeginTabBar("##ProceduralTabs");
        ImGui::PopStyleVar();
        auto tab = [&](const char* name) {
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, tabPadding);
            const bool open = tabs && ImGui::BeginTabItem(name);
            ImGui::PopStyleVar();
            return open;
        };
        if (tab("Terreno")) {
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

            if (scene.terrain.enabled) BaseControls(baseStatus[0], false, actions);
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
                look |= ClimateControls(d);
            }
            if (ImGui::CollapsingHeader("Rendimiento")) {
                look |= ViewControls(d);
            }

            if (look) ApplyTerrainLook(scene);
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
            ImGui::EndTabItem();
        }
        if (tab("Ciudad")) {
            DrawCityTab(scene, actions);
            ImGui::EndTabItem();
        }
        if (tab("Extras Animados")) {
            DrawExtrasTab(scene, selected, actions);
            DrawExtrasBase(actions);
            ImGui::EndTabItem();
        }
        if (tabs) ImGui::EndTabBar();
    }
    ImGui::End();
}

} // namespace oge
