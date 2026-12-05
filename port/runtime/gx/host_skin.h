// Main Stage skin for the host overlays (docs/redesigned-ui/DIRECTION.md 6.14, 6.15).
//
// While the Redesigned UI is on, the host's own overlays (net_overlay, replay_bar, replay_hud,
// training_overlay, practice_menu, signin_overlay, arena_panel, phob_menu, lab_view,
// coming_soon_overlay) take the Main Stage tokens: ink plates with hard shadows, signal-yellow
// focus, Barlow and JetBrains Mono, 0 radius. With it off every call here is a no-op or returns the
// stock value, so the overlays keep their own look.
//
// This header pulls in nothing from ui_sources/redesigned/, so any overlay (and its standalone test)
// can use it; host_skin.cpp is the one place that includes the theme. The Redesigned UI layer
// (redesigned_ui.cpp) feeds the switch, the fonts, the picture rectangle and the toast heartbeat.
// Pure presentation: never touches game memory. SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "imgui.h"
#include <cstdint>

namespace gx::redesigned::theme { struct Fonts; }

namespace gx::host_skin {

// ---- state (fed by redesigned_ui.cpp) ----
void set_active(bool on);            // MU_RUI_FLAG_ENABLED, every frame
bool active();
void set_fonts(const gx::redesigned::theme::Fonts& fonts);
void set_picture(ImVec2 min, ImVec2 max);   // the game picture the layer drew into last
bool picture(ImVec2* min, ImVec2* max);     // false until the layer has drawn once

// ---- type ----
enum class Face : uint8_t { Body, BodyBold, Title, Display, Mono, MonoBold };
ImFont* font(Face face);   // ImGui's current font when the bundled faces are not loaded
ImVec2 text_size(Face face, float px, const char* s);
// Text with its top left at `pos`; returns the advance.
float text(ImDrawList* dl, Face face, float px, ImVec2 pos, ImU32 col, const char* s);
// Over the live game: a void outline of `outline` px and a hard shadow under the fill.
void outlined_text(ImDrawList* dl, Face face, float px, ImVec2 pos, ImU32 col, const char* s, float outline = 2.0f);

// ---- tokens (3.1) ----
namespace col {
ImU32 void_(float a = 1.0f);
ImU32 ink900(float a = 1.0f);
ImU32 ink800(float a = 1.0f);
ImU32 ink700(float a = 1.0f);
ImU32 ink600(float a = 1.0f);
ImU32 ink500(float a = 1.0f);
ImU32 blueprint(float a = 1.0f);
ImU32 haze(float a = 1.0f);
ImU32 mist(float a = 1.0f);
ImU32 paper(float a = 1.0f);
ImU32 signal(float a = 1.0f);
ImU32 signal_deep(float a = 1.0f);
ImU32 signal_ink(float a = 1.0f);
ImU32 ok(float a = 1.0f);
ImU32 warn(float a = 1.0f);
ImU32 danger(float a = 1.0f);
ImU32 frost(float a = 1.0f);
ImU32 port(int port, float a = 1.0f);   // honours the colour-blind port palette
}  // namespace col

// ---- shapes ----
// 0-radius ink-900 plate, (shadow, shadow) hard void shadow, 1 px ink-500 border, 1 px paper top
// highlight, and an optional 4 px owner edge on the left.
void plate(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha = 1.0f, float shadow = 6.0f, ImU32 edge = 0);
// A blade (both vertical edges at the 10 degree slant, sheared about its bottom edge) with an
// optional hard shadow.
void blade(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 fill, float shadow = 0.0f, ImU32 shadow_col = 0);
void blade_outline(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float w);
// Slanted port chip ("P1".."P4" or `label`) in the port colour with void text; returns its width.
float port_chip(ImDrawList* dl, ImVec2 top_left, float h, int port, const char* label = nullptr, float alpha = 1.0f);

// ---- the palette pass ----
// Maps one stock overlay colour onto the nearest Main Stage token (dark navy to the ink ramp, gold
// and amber to signal, light text to paper and mist, red, green, orange, blue and cyan to danger,
// ok, warn, blueprint and frost). Alpha is kept.
ImU32 recolor(ImU32 c);
// Scoped palette pass for overlays that draw with their own hand-made look (practice_menu,
// arena_panel, phob_menu): every vertex `dl` gains during the scope is recoloured when
// the skin is active. Nested scopes on the same thread recolour once (the outermost does it).
class Recolor {
 public:
  explicit Recolor(ImDrawList* dl);
  ~Recolor();
  Recolor(const Recolor&) = delete;
  Recolor& operator=(const Recolor&) = delete;
 private:
  ImDrawList* dl_ = nullptr;
  int start_ = 0;
  bool on_ = false;
};

// ---- ImGui windows (6.13 control set) ----
// Pushes the Main Stage window colours, 0 rounding, hard edges and the Barlow body face when `on`;
// pops them at the end of the scope.
class WindowStyle {
 public:
  explicit WindowStyle(bool on);
  ~WindowStyle();
  WindowStyle(const WindowStyle&) = delete;
  WindowStyle& operator=(const WindowStyle&) = delete;
 private:
  int colors_ = 0, vars_ = 0;
  bool font_ = false;
};

// ---- toasts (6.14) ----
enum class Tone : uint8_t { Signal = 0, Ok = 1, Warn = 2, Danger = 3, Frost = 4, Port = 5 };
struct Toast {
  Tone tone = Tone::Signal;
  int port = -1;                   // with Tone::Port
  const char* chip = nullptr;      // short slanted chip ("REPLAY", "FRIENDS")
  const char* title = nullptr;
  const char* body = nullptr;
  const char* prompt = nullptr;    // optional right-side action hint
  float seconds = 5.0f;            // <= 0 stays until dismissed
  uint32_t dedup = 0;              // non-zero replaces a toast with the same key
  bool body_first = false;         // the title is generic ("NOTICE"): one-line (in-match) layouts show the body
};
// The Redesigned UI drew its toast stack this frame (redesigned_ui.cpp). Any thread.
void note_toasts_drawn();
// True while the skin is active and the stack has been drawn in the last half second, so a toast
// pushed now will be seen. Any thread.
bool toasts_live();
// Pushes onto the shared Main Stage stack. False (nothing pushed) when !toasts_live(): the caller
// then shows its alert its own way. Any thread.
bool toast(const Toast& t);
void dismiss_toast(uint32_t dedup);
// True while a toast with this key is on the stack, not leaving, and the stack is being drawn
// (toasts_live()): the caller's own fallback can stay hidden only while this holds. Any thread.
bool toast_showing(uint32_t dedup);

// Dedup keys for the host's alerts.
constexpr uint32_t kToastMatchFound = 0x4D460001u;
constexpr uint32_t kToastFriends = 0x4D460002u;
constexpr uint32_t kToastReplaySaved = 0x4D460003u;
constexpr uint32_t kToastCosmetic = 0x4D460004u;
constexpr uint32_t kToastNotice = 0x4D460005u;
constexpr uint32_t kToastFriendsMessage = 0x4D460006u;

}  // namespace gx::host_skin
