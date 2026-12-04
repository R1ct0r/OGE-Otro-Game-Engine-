// Pestana ZEGO: telas con el solver de contacto ZOZO (ppf-contact-solver), horneadas y reproducidas con la linea de tiempo.

#include "ui/editor_ui.hpp"

#include "physics/zego_cloth.hpp"
#include "physics/zego_live.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <imgui.h>
#include "ui/editor_ui_internal.hpp"
#include "ui/ui_theme.hpp"

namespace oge {

using namespace ui_detail;

namespace {

std::string FormatSeconds(float s) {
    if (s < 0.0f) return "--";
    const int total = static_cast<int>(std::lround(s));
    char buf[32];
    if (total >= 3600) {
        std::snprintf(buf, sizeof(buf), "%d:%02d:%02d", total / 3600, (total / 60) % 60, total % 60);
    } else {
        std::snprintf(buf, sizeof(buf), "%d:%02d", total / 60, total % 60);
    }
    return buf;
}

const char* StageLabel(const std::string& stage) {
    if (stage == "iniciando" || stage == "cargando") return "Iniciando ZOZO";
    if (stage == "preparando") return "Preparando escena";
    if (stage == "simulando") return "Simulando";
    if (stage == "guardando") return "Guardando resultado";
    if (stage == "listo") return "Listo";
    return "Trabajando";
}

} // namespace

void EditorUI::DrawInspectorTabZego(InspectorTabContext& ctx) {
    Scene& scene = ctx.scene;
    SceneObject*& selectedObject = ctx.selectedObject;
    UIActions& actions = ctx.actions;
    const ZegoPanelStatus& st = zegoStatus;

    auto hint = [](const char* text) {
        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
        ImGui::TextDisabled("%s", text);
        ImGui::PopTextWrapPos();
    };
    auto wrapped = [](const ImVec4& col, const std::string& text) {
        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
        ImGui::TextColored(col, "%s", text.c_str());
        ImGui::PopTextWrapPos();
    };
    const ImVec4 kOk(0.45f, 0.92f, 0.58f, 1.0f);
    const ImVec4 kWarn(1.0f, 0.78f, 0.35f, 1.0f);
    const ImVec4 kErr(1.0f, 0.45f, 0.40f, 1.0f);

    activeInspectorTabIdx_ = 6;
    ImGui::TextColored(ImVec4(0.42f, 0.86f, 0.92f, 1.0f), "ZEGO - Telas (ZOZO Contact Solver)");
    hint("Telas reales (cortinas, banderas, manteles, ropa) simuladas en tu GPU con el solver de contacto ZOZO. "
         "Se hornean una vez y luego se reproducen con la línea de tiempo, al pulsar P y en los juegos exportados.");

    // ---- Motor ZOZO ----
    if (st.solverFound) {
        ImGui::TextColored(kOk, "Motor ZOZO: listo");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", st.solverDir.c_str());
    } else {
        ImGui::TextColored(kWarn, "Motor ZOZO: no encontrado");
        hint("Coloca la carpeta 'zego_solver' (versión Windows de ppf-contact-solver) junto a OGE, o escribe su ruta:");
        char pathBuf[512] = {};
        std::snprintf(pathBuf, sizeof(pathBuf), "%s", scene.zegoGlobal.solverPath.c_str());
        ImGui::SetNextItemWidth(-60.0f);
        if (ImGui::InputText("##ZegoSolverPath", pathBuf, sizeof(pathBuf))) {
            scene.zegoGlobal.solverPath = pathBuf;
        }
        ImGui::SameLine();
        if (ImGui::Button("Buscar", ImVec2(-1.0f, 0.0f))) actions.zegoRedetectSolverRequested = true;
    }

    // ---- Tela del objeto seleccionado ----
    ImGui::Separator();
    if (ImGui::CollapsingHeader("Tela del objeto", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (!selectedObject) {
            hint("Selecciona una malla 3D para convertirla en tela, o crea una tela nueva abajo.");
        } else if (!selectedObject->zego.enabled) {
            std::string reason;
            const bool eligible = IsZegoClothEligible(scene, *selectedObject, &reason);
            if (!eligible) ImGui::BeginDisabled();
            if (ImGui::Button("Convertir en Tela ZEGO", ImVec2(-1.0f, 28.0f))) {
                actions.zegoConvertRequested = true;
                actions.zegoTargetObjId = selectedObject->id;
            }
            if (!eligible) ImGui::EndDisabled();
            if (!eligible) {
                hint(reason.c_str());
            } else {
                hint("La malla dejará de usar PEGO, BOGE, FEGO y pasto: la tela la mueve solo ZEGO.");
            }
        } else {
            SceneObject& obj = *selectedObject;
            ZegoClothData& z = obj.zego;
            ImGui::TextColored(kOk, "Tela activa: %s", obj.name.c_str());
            const MeshAsset* asset = scene.FindMeshAsset(obj.meshAssetId);
            const size_t tris = asset ? asset->vertices.size() / 3 : 0;
            ImGui::TextDisabled("Triángulos: %zu", tris);
            if (tris > 0 && tris < 200) {
                wrapped(kWarn, "Pocos triángulos: la tela casi no podrá doblarse. Usa 'Crear tela nueva' o subdivide la malla en Blender.");
            }

            int presetIdx = static_cast<int>(z.preset);
            ImGui::SetNextItemWidth(-82.0f);
            if (ImGui::BeginCombo("Material", ZegoPresetLabel(z.preset))) {
                for (int i = 0; i < kZegoPresetCount; ++i) {
                    const auto p = static_cast<ZegoClothPreset>(i);
                    if (ImGui::Selectable(ZegoPresetLabel(p), presetIdx == i)) {
                        if (p == ZegoClothPreset::Custom) {
                            z.preset = p;
                        } else {
                            ApplyZegoPreset(z, p);
                        }
                    }
                }
                ImGui::EndCombo();
            }
            hint(ZegoPresetHint(z.preset));

            int pinIdx = static_cast<int>(z.pinMode);
            ImGui::SetNextItemWidth(-82.0f);
            if (ImGui::BeginCombo("Sujeción", ZegoPinModeLabel(z.pinMode))) {
                for (int i = 0; i < kZegoPinModeCount; ++i) {
                    if (ImGui::Selectable(ZegoPinModeLabel(static_cast<ZegoPinMode>(i)), pinIdx == i)) {
                        z.pinMode = static_cast<ZegoPinMode>(i);
                    }
                }
                ImGui::EndCombo();
            }
            hint("Los puntos fijos no se mueven (barra de cortina, mástil). En telas horizontales, 'superior' es el borde trasero.");

            bool custom = false;
            float grams = z.densityKgM2 * 1000.0f;
            ImGui::SetNextItemWidth(150.0f);
            if (ImGui::SliderFloat("Peso", &grams, 20.0f, 1500.0f, "%.0f g/m²", ImGuiSliderFlags_Logarithmic)) {
                z.densityKgM2 = grams * 0.001f;
                custom = true;
            }
            ImGui::SetNextItemWidth(150.0f);
            custom |= ImGui::SliderFloat("Rigidez", &z.stiffness, 50.0f, 50000.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
            hint("Cuánto resiste la tela a deformarse en su propio plano.");
            ImGui::SetNextItemWidth(150.0f);
            custom |= ImGui::SliderFloat("Flexión", &z.bendStiffness, 0.05f, 500.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
            hint("Bajo = muchos pliegues finos (seda). Alto = pliegues grandes y suaves (cuero).");
            float strainPct = z.strainLimit * 100.0f;
            ImGui::SetNextItemWidth(150.0f);
            if (ImGui::SliderFloat("Estiramiento", &strainPct, 0.0f, 20.0f, strainPct <= 0.0f ? "sin límite" : "máx. %.1f %%")) {
                z.strainLimit = strainPct * 0.01f;
                custom = true;
            }
            ImGui::SetNextItemWidth(150.0f);
            custom |= ImGui::SliderFloat("Fricción", &z.friction, 0.0f, 1.5f, "%.2f");
            hint("Agarre al tocar otros objetos: bajo resbala, alto se queda pegada.");
            ImGui::SetNextItemWidth(150.0f);
            custom |= ImGui::SliderFloat("Grosor", &z.thicknessMm, 0.5f, 10.0f, "%.1f mm");
            hint("Separación mínima al tocar algo; evita que la tela atraviese los objetos.");
            if (ImGui::TreeNode("Avanzado")) {
                ImGui::SetNextItemWidth(150.0f);
                custom |= ImGui::SliderFloat("Poisson", &z.poissonRatio, 0.05f, 0.49f, "%.2f");
                hint("Cuánto se adelgaza la tela al estirarla (0.35 es lo habitual).");
                ImGui::TreePop();
            }
            if (custom) z.preset = ZegoClothPreset::Custom;

            ImGui::SeparatorText("En el juego");
            ImGui::Checkbox("Los personajes la empujan", &z.liveInteraction);
            if (z.liveInteraction) {
                if (z.bake) {
                    ImGui::SetNextItemWidth(150.0f);
                    ImGui::SliderFloat("Volver al horneado", &z.liveFollow, 0.0f, 1.0f, "%.2f");
                    hint("Al jugar, la tela sigue su movimiento horneado; cuando alguien la toca se aparta y luego vuelve. "
                         "Bajo = vuelve despacio (más suelta), alto = vuelve rápido.");
                } else {
                    hint("Sin hornear: al empezar el juego la tela ya aparece asentada y reacciona libremente "
                         "(gravedad, viento, choques). Hornear con ZOZO le da un movimiento de más calidad.");
                }
            } else {
                hint("La tela solo reproduce su horneado (no reacciona al personaje).");
            }

            if (z.bake) {
                if (ZegoBakeIsStale(scene, obj)) {
                    wrapped(kWarn, "La tela o la escena cambió desde el último horneado. Vuelve a hornear para ver los cambios.");
                } else {
                    ImGui::TextColored(kOk, "Horneada: %u frames", z.bake->frameCount);
                }
            } else {
                ImGui::TextDisabled("Sin hornear todavía.");
            }
            if (ImGui::Button("Quitar Tela ZEGO", ImVec2(-1.0f, 22.0f))) {
                actions.zegoDisableRequested = true;
                actions.zegoTargetObjId = obj.id;
            }
        }
    }

    // ---- Crear tela nueva ----
    if (ImGui::CollapsingHeader("Crear tela nueva")) {
        ImGui::SetNextItemWidth(150.0f);
        ImGui::SliderFloat("Tamaño", &zegoSheetSize_, 0.5f, 6.0f, "%.1f m");
        ImGui::SetNextItemWidth(150.0f);
        ImGui::SliderInt("Detalle", &zegoSheetRes_, 16, 96, "%d cuadros");
        hint("Más detalle = pliegues más finos, pero el horneado tarda más.");
        int orient = zegoSheetVertical_ ? 1 : 0;
        const char* orientLabels[] = {"Horizontal (mantel, sábana)", "Vertical (cortina, bandera)"};
        ImGui::SetNextItemWidth(-82.0f);
        if (ImGui::Combo("Orientación", &orient, orientLabels, 2)) zegoSheetVertical_ = (orient == 1);
        if (ImGui::Button("Crear Tela Nueva", ImVec2(-1.0f, 24.0f))) {
            actions.zegoCreateSheetRequested = true;
            actions.zegoSheetSize = zegoSheetSize_;
            actions.zegoSheetRes = zegoSheetRes_;
            actions.zegoSheetVertical = zegoSheetVertical_;
        }
    }

    // ---- Simulacion de la escena ----
    if (ImGui::CollapsingHeader("Simulación", ImGuiTreeNodeFlags_DefaultOpen)) {
        ZegoGlobalSettings& g = scene.zegoGlobal;
        int q = std::clamp(g.quality, 0, kZegoQualityCount - 1);
        ImGui::SetNextItemWidth(-82.0f);
        if (ImGui::BeginCombo("Calidad", ZegoQualityLabel(q))) {
            for (int i = 0; i < kZegoQualityCount; ++i) {
                if (ImGui::Selectable(ZegoQualityLabel(i), q == i)) g.quality = i;
            }
            ImGui::EndCombo();
        }
        ImGui::SetNextItemWidth(150.0f);
        ImGui::SliderFloat("Viento", &g.windSpeed, 0.0f, 30.0f, g.windSpeed <= 0.0f ? "sin viento" : "%.1f m/s");
        if (g.windSpeed > 0.0f) {
            ImGui::SetNextItemWidth(150.0f);
            ImGui::SliderFloat("Dirección", &g.windAngleDeg, 0.0f, 360.0f, "%.0f°");
            hint("0° sopla hacia +X, 90° hacia +Y.");
        }
        ImGui::SetNextItemWidth(150.0f);
        ImGui::SliderFloat("Aire", &g.airDensity, 0.0005f, 0.05f, "%.4f", ImGuiSliderFlags_Logarithmic);
        hint("Más aire: la tela cae más lento y el viento la empuja con más fuerza. 0.005 se parece al aire real.");
        ImGui::Checkbox("Chocar con objetos de la escena", &g.sceneColliders);
        hint("Cajas, esferas, cilindros y mallas cercanas son obstáculos; los animados se mueven durante la simulación. "
             "Los objetos dinámicos de PEGO se usan en su posición inicial.");
        ImGui::Checkbox("Piso invisible", &g.invisibleFloor);
        if (g.invisibleFloor) {
            ImGui::SameLine();
            ImGui::Checkbox("Altura auto", &g.floorAuto);
            if (!g.floorAuto) {
                ImGui::SetNextItemWidth(150.0f);
                ImGui::DragFloat("Altura piso", &g.floorZ, 0.01f, -100.0f, 100.0f, "Z = %.2f m");
            }
        }
        const auto& tl = scene.timeline;
        const float secs = (tl.frameEnd - tl.frameStart) / std::max(tl.fps, 1.0f);
        ImGui::TextDisabled("Duración: frames %.0f-%.0f a %.0f fps (%.1f s)", tl.frameStart, tl.frameEnd, tl.fps, secs);
        ImGui::TextDisabled("Gravedad (de PEGO): %.2f m/s²", scene.pegoGlobal.gravityZ);

        const int clothCount = CountZegoCloths(scene);
        ImGui::Separator();
        if (st.running) {
            const float frac = st.totalFrames > 0
                ? std::clamp(static_cast<float>(st.currentFrame) / static_cast<float>(st.totalFrames), 0.0f, 1.0f)
                : 0.0f;
            char overlay[128];
            if (st.stage == "simulando") {
                std::snprintf(overlay, sizeof(overlay), "%s %d/%d - quedan %s", StageLabel(st.stage), st.currentFrame,
                              st.totalFrames, FormatSeconds(st.remainingSeconds).c_str());
            } else {
                std::snprintf(overlay, sizeof(overlay), "%s... %s", StageLabel(st.stage), FormatSeconds(st.elapsedSeconds).c_str());
            }
            ImGui::ProgressBar(frac, ImVec2(-1.0f, 22.0f), overlay);
            if (ImGui::Button("Cancelar Horneado", ImVec2(-1.0f, 24.0f))) actions.zegoCancelBakeRequested = true;
            hint("Puedes seguir trabajando mientras se hornea; el resultado se aplicará al terminar.");
        } else {
            const bool canBake = st.solverFound && clothCount > 0;
            if (!canBake) ImGui::BeginDisabled();
            char bakeLabel[64];
            std::snprintf(bakeLabel, sizeof(bakeLabel), "Hornear con ZOZO (%d tela%s)", clothCount, clothCount == 1 ? "" : "s");
            if (ImGui::Button(bakeLabel, ImVec2(-1.0f, 30.0f))) actions.zegoBakeRequested = true;
            if (!canBake) ImGui::EndDisabled();
            if (clothCount == 0) {
                hint("Convierte una malla en tela o crea una tela nueva para poder hornear.");
            } else {
                hint("Simula todas las telas juntas (se tocan entre ellas). Luego pulsa Play en la línea de tiempo o P.");
            }
            if (SceneHasZegoBake(scene)) {
                if (ImGui::Button("Borrar Horneado de Telas", ImVec2(-1.0f, 22.0f))) actions.zegoClearBakesRequested = true;
            }
        }
        if (!st.lastMessage.empty()) {
            wrapped(st.lastIsError ? kErr : kOk, st.lastMessage);
        }
    }

    // ---- ZEGO Vivo: real-time cloth in game ----
    if (ImGui::CollapsingHeader("Telas en el juego (tiempo real)")) {
        ZegoGlobalSettings& g = scene.zegoGlobal;
        hint("Con P o en el juego exportado, los personajes, NPCs y objetos en movimiento empujan las telas. "
             "Una tela solo se calcula cuando alguien se le acerca (se adelanta a su llegada); el resto del tiempo "
             "no consume nada.");
        int lq = std::clamp(g.liveQuality, 0, kZegoLiveQualityCount - 1);
        ImGui::SetNextItemWidth(-90.0f);
        if (ImGui::BeginCombo("Calidad##vivo", ZegoLiveQualityLabel(lq))) {
            for (int i = 0; i < kZegoLiveQualityCount; ++i) {
                if (ImGui::Selectable(ZegoLiveQualityLabel(i), i == lq)) g.liveQuality = i;
            }
            ImGui::EndCombo();
        }
        ImGui::SetNextItemWidth(150.0f);
        ImGui::SliderInt("Telas a la vez", &g.liveMaxActive, 1, 32);
        hint("Máximo de telas calculándose al mismo tiempo; las demás esperan (siguen su horneado).");
        ImGui::SetNextItemWidth(150.0f);
        ImGui::SliderFloat("Distancia máx.", &g.liveMaxDistance, 5.0f, 150.0f, "%.0f m");
        hint("Las telas más lejos de la cámara no se calculan.");
        ImGui::Checkbox("Asentar telas sin hornear al empezar", &g.livePresettle);
        int liveCount = 0;
        for (const auto& o : scene.objects) {
            if (o.zego.enabled && o.zego.liveInteraction) ++liveCount;
        }
        ImGui::TextDisabled("Telas que reaccionan en el juego: %d", liveCount);
    }
    ImGui::EndTabItem();
}

} // namespace oge
