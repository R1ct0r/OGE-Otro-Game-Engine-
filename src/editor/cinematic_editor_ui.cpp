// Panels of the cinematics creation mode (see cinematic_editor.hpp).

#include "editor/cinematic_editor.hpp"

#include "editor/app_state.hpp"
#include "editor/editor_actions.hpp"
#include "ui/ui_theme.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <imgui.h>

namespace oge_editor {

using namespace oge;

namespace {

constexpr ImU32 kYellow = IM_COL32(255, 214, 64, 255);
constexpr ImU32 kCameraCol = IM_COL32(120, 190, 255, 255);
constexpr ImU32 kCharCol = IM_COL32(120, 220, 150, 255);
constexpr ImU32 kMeshCol = IM_COL32(255, 160, 70, 255);
constexpr ImU32 kSoundCol = IM_COL32(190, 140, 255, 255);
constexpr float kRowHeight = 24.0f;
constexpr int kMaxBarRows = 6; // Animations and sounds shown at once (the wheel scrolls the rest)

constexpr ImGuiWindowFlags kFixed = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse;

void Hint(const char* text) {
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("%s", text);
    ImGui::PopTextWrapPos();
}

bool Switch(const char* label, bool& on) {
    ImGui::PushID(label);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetTextLineHeight() + 2.0f, w = h * 1.9f;
    const bool clicked = ImGui::InvisibleButton("##switch", ImVec2(w + 8.0f + ImGui::CalcTextSize(label).x, h));
    if (clicked) on = !on;
    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    const float t = ui::Animate(ImGui::GetID("##anim"), on ? 1.0f : 0.0f, 16.0f), r = h * 0.5f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), ui::LerpColor(IM_COL32(58, 62, 74, 255), IM_COL32(64, 114, 224, 255), t), r);
    dl->AddCircleFilled(ImVec2(p.x + r + (w - h) * t, p.y + r), r - 2.5f, IM_COL32(240, 243, 250, 255));
    dl->AddText(ImVec2(p.x + w + 8.0f, p.y + 1.0f), ImGui::GetColorU32(ImGuiCol_Text), label);
    ImGui::PopID();
    return clicked;
}

/// Darkens the editor behind a centred menu and keeps it from being clicked by accident.
void DimBackground() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(vp->Size, ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.45f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##OGE_CinematicDim", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
    ImGui::End();
    ImGui::PopStyleVar(2);
}

/// 3D lines drawn over the viewport.
struct Projector {
    glm::mat4 vp{1.0f};
    float w = 1.0f, h = 1.0f;

    ImVec2 ToScreen(const glm::vec4& c) const { return ImVec2((c.x / c.w * 0.5f + 0.5f) * w, (0.5f - c.y / c.w * 0.5f) * h); }
    bool Point(const glm::vec3& p, ImVec2& out) const {
        const glm::vec4 c = vp * glm::vec4(p, 1.0f);
        if (c.w < 0.05f) return false;
        out = ToScreen(c);
        return true;
    }
    void Line(ImDrawList* dl, const glm::vec3& a, const glm::vec3& b, ImU32 col, float thick) const {
        glm::vec4 ca = vp * glm::vec4(a, 1.0f), cb = vp * glm::vec4(b, 1.0f);
        constexpr float kNear = 0.05f;
        if (ca.w < kNear && cb.w < kNear) return;
        if (ca.w < kNear) ca = glm::mix(ca, cb, (kNear - ca.w) / (cb.w - ca.w));
        if (cb.w < kNear) cb = glm::mix(cb, ca, (kNear - cb.w) / (ca.w - cb.w));
        dl->AddLine(ToScreen(ca), ToScreen(cb), col, thick);
    }
    void CameraShape(ImDrawList* dl, const CinematicCameraKey& k, float size, ImU32 col, float thick) const {
        const float cosP = std::cos(k.pitch);
        const glm::vec3 view = -glm::vec3(cosP * std::cos(k.yaw), cosP * std::sin(k.yaw), std::sin(k.pitch));
        const glm::vec3 right = glm::normalize(glm::cross(view, glm::vec3(0.0f, 0.0f, 1.0f)) + glm::vec3(1e-6f, 0.0f, 0.0f));
        const glm::vec3 up = glm::cross(right, view);
        const glm::vec3 c = k.position + view * size;
        const glm::vec3 r = right * (size * 0.62f), u = up * (size * 0.38f);
        const glm::vec3 q[4] = {c - r + u, c + r + u, c + r - u, c - r - u};
        for (int i = 0; i < 4; ++i) {
            Line(dl, k.position, q[i], col, thick);
            Line(dl, q[i], q[(i + 1) % 4], col, thick);
        }
        Line(dl, q[0], c + u * 1.7f, col, thick);
        Line(dl, q[1], c + u * 1.7f, col, thick);
    }
};

void Diamond(ImDrawList* dl, ImVec2 c, float r, ImU32 col, bool selected) {
    dl->AddQuadFilled(ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y), col);
    if (selected) dl->AddQuad(ImVec2(c.x, c.y - r - 2), ImVec2(c.x + r + 2, c.y), ImVec2(c.x, c.y + r + 2), ImVec2(c.x - r - 2, c.y), IM_COL32_WHITE, 1.8f);
}

} // namespace

void CinematicEditor::DrawUi(AppState& state, const std::string& message, bool isError) {
    if (stage_ == Stage::Closed) return;
    if (!message.empty() && Editing()) Say(message, isError);
    if (Editing()) {
        DrawOverlay(state);
        DrawHelpBar(state);
        if (draft_.mode == CinematicMode::SemiAuto) DrawActionsPanel(state);
        else DrawManualPanel(state);
        DrawMeshPanel(state);
        DrawSoundPanel(state);
        DrawTimeline(state);
        if (stage_ == Stage::SavePrompt) {
            DrawSavePrompt(state);
            return;
        }
        // Same 3D gizmo as the editor, next to the panels on the right
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        UIActions view;
        state.ui.Draw3DNavGizmo(state.camera, vp->WorkPos.x + vp->WorkSize.x - 286.0f, vp->WorkPos.y + 56.0f, view);
        if (view.gizmoSnapAxis >= 0) playing_ = false;
        ApplyNavGizmo(state, view);
        return;
    }
    DrawMenu(state);
}

void CinematicEditor::DrawMenu(AppState& state) {
    DimBackground();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(520.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowFocus(); // Always above the dimmed background
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22.0f, 18.0f));
    if (ImGui::Begin("##OGE_CinematicMenu", nullptr, kFixed | ImGuiWindowFlags_AlwaysAutoResize)) {
        ui::DrawWindowShadow();
        if (stage_ == Stage::Loading) {
            ImGui::TextColored(ui::kAccentText, "Preparando la cinemática %d...", job_.number);
            Hint("Leyendo las animaciones de la carpeta. Tarda unos segundos.");
        } else if (choosingFolder_) {
            ImGui::TextColored(ui::kAccentText, "¿Qué cinemática quieres crear?");
            Hint("Cada número es una carpeta dentro de cinematics.");
            ImGui::Spacing();
            for (const auto& f : folders_) {
                char label[128];
                std::snprintf(label, sizeof(label), "Carpeta %d   (%d acciones, %d de desplazamiento)%s", f.number, f.actions, f.links,
                              state.scene.FindCinematic(f.number) ? "  · continuar" : "");
                ImGui::BeginDisabled(f.actions == 0);
                if (ImGui::Button(label, ImVec2(-1.0f, 34.0f))) {
                    StartLoading(state, f);
                    ImGui::EndDisabled();
                    break;
                }
                ImGui::EndDisabled();
            }
            if (ImGui::Button("Volver", ImVec2(110.0f, 0.0f))) choosingFolder_ = false;
        } else {
            ImGui::TextColored(ui::kAccentText, "Crear cinemática");
            ImGui::Spacing();
            if (ImGui::Button("Manual", ImVec2(-1.0f, 40.0f))) {
                int32_t next = 1;
                while (state.scene.FindCinematic(next)) ++next;
                BeginManual(state, next);
            }
            Hint("Mueves y animas a mano la cámara y el personaje, hueso a hueso.");
            ImGui::Spacing();
            if (ImGui::Button("Semi-Automático", ImVec2(-1.0f, 40.0f))) {
                int usable = 0;
                const FolderInfo* only = nullptr;
                for (const auto& f : folders_) {
                    if (f.actions > 0) {
                        ++usable;
                        only = &f;
                    }
                }
                if (usable == 0) Say("Crea la carpeta cinematics\\1 y pon dentro tus animaciones de Mixamo: 1_Nombre.fbx, 2_Nombre.fbx...", true);
                else if (usable == 1) StartLoading(state, FolderInfo(*only));
                else choosingFolder_ = true;
            }
            Hint("Colocas al personaje en cada acción y OGE resuelve cómo llega de una a otra.");
            if (!state.scene.cinematics.empty() && stage_ == Stage::Menu) {
                ImGui::SeparatorText("Continuar una cinemática");
                for (size_t i = 0; i < state.scene.cinematics.size(); ++i) {
                    const Cinematic& c = state.scene.cinematics[i];
                    char label[64];
                    std::snprintf(label, sizeof(label), "%d · %s", c.number, c.mode == CinematicMode::Manual ? "Manual" : "Semi-Automático");
                    if (i % 3 != 0) ImGui::SameLine();
                    if (ImGui::Button(label, ImVec2(150.0f, 0.0f))) {
                        Edit(state, c.number);
                        break;
                    }
                }
            }
            ImGui::Spacing();
            ImGui::TextDisabled("C o Esc: cerrar");
        }
        if (messageTime_ > 0.0f) {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextColored(messageError_ ? ImVec4(1.0f, 0.5f, 0.42f, 1.0f) : ImVec4(0.45f, 0.88f, 0.56f, 1.0f), "%s", message_.c_str());
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void CinematicEditor::DrawSavePrompt(AppState& state) {
    DimBackground();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.42f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(430.0f, 0.0f), ImGuiCond_Always);
    ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22.0f, 18.0f));
    bool save = false, discard = false;
    if (ImGui::Begin("##OGE_CinematicSave", nullptr, kFixed | ImGuiWindowFlags_AlwaysAutoResize)) {
        ui::DrawWindowShadow();
        ImGui::TextColored(ui::kAccentText, "Terminar la cinemática");
        ImGui::SetNextItemWidth(130.0f);
        ImGui::InputInt("Número de cinemática", &saveNumber_);
        saveNumber_ = std::clamp(saveNumber_, 1, 9999);
        bool valid = true;
        if (draft_.mode == CinematicMode::SemiAuto && saveNumber_ != folderNumber_) {
            valid = false;
            ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.35f, 1.0f), "Debe ser %d, como su carpeta de animaciones.", folderNumber_);
        } else if (replaces_ || (saveNumber_ != draft_.number && state.scene.FindCinematic(saveNumber_))) {
            ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.35f, 1.0f), "Ya existe la %d: será reemplazada.", saveNumber_);
        }
        for (const auto& a : draft_.actions) {
            if (a.durationFrames <= 0.0f) {
                ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.35f, 1.0f), "Faltan acciones por colocar: podrás continuar después.");
                break;
            }
        }
        ImGui::Spacing();
        ImGui::BeginDisabled(!valid);
        save = ImGui::Button("Guardar y salir", ImVec2(-1.0f, 34.0f));
        ImGui::EndDisabled();
        discard = ImGui::Button("Salir sin guardar", ImVec2(190.0f, 0.0f));
        ImGui::SameLine();
        if (ImGui::Button("Seguir editando", ImVec2(-1.0f, 0.0f))) stage_ = Stage::Editing;
    }
    ImGui::End();
    ImGui::PopStyleVar();
    if (save) SaveAndClose(state, saveNumber_);
    else if (discard) Discard(state);
}

void CinematicEditor::DrawHelpBar(AppState& state) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    constexpr ImGuiWindowFlags kBar = kFixed | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing;
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + 14.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    if (ImGui::Begin("##OGE_CinematicBar", nullptr, kBar)) {
        ui::DrawWindowShadow();
        const bool semi = draft_.mode == CinematicMode::SemiAuto;
        ImGui::TextColored(ImVec4(1.0f, 0.84f, 0.25f, 1.0f), "CINEMÁTICA %d", draft_.number);
        ui::InlineDivider();
        if (grab_ != Grab::None) {
            ImGui::TextUnformatted("Clic: aceptar   ·   X / Y / Z: un solo eje   ·   Clic derecho: cancelar");
        } else if (timing_) {
            ImGui::TextUnformatted("Suelta Shift y la flecha cuando dure lo que quieras");
        } else if (semi && placing_) {
            ImGui::TextUnformatted("G: mover   ·   R: girar   ·   Mantén Shift + flecha derecha: duración");
        } else if (semi) {
            ImGui::TextUnformatted("Espacio: reproducir   ·   I: keyframe de cámara   ·   Ctrl+B: cámara estática   ·   Shift+S: cámara de juego");
        } else {
            ImGui::TextUnformatted("I: keyframe   ·   Ctrl+B: cámara estática   ·   Clic en un hueso + R: girarlo   ·   G: mover   ·   Espacio: reproducir");
        }
        if (!state.ui.ViewportViewLabel().empty()) {
            ui::InlineDivider();
            ImGui::TextColored(ImVec4(0.55f, 0.80f, 1.0f, 1.0f), "%s", state.ui.ViewportViewLabel().c_str());
        }
        ui::InlineDivider();
        ImGui::TextDisabled("C: terminar");
    }
    ImGui::End();

    if (timing_) {
        ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + 70.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        if (ImGui::Begin("##OGE_CinematicTiming", nullptr, kBar)) {
            ImGui::SetWindowFontScale(1.7f);
            ImGui::TextColored(ImVec4(1.0f, 0.84f, 0.25f, 1.0f), "%d fotogramas  (%.1f s)", static_cast<int>(timedFrames_), timedFrames_ / std::max(draft_.fps, 1.0f));
            ImGui::SetWindowFontScale(1.0f);
        }
        ImGui::End();
    } else if (messageTime_ > 0.0f) {
        ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + 62.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, std::clamp(messageTime_ / 0.4f, 0.05f, 1.0f));
        if (ImGui::Begin("##OGE_CinematicToast", nullptr, kBar | ImGuiWindowFlags_NoInputs)) {
            ImGui::TextColored(messageError_ ? ImVec4(1.0f, 0.5f, 0.42f, 1.0f) : ImVec4(0.45f, 0.88f, 0.56f, 1.0f), "%s", message_.c_str());
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }
}

void CinematicEditor::DrawActionsPanel(AppState& state) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + 14.0f, vp->WorkPos.y + 60.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(290.0f, 60.0f), ImVec2(290.0f, std::max(vp->WorkSize.y - TimelineHeight() - 88.0f, 160.0f)));
    int select = -1;
    bool replan = false;
    if (ImGui::Begin("##OGE_CinematicActions", nullptr, kFixed | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing)) {
        ui::DrawWindowShadow();
        ui::SmoothScrollCurrentWindow();
        ImGui::TextColored(ui::kAccentText, "Acciones");
        for (size_t i = 0; i < draft_.actions.size(); ++i) {
            CinematicAction& a = draft_.actions[i];
            const auto& clips = draft_.clipSet->clips;
            ImGui::PushID(static_cast<int>(i));
            const bool reachable = static_cast<int>(i) < introduced_;
            if (i > 0 && a.durationFrames > 0.0f) {
                // How the character gets here
                const bool automatic = a.travelClip < 0 || static_cast<size_t>(a.travelClip) >= clips.size();
                ImGui::TextColored(a.travelBlocked ? ImVec4(1.0f, 0.5f, 0.42f, 1.0f) : ImVec4(0.62f, 0.68f, 0.78f, 1.0f), "   %s",
                                   a.travelBlocked ? "Sin camino: línea recta" : a.travelSummary.c_str());
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 14.0f);
                ImGui::SetNextItemWidth(170.0f);
                if (ImGui::BeginCombo("##viaje", automatic ? "Automático" : CinematicClipLabel(clips[static_cast<size_t>(a.travelClip)].name).c_str())) {
                    int32_t choice = -2;
                    if (ImGui::Selectable("Automático", automatic)) choice = -1;
                    for (size_t k = 0; k < clips.size(); ++k) {
                        if (CinematicActionNumber(clips[k].name) > 0) continue;
                        if (ImGui::Selectable(clips[k].name.c_str(), a.travelClip == static_cast<int32_t>(k))) choice = static_cast<int32_t>(k);
                    }
                    if (choice != -2 && choice != a.travelClip) {
                        PushUndo();
                        a.travelClip = choice;
                        replan = true;
                    }
                    ImGui::EndCombo();
                }
            }
            char label[160];
            std::snprintf(label, sizeof(label), "%d. %s", static_cast<int>(i) + 1, CinematicClipLabel(clips[static_cast<size_t>(a.clip)].name).c_str());
            ImGui::BeginDisabled(!reachable);
            if (ImGui::Selectable(label, placing_ && selectedAction_ == static_cast<int>(i), 0, ImVec2(160.0f, 0.0f))) select = static_cast<int>(i);
            ImGui::EndDisabled();
            ImGui::SameLine(176.0f);
            if (a.durationFrames > 0.0f) {
                float frames = a.durationFrames;
                ImGui::SetNextItemWidth(92.0f);
                const bool changed = ImGui::DragFloat("##dur", &frames, 0.5f, 6.0f, 20000.0f, "%.0f fot.");
                if (ImGui::IsItemActivated()) PushUndo();
                if (changed) a.durationFrames = std::clamp(std::round(frames), 6.0f, 20000.0f);
                if (ImGui::IsItemDeactivatedAfterEdit()) replan = true;
            } else {
                ImGui::TextDisabled("%s", reachable ? "colócala" : "pendiente");
            }
            ImGui::PopID();
        }
    }
    ImGui::End();
    if (select >= 0) SelectAction(state, select);
    if (replan) {
        const bool wasPlacing = placing_;
        Replan(state);
        if (wasPlacing) SelectAction(state, selectedAction_);
        else GoToFrame(state, std::min(frame_, ContentEnd(state)), false);
    }
}

void CinematicEditor::DrawManualPanel(AppState& state) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + 14.0f, vp->WorkPos.y + 60.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(250.0f, 0.0f), ImGuiCond_Always);
    if (ImGui::Begin("##OGE_CinematicManual", nullptr, kFixed | ImGuiWindowFlags_NoFocusOnAppearing)) {
        ui::DrawWindowShadow();
        ImGui::TextColored(ui::kAccentText, "La tecla I guarda");
        int target = static_cast<int>(selectedBone_ >= 0 ? KeyTarget::Character : keyTarget_);
        ImGui::BeginDisabled(selectedBone_ >= 0);
        ImGui::RadioButton("Cámara y personaje", &target, 0);
        ImGui::RadioButton("Solo la cámara", &target, 1);
        ImGui::RadioButton("Solo el personaje", &target, 2);
        ImGui::EndDisabled();
        if (selectedBone_ >= 0) Hint("Con un hueso elegido se guarda solo el personaje.");
        else keyTarget_ = static_cast<KeyTarget>(target);
        ImGui::Spacing();
        const SceneObject* obj = state.scene.FindById(characterId_);
        const CharacterAsset* ch = obj ? state.scene.FindCharacterAsset(obj->characterAssetId) : nullptr;
        if (!ch) {
            Hint("Esta escena no tiene personaje: solo se anima la cámara.");
        } else {
            std::string name = "Todo el cuerpo";
            auto shortName = [](const std::string& n) {
                const size_t c = n.rfind(':');
                return c == std::string::npos ? n : n.substr(c + 1);
            };
            if (selectedBone_ >= 0 && static_cast<size_t>(selectedBone_) < ch->bones.size()) name = shortName(ch->bones[static_cast<size_t>(selectedBone_)].name);
            ImGui::TextUnformatted("Hueso");
            ImGui::SetNextItemWidth(-1.0f);
            if (ImGui::BeginCombo("##hueso", name.c_str())) {
                if (ImGui::Selectable("Todo el cuerpo", selectedBone_ < 0)) selectedBone_ = -1;
                for (size_t i = 0; i < ch->bones.size(); ++i) {
                    ImGui::PushID(static_cast<int>(i));
                    if (ImGui::Selectable(shortName(ch->bones[i].name).c_str(), selectedBone_ == static_cast<int>(i))) selectedBone_ = static_cast<int>(i);
                    ImGui::PopID();
                }
                ImGui::EndCombo();
            }
        }
        ImGui::Spacing();
        float seconds = draft_.lengthFrames / std::max(draft_.fps, 1.0f);
        ImGui::SetNextItemWidth(110.0f);
        const bool changed = ImGui::DragFloat("Duración", &seconds, 0.05f, 0.5f, 600.0f, "%.1f s");
        if (ImGui::IsItemActivated()) PushUndo();
        if (changed) {
            draft_.lengthFrames = std::round(std::clamp(seconds, 0.5f, 600.0f) * draft_.fps);
            draft_.lengthFrames = KeysEnd(); // Never shorter than its keyframes
        }
    }
    ImGui::End();
}

void CinematicEditor::DrawMeshPanel(AppState& state) {
    std::vector<const SceneObject*> animated;
    for (const auto& o : state.scene.objects) {
        float a = 0.0f, b = 0.0f;
        const bool mesh = o.shape == ShapeType::Mesh || o.shape == ShapeType::Box || o.shape == ShapeType::Sphere ||
                          o.shape == ShapeType::Cylinder || o.shape == ShapeType::Capsule || o.shape == ShapeType::Empty;
        if (mesh && ObjectAnimationSpan(o, a, b)) animated.push_back(&o);
    }
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float room = std::max(vp->WorkSize.y - TimelineHeight() - 88.0f, 160.0f);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x - 14.0f, vp->WorkPos.y + 60.0f), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(260.0f, 60.0f), ImVec2(260.0f, room * 0.5f - 5.0f));
    if (ImGui::Begin("##OGE_CinematicMeshes", nullptr, kFixed | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing)) {
        ui::DrawWindowShadow();
        ui::SmoothScrollCurrentWindow();
        ImGui::TextColored(ui::kAccentText, "Animaciones");
        if (animated.empty()) Hint("No hay mallas con animación de Blender en esta escena.");
        else Hint("Marca una y arrastra su barra en la línea de tiempo.");
        for (const SceneObject* o : animated) {
            ImGui::PushID(static_cast<int>(o->id));
            int entry = -1;
            for (size_t i = 0; i < draft_.meshAnims.size(); ++i) {
                if (draft_.meshAnims[i].objectId == o->id) entry = static_cast<int>(i);
            }
            bool included = entry >= 0;
            if (ImGui::Checkbox(o->name.c_str(), &included)) {
                PushUndo();
                const float before = ContentEnd(state);
                if (included) {
                    draft_.meshAnims.push_back({o->id, o->name, 0.0f});
                    float a = 0.0f, b = 0.0f;
                    if (ObjectAnimationSpan(*o, a, b) && a < 1.0f) draft_.meshAnims.back().shiftFrames = 1.0f - a;
                } else {
                    draft_.meshAnims.erase(draft_.meshAnims.begin() + entry);
                }
                selTrack_ = included ? Track::Mesh : Track::None;
                selKey_ = included ? static_cast<int>(draft_.meshAnims.size()) - 1 : -1;
                barScroll_ = included ? std::max(selKey_ - kMaxBarRows + 1, 0) : barScroll_;
                ++draft_.revision;
                if (ContentEnd(state) > before + 0.5f) Say("La cinemática se alarga para que la animación quepa entera");
                if (!placing_) ShowFrame(state);
            }
            for (auto& m : draft_.meshAnims) {
                if (m.objectId != o->id) continue;
                ImGui::Indent(14.0f);
                bool stays = m.staysAfter;
                if (Switch("Se queda así al terminar", stays)) {
                    PushUndo();
                    m.staysAfter = stays;
                    ++draft_.revision;
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s", m.staysAfter ? "Después de la cinemática se queda como terminó.\nEl jugador puede volver a usarla con sus triggers."
                                                         : "Después de la cinemática vuelve a estar como antes.");
                }
                ImGui::Unindent(14.0f);
                break;
            }
            ImGui::PopID();
        }
        meshPanelHeight_ = ImGui::GetWindowHeight();
    }
    ImGui::End();
}

void CinematicEditor::DrawSoundPanel(AppState& state) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float room = std::max(vp->WorkSize.y - TimelineHeight() - 88.0f, 160.0f);
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x - 14.0f, vp->WorkPos.y + 70.0f + meshPanelHeight_), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(260.0f, 60.0f), ImVec2(260.0f, std::max(room - meshPanelHeight_ - 10.0f, 70.0f)));
    if (ImGui::Begin("##OGE_CinematicSounds", nullptr, kFixed | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing)) {
        ui::DrawWindowShadow();
        ui::SmoothScrollCurrentWindow();
        ImGui::TextColored(ui::kAccentText, "Sonidos");
        bool any = false;
        for (auto& o : state.scene.objects) {
            if (o.shape != ShapeType::Audio) continue;
            if (!any) Hint("Marca uno y arrastra su barra para elegir cuándo empieza.");
            any = true;
            ImGui::PushID(static_cast<int>(o.id));
            int entry = -1;
            for (size_t i = 0; i < draft_.sounds.size(); ++i) {
                if (draft_.sounds[i].objectId == o.id) entry = static_cast<int>(i);
            }
            bool included = entry >= 0;
            if (ImGui::Checkbox(o.name.c_str(), &included)) {
                PushUndo();
                if (included) {
                    // It starts at the playhead
                    draft_.sounds.push_back({o.id, o.name, std::clamp(std::round(frame_), 1.0f, std::max(ContentEnd(state) - 1.0f, 1.0f)), CinematicSoundMode::Once});
                    entry = static_cast<int>(draft_.sounds.size()) - 1;
                    selTrack_ = Track::Sound;
                    selKey_ = entry;
                    barScroll_ = std::max(static_cast<int>(draft_.meshAnims.size()) + entry - kMaxBarRows + 1, 0);
                } else {
                    draft_.sounds.erase(draft_.sounds.begin() + entry);
                    entry = -1;
                    selTrack_ = Track::None;
                    selKey_ = -1;
                    o.audio.cinematic = AudioCinematicState::None;
                }
                ++draft_.revision;
            }
            if (entry >= 0) {
                ImGui::Indent(14.0f);
                int mode = static_cast<int>(draft_.sounds[static_cast<size_t>(entry)].mode);
                const int old = mode;
                ImGui::RadioButton("Sonido de Única Reproducción", &mode, 0);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Se oye una sola vez, dentro de la cinemática");
                ImGui::RadioButton("Sonido In Game", &mode, 1);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Al terminar la cinemática sigue sonando en el juego, sin cortes");
                if (mode != old) {
                    PushUndo();
                    draft_.sounds[static_cast<size_t>(entry)].mode = static_cast<CinematicSoundMode>(mode);
                    ++draft_.revision;
                }
                ImGui::Unindent(14.0f);
            }
            ImGui::PopID();
        }
        if (!any) Hint("No hay sonidos en esta escena. Añádelos en la pestaña Audio.");
    }
    ImGui::End();
}

float CinematicEditor::TimelineHeight() const {
    const int bars = static_cast<int>(draft_.meshAnims.size() + draft_.sounds.size());
    return 70.0f + kRowHeight * static_cast<float>(2 + std::min(bars, kMaxBarRows));
}

void CinematicEditor::DrawTimeline(AppState& state) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float rowH = kRowHeight;
    const int barCount = static_cast<int>(draft_.meshAnims.size() + draft_.sounds.size());
    const int barRows = std::min(barCount, kMaxBarRows);
    const int rows = 2 + barRows;
    const float height = TimelineHeight();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + 14.0f, vp->WorkPos.y + vp->WorkSize.y - height - 14.0f), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x - 28.0f, height), ImGuiCond_Always);
    if (!ImGui::Begin("##OGE_CinematicTimeline", nullptr, kFixed | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        return;
    }
    ui::DrawWindowShadow();
    if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0.0f) barScroll_ -= (ImGui::GetIO().MouseWheel > 0.0f) ? 1 : -1;
    barScroll_ = std::clamp(barScroll_, 0, barCount - barRows);
    const float end = ContentEnd(state);
    if (ImGui::Button(playing_ ? "Pausa" : "Reproducir", ImVec2(92.0f, 0.0f))) OnKey(state, 32 /* GLFW_KEY_SPACE */, 0);
    ImGui::SameLine();
    if (ImGui::Button("Keyframe (I)")) InsertKeys(state);
    ImGui::SameLine();
    if (ImGui::Button("Cámara estática (Ctrl+B)")) InsertStaticCamera(state);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("La cámara se queda quieta aquí hasta el siguiente keyframe de cámara");
    ImGui::SameLine();
    ImGui::Checkbox("Ver por la cámara", &lookThrough_);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Al reproducir, la vista sigue los keyframes de cámara");
    ui::InlineDivider();
    ImGui::Text("Fotograma %d / %d", static_cast<int>(std::round(frame_)), static_cast<int>(std::round(end)));
    ui::InlineDivider();
    ImGui::TextDisabled("%.1f s", end / std::max(draft_.fps, 1.0f));

    const float labelW = 120.0f;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float x0 = origin.x + labelW;
    const float width = std::max(ImGui::GetContentRegionAvail().x - labelW - 8.0f, 50.0f);
    // While dragging, the scale does not move under the mouse
    static float viewEnd = 120.0f;
    if (!draggingKey_ && !scrubbing_) viewEnd = std::max(end * 1.06f, 48.0f);
    auto xOf = [&](float f) { return x0 + (f - 1.0f) / (viewEnd - 1.0f) * width; };
    auto frameOf = [&](float x) { return 1.0f + (x - x0) / width * (viewEnd - 1.0f); };
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImU32 dim = IM_COL32(150, 160, 180, 160);
    const float rulerH = 16.0f;

    // Ruler (click or drag to move the playhead)
    float stepF = 5.0f;
    while (stepF / viewEnd * width < 46.0f) stepF *= (std::fmod(std::log10(stepF), 1.0f) > 0.6f) ? 2.0f : 5.0f;
    for (float f = 0.0f; f <= viewEnd; f += stepF) {
        const float x = xOf(std::max(f, 1.0f));
        dl->AddLine(ImVec2(x, origin.y + rulerH - 4.0f), ImVec2(x, origin.y + rulerH + rowH * static_cast<float>(rows)), IM_COL32(120, 130, 150, 40));
        char t[16];
        std::snprintf(t, sizeof(t), "%d", static_cast<int>(std::max(f, 1.0f)));
        dl->AddText(ImVec2(x + 3.0f, origin.y - 2.0f), dim, t);
    }
    const ImVec2 bottom(x0 + width, origin.y + rulerH + rowH * static_cast<float>(rows));
    dl->AddRectFilled(ImVec2(xOf(end), origin.y + rulerH), bottom, IM_COL32(0, 0, 0, 70));

    const float mouseX = ImGui::GetIO().MousePos.x;
    ImGui::SetCursorScreenPos(ImVec2(x0 - 6.0f, origin.y - 2.0f));
    ImGui::InvisibleButton("##regla", ImVec2(width + 12.0f, rulerH));
    if (ImGui::IsItemActive()) {
        scrubbing_ = true;
        playing_ = false;
        GoToFrame(state, std::clamp(std::round(frameOf(mouseX)), 1.0f, std::max(end, 1.0f)));
    } else {
        scrubbing_ = false;
    }

    auto rowY = [&](int r) { return origin.y + rulerH + rowH * (static_cast<float>(r) + 0.5f); };
    auto label = [&](int r, const char* text, ImU32 col) {
        dl->PushClipRect(ImVec2(origin.x, rowY(r) - rowH * 0.5f), ImVec2(x0 - 10.0f, rowY(r) + rowH * 0.5f), true);
        dl->AddText(ImVec2(origin.x, rowY(r) - ImGui::GetFontSize() * 0.5f), col, text);
        dl->PopClipRect();
        dl->AddLine(ImVec2(x0, rowY(r)), ImVec2(x0 + width, rowY(r)), IM_COL32(120, 130, 150, 45));
    };
    bool anyDrag = false;
    // Returns the frame a key is being dragged to (or -1)
    auto keyHandle = [&](const char* id, int index, float frame, int row, ImU32 col, bool selected, bool& clicked) {
        const float x = xOf(frame);
        ImGui::PushID(id);
        ImGui::PushID(index);
        ImGui::SetCursorScreenPos(ImVec2(x - 7.0f, rowY(row) - 9.0f));
        ImGui::InvisibleButton("##k", ImVec2(14.0f, 18.0f));
        clicked = ImGui::IsItemActivated();
        if (clicked) {
            dragStartFrame_ = frameOf(mouseX);
            dragOrigFrame_ = frame;
            draggingKey_ = false;
        }
        float to = -1.0f;
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) {
            if (!draggingKey_) PushUndo();
            draggingKey_ = anyDrag = true;
            to = std::max(std::round(dragOrigFrame_ + frameOf(mouseX) - dragStartFrame_), 1.0f);
        }
        Diamond(dl, ImVec2(x, rowY(row)), ImGui::IsItemHovered() ? 7.0f : 5.5f, col, selected);
        ImGui::PopID();
        ImGui::PopID();
        return to;
    };
    auto keyRow = [&](auto& keys, const char* id, Track track, int row, ImU32 col) {
        for (size_t i = 0; i < keys.size(); ++i) {
            bool clicked = false;
            const float to = keyHandle(id, static_cast<int>(i), keys[i].frame, row, col, selTrack_ == track && selKey_ == static_cast<int>(i), clicked);
            if (clicked) {
                selTrack_ = track;
                selKey_ = static_cast<int>(i);
            }
            if (to > 0.0f) {
                // Keys keep their order: a key stops next to its neighbours
                const float lo = (i > 0) ? keys[i - 1].frame + 1.0f : 1.0f;
                const float hi = (i + 1 < keys.size()) ? keys[i + 1].frame - 1.0f : 1e6f;
                keys[i].frame = std::clamp(to, lo, std::max(lo, hi));
                ++draft_.revision;
            }
        }
    };

    label(0, "Cámara", kCameraCol);
    for (size_t i = 0; i < draft_.cameraKeys.size(); ++i) {
        if (!draft_.cameraKeys[i].still) continue;
        const float to = (i + 1 < draft_.cameraKeys.size()) ? draft_.cameraKeys[i + 1].frame : end;
        dl->AddRectFilled(ImVec2(xOf(draft_.cameraKeys[i].frame), rowY(0) - 6.0f), ImVec2(xOf(to), rowY(0) + 6.0f), IM_COL32(120, 190, 255, 90), 3.0f);
    }
    keyRow(draft_.cameraKeys, "cam", Track::Camera, 0, kCameraCol);
    label(1, "Personaje", kCharCol);
    if (draft_.mode == CinematicMode::Manual) {
        keyRow(draft_.poseKeys, "pose", Track::Pose, 1, kCharCol);
    } else {
        for (size_t i = 0; i < draft_.actions.size(); ++i) {
            const CinematicAction& a = draft_.actions[i];
            if (a.durationFrames <= 0.0f) break;
            const float y0 = rowY(1) - 9.0f, y1 = rowY(1) + 9.0f;
            if (a.startFrame > a.travelStartFrame + 0.5f) {
                dl->AddRectFilled(ImVec2(xOf(a.travelStartFrame) + 1.0f, y0 + 4.0f), ImVec2(xOf(a.startFrame) - 1.0f, y1 - 4.0f),
                                  a.travelBlocked ? IM_COL32(220, 90, 80, 200) : IM_COL32(110, 120, 145, 200), 4.0f);
            }
            const ImVec2 p0(xOf(a.startFrame) + 1.0f, y0), p1(std::max(xOf(a.startFrame + a.durationFrames) - 1.0f, xOf(a.startFrame) + 3.0f), y1);
            dl->AddRectFilled(p0, p1, IM_COL32(58, 140, 88, 235), 4.0f);
            if (selectedAction_ == static_cast<int>(i) && placing_) dl->AddRect(p0, p1, IM_COL32_WHITE, 4.0f, 0, 1.6f);
            dl->PushClipRect(p0, p1, true);
            dl->AddText(ImVec2(p0.x + 5.0f, rowY(1) - ImGui::GetFontSize() * 0.5f), IM_COL32_WHITE,
                        CinematicClipLabel(draft_.clipSet->clips[static_cast<size_t>(a.clip)].name).c_str());
            dl->PopClipRect();
            ImGui::PushID(static_cast<int>(i) + 5000);
            ImGui::SetCursorScreenPos(p0);
            if (ImGui::InvisibleButton("##accion", ImVec2(std::max(p1.x - p0.x, 2.0f), y1 - y0))) SelectAction(state, static_cast<int>(i));
            ImGui::PopID();
        }
    }
    // Animations and sounds: one bar each, as long as they last. Returns the frame it is being dragged to (or -1)
    auto bar = [&](int index, int row, float from, float to, float tailTo, ImU32 col, const char* name, bool selected, bool& clicked) {
        const float left = std::clamp(xOf(from), x0, x0 + width - 6.0f);
        const ImVec2 p0(left, rowY(row) - 9.0f), p1(std::clamp(xOf(to), left + 6.0f, x0 + width), rowY(row) + 9.0f);
        ImGui::PushID(index + 9000);
        ImGui::SetCursorScreenPos(p0);
        ImGui::InvisibleButton("##barra", ImVec2(p1.x - p0.x, p1.y - p0.y));
        clicked = ImGui::IsItemActivated();
        if (clicked) {
            dragStartFrame_ = frameOf(mouseX);
            dragOrigFrame_ = from;
            draggingKey_ = false;
        }
        float moved = -1.0f;
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3.0f)) {
            if (!draggingKey_) PushUndo();
            draggingKey_ = anyDrag = true;
            moved = std::max(std::round(dragOrigFrame_ + frameOf(mouseX) - dragStartFrame_), 1.0f);
        }
        const bool hovered = ImGui::IsItemHovered();
        if (hovered && !draggingKey_) ImGui::SetTooltip("%s\nEmpieza en el fotograma %d y dura %.1f s", name, static_cast<int>(std::round(from)), (to - from) / std::max(draft_.fps, 1.0f));
        ImGui::PopID();
        if (tailTo > to) dl->AddRectFilled(ImVec2(p1.x, p0.y + 5.0f), ImVec2(std::min(xOf(tailTo), x0 + width), p1.y - 5.0f), (col & 0x00FFFFFF) | (90u << 24), 3.0f);
        dl->AddRectFilled(p0, p1, (col & 0x00FFFFFF) | ((hovered ? 235u : 190u) << 24), 4.0f);
        if (selected) dl->AddRect(p0, p1, IM_COL32_WHITE, 4.0f, 0, 1.6f);
        dl->PushClipRect(p0, p1, true);
        dl->AddText(ImVec2(p0.x + 6.0f, rowY(row) - ImGui::GetFontSize() * 0.5f), IM_COL32(20, 20, 26, 255), name);
        dl->PopClipRect();
        return moved;
    };
    const int meshCount = static_cast<int>(draft_.meshAnims.size());
    for (int r = 0; r < barRows; ++r) {
        const int b = barScroll_ + r, row = 2 + r;
        bool clicked = false;
        if (b < meshCount) {
            CinematicMeshAnim& m = draft_.meshAnims[static_cast<size_t>(b)];
            float lo = 0.0f, hi = 0.0f;
            const SceneObject* o = FindCinematicObject(state.scene, m.objectId, m.objectName);
            label(row, m.objectName.c_str(), kMeshCol);
            if (!o || !ObjectAnimationSpan(*o, lo, hi)) continue;
            const float to = bar(b, row, lo + m.shiftFrames, hi + m.shiftFrames, 0.0f, kMeshCol, m.objectName.c_str(), selTrack_ == Track::Mesh && selKey_ == b, clicked);
            if (to > 0.0f) {
                m.shiftFrames = to - lo;
                ++draft_.revision;
            }
            if (clicked) {
                selTrack_ = Track::Mesh;
                selKey_ = b;
            }
        } else {
            CinematicSound& snd = draft_.sounds[static_cast<size_t>(b - meshCount)];
            const SceneObject* o = FindCinematicObject(state.scene, snd.objectId, snd.objectName);
            label(row, snd.objectName.c_str(), kSoundCol);
            if (!o) continue;
            const float frames = state.audio.SoundDurationSeconds(o->audio) * draft_.fps;
            const float tail = snd.mode == CinematicSoundMode::InGame && o->audio.loop ? 1e6f : 0.0f; // Goes on with the game
            const float to = bar(b, row, snd.startFrame, snd.startFrame + frames, tail, kSoundCol, snd.objectName.c_str(),
                                 selTrack_ == Track::Sound && selKey_ == b - meshCount, clicked);
            if (to > 0.0f) {
                snd.startFrame = std::min(to, std::max(end - 1.0f, 1.0f)); // It must start before the cinematic ends
                ++draft_.revision;
            }
            if (clicked) {
                selTrack_ = Track::Sound;
                selKey_ = b - meshCount;
            }
        }
    }
    if (barCount > barRows) {
        const float top = origin.y + rulerH + rowH * 2.0f, h = rowH * static_cast<float>(barRows), x = x0 + width + 4.0f;
        const float unit = h / static_cast<float>(barCount);
        dl->AddRectFilled(ImVec2(x, top + unit * static_cast<float>(barScroll_)), ImVec2(x + 4.0f, top + unit * static_cast<float>(barScroll_ + barRows)), dim, 2.0f);
    }
    const bool released = draggingKey_ && !ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (released) {
        draggingKey_ = false;
        if (selTrack_ == Track::Camera || selTrack_ == Track::Pose) {
            if (draft_.mode == CinematicMode::SemiAuto) Replan(state);
            else draft_.lengthFrames = KeysEnd();
        }
        if (!placing_) GoToFrame(state, frame_, false);
    } else if (anyDrag && !placing_) {
        GoToFrame(state, frame_, false);
    }
    (void)anyDrag;

    const float px = xOf(frame_);
    dl->AddLine(ImVec2(px, origin.y), ImVec2(px, bottom.y), kYellow, 2.0f);
    dl->AddTriangleFilled(ImVec2(px - 5.0f, origin.y), ImVec2(px + 5.0f, origin.y), ImVec2(px, origin.y + 7.0f), kYellow);
    ImGui::End();
}

void CinematicEditor::DrawOverlay(AppState& state) {
    if (playing_) return; // Clean picture while it plays
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    Projector pr;
    pr.w = vp->Size.x;
    pr.h = vp->Size.y;
    pr.vp = state.camera.ProjectionMatrix(pr.w / std::max(pr.h, 1.0f)) * state.camera.ViewMatrix();
    ImDrawList* dl = ImGui::GetBackgroundDrawList();

    // Where the game camera will be when the cinematic ends
    CinematicCameraKey ref;
    if (Reference(state, ref)) {
        if (glm::length(ref.position - state.camera.Position()) > 0.35f) {
            pr.CameraShape(dl, ref, 0.75f, kYellow, 2.4f);
            ImVec2 p;
            if (pr.Point(ref.position, p)) dl->AddText(ImVec2(p.x + 10.0f, p.y - 22.0f), kYellow, "Cámara de juego (Shift+S)");
        }
    }
    // Camera track
    for (size_t i = 0; i < draft_.cameraKeys.size(); ++i) {
        const auto& k = draft_.cameraKeys[i];
        const bool sel = selTrack_ == Track::Camera && selKey_ == static_cast<int>(i);
        if (glm::length(k.position - state.camera.Position()) > 0.5f) pr.CameraShape(dl, k, 0.35f, sel ? IM_COL32_WHITE : kCameraCol, 1.5f);
        if (i + 1 < draft_.cameraKeys.size() && !k.still && !draft_.cameraKeys[i + 1].cut) {
            CinematicCameraKey a, b;
            EvaluateCinematicCamera(draft_, k.frame, a);
            for (int s = 1; s <= 16; ++s) {
                EvaluateCinematicCamera(draft_, glm::mix(k.frame, draft_.cameraKeys[i + 1].frame, static_cast<float>(s) / 16.0f), b);
                pr.Line(dl, a.position, b.position, IM_COL32(120, 190, 255, 130), 1.5f);
                a = b;
            }
        }
    }
    if (draft_.mode == CinematicMode::SemiAuto) {
        // Path the character will follow
        for (size_t i = 3; i < draft_.rootKeys.size(); i += 3) {
            pr.Line(dl, draft_.rootKeys[i - 3].position + glm::vec3(0, 0, 0.04f), draft_.rootKeys[i].position + glm::vec3(0, 0, 0.04f),
                    IM_COL32(120, 220, 150, 190), 2.0f);
        }
        for (int i = 0; i < introduced_ && i < static_cast<int>(draft_.actions.size()); ++i) {
            const CinematicAction& a = draft_.actions[static_cast<size_t>(i)];
            ImVec2 p;
            if (!pr.Point(a.position + glm::vec3(0, 0, 0.05f), p)) continue;
            pr.Line(dl, a.position, a.position + glm::vec3(std::sin(a.yaw), -std::cos(a.yaw), 0.0f) * 0.6f, kCharCol, 2.0f);
            dl->AddCircleFilled(p, 10.0f, (i == selectedAction_ && placing_) ? IM_COL32(255, 160, 50, 255) : IM_COL32(40, 110, 66, 235));
            char n[8];
            std::snprintf(n, sizeof(n), "%d", i + 1);
            const ImVec2 ts = ImGui::CalcTextSize(n);
            dl->AddText(ImVec2(p.x - ts.x * 0.5f, p.y - ts.y * 0.5f), IM_COL32_WHITE, n);
        }
        return;
    }
    // Manual: the character's own rig
    const SceneObject* obj = state.scene.FindById(characterId_);
    const CharacterAsset* ch = obj ? state.scene.FindCharacterAsset(obj->characterAssetId) : nullptr;
    if (!ch || pose_.size() != ch->bones.size()) return;
    std::vector<glm::mat4> mats;
    AlsAnimator::PoseBoneMatrices(*ch, pose_, mats);
    const glm::quat body = glm::angleAxis(poseYaw_, glm::vec3(0.0f, 0.0f, 1.0f));
    auto at = [&](size_t i) { return posePos_ + body * glm::vec3(mats[i][3]); };
    for (size_t i = 0; i < mats.size(); ++i) {
        const int32_t parent = ch->bones[i].parentIndex;
        const bool sel = selectedBone_ == static_cast<int>(i);
        if (parent >= 0) {
            const bool fromSel = selectedBone_ == parent;
            pr.Line(dl, at(static_cast<size_t>(parent)), at(i), fromSel ? IM_COL32(255, 170, 60, 255) : IM_COL32(120, 220, 150, 150), fromSel ? 3.0f : 1.5f);
        }
        ImVec2 p, q;
        if (!pr.Point(at(i), p)) continue;
        // Fingers seen from afar do not cover the hand
        float r = 3.5f;
        if (parent >= 0 && pr.Point(at(static_cast<size_t>(parent)), q)) r = std::clamp(std::hypot(p.x - q.x, p.y - q.y) * 0.35f, 1.0f, 3.5f);
        dl->AddCircleFilled(p, sel ? 6.0f : r, sel ? IM_COL32(255, 170, 60, 255) : IM_COL32(200, 245, 215, 220));
    }
}

} // namespace oge_editor
