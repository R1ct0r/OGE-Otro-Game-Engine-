#include "ui/ui_theme.hpp"

#include "ui/fonts/embedded_fonts.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace oge::ui {

namespace {

// Body text size. Roboto at 14 px keeps widgets almost exactly as tall as the
// previous built-in font (frame height 20 px instead of 19 px), so every
// hand-tuned panel layout keeps fitting.
constexpr float kBodyFontPx = 14.0f;

struct AnimState {
    float value = 0.0f;
    int lastFrame = -10;
};
std::unordered_map<ImGuiID, AnimState>& AnimStates() {
    static std::unordered_map<ImGuiID, AnimState> states;
    return states;
}

struct ScrollState {
    float shown = 0.0f;      // scroll position currently displayed
    float target = 0.0f;     // where the eased scroll is heading
    float lastApplied = 0.0f;
    int lastFrame = -10;
};
std::unordered_map<ImGuiID, ScrollState>& ScrollStates() {
    static std::unordered_map<ImGuiID, ScrollState> states;
    return states;
}

float FrameDt() {
    const float dt = ImGui::GetIO().DeltaTime;
    return (dt > 0.0f && dt < 0.25f) ? dt : (1.0f / 60.0f);
}

} // namespace

void LoadEditorFonts() {
    ImGuiIO& io = ImGui::GetIO();
    static const ImWchar kRanges[] = {
        0x0020, 0x00FF, // Basic Latin + Latin-1 (accents, enye, inverted marks)
        0x2010, 0x2027, // dashes, quotes, bullet, ellipsis
        0,
    };

    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false; // data lives in the executable
    cfg.OversampleH = 3;
    cfg.OversampleV = 2;
    cfg.PixelSnapH = false;

    void* data = const_cast<unsigned char*>(fonts::RobotoMediumData());
    const int size = fonts::RobotoMediumSize();

    ImFont* body = io.Fonts->AddFontFromMemoryTTF(data, size, kBodyFontPx, &cfg, kRanges);
    if (body == nullptr) {
        io.Fonts->AddFontDefault(); // embedded data unusable: keep the classic font
        return;
    }
    io.FontDefault = body;
}

void ApplyEditorTheme() {
    ImGuiStyle& style = ImGui::GetStyle();

    // Metrics
    style.WindowPadding = ImVec2(12.0f, 9.0f);
    style.FramePadding = ImVec2(6.0f, 3.0f);
    style.CellPadding = ImVec2(6.0f, 3.0f);
    style.ItemSpacing = ImVec2(8.0f, 6.0f);
    style.ItemInnerSpacing = ImVec2(6.0f, 4.0f);
    style.IndentSpacing = 16.0f;
    style.ScrollbarSize = 11.0f;
    style.GrabMinSize = 10.0f;

    style.WindowBorderSize = 1.0f;
    style.ChildBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.FrameBorderSize = 0.0f;
    style.TabBorderSize = 0.0f;
    style.TabBarBorderSize = 1.0f;

    style.WindowRounding = 10.0f;
    style.ChildRounding = 7.0f;
    style.FrameRounding = 6.0f;
    style.PopupRounding = 8.0f;
    style.ScrollbarRounding = 8.0f;
    style.GrabRounding = 5.0f;
    style.TabRounding = 6.0f;

    style.WindowTitleAlign = ImVec2(0.5f, 0.5f);
    style.SeparatorTextBorderSize = 1.0f;
    style.DisabledAlpha = 0.45f;
    style.AntiAliasedLines = true;
    style.AntiAliasedFill = true;
    style.CircleTessellationMaxError = 0.18f; // rounder circles / knobs

    // Palette: graphite panels with a cool tint, one blue accent.
    auto rgba = [](int r, int g, int b, float a = 1.0f) {
        return ImVec4(static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f, static_cast<float>(b) / 255.0f, a);
    };
    const ImVec4 accent = rgba(76, 141, 255);
    const ImVec4 accentHover = rgba(104, 160, 255);
    const ImVec4 accentActive = rgba(60, 120, 232);

    ImVec4* c = style.Colors;
    c[ImGuiCol_Text] = rgba(232, 236, 243);
    c[ImGuiCol_TextDisabled] = rgba(139, 147, 163);
    c[ImGuiCol_WindowBg] = rgba(21, 23, 28, 0.94f);
    c[ImGuiCol_ChildBg] = rgba(255, 255, 255, 0.015f);
    c[ImGuiCol_PopupBg] = rgba(26, 29, 35, 0.98f);
    c[ImGuiCol_Border] = rgba(255, 255, 255, 0.08f);
    c[ImGuiCol_BorderShadow] = rgba(0, 0, 0, 0.0f);

    c[ImGuiCol_FrameBg] = rgba(37, 41, 50, 0.95f);
    c[ImGuiCol_FrameBgHovered] = rgba(46, 52, 64, 1.0f);
    c[ImGuiCol_FrameBgActive] = rgba(52, 62, 82, 1.0f);

    c[ImGuiCol_TitleBg] = rgba(21, 23, 28, 1.0f);
    c[ImGuiCol_TitleBgActive] = rgba(28, 31, 38, 1.0f);
    c[ImGuiCol_TitleBgCollapsed] = rgba(21, 23, 28, 0.85f);
    c[ImGuiCol_MenuBarBg] = rgba(26, 29, 35, 1.0f);

    c[ImGuiCol_ScrollbarBg] = rgba(0, 0, 0, 0.0f);
    c[ImGuiCol_ScrollbarGrab] = rgba(255, 255, 255, 0.13f);
    c[ImGuiCol_ScrollbarGrabHovered] = rgba(255, 255, 255, 0.22f);
    c[ImGuiCol_ScrollbarGrabActive] = ImVec4(accent.x, accent.y, accent.z, 0.85f);

    c[ImGuiCol_CheckMark] = accentHover;
    c[ImGuiCol_SliderGrab] = accent;
    c[ImGuiCol_SliderGrabActive] = accentHover;

    c[ImGuiCol_Button] = rgba(44, 49, 60, 0.95f);
    c[ImGuiCol_ButtonHovered] = rgba(56, 64, 80, 1.0f);
    c[ImGuiCol_ButtonActive] = accentActive;

    c[ImGuiCol_Header] = ImVec4(accent.x, accent.y, accent.z, 0.22f);
    c[ImGuiCol_HeaderHovered] = ImVec4(accent.x, accent.y, accent.z, 0.32f);
    c[ImGuiCol_HeaderActive] = ImVec4(accent.x, accent.y, accent.z, 0.45f);

    c[ImGuiCol_Separator] = rgba(255, 255, 255, 0.08f);
    c[ImGuiCol_SeparatorHovered] = ImVec4(accent.x, accent.y, accent.z, 0.6f);
    c[ImGuiCol_SeparatorActive] = accent;

    c[ImGuiCol_ResizeGrip] = rgba(255, 255, 255, 0.06f);
    c[ImGuiCol_ResizeGripHovered] = ImVec4(accent.x, accent.y, accent.z, 0.5f);
    c[ImGuiCol_ResizeGripActive] = accent;

    c[ImGuiCol_Tab] = rgba(255, 255, 255, 0.0f);
    c[ImGuiCol_TabHovered] = rgba(56, 64, 80, 1.0f);
    c[ImGuiCol_TabSelected] = rgba(44, 52, 68, 1.0f);
    c[ImGuiCol_TabSelectedOverline] = accent;
    c[ImGuiCol_TabDimmed] = rgba(255, 255, 255, 0.0f);
    c[ImGuiCol_TabDimmedSelected] = rgba(38, 44, 56, 1.0f);
    c[ImGuiCol_TabDimmedSelectedOverline] = ImVec4(accent.x, accent.y, accent.z, 0.5f);

    c[ImGuiCol_PlotLines] = rgba(150, 160, 180);
    c[ImGuiCol_PlotLinesHovered] = accentHover;
    c[ImGuiCol_PlotHistogram] = accent;
    c[ImGuiCol_PlotHistogramHovered] = accentHover;

    c[ImGuiCol_TableHeaderBg] = rgba(30, 33, 40);
    c[ImGuiCol_TableBorderStrong] = rgba(255, 255, 255, 0.10f);
    c[ImGuiCol_TableBorderLight] = rgba(255, 255, 255, 0.05f);
    c[ImGuiCol_TableRowBg] = rgba(0, 0, 0, 0.0f);
    c[ImGuiCol_TableRowBgAlt] = rgba(255, 255, 255, 0.025f);

    c[ImGuiCol_TextLink] = accentHover;
    c[ImGuiCol_TextSelectedBg] = ImVec4(accent.x, accent.y, accent.z, 0.35f);
    c[ImGuiCol_DragDropTarget] = accentHover;
    c[ImGuiCol_NavCursor] = accent;
    c[ImGuiCol_NavWindowingHighlight] = rgba(255, 255, 255, 0.7f);
    c[ImGuiCol_NavWindowingDimBg] = rgba(10, 12, 16, 0.35f);
    c[ImGuiCol_ModalWindowDimBg] = rgba(10, 12, 16, 0.45f);
}

float EaseOutCubic(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const float u = 1.0f - t;
    return 1.0f - u * u * u;
}

ImU32 LerpColor(ImU32 a, ImU32 b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    auto ch = [&](int shift) {
        const float ca = static_cast<float>((a >> shift) & 0xFF);
        const float cb = static_cast<float>((b >> shift) & 0xFF);
        return static_cast<ImU32>(std::lround(ca + (cb - ca) * t)) << shift;
    };
    return ch(IM_COL32_R_SHIFT) | ch(IM_COL32_G_SHIFT) | ch(IM_COL32_B_SHIFT) | ch(IM_COL32_A_SHIFT);
}

float Animate(ImGuiID id, float target, float speed, float initial) {
    auto& states = AnimStates();
    const int frame = ImGui::GetFrameCount();
    auto it = states.find(id);
    if (it == states.end()) {
        it = states.emplace(id, AnimState{initial >= 0.0f ? initial : target, frame}).first;
    }
    AnimState& s = it->second;
    if (s.lastFrame == frame) return s.value; // already advanced this frame
    s.lastFrame = frame;
    const float k = 1.0f - std::exp(-speed * FrameDt());
    s.value += (target - s.value) * k;
    if (std::fabs(target - s.value) < 0.001f) s.value = target;
    return s.value;
}

float AppearFade(const char* windowName, float durationSec) {
    auto& states = AnimStates();
    const ImGuiID id = ImHashStr(windowName) ^ 0x5A17F00Du;
    const int frame = ImGui::GetFrameCount();
    AnimState& s = states[id];
    if (frame - s.lastFrame > 1) {
        s.value = 0.0f; // was hidden: restart the fade
    } else if (s.lastFrame != frame) {
        s.value += FrameDt() / std::max(durationSec, 0.01f);
    }
    s.lastFrame = frame;
    s.value = std::min(s.value, 1.0f);
    return EaseOutCubic(s.value);
}

void DrawWindowShadow() {
    const ImVec2 pos = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    if (size.x < 4.0f || size.y < 4.0f) return;
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    const float rounding = ImGui::GetStyle().WindowRounding;
    const float alphaMul = ImGui::GetStyle().Alpha;
    // Concentric rings outside the panel, fading out: a soft shadow that never darkens the panel itself.
    constexpr int kRings = 6;
    for (int i = 0; i < kRings; ++i) {
        const float grow = 1.0f + static_cast<float>(i) * 1.8f;
        const float a = (34.0f - static_cast<float>(i) * 5.5f) * alphaMul;
        if (a <= 0.0f) break;
        const ImVec2 p0(pos.x - grow, pos.y - grow + 2.0f);
        const ImVec2 p1(pos.x + size.x + grow, pos.y + size.y + grow + 2.0f);
        bg->AddRect(p0, p1, IM_COL32(0, 0, 0, static_cast<int>(a)), rounding + grow, 0, 1.9f);
    }
}

void InlineDivider() {
    ImGui::SameLine(0.0f, 9.0f);
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = ImGui::GetTextLineHeight();
    ImGui::GetWindowDrawList()->AddLine(
        ImVec2(p.x + 0.5f, p.y + h * 0.15f),
        ImVec2(p.x + 0.5f, p.y + h * 0.90f),
        ImGui::GetColorU32(ImGuiCol_TextDisabled, 0.45f), 1.0f);
    ImGui::Dummy(ImVec2(1.0f, h));
    ImGui::SameLine(0.0f, 9.0f);
}

void SmoothScrollCurrentWindow() {
    ImGuiContext& g = *GImGui;
    ImGuiWindow* w = g.CurrentWindow;
    if (w == nullptr) return;

    ScrollState& s = ScrollStates()[w->ID];
    const int frame = g.FrameCount;
    const float cur = w->Scroll.y;
    const float maxY = w->ScrollMax.y;

    const bool fresh = (frame - s.lastFrame > 1);
    const bool draggingBar = (g.ActiveId != 0 && g.ActiveId == ImGui::GetWindowScrollbarID(w, ImGuiAxis_Y));
    // Anything other than our own easing moved the scroll (scrollbar drag, keyboard navigation,
    // content shrinking, code calling SetScroll...): follow it immediately.
    const bool externalChange = std::fabs(cur - s.lastApplied) > 0.5f;
    s.lastFrame = frame;

    if (fresh || draggingBar || externalChange || maxY <= 0.0f) {
        s.shown = s.target = s.lastApplied = cur;
        if (maxY <= 0.0f) s.target = 0.0f;
        return;
    }

    s.target = std::clamp(s.target, 0.0f, maxY);
    const float k = 1.0f - std::exp(-16.0f * FrameDt());
    s.shown += (s.target - s.shown) * k;
    if (std::fabs(s.target - s.shown) < 0.25f) s.shown = s.target;
    s.shown = std::clamp(s.shown, 0.0f, maxY);
    if (std::fabs(s.shown - cur) > 0.01f) {
        ImGui::SetScrollY(std::round(s.shown));
    }
    s.lastApplied = std::round(s.shown);
}

void CaptureWheelForSmoothScroll() {
    ImGuiContext& g = *GImGui;
    if (g.IO.KeyCtrl || g.IO.KeyAlt || g.IO.KeyShift) return; // keep zoom / tab / horizontal behaviours

    // Same window ImGui would scroll: the hovered one, or the nearest scrollable parent of a child.
    ImGuiWindow* w = g.HoveredWindow;
    while (w != nullptr) {
        const bool canScroll = w->ScrollMax.y > 0.0f &&
            !(w->Flags & ImGuiWindowFlags_NoScrollWithMouse) &&
            !(w->Flags & ImGuiWindowFlags_NoMouseInputs);
        if (canScroll) break;
        if (!(w->Flags & ImGuiWindowFlags_ChildWindow)) { w = nullptr; break; }
        w = w->ParentWindow;
    }
    if (w == nullptr) return;

    auto& states = ScrollStates();
    auto it = states.find(w->ID);
    if (it == states.end() || g.FrameCount - it->second.lastFrame > 1) return; // not a smooth-scroll window

    float wheelY = 0.0f;
    for (ImGuiInputEvent& e : g.InputEventsQueue) {
        if (e.Type == ImGuiInputEventType_MouseWheel && e.MouseWheel.WheelY != 0.0f) {
            wheelY += e.MouseWheel.WheelY;
            e.MouseWheel.WheelY = 0.0f; // consumed here; ImGui would otherwise jump instantly
        }
    }
    if (wheelY == 0.0f) return;

    // Same distance per notch as ImGui's own wheel scrolling.
    const float maxStep = w->InnerRect.GetHeight() * 0.67f;
    const float step = ImTrunc(ImMin(5.0f * w->CalcFontSize(), maxStep));
    ScrollState& s = it->second;
    s.target = std::clamp(s.target - wheelY * step, 0.0f, w->ScrollMax.y);
}

} // namespace oge::ui
