#pragma once

// OGE editor look & feel: embedded fonts, colour palette, soft panel shadows,
// frame-rate independent animations and smooth (eased) mouse-wheel scrolling.

#include <imgui.h>

namespace oge::ui {

// Loads the embedded Roboto font. Call right after ImGui::CreateContext().
void LoadEditorFonts();

// Full colour palette and metrics of the editor.
void ApplyEditorTheme();

// Accent colours shared by custom-drawn widgets.
inline constexpr ImU32 kAccent = IM_COL32(76, 141, 255, 255);
inline constexpr ImU32 kAccentHover = IM_COL32(104, 160, 255, 255);
inline const ImVec4 kAccentText(0.47f, 0.70f, 1.0f, 1.0f);

// Moves a stored value towards `target` with exponential easing (speed in 1/s).
// The value is kept per `id` across frames; independent of the frame rate.
float Animate(ImGuiID id, float target, float speed = 14.0f, float initial = -1.0f);

// Fade-in factor (0..1) for a window that has just appeared. Call once per frame while visible.
float AppearFade(const char* windowName, float durationSec = 0.16f);

// Soft drop shadow around the current window (call between Begin and End).
void DrawWindowShadow();

// Thin vertical divider used between items on one line (replaces "|" text separators).
void InlineDivider();

ImU32 LerpColor(ImU32 a, ImU32 b, float t);
float EaseOutCubic(float t);

// Smooth scrolling: call inside a scrollable window/child (after Begin) to make the wheel
// glide instead of jumping. Scroll distance per wheel notch is unchanged.
void SmoothScrollCurrentWindow();
// Call once per frame before ImGui::NewFrame(): routes wheel input to smooth-scroll windows.
void CaptureWheelForSmoothScroll();

} // namespace oge::ui
