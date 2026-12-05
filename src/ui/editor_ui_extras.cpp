// "Extras Animados" tab of the "Generadores Procedurales" panel.

#include "extras/extra_settings.hpp"
#include "ui/editor_ui.hpp"
#include <algorithm>
#include <imgui.h>

namespace oge {

namespace {

constexpr float kItemW = 118.0f;

const char* const kSymbols[kExtraSymbolCount] = {
    "Punto", "Chispa", "Estrella", "Anillo", "Negra", "Corchea", "Corcheas", "Clave de sol",
    "Runa 1", "Runa 2", "Runa 3", "Pluma", "Pétalo", "Hoja", "Copo", "Llama",
    "Gota", "Calavera", "Murciélago", "Corazón", "Moneda", "Pica", "Diamante", "Hexágono",
    "Píxel", "Cero", "Uno", "Engranaje", "Luna", "Sol", "Humo", "Rayo",
    "Cruz", "Mira", "Triángulo", "Burbuja", "Flor", "Ancla", "Ola", "Huella",
    "Ojo", "Grieta", "Fantasma", "Corona", "Mariposa", "Media luna", "Flecha", "Mancha"};

void Help(const char* help) {
    if (help && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", help);
}

void Number(const char* label, float& v, float lo, float hi, const char* format = "%.2f", const char* help = nullptr) {
    ImGui::SetNextItemWidth(kItemW);
    ImGui::SliderFloat(label, &v, lo, hi, format, ImGuiSliderFlags_AlwaysClamp);
    Help(help);
}

void Percent(const char* label, float& v, float hi, const char* help = nullptr) {
    float p = v * 100.0f;
    ImGui::SetNextItemWidth(kItemW);
    if (ImGui::SliderFloat(label, &p, 0.0f, hi * 100.0f, "%.0f %%", ImGuiSliderFlags_AlwaysClamp)) v = p / 100.0f;
    Help(help);
}

void Choice(const char* label, int32_t& v, const char* names, const char* help = nullptr) {
    ImGui::SetNextItemWidth(kItemW);
    ImGui::Combo(label, &v, names, 14);
    Help(help);
}

void Symbol(const char* label, int32_t& v, const char* help = nullptr) {
    ImGui::SetNextItemWidth(kItemW);
    ImGui::Combo(label, &v, kSymbols, kExtraSymbolCount, 14);
    Help(help);
}

void Parameters(ExtraSettings& s) {
    if (ImGui::CollapsingHeader("Color y tamaño", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::ColorEdit3("Color##A", &s.colorA.x, ImGuiColorEditFlags_NoInputs);
        ImGui::SameLine(112.0f);
        ImGui::ColorEdit3("Interior##B", &s.colorB.x, ImGuiColorEditFlags_NoInputs);
        Percent("Brillo", s.glow, 2.0f, "0 % = sin luz propia, como algo real");
        Number("Tamaño##All", s.size, 0.3f, 3.0f, "%.2f", "Tamaño de todo a la vez");
        Percent("Luz", s.light, 3.0f, "Cuánto ilumina lo que tiene cerca (en escenas con alguna luz)");
    }
    if (ImGui::CollapsingHeader("Arma")) {
        Choice("Arma##Type", s.weapon, "Ninguna\0Espada\0Mandoble\0Daga\0Katana\0Estoque\0Sable\0Hacha\0Martillo\0Lanza\0Guadaña\0Báculo\0Varita\0Arco\0Escudo\0Sable de energía\0Pistola\0Rifle\0Garras\0Abanico\0Paraguas\0Espada musical\0Orbe\0Bastón\0");
        if (s.weapon != 0) {
            Choice("Mano", s.hand, "Derecha\0Izquierda\0Las dos\0");
            Choice("Material", s.material, "Acero\0Oro\0Madera\0Energía\0Cristal\0Sombra\0Hueso\0Neón\0");
            Choice("Aparece", s.appear, "Se materializa\0Crece\0Se arma por piezas\0Holograma\0Destello\0", "Cómo aparece y desaparece");
            Number("Tarda", s.appearTime, 0.03f, 2.0f, "%.2f s");
            Number("Largo", s.weaponLength, 0.3f, 3.0f);
            Number("Grosor", s.weaponWidth, 0.3f, 3.0f);
            Number("Curva", s.weaponCurve, -1.0f, 1.0f);
            Percent("Detalle", s.weaponDetail, 1.0f, "Cambia la guarda, las puntas y otros adornos del arma");
            Number("Inclinar", s.weaponPitch, -180.0f, 180.0f, "%.0f°", "Por si el arma no queda bien en la mano de tu personaje");
            Number("Girar", s.weaponTwist, -180.0f, 180.0f, "%.0f°");
        }
    }
    if (ImGui::CollapsingHeader("Estela")) {
        Choice("Estela##Type", s.trail, "Ninguna\0Suave\0Filo\0Pentagrama\0Fuego\0Rayos\0Tinta\0Píxeles\0Humo\0Datos\0", "Rastro que deja el movimiento");
        if (s.trail != 0) {
            Choice("Sale de", s.trailFrom, "Arma o manos\0Pies\0Manos y pies\0");
            Number("Dura##Trail", s.trailTime, 0.05f, 2.0f, "%.2f s");
            Number("Ancho##Trail", s.trailWidth, 0.1f, 3.0f);
        }
    }
    if (ImGui::CollapsingHeader("Símbolos en el aire")) {
        Number("Cantidad##Sym", s.rate, 0.0f, 200.0f, "%.0f /s", "0 = ninguno");
        Symbol("Símbolo 1", s.symbolA, "También se usa en el círculo y el aura");
        Symbol("Símbolo 2", s.symbolB);
        Choice("Movimiento", s.motion, "Flotan\0Caen\0Explotan\0Giran\0Remolino\0");
        Number("Tamaño##Sym", s.symbolSize, 0.2f, 5.0f);
        Number("Velocidad##Sym", s.symbolSpeed, 0.0f, 4.0f);
        Number("Duran", s.symbolLife, 0.1f, 5.0f, "%.1f s");
    }
    if (ImGui::CollapsingHeader("Pisadas")) {
        Choice("Pisada", s.step, "Ninguna\0Símbolo\0Onda\0Polvo\0Brotes\0", "Lo que aparece cuando el pie toca el suelo");
        if (s.step == static_cast<int>(ExtraStep::Symbol)) Symbol("Símbolo##Step", s.stepSymbol);
        if (s.step != 0) {
            Number("Tamaño##Step", s.stepSize, 0.2f, 4.0f);
            Number("Dura##Step", s.stepTime, 0.2f, 10.0f, "%.1f s");
        }
    }
    if (ImGui::CollapsingHeader("Círculo del suelo")) {
        Choice("Círculo", s.circle, "Ninguno\0Runas\0Pentagrama\0Radar\0Ondas\0Polígonos\0Engranaje\0Símbolos\0Sombra\0");
        if (s.circle != 0) {
            Number("Radio##Circle", s.circleRadius, 0.3f, 5.0f, "%.1f m");
            Number("Giro##Circle", s.circleSpin, -4.0f, 4.0f);
        }
    }
    if (ImGui::CollapsingHeader("Aura")) {
        Choice("Aura##Type", s.aura, "Ninguna\0Anillos\0Espiral\0Símbolos\0Columna de luz\0Rayos\0Cintas\0", "Alrededor del cuerpo");
        if (s.aura != 0) {
            int n = s.auraCount;
            ImGui::SetNextItemWidth(kItemW);
            if (ImGui::SliderInt("Cantidad##Aura", &n, 1, 12, "%d", ImGuiSliderFlags_AlwaysClamp)) s.auraCount = n;
            Number("Radio##Aura", s.auraRadius, 0.2f, 3.0f, "%.2f m");
            Number("Altura##Aura", s.auraHeight, 0.1f, 3.0f);
            Number("Giro##Aura", s.auraSpin, -4.0f, 4.0f);
        }
    }
    if (ImGui::CollapsingHeader("Adorno del cuerpo")) {
        Choice("Adorno", s.ornament, "Ninguno\0Alas\0Halo\0Corona\0Cuernos\0Visor\0Propulsores\0");
        if (s.ornament != 0) Number("Tamaño##Orn", s.ornamentSize, 0.3f, 3.0f);
    }
    if (ImGui::CollapsingHeader("Golpe")) {
        Percent("Momento", s.strikeAt, 1.0f, "En qué parte de la animación ocurre el golpe o el disparo. Se calcula solo.");
        Percent("Impacto", s.impact, 3.0f, "Chispas, ondas y grietas del golpe");
        bool emblem = s.emblem >= 0;
        if (ImGui::Checkbox("Símbolo gigante", &emblem)) s.emblem = emblem ? s.symbolA : -1;
        Help("Aparece detrás del personaje en el momento del golpe");
        if (s.emblem >= 0) {
            Symbol("Símbolo##Emblem", s.emblem);
            Number("Tamaño##Emblem", s.emblemSize, 0.2f, 4.0f);
        }
        Choice("Lanza", s.shot, "Nada\0Corte de luz\0Símbolo\0Bala\0Flecha\0Orbe\0", "Lo que sale disparado");
        if (s.shot != 0) {
            Number("Velocidad##Shot", s.shotSpeed, 0.2f, 4.0f);
            Number("Alcance", s.shotRange, 1.0f, 60.0f, "%.0f m");
        }
        Percent("Empuje", s.push, 3.0f, "Mueve los objetos con física PEGO de tipo dinámico que recibe el golpe. 0 % = solo decoración.");
    }
    if (ImGui::CollapsingHeader("Duración")) {
        Percent("Empieza", s.startAt, 1.0f, "Parte de la animación en la que aparece todo");
        Percent("Termina", s.endAt, 1.0f);
        Number("Se queda", s.linger, 0.0f, 5.0f, "%.2f s", "Tiempo que sigue en la mano después de la animación. Más tiempo: no desaparece entre golpe y golpe.");
    }
}

} // namespace

void EditorUI::DrawExtrasBase(UIActions& actions) {
    const BlenderBaseStatus& s = extrasBaseStatus;
    if (!s.any && !s.own && !s.exists) return;
    ImGui::Spacing();
    if (!ImGui::CollapsingHeader("Base de Blender##Extras", ImGuiTreeNodeFlags_DefaultOpen)) return;
    ImGui::PushTextWrapPos(0.0f);
    if (!s.saved) {
        ImGui::TextDisabled("Guarda el proyecto (Ctrl+S) y aquí aparecerá un archivo de Blender con las armas y adornos de tus animaciones, para que los cambies por los tuyos.");
        ImGui::PopTextWrapPos();
        return;
    }
    if (s.busy) ImGui::TextDisabled("%s", s.creating ? "Preparando el archivo de Blender..." : "Leyendo tus cambios...");
    else if (s.own) ImGui::TextColored(ImVec4(0.66f, 0.92f, 0.62f, 1.0f), "Tus modelos: %d", s.models);
    else ImGui::TextDisabled("Modelos generados por OGE");
    if (!s.error.empty()) ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.45f, 1.0f), "%s", s.error.c_str());
    if (s.own && !s.exists && !s.busy) ImGui::TextDisabled("Falta su archivo de Blender. Tus modelos siguen guardados en el proyecto.");
    if (!s.missing.empty() && !s.busy) {
        std::string list;
        for (const auto& m : s.missing) list += (list.empty() ? "" : ", ") + m;
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.45f, 1.0f), "Aún no están en el archivo: %s", list.c_str());
    }
    ImGui::PopTextWrapPos();
    auto ask = [&](BlenderBaseAction a) {
        actions.blenderBaseRequest = a;
        actions.blenderBaseExtras = true;
    };
    ImGui::BeginDisabled(s.busy);
    if (s.exists || s.any) {
        if (ImGui::Button("Abrir en Blender##Extras", ImVec2(-1.0f, 0.0f))) ask(BlenderBaseAction::Open);
        Help((s.file + "\nSolo las armas y adornos que diste a alguna animación.\nCambia los modelos o pon los tuyos en cada colección.\nAl guardar en Blender, OGE se actualiza solo.").c_str());
    }
    if (!s.missing.empty() && s.exists) {
        if (ImGui::Button("Añadir los nuevos al archivo", ImVec2(-1.0f, 0.0f))) ask(BlenderBaseAction::AddNew);
        Help("Añade al archivo de Blender las armas y adornos que diste después.\nCierra antes el archivo en Blender. La versión anterior queda como .blend1.");
    }
    if (s.exists) {
        if (ImGui::SmallButton("Actualizar##Extras")) ask(BlenderBaseAction::Refresh);
        Help("Vuelve a leer el archivo de Blender ahora");
        ImGui::SameLine();
    }
    if (ImGui::SmallButton("Usar la de otro proyecto")) ask(BlenderBaseAction::UseOther);
    Help("Elige la Base Extras (.blend) de otro proyecto y úsala en este.\nLa base actual se conserva en la misma carpeta.");
    if (s.own) {
        if (ImGui::SmallButton("Modelos generados##Extras")) ask(BlenderBaseAction::Restore);
        Help("Vuelve a las armas y adornos que genera OGE, con un archivo nuevo.\nEl tuyo se conserva en la misma carpeta (Ctrl+Z para deshacer).");
    }
    ImGui::EndDisabled();
    if (!s.notes.empty() && ImGui::TreeNode("##ExtrasNotes", "Avisos (%d)", static_cast<int>(s.notes.size()))) {
        ImGui::PushTextWrapPos(0.0f);
        for (const auto& n : s.notes) ImGui::TextDisabled("%s", n.c_str());
        ImGui::PopTextWrapPos();
        ImGui::TreePop();
    }
}

void EditorUI::DrawExtrasTab(Scene& scene, const SceneObject* selected, UIActions& actions) {
    auto isCharacter = [](const SceneObject& o) { return o.shape == ShapeType::Character || o.shape == ShapeType::Npc; };
    const SceneObject* who = selected && isCharacter(*selected) ? selected : scene.FindById(extrasObject_);
    if (!who || !isCharacter(*who)) who = scene.FindCharacterObject();
    const CharacterAsset* ch = nullptr;
    if (who) {
        extrasObject_ = who->id;
        ch = scene.FindCharacterAsset(who->shape == ShapeType::Npc && who->npc.characterAssetId != 0 ? who->npc.characterAssetId : who->characterAssetId);
    }
    if (!ch || ch->animations.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ImGui::TextDisabled(ch ? "Este personaje aún no tiene animaciones. Añádelas en la pestaña Personaje."
                               : "Selecciona un personaje para darle armas, magia y pisadas que acompañan sus animaciones.");
        ImGui::PopTextWrapPos();
        return;
    }
    ImGui::TextColored(ImVec4(0.55f, 0.88f, 1.0f, 1.0f), "%s", who->name.c_str());

    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::BeginCombo("##ExtraTheme", ExtraThemeName(extrasTheme_), ImGuiComboFlags_HeightLargest)) {
        for (int t = 0; t < kExtraThemeCount; ++t) {
            if (ImGui::Selectable(ExtraThemeName(t), t == extrasTheme_)) extrasTheme_ = t;
        }
        ImGui::EndCombo();
    }
    Help("Estilo");

    const CharacterAnimClip* clip = nullptr;
    for (const auto& c : ch->animations) {
        if (c.id == extrasClip_) clip = &c;
    }
    if (!clip) clip = &ch->animations.front();
    AnimExtra* extra = FindAnimExtra(scene.animExtras, ch->id, clip->id, clip->name);

    auto apply = [&](const CharacterAnimClip& c, int theme, int variant, int seed) {
        const ExtraSettings s = MakeExtraSettings(theme, variant, AnalyzeExtraClip(*ch, c), c.name, seed);
        if (AnimExtra* e = FindAnimExtra(scene.animExtras, ch->id, c.id, c.name)) e->s = s;
        else scene.animExtras.push_back({ch->id, c.id, c.name, s});
    };

    ImGui::TextDisabled("Animaciones");
    const float row = ImGui::GetTextLineHeightWithSpacing();
    if (ImGui::BeginChild("##ExtraClips", ImVec2(0.0f, row * static_cast<float>(std::clamp<size_t>(ch->animations.size(), 2, 7)) + 8.0f), ImGuiChildFlags_Borders)) {
        for (const auto& c : ch->animations) {
            ImGui::PushID(static_cast<int>(c.id));
            const bool has = FindAnimExtra(scene.animExtras, ch->id, c.id, c.name) != nullptr;
            if (has) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.66f, 0.92f, 0.62f, 1.0f));
            if (ImGui::Selectable(c.name.empty() ? "(sin nombre)" : c.name.c_str(), &c == clip)) extrasClip_ = c.id;
            if (has) ImGui::PopStyleColor();
            Help(has ? "Con extras" : "Sin extras");
            ImGui::PopID();
        }
    }
    ImGui::EndChild();

    ImGui::TextDisabled("Variantes");
    const int shown = extra && extra->s.theme == extrasTheme_ ? extra->s.variant : -1;
    int wanted = -2;
    for (int v = 0; v < kExtraVariantCount; ++v) {
        if (ImGui::Selectable(ExtraVariantName(extrasTheme_, v), v == shown, 0, ImVec2(v % 2 ? 0.0f : 106.0f, 0.0f))) wanted = v;
        if (v % 2 == 0) ImGui::SameLine();
    }
    if (wanted >= 0) apply(*clip, extrasTheme_, wanted, 1);
    if (ImGui::Button("Poner en todas", ImVec2(112.0f, 0.0f))) {
        for (const auto& c : ch->animations) apply(c, extrasTheme_, std::max(shown, 0), 1);
    }
    Help("Da esta variante a todas las animaciones del personaje. Cada una recibe lo que le corresponde:\narma al atacar, huellas al caminar, escudo al defenderse...");
    ImGui::SameLine();
    ImGui::BeginDisabled(!extra);
    if (ImGui::Button("Quitar", ImVec2(-1.0f, 0.0f)) && extra) {
        scene.animExtras.erase(scene.animExtras.begin() + (extra - scene.animExtras.data()));
    }
    ImGui::EndDisabled();
    Help("Deja esta animación sin extras");

    extra = FindAnimExtra(scene.animExtras, ch->id, clip->id, clip->name);
    if (!extra) return;
    ImGui::Separator();
    ImGui::Checkbox("Verlo en la escena", &extrasPreview_);
    if (extrasPreview_) {
        actions.extraPreviewObject = who->id;
        actions.extraPreviewClip = clip->id;
    }
    int seed = extra->s.seed;
    ImGui::SetNextItemWidth(70.0f);
    bool remake = ImGui::InputInt("##ExtraSeed", &seed, 0);
    Help("Cada número es una versión distinta de la misma variante (1 = la original)");
    ImGui::SameLine();
    if (ImGui::Button("Otra versión", ImVec2(-1.0f, 0.0f))) {
        seed = static_cast<int>((static_cast<uint32_t>(seed) * 1103515245u + 12345u + static_cast<uint32_t>(ImGui::GetFrameCount())) % 100000u) + 2;
        remake = true;
    }
    if (remake) apply(*clip, extra->s.theme, extra->s.variant, seed);
    else Parameters(extra->s);
}

} // namespace oge
