// "Main Stage" design system for the optional Redesigned UI (docs/redesigned-ui/DIRECTION.md).
// Tokens (section 3), units, the bundled type roles, the text engine (sheared, tracked, tabular,
// outlined) and the flat primitives every surface is built from: blades, plates, diamonds, hatch,
// halftone, the blueprint grid, registration marks, chips and button glyphs.
// Original clean-room code. SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <unordered_map>
#include <vector>

#include "../../user_texture.h"
#include "../../pc_settings_lang.h"

namespace gx::redesigned::theme {

// =============================================================================================
// 3.1 Colour
// =============================================================================================
inline ImU32 rgba(int r, int g, int b, float a = 1.0f) {
  return IM_COL32(std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255),
                  (int)std::lround(255.0f * std::clamp(a, 0.0f, 1.0f)));
}
inline ImU32 hex(uint32_t rgb, float a = 1.0f) {
  return rgba((int)((rgb >> 16) & 0xFFu), (int)((rgb >> 8) & 0xFFu), (int)(rgb & 0xFFu), a);
}
inline float alpha_of(ImU32 col) { return (float)((col >> IM_COL32_A_SHIFT) & 0xFFu) / 255.0f; }
inline ImU32 with_alpha(ImU32 col, float a) {
  return (col & ~IM_COL32_A_MASK) |
         ((ImU32)std::lround(255.0f * std::clamp(a, 0.0f, 1.0f)) << IM_COL32_A_SHIFT);
}
inline ImU32 mul_alpha(ImU32 col, float mul) { return with_alpha(col, alpha_of(col) * mul); }
inline ImU32 lerp_color(ImU32 a, ImU32 b, float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  auto ch = [&](int shift) {
    const float x = (float)((a >> shift) & 0xFFu), y = (float)((b >> shift) & 0xFFu);
    return (ImU32)std::lround(x + (y - x) * t) << shift;
  };
  return ch(IM_COL32_R_SHIFT) | ch(IM_COL32_G_SHIFT) | ch(IM_COL32_B_SHIFT) | ch(IM_COL32_A_SHIFT);
}

namespace tok {
// Ink: indigo-biased neutrals.
inline ImU32 void_(float a = 1.0f)     { return hex(0x05060F, a); }
inline ImU32 ink900(float a = 1.0f)    { return hex(0x0A0C1C, a); }
inline ImU32 ink800(float a = 1.0f)    { return hex(0x10132B, a); }
inline ImU32 ink700(float a = 1.0f)    { return hex(0x181C3D, a); }
inline ImU32 ink600(float a = 1.0f)    { return hex(0x242A57, a); }
inline ImU32 ink500(float a = 1.0f)    { return hex(0x39407A, a); }
inline ImU32 blueprint(float a = 1.0f) { return hex(0x5B6CFF, a); }
inline ImU32 haze(float a = 1.0f)      { return hex(0x8E97C9, a); }
inline ImU32 mist(float a = 1.0f)      { return hex(0xC5CBEA, a); }
inline ImU32 paper(float a = 1.0f)     { return hex(0xF4F6FF, a); }
// System voice.
inline ImU32 signal(float a = 1.0f)      { return hex(0xFFD60A, a); }
inline ImU32 signal_deep(float a = 1.0f) { return hex(0xC99A00, a); }
inline ImU32 signal_ink(float a = 1.0f)  { return hex(0x161200, a); }
// Semantic: never without a shape or a word beside them.
inline ImU32 ok(float a = 1.0f)     { return hex(0x2EE6A6, a); }
inline ImU32 warn(float a = 1.0f)   { return hex(0xFF9F1C, a); }
inline ImU32 danger(float a = 1.0f) { return hex(0xFF3D57, a); }
inline ImU32 frost(float a = 1.0f)  { return hex(0x5CE1FF, a); }
// Scrims and shadows (3.1, 3.5).
constexpr float kScrimOverGame = 0.58f;
constexpr float kHardShadow = 0.55f;
}  // namespace tok

// Player voices. Teams: red = P1, blue = P2, green = P4. A CPU outside teams is grey.
// Routed through tables.inl's palette table so Colour-Blind Safe Port Palette (DIRECTION 6.13)
// applies consistently across HUD, Pause, Select, Results, Ranked, and Toasts.
inline bool colorblind_ports();
inline uint32_t port_rgb_for_palette(int port, int team, bool is_cpu, bool deep, bool colorblind);

inline uint32_t port_rgb(int port, int team, bool is_cpu, bool deep) {
  return port_rgb_for_palette(port, team, is_cpu, deep, colorblind_ports());
}
inline ImU32 port_bright(int port, int team = -1, bool is_cpu = false, float a = 1.0f) {
  return hex(port_rgb(port, team, is_cpu, false), a);
}
inline ImU32 port_deep(int port, int team = -1, bool is_cpu = false, float a = 1.0f) {
  return hex(port_rgb(port, team, is_cpu, true), a);
}
inline ImU32 port_color(int port, int team = -1, bool is_cpu = false, float a = 1.0f) {
  return port_bright(port, team, is_cpu, a);
}
inline ImU32 cpu_grey(float a = 1.0f) { return hex(0x9BA3BD, a); }

// Damage ramp (3.1): fill colour of the digits, linear interpolation between stops, never darker
// than #D61F3A.
inline ImU32 damage_color(float percent, float a = 1.0f) {
  static const float kAt[6] = {0.0f, 40.0f, 80.0f, 110.0f, 150.0f, 200.0f};
  static const uint32_t kHex[6] = {0xF4F6FF, 0xFFE08A, 0xFF9E4B, 0xFF6B3D, 0xF0283C, 0xD61F3A};
  const float p = std::clamp(percent, 0.0f, 200.0f);
  int i = 0;
  while (i < 4 && p > kAt[i + 1]) ++i;
  const float t = (p - kAt[i]) / (kAt[i + 1] - kAt[i]);
  return with_alpha(lerp_color(hex(kHex[i]), hex(kHex[i + 1]), t), a);
}
// Stamina: the same ramp inverted on remaining HP.
inline ImU32 stamina_color(float hp, float max_hp, float a = 1.0f) {
  const float frac = max_hp > 0.0f ? std::clamp(hp / max_hp, 0.0f, 1.0f) : 1.0f;
  return damage_color((1.0f - frac) * 200.0f, a);
}

// =============================================================================================
// 3.4 Shape: one slant, 10 degrees forward, applied as a vertex shear.
// =============================================================================================
constexpr float kSlantDeg = 10.0f;
constexpr float kTanSlant = 0.17632698f;

// 2x3 affine map from layout space (unsheared, 1080p-relative pixels) to the screen.
struct Affine {
  float m00 = 1.0f, m01 = 0.0f, m10 = 0.0f, m11 = 1.0f, tx = 0.0f, ty = 0.0f;
  ImVec2 operator()(ImVec2 p) const { return ImVec2(m00 * p.x + m01 * p.y + tx, m10 * p.x + m11 * p.y + ty); }
  // (this after o): apply `o` first, then this.
  Affine after(const Affine& o) const {
    Affine r;
    r.m00 = m00 * o.m00 + m01 * o.m10; r.m01 = m00 * o.m01 + m01 * o.m11;
    r.m10 = m10 * o.m00 + m11 * o.m10; r.m11 = m10 * o.m01 + m11 * o.m11;
    r.tx = m00 * o.tx + m01 * o.ty + tx; r.ty = m10 * o.tx + m11 * o.ty + ty;
    return r;
  }
  bool is_translation() const { return m00 == 1.0f && m01 == 0.0f && m10 == 0.0f && m11 == 1.0f; }
  float scale_x() const { return std::sqrt(m00 * m00 + m10 * m10); }
  static Affine translate(float x, float y) { Affine a; a.tx = x; a.ty = y; return a; }
  static Affine scale_about(ImVec2 p, float sx, float sy) {
    Affine a; a.m00 = sx; a.m11 = sy; a.tx = p.x - sx * p.x; a.ty = p.y - sy * p.y; return a;
  }
  // Leans everything above `y0` to the right: x' = x + (y0 - y) * k.
  static Affine shear_about(float y0, float k = kTanSlant) {
    Affine a; a.m01 = -k; a.tx = k * y0; return a;
  }
};

// =============================================================================================
// Half-plane clips (review round 2: F9, F11, P12). ImGui clips on axis-aligned rects only; the
// system's edges lean. A ClipScope pushes planes that poly4 (so rect_m, blade, hatch, the chip),
// emit_glyphs and emit_ink (so all text and its ink) honour: a slanted wipe, a blade-shaped
// container and a moving cursor plate clip shapes and type on their own leaning edges. Circles,
// images and ImGui's own primitives are not clipped by planes. A plane keeps a*x + b*y + c >= 0
// in screen space.
// =============================================================================================
struct Plane { float a = 0.0f, b = 0.0f, c = 0.0f; };
inline std::vector<Plane>& clip_planes() {
  thread_local std::vector<Plane> planes;
  return planes;
}
struct ClipScope {
  size_t keep;
  ClipScope(const Plane* p, size_t n) : keep(clip_planes().size()) { clip_planes().insert(clip_planes().end(), p, p + n); }
  ClipScope(std::initializer_list<Plane> p) : ClipScope(p.begin(), p.size()) {}
  ~ClipScope() { clip_planes().resize(keep); }
  ClipScope(const ClipScope&) = delete;
  ClipScope& operator=(const ClipScope&) = delete;
};
inline Plane flip(const Plane& p) { return Plane{-p.a, -p.b, -p.c}; }
// Keeps what lies left of (or right of) the line through (x, y) that leans with the slant
// (x grows by tan 10 deg per unit going up), the shape of every blade's edge.
inline Plane keep_left_of_slant(float x, float y) { return Plane{-1.0f, -kTanSlant, x + kTanSlant * y}; }
inline Plane keep_right_of_slant(float x, float y) { return flip(keep_left_of_slant(x, y)); }
inline Plane keep_below(float y) { return Plane{0.0f, 1.0f, -y}; }   // screen y >= y0
inline Plane keep_above(float y) { return Plane{0.0f, -1.0f, y}; }   // screen y <= y0

struct ClipVert { ImVec2 p, uv; };
// Sutherland-Hodgman against the active planes (zero heap allocation). Returns the vertex count (0: all outside).
inline int clip_convex(const ClipVert* in, int n, ClipVert* out, int cap) {
  const auto& planes = clip_planes();
  constexpr int kMaxVerts = 24;
  if (n <= 0 || n > kMaxVerts) return 0;
  ClipVert buf_a[kMaxVerts], buf_b[kMaxVerts];
  ClipVert* a = buf_a;
  ClipVert* b = buf_b;
  int an = n;
  for (int i = 0; i < n; ++i) a[i] = in[i];
  for (const Plane& pl : planes) {
    int bn = 0;
    for (int i = 0; i < an; ++i) {
      const ClipVert& p = a[i];
      const ClipVert& q = a[(i + 1) % an];
      const float dp = pl.a * p.p.x + pl.b * p.p.y + pl.c, dq = pl.a * q.p.x + pl.b * q.p.y + pl.c;
      if (dp >= 0.0f && bn < kMaxVerts) b[bn++] = p;
      if ((dp >= 0.0f) != (dq >= 0.0f) && bn < kMaxVerts) {
        const float t = dp / (dp - dq);
        b[bn++] = ClipVert{ImVec2(p.p.x + (q.p.x - p.p.x) * t, p.p.y + (q.p.y - p.p.y) * t),
                           ImVec2(p.uv.x + (q.uv.x - p.uv.x) * t, p.uv.y + (q.uv.y - p.uv.y) * t)};
      }
    }
    std::swap(a, b);
    an = bn;
    if (an < 3) return 0;
  }
  const int k = std::min(an, cap);
  for (int i = 0; i < k; ++i) out[i] = a[i];
  return k;
}
// One textured quad (corners in order), through the planes. Reserves its own room.
inline void prim_quad_uv_clipped(ImDrawList* dl, const ImVec2 (&p)[4], const ImVec2 (&uv)[4], ImU32 col) {
  if (clip_planes().empty()) {
    dl->PrimReserve(6, 4);
    dl->PrimQuadUV(p[0], p[1], p[2], p[3], uv[0], uv[1], uv[2], uv[3], col);
    return;
  }
  const ClipVert in[4] = {{p[0], uv[0]}, {p[1], uv[1]}, {p[2], uv[2]}, {p[3], uv[3]}};
  ClipVert out[16];
  const int n = clip_convex(in, 4, out, 16);
  if (n < 3) return;
  dl->PrimReserve((n - 2) * 3, n);
  const ImDrawIdx first = (ImDrawIdx)dl->_VtxCurrentIdx;
  for (int i = 0; i < n; ++i) dl->PrimWriteVtx(out[i].p, out[i].uv, col);
  for (int i = 1; i + 1 < n; ++i) {
    dl->PrimWriteIdx(first);
    dl->PrimWriteIdx((ImDrawIdx)(first + i));
    dl->PrimWriteIdx((ImDrawIdx)(first + i + 1));
  }
}

// The cursor-plate rule (DIRECTION 4.7, round 2), for every cursor from here on: `draw(true)` is
// drawn inside the plate's current region (its planes) and `draw(false)` everywhere outside it, so
// text takes the plate's colours only where the plate is under it, on every frame of its travel.
// The outside of a convex region is cut into disjoint convex pieces (outside plane i, inside
// planes 0..i-1).
template <class F>
inline void draw_split(const Plane* region, size_t n, F&& draw) {
  {
    ClipScope in(region, n);
    draw(true);
  }
  for (size_t i = 0; i < n && i < 8; ++i) {
    Plane piece[8];
    size_t k = 0;
    for (size_t j = 0; j < i; ++j) piece[k++] = region[j];
    piece[k++] = flip(region[i]);
    ClipScope out(piece, k);
    draw(false);
  }
}

// =============================================================================================
// 3.3 Units and grid. 1u = picture height / 1080. Layout stays inside the centred 16:9 safe frame
// on ultrawide; 4:3 narrows the frame (and the select-screen layouts with it).
// =============================================================================================
struct SwissGrid {
  ImVec2 pic_min{};
  ImVec2 pic_max{};
  float W = 1280.0f;
  float H = 720.0f;
  float safe_x0 = 0.0f;
  float safe_x1 = 1280.0f;
  float safe_w = 1280.0f;
  float u = 1.0f;           // H / 1080
  float aspect = 16.0f / 9.0f;
  bool is_narrow = false;   // 4:3 and anything under 1.55
  bool is_ultrawide = false;// wider than 1.85
  float cx = 640.0f;        // centre of the safe frame
  // Main Stage margins (3.3): menu-class side margin, select-screen side margin.
  float menu_margin = 64.0f;
  float select_margin = 110.0f;

  ImVec2 pt(float nx, float ny) const { return ImVec2(safe_x0 + nx * safe_w, pic_min.y + ny * H); }
  float x(float nx) const { return safe_x0 + nx * safe_w; }
  float y(float ny) const { return pic_min.y + ny * H; }
  // A 1080p canvas position (in u) mapped into the safe frame, measured from its left edge.
  ImVec2 at(float x_u, float y_u) const { return ImVec2(safe_x0 + x_u * u, pic_min.y + y_u * u); }
  float ux(float x_u) const { return safe_x0 + x_u * u; }
  float uy(float y_u) const { return pic_min.y + y_u * u; }
  float bottom(float from_bottom_u) const { return pic_max.y - from_bottom_u * u; }
  // A stroke of `w` u, never under one physical pixel.
  float stroke(float w) const { return std::max(1.0f, w * u); }
};

inline SwissGrid compute_swiss_grid(ImVec2 pic_min, ImVec2 pic_max) {
  SwissGrid g{};
  g.pic_min = pic_min;
  g.pic_max = pic_max;
  g.W = std::max(1.0f, pic_max.x - pic_min.x);
  g.H = std::max(1.0f, pic_max.y - pic_min.y);
  g.aspect = g.W / g.H;
  g.is_ultrawide = (g.aspect > 1.85f);
  g.is_narrow = (g.aspect < 1.55f);
  g.safe_w = std::min(g.W, g.H * (16.0f / 9.0f));
  g.safe_x0 = pic_min.x + (g.W - g.safe_w) * 0.5f;
  g.safe_x1 = g.safe_x0 + g.safe_w;
  g.cx = (g.safe_x0 + g.safe_x1) * 0.5f;
  g.u = g.H / 1080.0f;
  g.menu_margin = (g.is_narrow ? 60.0f : 64.0f) * g.u;
  g.select_margin = (g.is_narrow ? 60.0f : 110.0f) * g.u;
  return g;
}

// The menu screens' grid (title, menus, select, stage select, loading, results, rules, ranked). Their
// layouts are drawn for two widths: 1920u (16:9) and 1440u (4:3, "narrow"). A picture narrower than
// either (Melee's own 73:60, the default Auto aspect, 1314u wide; 16:10, 1728u) ran them past its
// right edge: the select's last roster column, the results table, the stage strip. Those pictures
// get the widest box of the shape the layout is drawn for, centred in them; the screens still fill
// the whole picture with their backdrops. The match HUD keeps compute_swiss_grid (the picture).
inline SwissGrid compute_menu_grid(ImVec2 pic_min, ImVec2 pic_max) {
  const float w = std::max(1.0f, pic_max.x - pic_min.x);
  const float h = std::max(1.0f, pic_max.y - pic_min.y);
  const float a = w / h;
  float box = 0.0f;
  if (a < 4.0f / 3.0f - 1e-3f) box = 4.0f / 3.0f;
  else if (a >= 1.55f && a < 16.0f / 9.0f - 1e-3f) box = 16.0f / 9.0f;
  if (box > 0.0f) {
    const float bh = w / box;
    pic_min.y += (h - bh) * 0.5f;
    pic_max.y = pic_min.y + bh;
  }
  return compute_swiss_grid(pic_min, pic_max);
}

// =============================================================================================
// 3.2 Typography. Bundled static faces (SIL OFL 1.1, assets/fonts/), upright only; obliques are a
// vertex shear at the system slant.
// =============================================================================================
struct Fonts {
  // Pre-Main-Stage role pointers (menus.inl, settings_theme.inl) until P2/P3.
  ImFont* display = nullptr;
  ImFont* heading = nullptr;
  ImFont* body = nullptr;
  ImFont* mono = nullptr;
  // Barlow Condensed 600 / 700 / 800 / 900: display, headings, all numerals.
  ImFont* bc600 = nullptr;
  ImFont* bc700 = nullptr;
  ImFont* bc800 = nullptr;
  ImFont* bc900 = nullptr;
  // Barlow 500 / 600 / 700: body, labels, hints.
  ImFont* b500 = nullptr;
  ImFont* b600 = nullptr;
  ImFont* b700 = nullptr;
  // JetBrains Mono 500 / 700: annotation, connect codes.
  ImFont* jb500 = nullptr;
  ImFont* jb700 = nullptr;
};

inline ImFont* pick_font(ImFont* preferred) { return preferred ? preferred : ImGui::GetFont(); }

// ImGui sizes a font by its line height (hhea ascent - descent); the spec, like CSS, sizes by the
// em. Each bundled face registers its line-height/em and cap-height/em ratios in a tiny flat table
// (at most 9 bundled faces) so hot text calls never hit a hash map or re-probe the font atlas.
struct FontMetricEntry {
  const ImFont* font = nullptr;
  float em_scale = 1.0f;
  float cap_ratio = 0.0f;
};
struct FontMetricCache {
  static constexpr int kMax = 32;
  FontMetricEntry entries[kMax]{};
  int count = 0;
  FontMetricEntry* find(const ImFont* f) {
    for (int i = 0; i < count; ++i)
      if (entries[i].font == f) return &entries[i];
    return nullptr;
  }
  FontMetricEntry* find_or_add(const ImFont* f) {
    if (FontMetricEntry* e = find(f)) return e;
    if (count >= kMax) return nullptr;
    FontMetricEntry& e = entries[count++];
    e = FontMetricEntry{f, 1.0f, 0.0f};
    return &e;
  }
  void clear() { count = 0; }
};
inline FontMetricCache& font_metric_cache() {
  static FontMetricCache c;
  return c;
}
inline void clear_font_metrics() { font_metric_cache().clear(); }
inline void set_em_scale(const ImFont* f, float s) {
  if (!f || s <= 0.5f || s >= 2.0f) return;
  if (FontMetricEntry* e = font_metric_cache().find_or_add(f)) e->em_scale = s;
}
inline float em_scale(const ImFont* f) {
  if (const FontMetricEntry* e = font_metric_cache().find(f)) return e->em_scale;
  return 1.0f;
}
inline void set_cap_ratio(const ImFont* f, float r) {
  if (!f || r <= 0.3f || r >= 1.2f) return;
  if (FontMetricEntry* e = font_metric_cache().find_or_add(f)) e->cap_ratio = r;
}
inline float cap_ratio(const ImFont* f) {
  if (const FontMetricEntry* e = font_metric_cache().find(f)) return e->cap_ratio;
  return 0.0f;
}
// ImGui pixel size for an em size in pixels.
inline float font_px(ImFont* f, float em_px) { return std::round(em_px * em_scale(pick_font(f))); }

enum class Role {
  DisplayXXL,  // BC 900 400u: GO!, GAME!
  DisplayXL,   // BC 800 150-300u: winner, stage name, PAUSED
  Damage,      // BC 800 140u (4P 112u)
  DisplayL,    // BC 800 92u: selected menu row
  DisplayM,    // BC 700 72u: unselected menu row
  Heading,     // BC 700 40-48u
  Title,       // BC 700 28-34u
  LabelL,      // Barlow 600 18u, 0.10em, upper
  Label,       // Barlow 600 14-16u, 0.14em (0.08 at 16), upper
  Body,        // Barlow 500 20u
  BodyS,       // Barlow 500 16u
  Mono,        // JBM 500 13u, 0.06em, upper
  MonoL,       // JBM 500 16u, 0.04em
};

struct Type {
  ImFont* font = nullptr;
  float px = 16.0f;        // ImGui pixel size (whole pixels): the em scaled to the face's line height
  float em = 16.0f;        // the em in pixels (the size the spec names)
  float tracking = 0.0f;   // pixels added after each glyph
  bool slant = false;      // leans with the system slant
};

// A role at a size in u (0 = the role's nominal size), as pixels at this picture height.
inline Type role(const Fonts& f, Role r, float u, float size_u = 0.0f) {
  Type t;
  float em_tracking = 0.0f;
  float floor_px = 1.0f;
  const bool small_picture = (u * 1080.0f) < 900.0f;
  switch (r) {
    case Role::DisplayXXL: t.font = f.bc900; size_u = size_u > 0 ? size_u : 400.0f; t.slant = true; break;
    case Role::DisplayXL:  t.font = f.bc800; size_u = size_u > 0 ? size_u : 150.0f; em_tracking = -0.01f; t.slant = true; break;
    case Role::Damage:     t.font = f.bc800; size_u = size_u > 0 ? size_u : 140.0f; t.slant = true; break;
    case Role::DisplayL:   t.font = f.bc800; size_u = size_u > 0 ? size_u : 92.0f; t.slant = true; break;
    case Role::DisplayM:   t.font = f.bc700; size_u = size_u > 0 ? size_u : 72.0f; em_tracking = 0.005f; t.slant = true; break;
    case Role::Heading:    t.font = f.bc700; size_u = size_u > 0 ? size_u : 44.0f; em_tracking = 0.01f; t.slant = true; break;
    case Role::Title:      t.font = f.bc700; size_u = size_u > 0 ? size_u : 30.0f; em_tracking = 0.02f; t.slant = true; break;
    case Role::LabelL:     t.font = f.b600; size_u = size_u > 0 ? size_u : 18.0f; em_tracking = 0.10f; floor_px = 13.0f; break;
    case Role::Label:
      t.font = f.b600; size_u = size_u > 0 ? size_u : 14.0f;
      if (small_picture && size_u < 16.0f) size_u = 16.0f;
      em_tracking = size_u >= 16.0f ? 0.08f : 0.14f;
      if (small_picture) em_tracking -= 0.02f;
      floor_px = 13.0f; break;
    case Role::Body:       t.font = f.b500; size_u = size_u > 0 ? size_u : 20.0f; floor_px = 15.0f; break;
    case Role::BodyS:      t.font = f.b500; size_u = size_u > 0 ? size_u : 16.0f; floor_px = 15.0f; break;
    case Role::Mono:
      t.font = f.jb500; size_u = size_u > 0 ? size_u : 13.0f;
      if (small_picture && size_u < 16.0f) size_u = 16.0f;
      em_tracking = small_picture ? 0.04f : 0.06f;
      floor_px = 12.0f; break;
    case Role::MonoL:      t.font = f.jb500; size_u = size_u > 0 ? size_u : 16.0f; em_tracking = 0.04f; floor_px = 12.0f; break;
  }
  t.font = pick_font(t.font);
  t.em = std::max(floor_px, std::round(size_u * u));
  t.px = font_px(t.font, t.em);
  t.tracking = em_tracking * t.em;
  return t;
}

// ---- Glyph access ----
inline ImFontBaked* baked(ImFont* font, float px) { return pick_font(font)->GetFontBaked(px); }

inline const char* next_codepoint(const char* s, const char* end, unsigned int* c) {
  if (!s || s >= end || !*s) { *c = 0; return end; }
  const int n = ImTextCharFromUtf8(c, s, end);
  return s + std::max(1, n);
}

inline float ascent(ImFont* font, float px) { return baked(font, px)->Ascent; }

// ---- Glyph prewarm probe (3.2, round 3) ----
// While a probe is installed, text measurement and layout never rasterise: a glyph the atlas does
// not hold yet (and an ink outline the ink cache does not hold yet) is recorded and stood in for by
// an estimate. The match prewarm (prewarm.inl) runs the match screen through a probe while the
// overlay is on another screen, then rasterises what was recorded a few glyphs a frame.
struct WarmNeed {
  ImFont* font = nullptr;
  float px = 0.0f;
  unsigned int cp = 0;
  float radius = 0.0f;   // > 0: the ink outline at this radius as well
};
struct WarmProbe {
  std::vector<WarmNeed> needs;
  void need(ImFont* font, float px, unsigned int cp, float radius) { needs.push_back({font, px, cp, radius}); }
};
inline WarmProbe*& warm_probe() {
  static WarmProbe* p = nullptr;
  return p;
}
// The glyph for `c`, or null under a probe when it is not rasterised yet (the probe records it).
inline const ImFontGlyph* find_glyph(ImFont* font, ImFontBaked* b, float px, unsigned int c) {
  if (WarmProbe* p = warm_probe()) {
    if (!b->IsGlyphLoaded((ImWchar)c)) { p->need(pick_font(font), px, c, 0.0f); return nullptr; }
  }
  return b->FindGlyph((ImWchar)c);
}
inline float char_advance(ImFont* font, ImFontBaked* b, float px, unsigned int c) {
  if (WarmProbe* p = warm_probe()) {
    if (!b->IsGlyphLoaded((ImWchar)c)) { p->need(pick_font(font), px, c, 0.0f); return px * 0.45f; }
  }
  return b->GetCharAdvance((ImWchar)c);
}

// Height of a capital (H), for optical centring of upper-case display type.
inline float cap_height(ImFont* font, float px) {
  ImFontBaked* b = baked(font, px);
  const ImFontGlyph* g = find_glyph(font, b, px, 'H');
  return (g && g->Y1 > g->Y0) ? (g->Y1 - g->Y0) : px * 0.7f;
}

// Hand kerning for display sizes (3.2): the pairs the rasteriser leaves loose, in em. Checked at
// 300u on every banner and pause word (review round 1, F3).
inline float kern_pair(unsigned int a, unsigned int b) {
  auto up = [](unsigned int c) { return (c >= 'a' && c <= 'z') ? c - 32u : c; };
  a = up(a); b = up(b);
  struct Pair { char a, b; float em; };
  static const Pair kPairs[] = {
      {'P', 'A', -0.05f}, {'A', 'Y', -0.05f}, {'Y', 'A', -0.05f}, {'A', 'T', -0.04f}, {'T', 'A', -0.04f},
      {'L', 'Y', -0.04f}, {'A', 'V', -0.03f}, {'V', 'A', -0.03f}, {'L', 'T', -0.03f}, {'F', 'O', -0.03f},
      {'T', 'O', -0.03f}, {'T', 'R', -0.03f}, {'R', 'A', -0.02f}, {'U', 'A', -0.02f}, {'A', 'U', -0.01f},
  };
  for (const Pair& p : kPairs)
    if ((unsigned int)p.a == a && (unsigned int)p.b == b) return p.em;
  return 0.0f;
}

struct TextOpts {
  float tracking = 0.0f;   // pixels after each glyph
  bool tabular = false;    // digits in fixed cells of `cell_em`
  float cell_em = 0.47f;
  bool kern = false;       // hand pair table (display-xl and larger)
  bool upper = false;      // ASCII upper-casing at draw time
};

inline unsigned int upper_cp(unsigned int c) { return (c >= 'a' && c <= 'z') ? c - 32u : c; }

// Every word the Redesigned UI draws is shown in the player's language (lang/pc-settings, the launcher's picker):
// measuring and laying out look the English up, so a label and its width always agree. Names, numbers and other text
// with no line of its own pass through unchanged.
inline const char* ui_text(const char* english) { return settings_lang::text(english); }

inline float text_width(ImFont* font, float px, const char* text, const TextOpts& o = {}) {
  if (!text || !*text) return 0.0f;
  text = ui_text(text);
  ImFontBaked* b = baked(font, px);
  const float em = px / em_scale(pick_font(font));
  const char* end = text + std::strlen(text);
  float w = 0.0f;
  unsigned int prev = 0;
  bool first = true;
  for (const char* p = text; p < end;) {
    unsigned int c;
    p = next_codepoint(p, end, &c);
    if (!c) break;
    if (o.upper) c = upper_cp(c);
    if (!first) w += o.tracking;
    if (o.kern && prev) w += kern_pair(prev, c) * em;
    const bool digit = o.tabular && c >= '0' && c <= '9';
    w += digit ? o.cell_em * em : char_advance(font, b, px, c);
    prev = c;
    first = false;
  }
  return w;
}

// One emitted glyph: its quad in layout space and the atlas UVs.
struct GlyphQuad {
  ImVec2 p0, p1;      // layout-space top-left / bottom-right
  ImVec2 uv0, uv1;
  unsigned int cp = 0;
  float pen_x = 0.0f; // pen position (left of the cell)
};

// Lays out `text` from a baseline-left origin. Returns the advance width.
inline float layout_text(ImFont* font, float px, ImVec2 baseline_left, const char* text, const TextOpts& o,
                         std::vector<GlyphQuad>* out) {
  if (!text || !*text) return 0.0f;
  text = ui_text(text);
  ImFontBaked* b = baked(font, px);
  const float em = px / em_scale(pick_font(font));
  const float top = baseline_left.y - b->Ascent;
  const char* end = text + std::strlen(text);
  float x = baseline_left.x;
  unsigned int prev = 0;
  bool first = true;
  for (const char* p = text; p < end;) {
    unsigned int c;
    p = next_codepoint(p, end, &c);
    if (!c) break;
    if (o.upper) c = upper_cp(c);
    if (!first) x += o.tracking;
    if (o.kern && prev) x += kern_pair(prev, c) * em;
    const ImFontGlyph* g = find_glyph(font, b, px, c);
    const bool digit = o.tabular && c >= '0' && c <= '9';
    const float adv = g ? g->AdvanceX : (warm_probe() ? px * 0.45f : 0.0f);
    const float cell = digit ? o.cell_em * em : adv;
    const float gx = x + (cell - adv) * 0.5f;   // centred in its cell
    if (g && g->Visible && out) {
      GlyphQuad q;
      q.p0 = ImVec2(gx + g->X0, top + g->Y0);
      q.p1 = ImVec2(gx + g->X1, top + g->Y1);
      q.uv0 = ImVec2(g->U0, g->V0);
      q.uv1 = ImVec2(g->U1, g->V1);
      q.cp = c;
      q.pen_x = gx;
      out->push_back(q);
    }
    x += cell;
    prev = c;
    first = false;
  }
  return x - baseline_left.x;
}

// Emits glyph quads with one colour through `m`. Pixel-snaps when `m` is a pure translation, so
// upright type lands on whole pixels.
inline void emit_glyphs(ImDrawList* dl, ImFont* font, const std::vector<GlyphQuad>& quads, ImU32 col,
                        const Affine& m) {
  if (quads.empty() || alpha_of(col) <= 0.0f) return;
  font = pick_font(font);
  dl->PushTexture(font->OwnerAtlas->TexRef);
  const bool snap = m.is_translation();
  for (const GlyphQuad& q : quads) {
    ImVec2 a = q.p0, c = q.p1;
    if (snap) {
      const float dx = std::round(a.x + m.tx) - (a.x + m.tx);
      const float dy = std::round(a.y + m.ty) - (a.y + m.ty);
      a.x += dx; c.x += dx; a.y += dy; c.y += dy;
    }
    const ImVec2 p[4] = {m(a), m(ImVec2(c.x, a.y)), m(c), m(ImVec2(a.x, c.y))};
    const ImVec2 uv[4] = {q.uv0, ImVec2(q.uv1.x, q.uv0.y), q.uv1, ImVec2(q.uv0.x, q.uv1.y)};
    prim_quad_uv_clipped(dl, p, uv, col);
  }
  dl->PopTexture();
}

// Ink: the outline and hard shadow that make over-game type legible (3.5).
struct Ink {
  float outline = 0.0f;               // pixels outside the glyph
  ImU32 outline_col = 0;
  ImVec2 shadow{0.0f, 0.0f};          // offset of the hard shadow (of the outlined shape)
  ImU32 shadow_col = 0;
  float alpha = -1.0f;                // >= 0: the ink's own opacity instead of the fill's
};
inline Ink ink_over_game(float outline_px, float shadow_px, float shadow_alpha = tok::kHardShadow) {
  Ink k;
  k.outline = outline_px;
  k.outline_col = tok::void_();
  k.shadow = ImVec2(shadow_px, shadow_px);
  k.shadow_col = tok::void_(shadow_alpha);
  return k;
}
inline void emit_ink(ImDrawList* dl, ImFont* font, float px, const std::vector<GlyphQuad>& quads, const Ink& ink,
                     const Affine& m, float alpha);   // ink.inl

// Draws text whose baseline starts at `pos` (layout space), through `m` (which carries any shear).
// `slant` shears the run about its own baseline in addition to `m`.
inline float draw_text(ImDrawList* dl, const Type& t, ImVec2 pos, ImU32 col, const char* text,
                       const TextOpts& o_in = {}, const Affine& m = Affine{}, const Ink* ink = nullptr,
                       bool slant_override = false, bool slant_value = false) {
  if (!text || !*text) return 0.0f;
  TextOpts o = o_in;
  if (o.tracking == 0.0f) o.tracking = t.tracking;
  thread_local std::vector<GlyphQuad> quads;
  quads.clear();
  // A glyph rasterised mid-run can grow (and repack) the atlas: lay out again so every quad's UVs
  // belong to the texture that is bound when they are emitted.
  ImFontAtlas* atlas = pick_font(t.font)->OwnerAtlas;
  ImTextureData* before = atlas ? atlas->TexData : nullptr;
  float w = layout_text(t.font, t.px, pos, text, o, &quads);
  if (atlas && atlas->TexData != before) {
    quads.clear();
    w = layout_text(t.font, t.px, pos, text, o, &quads);
  }
  const bool slant = slant_override ? slant_value : t.slant;
  const Affine mm = slant ? m.after(Affine::shear_about(pos.y)) : m;
  if (ink && (ink->outline > 0.0f || ink->shadow_col != 0))
    emit_ink(dl, t.font, t.px, quads, *ink, mm, ink->alpha >= 0.0f ? ink->alpha : alpha_of(col));
  emit_glyphs(dl, t.font, quads, col, mm);
  return w;
}

// Horizontal alignment helper: `align` 0 = left edge at x, 0.5 = centred, 1 = right edge at x.
inline float draw_text_aligned(ImDrawList* dl, const Type& t, ImVec2 pos, float align, ImU32 col, const char* text,
                               const TextOpts& o_in = {}, const Affine& m = Affine{}, const Ink* ink = nullptr) {
  TextOpts o = o_in;
  if (o.tracking == 0.0f) o.tracking = t.tracking;
  const float w = text_width(t.font, t.px, text, o);
  draw_text(dl, t, ImVec2(pos.x - w * align, pos.y), col, text, o, m, ink);
  return w;
}

// Player-authored text (names, tags) shrinks to fit, down to 60%, before any ellipsis (3.2).
// Writes the possibly shortened text to `out` and returns the pixel size to use.
inline float fit_text(const Type& t, const char* text, const TextOpts& o_in, float max_w, char* out, size_t out_sz,
                      float min_ratio = 0.6f) {
  TextOpts o = o_in;
  if (o.tracking == 0.0f) o.tracking = t.tracking;
  std::snprintf(out, out_sz, "%s", text ? ui_text(text) : "");   // shortened in the language it is shown in
  for (size_t n = std::strlen(out); n > 0 && ((unsigned char)out[n - 1] & 0x80u) && out_sz > 0 && n + 1 >= out_sz;) {
    // Cut by the buffer: drop a partial last character.
    size_t start = n - 1;
    while (start > 0 && ((unsigned char)out[start] & 0xC0u) == 0x80u) --start;
    const unsigned char lead = (unsigned char)out[start];
    const size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    if (n - start < need) out[start] = '\0';
    break;
  }
  if (max_w <= 0.0f) return t.px;
  const float w = text_width(t.font, t.px, out, o);
  if (w <= max_w) return t.px;
  const float px = std::max(std::floor(t.px * min_ratio), std::floor(t.px * max_w / w));
  TextOpts os = o;
  os.tracking = o.tracking * px / t.px;
  if (text_width(t.font, px, out, os) <= max_w) return px;
  size_t n = std::strlen(out);
  while (n > 1) {
    --n;
    while (n > 0 && ((unsigned char)out[n] & 0xC0u) == 0x80u) --n;   // whole UTF-8 sequences
    std::snprintf(out + n, out_sz - n, "...");
    if (text_width(t.font, px, out, os) <= max_w) break;
  }
  return px;
}

// =============================================================================================
// Primitives (3.4 to 3.7). Shapes are given in layout space and mapped through an Affine.
// =============================================================================================
inline void poly4(ImDrawList* dl, const Affine& m, ImVec2 a, ImVec2 b, ImVec2 c, ImVec2 d, ImU32 col) {
  if (alpha_of(col) <= 0.0f) return;
  const ImVec2 pts[4] = {m(a), m(b), m(c), m(d)};
  if (clip_planes().empty()) { dl->AddConvexPolyFilled(pts, 4, col); return; }
  const ClipVert in[4] = {{pts[0], {}}, {pts[1], {}}, {pts[2], {}}, {pts[3], {}}};
  ClipVert out[16];
  const int n = clip_convex(in, 4, out, 16);
  if (n < 3) return;
  ImVec2 q[16];
  for (int i = 0; i < n; ++i) q[i] = out[i].p;
  dl->AddConvexPolyFilled(q, n, col);
}
// A convex polygon of up to eight points, through the clip planes.
inline void poly_n(ImDrawList* dl, const ImVec2* pts, int n, ImU32 col) {
  if (alpha_of(col) <= 0.0f || n < 3 || n > 8) return;
  if (clip_planes().empty()) { dl->AddConvexPolyFilled(pts, n, col); return; }
  ClipVert in[8];
  for (int i = 0; i < n; ++i) in[i] = ClipVert{pts[i], ImVec2()};
  ClipVert out[24];
  const int m = clip_convex(in, n, out, 24);
  if (m < 3) return;
  ImVec2 q[24];
  for (int i = 0; i < m; ++i) q[i] = out[i].p;
  dl->AddConvexPolyFilled(q, m, col);
}
inline void rect_m(ImDrawList* dl, const Affine& m, ImVec2 p0, ImVec2 p1, ImU32 col) {
  poly4(dl, m, p0, ImVec2(p1.x, p0.y), p1, ImVec2(p0.x, p1.y), col);
}

// Blade: a parallelogram with both vertical edges leaning at the slant, sheared about `origin_y`
// (default: its own bottom edge, so the bottom edge stays where it is given).
inline void blade(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 col, float origin_y = NAN, const Affine& m = Affine{}) {
  const float oy = std::isnan(origin_y) ? p1.y : origin_y;
  rect_m(dl, m.after(Affine::shear_about(oy)), p0, p1, col);
}
// Blade with its hard shadow (3.5): the same shape offset, drawn first.
inline void blade_shadowed(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 col, ImVec2 shadow, ImU32 shadow_col,
                           float origin_y = NAN, const Affine& m = Affine{}) {
  const float oy = std::isnan(origin_y) ? p1.y : origin_y;
  blade(dl, ImVec2(p0.x + shadow.x, p0.y + shadow.y), ImVec2(p1.x + shadow.x, p1.y + shadow.y), shadow_col,
        oy + shadow.y, m);
  blade(dl, p0, p1, col, oy, m);
}
// A blade over the live game (3.5, review round 1 F2): the blade grown by `ring` on every side in
// `void`, hard edged, drawn under it. Both share the shear origin, so the ring is even all round.
inline void blade_outlined(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 col, float ring, float origin_y = NAN,
                           const Affine& m = Affine{}, float ring_alpha = -1.0f) {
  const float oy = std::isnan(origin_y) ? p1.y : origin_y;
  const float ra = ring_alpha >= 0.0f ? ring_alpha : alpha_of(col);
  blade(dl, ImVec2(p0.x - ring, p0.y - ring), ImVec2(p1.x + ring, p1.y + ring), tok::void_(ra), oy, m);
  blade(dl, p0, p1, col, oy, m);
}
// Outline of a blade (inner stroke of `w` pixels).
inline void blade_outline(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 col, float w, float origin_y = NAN,
                          const Affine& m = Affine{}) {
  const float oy = std::isnan(origin_y) ? p1.y : origin_y;
  const Affine mm = m.after(Affine::shear_about(oy));
  rect_m(dl, mm, p0, ImVec2(p1.x, p0.y + w), col);
  rect_m(dl, mm, ImVec2(p0.x, p1.y - w), p1, col);
  rect_m(dl, mm, ImVec2(p0.x, p0.y + w), ImVec2(p0.x + w, p1.y - w), col);
  rect_m(dl, mm, ImVec2(p1.x - w, p0.y + w), ImVec2(p1.x, p1.y - w), col);
}
// Plate: axis-aligned, zero radius.
inline void plate(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImU32 col) {
  if (alpha_of(col) > 0.0f) dl->AddRectFilled(p0, p1, col, 0.0f);
}
// Diamond: a 45-degree square, `size` across.
inline void diamond(ImDrawList* dl, ImVec2 c, float size, ImU32 col) {
  const float r = size * 0.5f;
  const ImVec2 pts[4] = {ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y)};
  dl->AddConvexPolyFilled(pts, 4, col);
}
inline void diamond_outline(ImDrawList* dl, ImVec2 c, float size, ImU32 col, float w) {
  const float r = size * 0.5f;
  const ImVec2 pts[4] = {ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y)};
  dl->AddPolyline(pts, 4, col, ImDrawFlags_Closed, w);
}
// Hatch: `stripe` wide bars on a `pitch`, leaning with the slant, clipped to the layout rect
// [p0, p1] (which is itself sheared about `origin_y`). Means "limited".
inline void hatch(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float stripe, float pitch, ImU32 col, float origin_y = NAN,
                  const Affine& m = Affine{}, float phase = 0.0f) {
  if (pitch <= 0.5f || stripe <= 0.0f || alpha_of(col) <= 0.0f) return;
  const float oy = std::isnan(origin_y) ? p1.y : origin_y;
  const Affine mm = m.after(Affine::shear_about(oy));
  for (float x = p0.x + phase - pitch; x < p1.x; x += pitch) {
    const float a = std::max(p0.x, x), b = std::min(p1.x, x + stripe);
    if (b > a) rect_m(dl, mm, ImVec2(a, p0.y), ImVec2(b, p1.y), col);
  }
}
// Registration marks (3.4): 22u crosses, haze at 55%, 24u in from each corner of a frame.
inline void registration_marks(ImDrawList* dl, ImVec2 f0, ImVec2 f1, float u, float alpha = 1.0f) {
  const ImU32 col = tok::haze(0.55f * alpha);
  const float s = 22.0f * u, in = 24.0f * u, w = std::max(1.0f, u);
  const ImVec2 corners[4] = {ImVec2(f0.x + in, f0.y + in), ImVec2(f1.x - in - s, f0.y + in),
                             ImVec2(f0.x + in, f1.y - in - s), ImVec2(f1.x - in - s, f1.y - in - s)};
  for (const ImVec2& c : corners) {
    const float mx = std::round(c.x + s * 0.5f), my = std::round(c.y + s * 0.5f);
    dl->AddRectFilled(ImVec2(mx - w * 0.5f, c.y), ImVec2(mx + w * 0.5f, c.y + s), col);
    dl->AddRectFilled(ImVec2(c.x, my - w * 0.5f), ImVec2(c.x + s, my + w * 0.5f), col);
  }
}
// Blueprint grid (3.6): 64u cells in ink-500 at 22%, every fourth line blueprint at 20%, inside
// the clip rect [c0, c1]. `origin` anchors the lattice; `alpha` is the layer opacity.
inline void blueprint_grid(ImDrawList* dl, ImVec2 c0, ImVec2 c1, ImVec2 origin, float u, float alpha) {
  if (alpha <= 0.0f) return;
  const float cell = 64.0f * u, w = std::max(1.0f, u);
  const ImU32 fine = tok::ink500(0.22f * alpha), coarse = tok::blueprint(0.20f * alpha);
  const int i0 = (int)std::floor((c0.x - origin.x) / cell), i1 = (int)std::ceil((c1.x - origin.x) / cell);
  for (int i = i0; i <= i1; ++i) {
    const float x = std::round(origin.x + i * cell);
    if (x < c0.x || x > c1.x) continue;
    dl->AddRectFilled(ImVec2(x, c0.y), ImVec2(x + w, c1.y), (i % 4 == 0) ? coarse : fine);
  }
  const int j0 = (int)std::floor((c0.y - origin.y) / cell), j1 = (int)std::ceil((c1.y - origin.y) / cell);
  for (int j = j0; j <= j1; ++j) {
    const float y = std::round(origin.y + j * cell);
    if (y < c0.y || y > c1.y) continue;
    dl->AddRectFilled(ImVec2(c0.x, y), ImVec2(c1.x, y + w), (j % 4 == 0) ? coarse : fine);
  }
}

// The blueprint grid inside a layout rect that is itself mapped through `m` (e.g. a sheared
// blade): the lattice leans with its container.
inline void blueprint_grid_m(ImDrawList* dl, ImVec2 p0, ImVec2 p1, ImVec2 origin, float u, float alpha, const Affine& m) {
  if (alpha <= 0.0f) return;
  const float cell = 64.0f * u, w = std::max(1.0f, u);
  const ImU32 fine = tok::ink500(0.22f * alpha), coarse = tok::blueprint(0.20f * alpha);
  for (int i = (int)std::ceil((p0.x - origin.x) / cell); origin.x + i * cell <= p1.x; ++i) {
    const float x = origin.x + i * cell;
    rect_m(dl, m, ImVec2(x, p0.y), ImVec2(x + w, p1.y), (i % 4 == 0) ? coarse : fine);
  }
  for (int j = (int)std::ceil((p0.y - origin.y) / cell); origin.y + j * cell <= p1.y; ++j) {
    const float y = origin.y + j * cell;
    rect_m(dl, m, ImVec2(p0.x, y), ImVec2(p1.x, y + w), (j % 4 == 0) ? coarse : fine);
  }
}

// Halftone (3.6): void dots at `alpha`, 10u pitch, radius 28% of pitch. Drawn from a small
// generated dot tile (ink.inl), so a field costs a handful of quads. `fade` runs the dots out
// from `alpha` at the top-left to 0 at the bottom-right of the field when set.
inline void halftone(ImDrawList* dl, ImVec2 p0, ImVec2 p1, float u, float alpha, bool fade);   // ink.inl

// ---- Controller glyphs (3.7): original vector shapes, the letter always printed ----
// Round 2 (P18): glyphs draw at 1.0 on every aspect, and a capsule caption (START, keys) is never
// under 12u cap height. Stick and StickLR are the control stick with its up-down or left-right
// marks (a menu's "select" and "change").
enum class Glyph { A, B, X, Y, Z, L, R, Start, C, Key, Stick, StickLR };

// The capsule caption (START, keys): Barlow 700 at the em whose cap height is 12u.
inline Type capsule_caption(const Fonts& f, float u) {
  Type t;
  t.font = pick_font(f.b700);
  float ratio = cap_ratio(t.font);
  if (ratio <= 0.0f) {
    const float ref_em = 100.0f;
    ratio = cap_height(t.font, font_px(t.font, ref_em)) / ref_em;
    if (!warm_probe()) set_cap_ratio(t.font, ratio);
  }
  t.em = std::max(10.0f, std::ceil(12.0f * u / std::max(0.5f, ratio)));
  t.px = font_px(t.font, t.em);
  t.tracking = 0.06f * t.em;
  return t;
}
constexpr float kCapsuleH = 32.0f;   // u

// Draws a glyph whose left edge is at `left_mid.x`, vertically centred on `left_mid.y`.
// Returns its width. `text` names keyboard keys for Glyph::Key. `outline_override` recolours the
// outlined glyphs (L, R, the capsules); `solid` fills a capsule with that colour instead, its
// caption then in `outline_override` (the START capsule on the Continue plate, P18).
inline float draw_glyph(ImDrawList* dl, const Fonts& f, Glyph g, ImVec2 left_mid, float u, float alpha = 1.0f,
                        const char* text = nullptr, ImU32 outline_override = 0, ImU32 solid = 0) {
  const float stroke = std::max(1.0f, 2.0f * u);
  auto letter = [&](const char* s, ImVec2 c, float size_u, ImU32 col, ImFont* font, float trk_em = 0.0f) {
    Type t;
    t.font = pick_font(font);
    t.em = std::max(10.0f, std::round(size_u * u));
    t.px = font_px(t.font, t.em);
    t.tracking = trk_em * t.em;
    TextOpts o;
    const float w = text_width(t.font, t.px, s, o);
    const float cap = cap_height(t.font, t.px);
    draw_text(dl, t, ImVec2(c.x - w * 0.5f, std::round(c.y + cap * 0.5f)), col, s, o);
  };
  const float cy = left_mid.y;
  switch (g) {
    case Glyph::A: {
      const float r = 15.0f * u;
      const ImVec2 c(left_mid.x + r, cy);
      dl->AddCircleFilled(c, r, tok::ok(alpha), 32);
      letter("A", c, 17.0f, tok::void_(alpha), f.b700);
      return 2.0f * r;
    }
    case Glyph::B: {
      const float r = 13.0f * u;
      const ImVec2 c(left_mid.x + r, cy);
      dl->AddCircleFilled(c, r, tok::danger(alpha), 32);
      letter("B", c, 15.0f, tok::void_(alpha), f.b700);
      return 2.0f * r;
    }
    case Glyph::C: {
      const float r = 15.0f * u;
      const ImVec2 c(left_mid.x + r, cy);
      dl->AddCircleFilled(c, r, tok::signal(alpha), 32);
      letter("C", c, 17.0f, tok::void_(alpha), f.b700);
      return 2.0f * r;
    }
    case Glyph::X:
    case Glyph::Y: {
      // Kidney: a 30u square with three round corners and one tight one.
      const float s = 30.0f * u;
      const ImVec2 p0(left_mid.x, cy - s * 0.5f), p1(left_mid.x + s, cy + s * 0.5f);
      dl->AddRectFilled(p0, p1, tok::mist(alpha), 13.0f * u,
                        ImDrawFlags_RoundCornersTopLeft | ImDrawFlags_RoundCornersTopRight |
                            ImDrawFlags_RoundCornersBottomRight);
      dl->AddRectFilled(ImVec2(p0.x, p1.y - 6.0f * u), ImVec2(p0.x + 6.0f * u, p1.y), tok::mist(alpha), 0.0f);
      letter(g == Glyph::X ? "X" : "Y", ImVec2(left_mid.x + s * 0.5f, cy), 17.0f, tok::void_(alpha), f.b700);
      return s;
    }
    case Glyph::Z: {
      const float w = 36.0f * u, h = 26.0f * u;
      dl->AddRectFilled(ImVec2(left_mid.x, cy - h * 0.5f), ImVec2(left_mid.x + w, cy + h * 0.5f),
                        tok::blueprint(alpha), 4.0f * u);
      letter("Z", ImVec2(left_mid.x + w * 0.5f, cy), 16.0f, tok::paper(alpha), f.b700);
      return w;
    }
    case Glyph::L:
    case Glyph::R: {
      const float w = 32.0f * u, h = 26.0f * u;
      const ImU32 col = outline_override ? outline_override : tok::mist(alpha);
      const ImVec2 p0(left_mid.x + stroke * 0.5f, cy - h * 0.5f), p1(left_mid.x + w - stroke * 0.5f, cy + h * 0.5f);
      dl->AddRect(p0, p1, col, 6.0f * u,
                  ImDrawFlags_RoundCornersTopLeft | ImDrawFlags_RoundCornersTopRight, stroke);
      letter(g == Glyph::L ? "L" : "R", ImVec2(left_mid.x + w * 0.5f, cy), 16.0f, col, f.b700);
      return w;
    }
    case Glyph::Start:
    case Glyph::Key: {
      const char* s = (g == Glyph::Start) ? "START" : (text ? text : "");
      const Type t = capsule_caption(f, u);
      TextOpts o;
      o.tracking = t.tracking;
      const float tw = text_width(t.font, t.px, s, o);
      const float h = kCapsuleH * u, w = std::max(h, tw + 24.0f * u);
      const ImU32 col = outline_override ? outline_override : tok::mist(alpha);
      if (solid) {
        dl->AddRectFilled(ImVec2(left_mid.x, cy - h * 0.5f), ImVec2(left_mid.x + w, cy + h * 0.5f), solid, h * 0.5f);
      } else {
        dl->AddRect(ImVec2(left_mid.x + stroke * 0.5f, cy - h * 0.5f + stroke * 0.5f),
                    ImVec2(left_mid.x + w - stroke * 0.5f, cy + h * 0.5f - stroke * 0.5f), col, h * 0.5f, 0, stroke);
      }
      const float cap = cap_height(t.font, t.px);
      draw_text(dl, t, ImVec2(std::round(left_mid.x + (w - tw) * 0.5f), std::round(cy + cap * 0.5f)), col, s, o);
      return w;
    }
    case Glyph::Stick:
    case Glyph::StickLR: {
      // The control stick: a 30u gate ring, the 12u cap, and two 7u marks for the directions.
      const float r = 15.0f * u;
      const ImVec2 c(left_mid.x + r, cy);
      const ImU32 col = outline_override ? outline_override : tok::mist(alpha);
      dl->AddCircle(c, r - stroke * 0.5f, col, 32, stroke);
      dl->AddCircleFilled(c, 6.0f * u, col, 24);
      const float m = 4.0f * u, tip = r - 3.5f * u, base = tip - 4.5f * u;
      for (int k = 0; k < 2; ++k) {
        const float sgn = k ? 1.0f : -1.0f;
        ImVec2 p[3];
        if (g == Glyph::Stick) {
          p[0] = ImVec2(c.x, c.y + sgn * tip);
          p[1] = ImVec2(c.x - m, c.y + sgn * base);
          p[2] = ImVec2(c.x + m, c.y + sgn * base);
        } else {
          p[0] = ImVec2(c.x + sgn * tip, c.y);
          p[1] = ImVec2(c.x + sgn * base, c.y - m);
          p[2] = ImVec2(c.x + sgn * base, c.y + m);
        }
        dl->AddTriangleFilled(p[0], p[1], p[2], col);
      }
      return 2.0f * r;
    }
  }
  return 0.0f;
}

// Width of a glyph as draw_glyph() would draw it.
inline float glyph_width(const Fonts& f, Glyph g, float u, const char* text = nullptr) {
  switch (g) {
    case Glyph::A: case Glyph::C: case Glyph::X: case Glyph::Y: case Glyph::Stick: case Glyph::StickLR: return 30.0f * u;
    case Glyph::B: return 26.0f * u;
    case Glyph::Z: return 36.0f * u;
    case Glyph::L: case Glyph::R: return 32.0f * u;
    case Glyph::Start: case Glyph::Key: {
      const char* s = (g == Glyph::Start) ? "START" : (text ? text : "");
      const Type t = capsule_caption(f, u);
      TextOpts o;
      o.tracking = t.tracking;
      return std::max(kCapsuleH * u, text_width(t.font, t.px, s, o) + 24.0f * u);
    }
  }
  return 0.0f;
}

// Port chip: a slanted port-colour blade with the port label (P1..P4, CPU) in BC 800, void.
// `left_bottom` is the chip's bottom-left; returns its width.
inline float draw_chip(ImDrawList* dl, const Fonts& f, const char* label, ImVec2 left_bottom, float u, ImU32 fill,
                       ImU32 text_col, float height_u = 28.0f, float size_u = 20.0f, const Affine& m = Affine{}) {
  Type t = role(f, Role::Title, u, size_u);
  t.font = pick_font(f.bc800);
  t.tracking = 0.04f * t.em;
  TextOpts o;
  const float tw = text_width(t.font, t.px, label, o);
  const float pad = 12.0f * u * (size_u / 20.0f);
  const float h = height_u * u, w = tw + 2.0f * pad;
  const ImVec2 p0(left_bottom.x, left_bottom.y - h), p1(left_bottom.x + w, left_bottom.y);
  blade(dl, p0, p1, fill, p1.y, m);
  const float cap = cap_height(t.font, t.px);
  const float base = std::round(p1.y - (h - cap) * 0.5f);
  draw_text(dl, t, ImVec2(p0.x + pad, base), text_col, label, o, m.after(Affine::shear_about(p1.y)), nullptr, true, false);
  return w;
}

inline const char* port_label(int port, bool is_cpu) {
  static const char* kLabels[4] = {"P1", "P2", "P3", "P4"};
  if (is_cpu) return "CPU";
  return (port >= 0 && port < 4) ? kLabels[port] : "P?";
}

#include "tables.inl"

}  // namespace gx::redesigned::theme

#include "motion.h"
#include "ink.inl"
