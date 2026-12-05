// Start screen C4a, "Blade cut" (title round 4, C4a, with C4b's cut as its change): a fighter in
// colour seen through three slanted blades whose widths come from the fighter's own picture (its
// alpha: the opaque box and the head's ends), so a cut never crosses the head and no blade is empty.
// The change is C4b's blade cut: a paper line with a signal underline slashes through the fighter
// (50 ms), the two halves hold 14u apart (hit-stop, 50 ms), then leave along the line (200 ms, exit)
// while the next fighter, a void shape for its first four frames, stands in the blades as they move
// to its widths. START: the gaps open from 16u to 30u while the fighter is a void shape.
// Original clean-room code.
// SPDX-License-Identifier: GPL-2.0-or-later
// Included by menus.inl inside namespace gx::redesigned::menus.

namespace title::c4a {

inline LockupSpec lockup(bool narrow) { return lockup_left(narrow); }

struct Layout {
  float fx = 0, h = 640, floor_y = 0;
  float tops[3] = {0, 0, 0};
  float name_x = 0, name_top = 0, name_px = 124;
};
inline Layout layout(const Frame& f) {
  Layout l;
  l.fx = f.X(1420.0f, 1060.0f);
  l.h = f.narrow ? 580.0f : 640.0f;
  l.floor_y = f.Y(kFloor);
  l.tops[0] = f.Y(150.0f);
  l.tops[1] = f.Y(-60.0f);
  l.tops[2] = f.Y(90.0f);
  // The name stands under the lockup, on its slant, clear of the blades (owner review: over the
  // blades it covered the fighter): its left edge follows the word's, its width stops 48u short of
  // the left blade (art() fits it, stepping the size down when a wide fighter leaves less room).
  const LockupSpec L = lockup_left(f.narrow);
  l.name_top = f.Y(f.narrow ? 598.0f : 640.0f);
  l.name_px = f.narrow ? 92.0f : 116.0f;
  l.name_x = f.g.ux(L.x) + f.T(l.name_top + l.name_px * 0.5f * f.u) - f.T(f.Y(L.baseline));
  return l;
}

// The blades' four edges (at y 540) for one fighter: the middle blade is the head's width + 28u (at
// least 176u, at most 74% of the body), centred on the head at the head's height; the side blades
// take the rest of the body + 12u (at least 112u each).
struct Edges { float e[4] = {0, 0, 0, 0}; };
inline Edges fit_edges(const Frame& f, const Figure& fg) {
  const float u = f.u;
  const float left = fg.box_a.x, right = fg.box_b.x, top = fg.box_a.y, floor_y = fg.box_b.y;
  const float bw = right - left;
  const float mw = std::min(std::max(176.0f * u, fg.head1 - fg.head0 + 28.0f * u), std::max(176.0f * u, 0.74f * bw));
  const float m0 = (fg.head0 + fg.head1) * 0.5f - f.T(fg.head_y) - mw * 0.5f, m1 = m0 + mw;
  Edges E;
  E.e[0] = std::min(left - 12.0f * u - f.T(top), m0 - 112.0f * u);
  E.e[1] = m0;
  E.e[2] = m1;
  E.e[3] = std::max(right + 12.0f * u - f.T(floor_y), m1 + 112.0f * u);
  return E;
}
inline Edges lerp_edges(const Edges& a, const Edges& b, float t) {
  Edges r;
  for (int i = 0; i < 4; ++i) r.e[i] = a.e[i] + (b.e[i] - a.e[i]) * t;
  return r;
}

// One blade's slice of a fighter: the picture moved `dx` (the side slices sit 16u outwards) and `off`
// (a half leaving along the cut), clipped to the blade (moved with it) and to `extra` planes.
inline void slice(const Frame& f, ImTextureData* tex, const Figure& fg, float dx, ImVec2 off, float xa, float xb, float yt,
                  float floor_y, ImU32 tint, bool shadow, const Plane* extra = nullptr, int n_extra = 0) {
  if (!tex || xb <= xa) return;
  const float sx = off.x + off.y * theme::kTanSlant;   // a slanted edge moved by off, at y 540
  Plane pl[6];
  slant_planes(f, xa + sx, xb + sx, yt + off.y, floor_y + off.y, pl);
  int n = 4;
  for (int i = 0; i < n_extra && n < 6; ++i) pl[n++] = extra[i];
  theme::ClipScope sc(pl, (size_t)n);
  const ImVec2 o(dx + off.x, off.y);
  if (shadow) {
    const float s = 12.0f * f.u;
    image(f.dl, tex, ImVec2(fg.a.x + o.x + s, fg.a.y + o.y + s), ImVec2(fg.b.x + o.x + s, fg.b.y + o.y + s),
          tok::void_(tok::kHardShadow * theme::alpha_of(tint)));
  }
  image(f.dl, tex, ImVec2(fg.a.x + o.x, fg.a.y + o.y), ImVec2(fg.b.x + o.x, fg.b.y + o.y), tint);
}

inline ImU32 white(float a) { return IM_COL32(255, 255, 255, (int)(255.0f * mo::clamp01(a))); }

inline void art(Frame& f) {
  TitleVisit& v = *f.visit;
  const Layout l = layout(f);
  const float u = f.u;
  if (f.live) step_changes(v, f.age, [&](int i) { return i < 3 && still(v.fighter[i], false) != nullptr; });
  const int cur = v.fighter[v.shown], old = v.fighter[v.prev];
  ImTextureData* tex = still(cur, true);
  if (!tex) return;
  ImTextureData* tex_old = (v.prev != v.shown) ? still(old, true) : nullptr;
  const Figure fg = figure_at(f, tex, l.fx, l.h, l.floor_y);
  const Edges E1 = fit_edges(f, fg);
  Figure fg_old{};
  Edges E0 = E1;
  if (tex_old) {
    fg_old = figure_at(f, tex_old, l.fx, l.h, l.floor_y);
    E0 = fit_edges(f, fg_old);
  }
  // The change: st seconds into it (Full: the cut; Reduced: an 80 ms cross-fade).
  const bool changing = tex_old != nullptr;
  const float st = changing ? f.age - v.change_at : 10.0f;
  float k1 = 1.0f;   // the blades' move to the new widths
  if (changing && mo::full()) k1 = mo::snap(mo::clamp01((st - 0.10f) / mo::kBase));
  const Edges E = (changing && mo::full()) ? lerp_edges(E0, E1, k1) : E1;
  // START: the gaps open 16u to 30u (punch over fast) and the fighter is a void shape for the hold.
  float gap = 16.0f * u;
  if (f.pressed && mo::full()) gap += 14.0f * u * mo::punch(mo::clamp01(f.exit / mo::kFast));
  const float dxs[3] = {-gap, 0.0f, gap};
  const bool void_shape = f.pressed && (f.hold || !mo::full());
  const ImU32 tint_now = void_shape ? tok::void_(0.94f * f.alpha) : white(f.alpha);

  for (int i = 0; i < 3; ++i) {
    const float k0 = f.in_snap(0.04f + 0.04f * i, mo::kBase);
    const float xa = E.e[i] + dxs[i], xb = E.e[i + 1] + dxs[i], yt = l.tops[i];
    const float xe = xa + (xb - xa) * k0;
    if (k0 <= 0.0f) continue;
    field(f, xa, xe, yt, l.floor_y, i != 1, f.alpha);
    const float a_fade = (changing && mo::reduced()) ? mo::clamp01(st / mo::kReducedFade) : 1.0f;
    // The new (or only) fighter: a void shape for its first four frames after the cut.
    ImU32 tint = tint_now;
    if (changing && mo::full() && st >= 0.10f && st < 0.165f) tint = tok::void_(0.94f * f.alpha);
    if (changing && mo::reduced()) tint = theme::mul_alpha(tint, a_fade);
    const bool new_in = !changing || !mo::full() || st >= 0.10f;
    if (new_in) slice(f, tex, fg, dxs[i], ImVec2(0, 0), xa, xe, yt, l.floor_y, tint, true);
    if (changing && mo::reduced() && a_fade < 1.0f) {
      slice(f, tex_old, fg_old, dxs[i], ImVec2(0, 0), xa, xe, yt, l.floor_y, white((1.0f - a_fade) * f.alpha), true);
    }
  }

  // The cut (Full): the old fighter, as it stood in its blades, splits along a 22-degree line through
  // its middle and the halves leave along it, clipped by the blades' outer edges.
  if (changing && mo::full() && st < 0.30f) {
    const float ang = 22.0f * 3.14159265f / 180.0f;
    const ImVec2 dir(std::cos(ang), -std::sin(ang));
    const ImVec2 p(l.fx, l.floor_y - 0.5f * l.h * u);
    const float d = st < 0.05f ? 0.0f : 14.0f * u + 760.0f * u * mo::exit(mo::clamp01((st - 0.10f) / 0.20f));
    const Plane outer[2] = {theme::keep_right_of_slant(E.e[0] - 26.0f * u, f.mid()),
                            theme::keep_left_of_slant(E.e[3] + 26.0f * u, f.mid())};
    theme::ClipScope oc(outer, 2);
    for (int half = 0; half < 2; ++half) {
      const float sgn = half == 0 ? 1.0f : -1.0f;
      const ImVec2 off(d * sgn * dir.x, d * sgn * dir.y);
      // Keeps the side of the cut (moved with the half) this half is on: up-right (0) or down-left (1).
      const float na = -std::sin(ang), nb = -std::cos(ang);
      Plane hp{na, nb, -(na * (p.x + off.x) + nb * (p.y + off.y))};
      if (half == 1) hp = theme::flip(hp);
      for (int i = 0; i < 3; ++i) {
        slice(f, tex_old, fg_old, (i == 0 ? -16.0f : i == 2 ? 16.0f : 0.0f) * u, off, E0.e[i] + (i == 0 ? -16.0f : i == 2 ? 16.0f : 0.0f) * u,
              E0.e[i + 1] + (i == 0 ? -16.0f : i == 2 ? 16.0f : 0.0f) * u, l.tops[i], l.floor_y, white(f.alpha), true, &hp, 1);
      }
    }
  }
  if (changing && mo::full() && st < 0.20f) {   // the slash: paper 10u, a 5u signal line under it
    const float ang = 22.0f * 3.14159265f / 180.0f;
    const ImVec2 dir(std::cos(ang), -std::sin(ang)), nrm(std::sin(ang), std::cos(ang));
    const ImVec2 p(l.fx, l.floor_y - 0.5f * l.h * u);
    const float L0 = 380.0f * u;
    const float ta = mo::snap(mo::clamp01((st - 0.10f) / 0.10f)), hb = mo::snap(mo::clamp01(st / 0.05f));
    const float s0 = -L0 + 2.0f * L0 * ta, s1 = -L0 + 2.0f * L0 * hb;
    if (s1 - s0 > 1.0f) {
      const ImVec2 a0(p.x + dir.x * s0, p.y + dir.y * s0), a1(p.x + dir.x * s1, p.y + dir.y * s1);
      const float o = 7.5f * u;
      draw_line_clipped(f.dl, ImVec2(a0.x + nrm.x * o, a0.y + nrm.y * o), ImVec2(a1.x + nrm.x * o, a1.y + nrm.y * o),
                        tok::signal(f.alpha), 5.0f * u);
      draw_line_clipped(f.dl, a0, a1, tok::paper(f.alpha), 10.0f * u);
    }
  }

  // The name: "NN / 26 · SERIES" over the fighter's name. The new name wipes in with the new fighter.
  const float na = f.in(0.24f, mo::kMicro) * f.alpha;
  const bool new_name = !changing || !mo::full() || st >= 0.10f;
  const int who = new_name ? cur : old;
  float wipe = 1.0f;
  if (changing && mo::full() && new_name) wipe = mo::snap(mo::clamp01((st - 0.10f) / (mo::kBase + 0.08f)));
  char hi[8], line[48];
  std::snprintf(hi, sizeof hi, "%02d", css_slot(who) + 1);
  std::snprintf(line, sizeof line, " / 26  \xC2\xB7  %s", theme::fighter_info(who).series_name);
  // Room: to 48u left of the left blade's edge at the name's foot (the nearer of the old and new
  // fighter's blades, with the START gap at its widest).
  const float foot = l.name_top + (l.name_px + 40.0f) * u;
  const float blade_x = std::min(E0.e[0], E1.e[0]) - 30.0f * u + f.T(foot);
  const float max_w = std::max(160.0f * u, std::min(blade_x - 48.0f * u, f.g.safe_x1 - f.g.menu_margin) - l.name_x);
  name_block(f, l.name_x, l.name_top, l.name_px, line, f.pressed ? tok::signal() : tok::paper(), hi,
             theme::fighter_info(who).upper_name, tok::paper(), na, wipe, false, max_w);
}

inline bool ready(TitleVisit& v) { return still(v.fighter[0], false) != nullptr; }
inline void warm(const TitleVisit& v) {
  for (int i = 0; i < 2; ++i) {
    if (ImTextureData* t = still(v.fighter[i], false)) (void)fit_of(t);
  }
}

inline const ScreenDef& def() {
  static const ScreenDef d = [] {
    ScreenDef s;
    s.id = Screen::C4a;
    s.lockup = &lockup;
    s.art = &art;
    s.ready = &ready;
    s.warm = &warm;
    return s;
  }();
  return d;
}

}  // namespace title::c4a
