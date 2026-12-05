// Start screen C5a, "Challenger" (title round 4, C5a): a giant void silhouette stands on a blueprint
// field at the right, off the wordmark. On the idle clock's beat (A's tempo) a slanted band of light
// crosses it and shows the fighter's colours inside the band; the caption is Melee's own "A new foe
// has appeared!". START names the fighter: the silhouette is in colour and the caption reads its
// number, series and name for the hold, then the shared wipe. Mr. Game & Watch is not in its pool (he
// is a silhouette already). Original clean-room code.
// SPDX-License-Identifier: GPL-2.0-or-later
// Included by menus.inl inside namespace gx::redesigned::menus.

namespace title::c5a {

inline LockupSpec lockup(bool narrow) { return lockup_left(narrow); }

struct Layout {
  float cx = 0, fw = 0, h = 832, floor_y = 0, top = 0;
  float cap_x = 0, cap_top = 0, cap_px = 124;
};
inline Layout layout(const Frame& f) {
  Layout l;
  l.cx = f.X(1440.0f, 1060.0f);
  l.fw = (f.narrow ? 560.0f : 740.0f) * f.u;
  l.h = f.narrow ? 720.0f : 832.0f;
  l.floor_y = f.Y(kFloor);
  l.top = f.Y(-60.0f);
  l.cap_x = f.X(968.0f, 700.0f);
  l.cap_top = f.Y(f.narrow ? 650.0f : 640.0f);
  l.cap_px = f.narrow ? 96.0f : 124.0f;
  return l;
}

inline ImU32 white(float a) { return IM_COL32(255, 255, 255, (int)(255.0f * mo::clamp01(a))); }

// One fighter: its void shape, and its colours where `lit` planes allow (the light pass, or START).
inline void challenger(const Frame& f, const Layout& l, ImTextureData* tex, float a, bool colour) {
  const Figure fg = figure_at(f, tex, l.cx, l.h, l.floor_y);
  image(f.dl, tex, fg.a, fg.b, colour ? white(a) : tok::void_(0.94f * a));
}

inline void art(Frame& f) {
  TitleVisit& v = *f.visit;
  const Layout l = layout(f);
  const float u = f.u;
  if (f.live) step_changes(v, f.age, [&](int i) { return i < 3 && still(v.fighter[i], false) != nullptr; });
  ImTextureData* tex = still(v.fighter[v.shown], true);
  if (!tex) return;
  ImTextureData* tex_old = v.prev != v.shown ? still(v.fighter[v.prev], true) : nullptr;
  const float fr0 = l.cx - l.fw * 0.5f, fr1 = l.cx + l.fw * 0.5f;
  const float xa = fr0 - 150.0f * u, xb = fr1 + 190.0f * u;
  const float k0 = f.in_snap(0.04f, mo::kSlow);
  if (k0 <= 0.0f) return;
  const Plane enter = theme::keep_left_of_slant(xa + (xb - xa) * k0, f.mid());
  theme::ClipScope es(&enter, k0 < 1.0f ? 1 : 0);
  const Plane floor_p = theme::keep_above(l.floor_y);
  theme::ClipScope fs(&floor_p, 1);
  field(f, fr0, fr1, l.top, l.floor_y, false, f.alpha);
  const bool colour = f.pressed;
  // The change (Full: a wipe behind a 10u paper edge, base, snap; Reduced: an 80 ms cross-fade).
  float k1 = 1.0f;
  if (tex_old) k1 = change_k(f, mo::kBase);
  const float w1 = xa + (xb - xa) * (mo::full() ? mo::snap(k1) : 1.0f);
  if (tex_old && k1 < 1.0f) {
    if (mo::full()) {
      const Plane right = theme::keep_right_of_slant(w1, f.mid());
      theme::ClipScope rs(&right, 1);
      challenger(f, l, tex_old, f.alpha, colour);
    } else {
      challenger(f, l, tex_old, f.alpha * (1.0f - k1), colour);
    }
  }
  {
    const Plane left = theme::keep_left_of_slant(w1, f.mid());
    theme::ClipScope ls(&left, (tex_old && k1 < 1.0f && mo::full()) ? 1 : 0);
    challenger(f, l, tex, f.alpha * ((tex_old && !mo::full()) ? k1 : 1.0f), colour);
  }
  if (tex_old && k1 > 0.0f && k1 < 1.0f && mo::full())
    theme::blade(f.dl, ImVec2(w1 - 5.0f * u, l.top), ImVec2(w1 + 5.0f * u, l.floor_y), tok::paper(f.alpha), f.mid());
  // The light pass: on the beat, a 150u band crosses the field in 500 ms (swift); inside it the fighter
  // is in colour, its edges two 4u paper lines.
  const float b = beat(f);
  if (f.live && !colour && b >= 0.0f && b < 0.5f) {
    const float bw = 150.0f * u;
    const float gx = (fr0 - bw - 20.0f * u) + (fr1 + 20.0f * u - (fr0 - bw - 20.0f * u)) * mo::swift(b / 0.5f);
    {
      const Plane band[2] = {theme::keep_right_of_slant(std::max(gx, fr0), f.mid()),
                             theme::keep_left_of_slant(std::min(gx + bw, fr1), f.mid())};
      theme::ClipScope bs(band, 2);
      challenger(f, l, tex, f.alpha, true);
    }
    const Plane inside[2] = {theme::keep_right_of_slant(fr0, f.mid()), theme::keep_left_of_slant(fr1, f.mid())};
    theme::ClipScope is(inside, 2);
    for (int e = 0; e < 2; ++e) {
      const float x = gx + e * bw;
      theme::blade(f.dl, ImVec2(x - 2.0f * u, l.top), ImVec2(x + 2.0f * u, l.floor_y), tok::paper(f.alpha), f.mid());
    }
  }
}

// The caption: "?? / 26 · A NEW FOE HAS APPEARED!" over CHALLENGER; START names the fighter.
inline void caption(Frame& f) {
  const Layout l = layout(f);
  const int who = f.visit->fighter[f.visit->shown];
  const float a = f.in(0.24f, mo::kMicro) * f.alpha;
  const float wipe = f.in_snap(0.20f, mo::kBase);
  char hi[8], line[64];
  const char* name = "CHALLENGER";
  if (f.pressed) {
    std::snprintf(hi, sizeof hi, "%02d", css_slot(who) + 1);
    std::snprintf(line, sizeof line, " / 26  \xC2\xB7  %s", theme::fighter_info(who).series_name);
    name = theme::fighter_info(who).upper_name;
  } else {
    std::snprintf(hi, sizeof hi, "??");
    std::snprintf(line, sizeof line, " / 26  \xC2\xB7  A NEW FOE HAS APPEARED!");
  }
  name_block(f, l.cap_x, l.cap_top, l.cap_px, line, f.pressed ? tok::signal() : tok::paper(), hi, name, tok::paper(), a,
             wipe, false, f.g.safe_x1 - f.g.menu_margin - l.cap_x);
}

inline void art_and_caption(Frame& f) {
  art(f);
  caption(f);
}

inline bool ready(TitleVisit& v) { return still(v.fighter[0], false) != nullptr; }
inline void warm(const TitleVisit& v) {
  for (int i = 0; i < 2; ++i) (void)still(v.fighter[i], false);
}

inline const ScreenDef& def() {
  static const ScreenDef d = [] {
    ScreenDef s;
    s.id = Screen::C5a;
    s.lockup = &lockup;
    s.art = &art_and_caption;
    s.ready = &ready;
    s.warm = &warm;
    return s;
  }();
  return d;
}

}  // namespace title::c5a
