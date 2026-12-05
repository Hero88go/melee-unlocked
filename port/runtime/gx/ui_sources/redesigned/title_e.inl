// Start screen E, "Now on stage" (title round 4, E): a tournament stage fills the picture down to the
// band (tinted toward blueprint and darkened), the lockup stands on a dark blade at the left, and the
// stage's name stands at the right over "NOW ON STAGE · STARTER STAGE". The stage is pushed in from
// 1.00 to 1.05 over the visit (Full); at 2.2 s the next stage wipes over it behind a paper edge.
// START: the name turns signal for the hold. The stage is the engine's own render of the stage file at
// 1920 x 1080 (the disc asset bank's stage job at the window's size), made once and kept in the disk
// cache; until it exists the screen is not in the random pool. Original clean-room code.
// SPDX-License-Identifier: GPL-2.0-or-later
// Included by menus.inl inside namespace gx::redesigned::menus.

namespace title::e {

inline LockupSpec lockup(bool narrow) { return lockup_left(narrow); }

inline float panel_x(const Frame& f) { return f.X(836.0f, 660.0f); }

// One stage in the picture right of the panel (from the panel's edge at the floor, where it is
// furthest left, to the picture's right edge; top to floor), cover-cropped about the render's centre
// so the whole stage stands in the part that shows, tinted (0.62, 0.68, 1.0) and pushed in by `push`.
inline void draw_stage(const Frame& f, ImTextureData* tex, float push, float a) {
  if (!tex || tex->Width <= 0 || tex->Height <= 0 || a <= 0.001f) return;
  const float floor_y = f.Y(kFloor);
  const ImVec2 p0(std::max(f.pic_min.x, panel_x(f) + f.T(floor_y)), f.pic_min.y), p1(f.pic_max.x, floor_y);
  const float rw = p1.x - p0.x, rh = p1.y - p0.y;
  if (rw <= 1.0f || rh <= 1.0f) return;
  const float ta = (float)tex->Width / (float)tex->Height, ra = rw / rh;
  ImVec2 uv0(0, 0), uv1(1, 1);
  if (ta > ra) {
    const float keep = ra / ta;
    uv0.x = (1.0f - keep) * 0.5f; uv1.x = uv0.x + keep;
  } else {
    const float keep = ta / ra;
    uv0.y = (1.0f - keep) * 0.55f; uv1.y = uv0.y + keep;
  }
  const ImVec2 fo(0.5f, 0.5f);   // the render's centre: the stage's own
  uv0 = ImVec2(fo.x + (uv0.x - fo.x) / push, fo.y + (uv0.y - fo.y) / push);
  uv1 = ImVec2(fo.x + (uv1.x - fo.x) / push, fo.y + (uv1.y - fo.y) / push);
  image(f.dl, tex, p0, p1, IM_COL32(158, 173, 255, (int)(255.0f * mo::clamp01(a))), uv0, uv1);
}

// The background (live only; on START the void blade covers it): the stage, its change, the darkening.
inline void background(Frame& f) {
  TitleVisit& v = *f.visit;
  const float u = f.u;
  step_changes(v, f.age, [&](int i) { return i < 3 && stage_art(v.stage[i], false) != nullptr; });
  ImTextureData* tex = stage_art(v.stage[v.shown], true);
  ImTextureData* tex_old = v.prev != v.shown ? stage_art(v.stage[v.prev], true) : nullptr;
  const float push = mo::full() ? 1.0f + 0.05f * std::min(f.age, 10.0f) / 10.0f : 1.0f;
  const float floor_y = f.Y(kFloor);
  const Plane fp = theme::keep_above(floor_y);
  theme::ClipScope fs(&fp, 1);
  float k = 1.0f;
  if (tex_old) k = change_k(f, mo::kSlow);
  if (tex_old && k < 1.0f && mo::full()) {
    const float w = (f.pic_min.x - 260.0f * u) + (f.pic_max.x + 560.0f * u - f.pic_min.x) * mo::snap(k);
    {
      const Plane r = theme::keep_right_of_slant(w, f.mid());
      theme::ClipScope rs(&r, 1);
      draw_stage(f, tex_old, push, f.alpha);
    }
    {
      const Plane l = theme::keep_left_of_slant(w, f.mid());
      theme::ClipScope ls(&l, 1);
      draw_stage(f, tex, push, f.alpha);
    }
    theme::blade(f.dl, ImVec2(w - 5.0f * u, f.pic_min.y), ImVec2(w + 5.0f * u, floor_y), tok::paper(f.alpha), f.mid());
  } else {
    if (tex_old && k < 1.0f) draw_stage(f, tex_old, push, f.alpha);
    draw_stage(f, tex, push, (tex_old && k < 1.0f) ? f.alpha * k : f.alpha);
  }
  rect(f.dl, f.pic_min, ImVec2(f.pic_max.x, floor_y), tok::ink900(0.22f));
}

// Below the floor the picture is ink-900 (the band sits on it).
inline void below_floor(Frame& f) {
  rect(f.dl, ImVec2(f.pic_min.x, f.Y(kFloor)), f.pic_max, tok::ink900());
}

inline void background_all(Frame& f) {
  background(f);
  below_floor(f);
}

// The dark blade the lockup stands on (ink-900 86%, a 10u blueprint edge, halftone at its top), and
// the stage's name at the right.
inline void art(Frame& f) {
  const TitleVisit& v = *f.visit;
  const float u = f.u;
  const float floor_y = f.Y(kFloor), top = f.Y(-60.0f);
  const float px = panel_x(f), x_left = f.pic_min.x - 400.0f * u;
  const float kp = f.in_snap(0.0f, mo::kSlow);
  if (kp > 0.0f) {
    const Plane wipe = theme::keep_left_of_slant(f.g.ux(-300.0f) + (1400.0f * u) * kp, f.mid());
    theme::ClipScope ws(&wipe, kp < 1.0f ? 1 : 0);
    slant_quad(f, x_left, px + 10.0f * u, top, floor_y, tok::blueprint(f.alpha));
    slant_quad(f, x_left, px, top, floor_y, tok::ink900(0.86f * f.alpha));
    Plane pl[4];
    slant_planes(f, x_left, px, top, floor_y, pl);
    theme::ClipScope hs(pl, 4);
    theme::halftone(f.dl, ImVec2(f.pic_min.x, f.pic_min.y), ImVec2(px + f.T(top), f.pic_min.y + 420.0f * u), u, 0.5f * f.alpha, true);
  }
  // The name, right-aligned at the margin.
  const bool changed = v.prev != v.shown;
  const float st = changed ? f.age - v.change_at : 10.0f;
  const bool new_name = !changed || !mo::full() || st >= 0.06f;
  const int icon = v.stage[new_name ? v.shown : v.prev];
  float wipe = f.in_snap(0.20f, mo::kBase);
  if (changed && mo::full() && new_name) wipe = mo::snap(mo::clamp01((st - 0.06f) / (mo::kBase + 0.08f)));
  char line[64];
  std::snprintf(line, sizeof line, "NOW ON STAGE  \xC2\xB7  %s", stage_tag(icon));
  const float rx = f.g.safe_x1 - f.g.menu_margin;
  name_block(f, rx, f.Y(626.0f), f.narrow ? 96.0f : 124.0f, line, tok::paper(), nullptr,
             theme::stage_info_by_icon(icon).name, f.pressed ? tok::signal() : tok::paper(),
             f.in(0.26f, mo::kMicro) * f.alpha, wipe, true, rx - (px + 120.0f * u), tok::ink900(0.92f));
}

inline bool ready(TitleVisit& v) { return stage_art(v.stage[0], false) != nullptr; }
inline void warm(const TitleVisit& v) {
  for (int i = 0; i < 2; ++i) (void)stage_art(v.stage[i], false);
}

inline const ScreenDef& def() {
  static const ScreenDef d = [] {
    ScreenDef s;
    s.id = Screen::E;
    s.lockup = &lockup;
    s.background = &background_all;
    s.art = &art;
    s.ready = &ready;
    s.warm = &warm;
    return s;
  }();
  return d;
}

}  // namespace title::e
