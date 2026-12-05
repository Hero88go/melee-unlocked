// Start screen D, "Roster wall" (title round 4, D): all 26 faces stand dim in one slanted wall in the
// character select's order (Dr. Mario first, two empty corners in the last row); a signal cursor cuts
// from face to face on the idle clock (1.0 s, then every 1.2 s: two per beat), the new face paper for
// 80 ms, its name wiping in. The busts are 384 x 384, sharp at every size. START: the cursor's frame is
// paper and its face grows to 1.26 while the others go darker for the hold. Original clean-room code.
// SPDX-License-Identifier: GPL-2.0-or-later
// Included by menus.inl inside namespace gx::redesigned::menus.

namespace title::d {

inline LockupSpec lockup(bool narrow) { return lockup_left(narrow); }

struct Layout {
  float s = 128, p = 136;   // tile size and pitch (u)
  float x0 = 900, y0 = 92;  // the wall's origin (u)
  int cols = 7;
  float name_x = 884, name_top = 644, name_px = 100;
};
inline Layout layout(const Frame& f) {
  Layout l;
  if (f.narrow) {   // 4:3: six columns of 104u tiles (round 4, computed)
    l.s = 104; l.p = 112; l.x0 = 676; l.y0 = 96; l.cols = 6;   // 676: the top row's last tile clears the picture edge
    l.name_x = 690; l.name_top = 668; l.name_px = 80;
  }
  return l;
}
// Tile i (character select order): its top-left (screen) and centre height.
inline void tile_at(const Frame& f, const Layout& l, int i, float* x, float* y, float* yc, int* row = nullptr, int* col = nullptr) {
  const int full_rows = 26 / l.cols;              // 3 rows of 7 (4 of 6 on 4:3), then the rest centred
  const int in_full = full_rows * l.cols;
  int r, c;
  if (i < in_full) { r = i / l.cols; c = i % l.cols; }
  else {
    r = full_rows;
    const int left = 26 - in_full;
    c = i - in_full + (l.cols - left) / 2;
  }
  *y = f.Y(l.y0 + r * l.p);
  *yc = *y + l.s * 0.5f * f.u;
  *x = f.g.ux(l.x0 + c * l.p) + f.T(*yc);
  if (row) *row = r;
  if (col) *col = c;
}

// The cursor's place in this visit's tile list at `age`. Full: 1.0 s, then every 1.2 s. Reduced: every
// 4.8 s, no flash. Off: it does not move.
inline int cursor_step(float age) {
  if (mo::off() || age < kClockFirst) return 0;
  const float period = mo::full() ? 1.2f : kChangePeriod;
  return 1 + (int)((age - kClockFirst) / period);
}
inline float since_step(float age) {
  if (!mo::full() || age < kClockFirst) return 9.0f;
  return std::fmod(age - kClockFirst, 1.2f);
}

inline void draw_tile(const Frame& f, const Layout& l, ImTextureData* tex, float x, float y, float yc, float scale, float k,
                      ImU32 tint, bool frame_on, ImU32 frame_col, bool flash) {
  const float u = f.u;
  const float s = l.s * u;
  const float cx = x + s * 0.5f, hs = s * 0.5f * scale;
  const float tx0 = cx - hs, tx1 = cx + hs, ty0 = yc - hs, ty1 = yc + hs;
  const Plane wipe = theme::keep_left_of_slant(tx0 + (tx1 - tx0 + 4.0f * u) * k, yc);
  theme::ClipScope ws(&wipe, k < 1.0f ? 1 : 0);
  if (frame_on) {   // the cursor: a 6u frame and a hard (12, 12) shadow
    const float r = 6.0f * u;
    theme::blade(f.dl, ImVec2(tx0 - r + 12.0f * u, ty0 - r + 12.0f * u), ImVec2(tx1 + r + 12.0f * u, ty1 + r + 12.0f * u),
                 tok::void_(tok::kHardShadow * f.alpha), yc + 12.0f * u);
    theme::blade(f.dl, ImVec2(tx0 - r, ty0 - r), ImVec2(tx1 + r, ty1 + r), theme::mul_alpha(frame_col, f.alpha), yc);
  }
  Plane pl[4] = {theme::keep_right_of_slant(tx0, yc), theme::keep_left_of_slant(tx1, yc), theme::keep_below(ty0),
                 theme::keep_above(ty1)};
  theme::ClipScope ts(pl, 4);
  theme::blade(f.dl, ImVec2(tx0, ty0), ImVec2(tx1, ty1), tok::ink700(f.alpha), yc);
  // The bust, upright inside the slanted tile, a little larger than it (as the select's tiles).
  const float pad = 14.0f * u * scale, ext = (l.s + 28.0f) * u * scale;
  image(f.dl, tex, ImVec2(tx0 - pad, ty0 - 2.0f * u * scale), ImVec2(tx0 - pad + ext, ty0 - 2.0f * u * scale + ext), tint);
  if (flash) theme::blade(f.dl, ImVec2(tx0, ty0), ImVec2(tx1, ty1), tok::paper(f.alpha), yc);
}

inline void art(Frame& f) {
  const TitleVisit& v = *f.visit;
  const Layout l = layout(f);
  const int step = cursor_step(f.age);
  const int sel = v.tile[step % 8];
  const float since = since_step(f.age);
  const float a = f.alpha;
  const auto tint_of = [&](float r, float g, float b) {
    return IM_COL32((int)(255 * r), (int)(255 * g), (int)(255 * b), (int)(255 * mo::clamp01(a)));
  };
  const ImU32 dim = (f.pressed && f.hold) ? tint_of(0.16f, 0.18f, 0.36f) : tint_of(0.40f, 0.44f, 0.86f);
  float x = 0, y = 0, yc = 0;
  for (int i = 0; i < 26; ++i) {
    if (i == sel) continue;
    int r = 0, c = 0;
    tile_at(f, l, i, &x, &y, &yc, &r, &c);
    const float k = f.in_snap(0.04f + mo::kStaggerStep * c + 0.012f * r, mo::kBase);
    if (k <= 0.0f) continue;
    draw_tile(f, l, bust(kCssOrder[i], true), x, y, yc, 1.0f, k, dim, false, 0, false);
  }
  // The cursor's tile, over the others.
  tile_at(f, l, sel, &x, &y, &yc);
  const float k = f.in_snap(0.04f + mo::kStaggerStep * 3, mo::kBase);
  float sc = 1.16f;
  if (f.pressed && mo::full()) sc += 0.10f * mo::punch(mo::clamp01(f.exit / mo::kFast));
  const bool flash = f.live && since < mo::kMicro && f.age > 0.3f;
  const float cur_a = f.in(0.26f, mo::kMicro);
  draw_tile(f, l, bust(kCssOrder[sel], true), x, y, yc, sc, k, tint_of(1, 1, 1), cur_a > 0.5f,
            f.pressed ? tok::paper() : tok::signal(), flash);

  // The name: "NN / 26 · SERIES" over the fighter's name; it wipes in on each hop (fast, snap).
  const int who = kCssOrder[sel];
  char hi[8], line[48];
  std::snprintf(hi, sizeof hi, "%02d", sel + 1);
  std::snprintf(line, sizeof line, " / 26  \xC2\xB7  %s", theme::fighter_info(who).series_name);
  const float wipe = (f.live && since < 9.0f) ? mo::snap(mo::clamp01(since / mo::kFast)) : 1.0f;
  const float nx = f.g.ux(l.name_x);
  name_block(f, nx, f.Y(l.name_top), l.name_px, line, f.pressed ? tok::signal() : tok::paper(), hi,
             theme::fighter_info(who).upper_name, tok::paper(), f.in(0.26f, mo::kMicro) * a, wipe, false,
             f.g.safe_x1 - f.g.menu_margin - nx);
}

// All 26 busts must be in: a wall with a hole or a disc thumbnail is not shown.
inline bool ready(TitleVisit&) {
  for (int ck = 0; ck < 26; ++ck) if (!bust(ck, false)) return false;
  return true;
}
inline void warm(const TitleVisit&) {
  for (int ck = 0; ck < 26; ++ck) (void)bust(ck, false);
}

inline const ScreenDef& def() {
  static const ScreenDef d = [] {
    ScreenDef s;
    s.id = Screen::D;
    s.lockup = &lockup;
    s.art = &art;
    s.ready = &ready;
    s.warm = &warm;
    return s;
  }();
  return d;
}

}  // namespace title::d
