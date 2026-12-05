// "Main Stage" F1 PC Settings theme (overlay_style == 8, docs/redesigned-ui/DIRECTION.md 6.13).
// Tokens only: ink-900 97%, 0 radius, 1u ink-500 border, (10, 10) hard shadow, signal active rail
// plate with signal-ink text, blade toggles/sliders/buttons, 2u signal focus ring 2u outside,
// Barlow 500 >= 16 px body text. Zero legacy_theme.inl dependencies.
// Original clean-room code. SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "../../redesigned_ui.h"
#include "theme.h"
#include <cctype>
#include <cstdio>

namespace gx::redesigned::settings_theme {

namespace tok = theme::tok;

// 4 Main Stage token accents for overlay_style == 8 (default 0: Signal Yellow #FFD60A).
inline const char* palette_name(int variant) {
  static constexpr const char* kNames[4] = {
    "Signal Yellow",
    "Blueprint Cobalt",
    "Emerald Signal",
    "Paper Monochrome",
  };
  return kNames[std::clamp(variant, 0, 3)];
}

inline ImU32 accent_for(int variant) {
  static constexpr ImU32 kAccents[4] = {
    IM_COL32(255, 214,  10, 255),  // Signal Yellow (#FFD60A)
    IM_COL32( 91, 108, 255, 255),  // Blueprint Cobalt (#5B6CFF)
    IM_COL32( 46, 230, 166, 255),  // Emerald Signal (#2EE6A6)
    IM_COL32(244, 246, 255, 255),  // Paper Monochrome (#F4F6FF)
  };
  return kAccents[std::clamp(variant, 0, 3)];
}

// High-contrast ink color for text sitting directly on `accent`.
inline ImU32 accent_ink_for(ImU32 accent) {
  const ImVec4 c = ImGui::ColorConvertU32ToFloat4(accent);
  const float luma = 0.299f * c.x + 0.587f * c.y + 0.114f * c.z;
  return (luma > 0.54f) ? tok::signal_ink() : tok::paper();
}

// Hard-shadow deep tone paired with `accent` (signal-deep for Signal Yellow).
inline ImU32 accent_deep_for(ImU32 accent) {
  if ((accent & 0x00FFFFFFu) == (tok::signal() & 0x00FFFFFFu)) {
    return tok::signal_deep();
  }
  return theme::lerp_color(accent, tok::void_(), 0.45f);
}

inline void to_upper_ascii(char* dst, size_t n, const char* src) {
  if (!dst || n == 0) return;
  size_t i = 0;
  for (; src && src[i] && i + 1 < n; ++i) {
    const unsigned char c = (unsigned char)src[i];
    dst[i] = (c < 0x80u) ? (char)std::toupper(c) : (char)c;
  }
  dst[i] = '\0';
}

// 6.13 Focus ring: 2u signal, 2u outside.
inline void draw_focus_ring(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 accent) {
  dl->AddRect(ImVec2(a.x - 2.0f, a.y - 2.0f), ImVec2(b.x + 2.0f, b.y + 2.0f), accent, 0.0f, 0, 2.0f);
}

// 6.13 Window plate: ink-900 97%, 0 radius, 1u ink-500 border, (10, 10) hard shadow.
inline void draw_panel_backdrop(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float transparency_scale,
                                ImU32 accent) {
  (void)accent;
  const float a = std::clamp(transparency_scale, 0.25f, 1.0f);

  // Hard (10, 10) void shadow at 55% (zero rounding, zero soft blur).
  theme::plate(dl, ImVec2(p0.x + 10.0f, p0.y + 10.0f), ImVec2(p1.x + 10.0f, p1.y + 10.0f),
               tok::void_(tok::kHardShadow * a));

  // Solid ink-900 97% plate, 0 radius.
  theme::plate(dl, p0, p1, tok::ink900(0.97f * a));

  // 1px inner top paper highlight (10%, 3.5) and 1px ink-500 architectural border.
  dl->AddRectFilled(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p0.y + 2.0f),
                    tok::paper(0.10f * a));
  dl->AddRect(p0, p1, tok::ink500(a), 0.0f, 0, 1.0f);
}

// 6.13 Header: "PC SETTINGS" in heading 40u slanted, centred in the 68 px header beside the close
// button. No breadcrumb and no page heading: the lit rail tab names the page.
inline void draw_header(ImDrawList* dl, ImFont* display_font, ImVec2 p0, float width) {
  ImFont* f_disp = theme::pick_font(display_font);

  // Main slanted heading: "PC SETTINGS" in heading 36-40px (Barlow Condensed Bold, 10 deg forward slant).
  theme::Type ht;
  ht.font = f_disp;
  ht.em = 38.0f;
  ht.px = theme::font_px(ht.font, ht.em);
  ht.tracking = 0.01f * ht.em;
  ht.slant = true;
  theme::draw_text(dl, ht, ImVec2(std::round(p0.x + 22.0f), std::round(p0.y + 48.0f)),
                   tok::paper(), "PC SETTINGS");

  // Crisp 1px ink-500 header divider.
  dl->AddRectFilled(ImVec2(p0.x + 1.0f, p0.y + 68.0f), ImVec2(p0.x + width - 1.0f, p0.y + 69.0f),
                    tok::ink500());
}

inline void draw_modal_scrim(ImDrawList* dl, ImVec2 screen_size, float alpha_mul = 1.0f) {
  const float a = std::clamp(alpha_mul, 0.0f, 1.0f);
  if (a <= 0.005f) return;
  theme::plate(dl, ImVec2(0.0f, 0.0f), screen_size, tok::void_(tok::kScrimOverGame * a));
}

inline void draw_nav_rail_divider(ImDrawList* dl, float x, float y0, float y1) {
  dl->AddRectFilled(ImVec2(std::round(x), y0), ImVec2(std::round(x) + 1.0f, y1), tok::ink500());
}

inline void draw_scroll_bottom_fade(ImDrawList* dl, ImVec2 min_pt, ImVec2 max_pt, float fade_h = 18.0f) {
  const float y0 = std::max(min_pt.y, max_pt.y - fade_h);
  dl->AddRectFilledMultiColor(ImVec2(min_pt.x, y0), max_pt,
                              tok::ink900(0.0f), tok::ink900(0.0f),
                              tok::ink900(0.94f), tok::ink900(0.94f));
}

// 6.13 Left rail item: title 26u (fitted cleanly to rail width); active sits on a signal plate
// with signal-ink text and hard deep shadow.
inline void draw_nav_item(ImDrawList* dl, ImFont* head_font, ImVec2 a, ImVec2 b,
                          const char* label, bool selected, bool hovered, ImU32 accent,
                          bool draw_tri = true, bool rail_focused = false) {
  (void)draw_tri;
  const float h = b.y - a.y;
  const ImU32 active_ink = accent_ink_for(accent);
  const ImU32 active_deep = accent_deep_for(accent);

  if (selected) {
    // Hard (4, 4) deep shadow + solid 0-radius signal plate + two thin trailing accent-ink bars.
    theme::plate(dl, ImVec2(a.x + 4.0f, a.y + 4.0f), ImVec2(b.x + 4.0f, b.y + 4.0f), active_deep);
    theme::plate(dl, a, b, accent);
    dl->AddRectFilled(ImVec2(b.x - 10.0f, a.y), ImVec2(b.x - 6.0f, b.y), active_ink);
    dl->AddRectFilled(ImVec2(b.x - 14.0f, a.y), ImVec2(b.x - 12.0f, b.y), active_ink);
    if (rail_focused) {
      draw_focus_ring(dl, a, b, tok::paper());
    }
  } else if (hovered) {
    theme::plate(dl, a, b, tok::ink700());
    dl->AddRectFilled(a, ImVec2(a.x + 3.0f, b.y), tok::ink500());
  }

  char upper[48];
  to_upper_ascii(upper, sizeof upper, label);

  theme::Type tt;
  tt.font = theme::pick_font(head_font);
  tt.em = selected ? 24.0f : 22.0f;
  tt.px = theme::font_px(tt.font, tt.em);
  tt.tracking = 0.02f * tt.em;
  tt.slant = selected;

  char fitted[52];
  const float tx = std::round(a.x + 14.0f);
  const float max_w = std::max(40.0f, (b.x - a.x) - (selected ? 34.0f : 20.0f));
  theme::Type tf = tt;
  tf.px = theme::fit_text(tt, upper, theme::TextOpts{}, max_w, fitted, sizeof fitted, 0.7f);
  const float cap = theme::cap_height(tf.font, tf.px);
  const float base_y = std::round(a.y + (h + cap) * 0.5f);
  theme::draw_text(dl, tf, ImVec2(tx, base_y),
                   selected ? active_ink : (hovered ? tok::paper() : tok::mist()), fitted);
}

// Rail focus indicator (kept for signature compatibility; Main Stage uses the active signal plate).
inline void draw_nav_cursor(ImDrawList* dl, float x, float cy, ImU32 accent, bool rail_focused = false) {
  if (!rail_focused) return;
  dl->AddRectFilled(ImVec2(x - 6.0f, cy - 12.0f), ImVec2(x - 3.0f, cy + 12.0f), accent);
}

// 6.13 Collapsible section header: sharp 0-radius ink-800/ink-700 plate, 3px left bar, ink-500 rule.
inline void draw_section_header(ImDrawList* dl, ImFont* head_font, ImVec2 at, float width, float height,
                                const char* title, bool open, bool hot, ImU32 accent) {
  const ImVec2 end(at.x + width, at.y + height);
  theme::plate(dl, at, end, hot ? tok::ink700() : tok::ink800());
  dl->AddRectFilled(at, ImVec2(at.x + 3.0f, end.y), open ? accent : tok::ink500());
  dl->AddRectFilled(ImVec2(at.x, end.y - 1.0f), end, tok::ink500());
  if (hot) {
    draw_focus_ring(dl, at, end, accent);
  }

  const float mid = at.y + height * 0.5f;
  const float s = 4.5f;
  const ImU32 chev_col = open ? accent : tok::haze();
  if (open) {
    dl->AddTriangleFilled(ImVec2(at.x + 12.0f, mid - s * 0.55f),
                          ImVec2(at.x + 12.0f + 2.0f * s, mid - s * 0.55f),
                          ImVec2(at.x + 12.0f + s, mid + s * 0.85f), chev_col);
  } else {
    dl->AddTriangleFilled(ImVec2(at.x + 13.0f, mid - s),
                          ImVec2(at.x + 13.0f, mid + s),
                          ImVec2(at.x + 13.0f + 1.55f * s, mid), chev_col);
  }

  char upper[96];
  to_upper_ascii(upper, sizeof upper, title);

  theme::Type tt;
  tt.font = theme::pick_font(head_font);
  tt.em = 18.0f;
  tt.px = theme::font_px(tt.font, tt.em);
  tt.tracking = 0.04f * tt.em;
  tt.slant = true;
  const float cap = theme::cap_height(tt.font, tt.px);
  theme::draw_text(dl, tt, ImVec2(std::round(at.x + 30.0f), std::round(mid + cap * 0.5f)),
                   open ? tok::paper() : tok::mist(), upper);
}

// 6.13 Search input chrome: 0-radius ink-500 border, 2px signal outer focus ring when focused.
inline void draw_search_chrome(ImDrawList* dl, ImVec2 a, ImVec2 b, bool focused, bool has_text, ImU32 accent) {
  dl->AddRect(a, b, focused ? accent : (has_text ? tok::mist(0.65f) : tok::ink500()), 0.0f, 0, 1.0f);
  if (focused) {
    draw_focus_ring(dl, a, b, accent);
  }
  const float cy = (a.y + b.y) * 0.5f;
  const ImVec2 mc(a.x + 14.0f, cy - 1.0f);
  const float mr = 4.6f;
  const ImU32 icon_col = focused ? accent : tok::haze();
  dl->AddCircle(mc, mr, icon_col, 16, 1.5f);
  dl->AddLine(ImVec2(mc.x + mr * 0.72f, mc.y + mr * 0.72f),
              ImVec2(mc.x + mr * 1.45f, mc.y + mr * 1.45f), icon_col, 1.6f);
}

// 6.13 Blade toggle: 44x22 blade track (ink-700 off, signal on) with paper blade thumb.
inline void draw_blade_toggle(ImDrawList* dl, ImVec2 track_a, ImVec2 track_b, bool value,
                              float anim_pos, bool focused, ImU32 accent) {
  const float th = track_b.y - track_a.y;
  const float tw = track_b.x - track_a.x;
  const float oy = track_b.y;
  const ImU32 track_col = value ? accent : tok::ink700();
  theme::blade(dl, track_a, track_b, track_col, oy);
  theme::blade_outline(dl, track_a, track_b, focused ? accent : tok::ink500(), 1.0f, oy);

  const float pad = 3.0f;
  const float thumb_w = std::max(12.0f, tw * 0.40f);
  const float travel = std::max(0.0f, tw - 2.0f * pad - thumb_w);
  const float tx0 = track_a.x + pad + std::clamp(anim_pos, 0.0f, 1.0f) * travel;
  const ImVec2 ta(tx0, track_a.y + pad);
  const ImVec2 tb(tx0 + thumb_w, track_b.y - pad);
  theme::blade_outlined(dl, ta, tb, tok::paper(), 1.0f, oy);
  (void)th;
}

// 6.13 Slider track: 8px ink-700 track, paper fill, 4px signal marker, tabular value at right.
inline void draw_blade_slider(ImDrawList* dl, ImFont* value_font, ImVec2 a, ImVec2 b,
                              float frac, const char* value_text, bool focused, bool active,
                              ImU32 accent) {
  const float h = b.y - a.y;
  const float mid_y = (a.y + b.y) * 0.5f;
  const float val_zone = 64.0f;
  const float track_x0 = a.x + 8.0f;
  const float track_x1 = std::max(track_x0 + 40.0f, b.x - val_zone - 12.0f);
  const float f = std::clamp(frac, 0.0f, 1.0f);
  const float fill_x = track_x0 + (track_x1 - track_x0) * f;

  theme::plate(dl, a, b, focused || active ? tok::ink800() : tok::ink900(0.65f));
  dl->AddRect(a, b, focused || active ? accent : tok::ink500(), 0.0f, 0, 1.0f);
  if (focused) draw_focus_ring(dl, a, b, accent);

  // 8px ink-700 track + paper fill + 4px signal marker.
  theme::blade(dl, ImVec2(track_x0, mid_y - 4.0f), ImVec2(track_x1, mid_y + 4.0f), tok::ink700(), mid_y + 4.0f);
  if (fill_x > track_x0 + 1.0f) {
    theme::blade(dl, ImVec2(track_x0, mid_y - 4.0f), ImVec2(fill_x, mid_y + 4.0f), tok::paper(), mid_y + 4.0f);
  }
  theme::blade(dl, ImVec2(fill_x - 2.0f, mid_y - 9.0f), ImVec2(fill_x + 2.0f, mid_y + 9.0f),
               active ? tok::paper() : accent, mid_y + 9.0f);

  // Value in tabular cells right-aligned.
  if (value_text && *value_text) {
    theme::Type vt;
    vt.font = theme::pick_font(value_font);
    vt.em = 16.0f;
    vt.px = theme::font_px(vt.font, vt.em);
    vt.slant = false;
    theme::TextOpts o;
    o.tabular = true;
    const float vw = theme::text_width(vt.font, vt.px, value_text, o);
    const float cap = theme::cap_height(vt.font, vt.px);
    theme::draw_text(dl, vt, ImVec2(std::round(b.x - 10.0f - vw), std::round(a.y + (h + cap) * 0.5f)),
                     tok::paper(), value_text, o);
  }
}

// 6.13 Blade button: style_kind 0=primary paper blade, 1=outlined secondary blade, 2=danger blade.
inline void draw_blade_button(ImDrawList* dl, ImFont* head_font, ImVec2 a, ImVec2 b,
                              const char* label, int style_kind, bool hovered, bool active,
                              bool focused, ImU32 accent) {
  const float h = b.y - a.y;
  const float oy = b.y;
  ImU32 fill = tok::ink800();
  ImU32 border = tok::ink500();
  ImU32 ink = tok::paper();
  if (style_kind == 0) {
    fill = active ? accent : (hovered ? tok::paper() : tok::paper(0.92f));
    border = fill;
    ink = tok::void_();
  } else if (style_kind == 2) {
    fill = active ? tok::danger() : (hovered ? tok::danger(0.92f) : tok::danger(0.76f));
    border = tok::danger();
    ink = tok::void_();
  } else {
    fill = active ? tok::ink600() : (hovered ? tok::ink700() : tok::ink800());
    border = hovered ? tok::paper(0.75f) : tok::ink500();
    ink = tok::paper();
  }

  // Hard (4, 4) void shadow + slanted blade.
  theme::blade(dl, ImVec2(a.x + 4.0f, a.y + 4.0f), ImVec2(b.x + 4.0f, b.y + 4.0f),
               tok::void_(tok::kHardShadow), oy + 4.0f);
  theme::blade(dl, a, b, fill, oy);
  if (style_kind == 1) {
    theme::blade_outline(dl, a, b, border, 1.0f, oy);
  }
  if (focused) {
    theme::blade_outline(dl, ImVec2(a.x - 2.0f, a.y - 2.0f), ImVec2(b.x + 2.0f, b.y + 2.0f),
                         accent, 2.0f, oy);
  }

  if (label && *label) {
    char upper[64];
    to_upper_ascii(upper, sizeof upper, label);
    theme::Type tt;
    tt.font = theme::pick_font(head_font);
    tt.em = 17.0f;
    tt.px = theme::font_px(tt.font, tt.em);
    tt.tracking = 0.04f * tt.em;
    tt.slant = true;
    const float tw = theme::text_width(tt.font, tt.px, upper, theme::TextOpts{tt.tracking});
    const float cap = theme::cap_height(tt.font, tt.px);
    const float tx = std::round((a.x + b.x - tw) * 0.5f);
    const float base_y = std::round(a.y + (h + cap) * 0.5f);
    theme::draw_text(dl, tt, ImVec2(tx, base_y), ink, upper);
  }
}

}  // namespace gx::redesigned::settings_theme

// =============================================================================================
// DIRECTION 6.15 Shared Host Overlay Reskin Kit
// Used by net_overlay, replay_bar, replay_hud, training_overlay, practice_menu, signin_overlay,
// arena_panel, phob_menu, lab_view, and coming_soon_overlay when Redesigned UI is active.
// =============================================================================================
namespace gx::redesigned::overlay_kit {

namespace tok = theme::tok;

inline bool active() {
  return (gx::redesigned_ui::flags() & MU_RUI_FLAG_ENABLED) != 0u;
}

// 0-radius ink-900/ink-800 plate with (shadow_px, shadow_px) hard void shadow, 1px ink-500
// border, 1px paper 10% top highlight, and optional 4px left owner edge.
inline void plate(ImDrawList* dl, ImVec2 a, ImVec2 b, float alpha = 1.0f,
                  float shadow_px = 8.0f, ImU32 left_edge = 0, bool use_ink800 = false) {
  if (!dl || alpha <= 0.005f) return;
  if (shadow_px > 0.0f) {
    theme::plate(dl, ImVec2(a.x + shadow_px, a.y + shadow_px), ImVec2(b.x + shadow_px, b.y + shadow_px),
                 tok::void_(tok::kHardShadow * alpha));
  }
  theme::plate(dl, a, b, use_ink800 ? tok::ink800(0.95f * alpha) : tok::ink900(0.96f * alpha));
  dl->AddRectFilled(ImVec2(a.x + 1.0f, a.y + 1.0f), ImVec2(b.x - 1.0f, a.y + 2.0f),
                    tok::paper(0.10f * alpha));
  dl->AddRect(a, b, tok::ink500(alpha), 0.0f, 0, 1.0f);
  if (left_edge != 0) {
    theme::plate(dl, a, ImVec2(a.x + 4.0f, b.y), theme::mul_alpha(left_edge, alpha));
  }
}

// Slanted Main Stage blade with hard offset shadow and optional 1px outline.
inline void blade_box(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 fill, ImU32 shadow_col,
                      float shadow_px = 6.0f, ImU32 border_col = 0) {
  if (!dl) return;
  if (shadow_px > 0.0f && theme::alpha_of(shadow_col) > 0.005f) {
    theme::blade(dl, ImVec2(a.x + shadow_px, a.y + shadow_px), ImVec2(b.x + shadow_px, b.y + shadow_px),
                 shadow_col, b.y + shadow_px);
  }
  theme::blade(dl, a, b, fill, b.y);
  if (border_col != 0) {
    theme::blade_outline(dl, a, b, border_col, 1.0f, b.y);
  }
}

// Compact slanted port chip ("P1".."P4") honoring the colour-blind safe palette; returns width.
inline float port_chip(ImDrawList* dl, ImVec2 top_left, float h, int port, int team = -1,
                       const char* label_override = nullptr, float alpha = 1.0f) {
  if (!dl || alpha <= 0.005f) return 0.0f;
  const char* lbl = label_override ? label_override : theme::port_label(port, false);
  ImFont* f = ImGui::GetFont();
  const float px = std::max(12.0f, std::round(h * 0.68f));
  const ImVec2 ts = f->CalcTextSizeA(px, FLT_MAX, 0.0f, lbl);
  const float pad = std::max(6.0f, h * 0.34f);
  const float w = ts.x + 2.0f * pad;
  const ImVec2 a = top_left;
  const ImVec2 b(a.x + w, a.y + h);
  const ImU32 pc = theme::port_bright_for(port, team, false, alpha);
  theme::blade_outlined(dl, a, b, pc, std::max(1.0f, h * 0.10f), b.y);
  dl->AddText(f, px, ImVec2(std::round(a.x + pad), std::round(a.y + (h - ts.y) * 0.5f)),
              tok::void_(alpha), lbl);
  return w;
}

// Crisp outlined over-game readout text (8-tap void outline + fill) for match HUD overlays.
inline void outlined_text(ImDrawList* dl, ImFont* font, float px, ImVec2 pos,
                          ImU32 fill, const char* text, float outline_px = 2.0f, float alpha = 1.0f) {
  if (!dl || !text || !*text || alpha <= 0.005f) return;
  ImFont* f = theme::pick_font(font);
  const float o = std::max(1.0f, outline_px);
  const ImU32 out_col = tok::void_(alpha);
  static constexpr float kDirs[8][2] = {
    {-1, 0}, {1, 0}, {0, -1}, {0, 1}, {-0.707f, -0.707f}, {0.707f, -0.707f}, {-0.707f, 0.707f}, {0.707f, 0.707f}
  };
  dl->AddText(f, px, ImVec2(pos.x + o, pos.y + o), tok::void_(tok::kHardShadow * alpha), text);
  for (int i = 0; i < 8; ++i) {
    dl->AddText(f, px, ImVec2(pos.x + kDirs[i][0] * o, pos.y + kDirs[i][1] * o), out_col, text);
  }
  dl->AddText(f, px, pos, theme::mul_alpha(fill, alpha), text);
}

}  // namespace gx::redesigned::overlay_kit
