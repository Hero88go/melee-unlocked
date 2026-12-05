// Start screen A, "Round 2" (title round 2 spec, with the round 3 audit fixes): one light, one
// direction. A centred 360u wordmark with a cut face (paper above a hard line, mist below) is revealed
// by one slanted wipe; streaks leave the tunnel's vanishing point; on the idle clock a light pass
// crosses the word (the tones swap inside it), then the plate. START: the face floods signal behind a
// paper edge and twelve shards leave the plate, inside the 80 ms hold. The echo outlines of the spec
// are not built (no cheap hollow-glyph path; the spec drops them in that case). Original clean-room code.
// SPDX-License-Identifier: GPL-2.0-or-later
// Included by menus.inl inside namespace gx::redesigned::menus.

namespace title::a {

inline LockupSpec lockup(bool narrow) {
  LockupSpec L = lockup_centre(narrow);
  L.word_px = narrow ? 300.0f : 360.0f;
  L.baseline = 580.0f;
  L.tag_x = narrow ? 110.0f : 138.0f;
  L.tag_top = 562.0f;
  L.tag_h = 64.0f;
  L.tag_px = 43.0f;
  L.s1 = 12.0f;
  L.s2 = 24.0f;
  return L;
}

// A fixed pseudo-random value in [0, 1) per (line, salt): the streaks' table without a table.
inline float hash01(int i, int salt) {
  uint32_t h = (uint32_t)i * 0x9E3779B1u + (uint32_t)salt * 0x85EBCA77u;
  h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
  return (float)(h & 0xFFFFFFu) / 16777216.0f;
}

// Streaks (round 2 spec 2.1): 18 lines, 2u, from the vanishing point (cx, y 470). None starts inside
// r = 430u, so none crosses the word's face; none is drawn below y 790, so none crosses the band, the
// plate or the hint (round 3 fix). Full only.
inline void background(Frame& f) {
  if (!f.live || !mo::full()) return;
  const float u = f.u;
  const ImVec2 V(f.g.cx, f.Y(470.0f));
  const float thick = f.g.stroke(2.0f);
  const Plane keep = theme::keep_above(f.Y(790.0f));
  theme::ClipScope sc(&keep, 1);
  for (int i = 0; i < 18; ++i) {
    const float ang = (i * 20.0f + 12.6f * hash01(i, 1)) * 3.14159265f / 180.0f;
    const float period = 1.3f + 1.1f * hash01(i, 2);
    const float phase = hash01(i, 3);
    float p = f.age / period + phase;
    p -= std::floor(p);
    const float r = (430.0f + 900.0f * p * p) * u, len = (60.0f + 320.0f * p * p) * u;
    float am = 1.0f;
    if (p < 0.20f) am = p / 0.20f;
    else if (p > 0.85f) am = (1.0f - p) / 0.15f;
    const ImU32 col = (i % 5 == 4) ? tok::paper(0.30f * am) : tok::blueprint(0.55f * am);
    const float dx = std::cos(ang), dy = std::sin(ang) * 0.82f;
    const ImVec2 p0(V.x + dx * r, V.y + dy * r), p1(V.x + dx * (r + len), V.y + dy * (r + len));
    draw_line_clipped(f.dl, p0, p1, col, thick);
  }
}

// The cut face and its light: the reveal wipe, the two tones, the light pass and the START flood.
inline void word(Frame& f, const LockupSpec& L) {
  const float a = f.alpha;
  if (a <= 0.001f) return;
  const WordBox wb = word_box(f, L);
  const float u = f.u;
  const bool entering = f.live && mo::full();
  const float k = entering ? mo::snap(mo::clamp01(f.age / mo::kSlow)) : 1.0f;
  const float slide = -28.0f * u * (1.0f - k);
  const float edge = wb.x0 - 140.0f * u + (wb.x1 + 150.0f * u - (wb.x0 - 140.0f * u)) * k;
  const float split = wb.base - 0.40f * wb.cap;
  const float cap_top = wb.base - wb.cap;
  // The shadows extrude from 200 ms (punch over fast); before that they sit under the face.
  const float e = entering ? (f.age < 0.200f ? 0.0f : mo::punch(mo::clamp01((f.age - 0.200f) / mo::kFast))) : 1.0f;
  const float s1 = L.s1 * u * e, s2 = L.s2 * u * e;
  if (k > 0.0f) {
    const Plane reveal = theme::keep_left_of_slant(edge, wb.base);
    theme::ClipScope sc(&reveal, k < 1.0f ? 1 : 0);
    for (int i = 0; i < 5; ++i) draw_letter(f, wb, i, slide + s2, s2, tok::void_(tok::kHardShadow * a));
    for (int i = 0; i < 5; ++i) draw_letter(f, wb, i, slide + s1, s1, tok::blueprint(a));
    // START: the face is signal above the split and signal-deep below it, flooding left to right
    // behind a 26u paper edge (snap over fast); Reduced: signal on the press frame.
    float flood = -1e9f;
    if (f.pressed) {
      const float fa = wb.x0 - 120.0f * u, fb = wb.x1 + 160.0f * u;
      flood = mo::full() ? fa + (fb - fa) * mo::snap(mo::clamp01(f.exit / mo::kFast)) : 1e9f;
    }
    for (int tone = 0; tone < 2; ++tone) {   // 0: above the split, 1: below
      const Plane side = tone == 0 ? theme::keep_above(split) : theme::keep_below(split);
      theme::ClipScope ss(&side, 1);
      const ImU32 base_col = tone == 0 ? tok::paper(a) : tok::mist(a);
      if (flood > -1e8f) {
        const Plane rest_p = theme::keep_right_of_slant(flood, wb.base);
        {
          theme::ClipScope r(&rest_p, 1);
          for (int i = 0; i < 5; ++i) draw_letter(f, wb, i, slide, 0.0f, base_col);
        }
        const Plane done_p = theme::flip(rest_p);
        theme::ClipScope d(&done_p, 1);
        for (int i = 0; i < 5; ++i) draw_letter(f, wb, i, slide, 0.0f, tone == 0 ? tok::signal(a) : tok::signal_deep(a));
      } else {
        for (int i = 0; i < 5; ++i) draw_letter(f, wb, i, slide, 0.0f, base_col);
      }
    }
    if (flood > -1e8f && flood < wb.x1 + 140.0f * u) {   // the flood's paper edge, inside the letters
      const Plane band[2] = {theme::keep_left_of_slant(flood, wb.base), theme::keep_right_of_slant(flood - 26.0f * u, wb.base)};
      theme::ClipScope be(band, 2);
      for (int i = 0; i < 5; ++i) draw_letter(f, wb, i, slide, 0.0f, tok::paper(a));
    }
    // The light pass (on the clock's beat, 500 ms, swift): a 110u band crosses the word; inside it
    // the two tones swap. Hard edges.
    const float b = beat(f);
    if (f.live && b >= 0.0f && b < 0.5f) {
      const float t = mo::swift(b / 0.5f);
      const float bx = wb.x0 - 160.0f * u - 110.0f * u + (wb.x1 + 160.0f * u - (wb.x0 - 160.0f * u - 110.0f * u)) * t;
      for (int tone = 0; tone < 2; ++tone) {
        const Plane pl[3] = {theme::keep_right_of_slant(bx, wb.base), theme::keep_left_of_slant(bx + 110.0f * u, wb.base),
                             tone == 0 ? theme::keep_above(split) : theme::keep_below(split)};
        theme::ClipScope lp(pl, 3);
        for (int i = 0; i < 5; ++i) draw_letter(f, wb, i, 0.0f, 0.0f, tone == 0 ? tok::mist(a) : tok::paper(a));
      }
    }
  }
  // The wipe's blade: paper, 96u wide, a 28u signal blade on its left; its right edge is the wipe
  // edge. From the cap top - 34u to the baseline + 44u, clipped at x1 + 60u. Gone once 93% is shown.
  if (entering && k < 0.93f) {
    const float y0 = cap_top - 34.0f * u, y1 = wb.base + 44.0f * u, m = (y0 + y1) * 0.5f;
    const Plane clip = theme::keep_left_of_slant(wb.x1 + 60.0f * u, wb.base);
    theme::ClipScope sc(&clip, 1);
    theme::blade(f.dl, ImVec2(edge - 96.0f * u, y0), ImVec2(edge, y1), tok::paper(a), m);
    theme::blade(f.dl, ImVec2(edge - 124.0f * u, y0), ImVec2(edge - 96.0f * u, y1), tok::signal(a), m);
  }
}

// START's shards (round 2 spec 3.3): twelve slanted bars in two fans from the plate's centre, inner
// radius 400u; heads out in 100 ms, tails follow 50 ms later; all gone by 170 ms. Full only.
inline void front(Frame& f) {
  if (f.live || !mo::full() || f.exit >= 0.170f) return;
  const float u = f.u;
  const ImVec2 C(f.g.cx, f.Y(852.0f));
  static const float kLen[6] = {240.0f, 380.0f, 300.0f, 420.0f, 260.0f, 340.0f};
  static const float kThick[6] = {8.0f, 14.0f, 6.0f, 12.0f, 8.0f, 10.0f};
  const float t = f.exit;
  for (int side = 0; side < 2; ++side) {
    for (int j = 0; j < 6; ++j) {
      const float head = 400.0f + kLen[j] * mo::snap(mo::clamp01(t / 0.100f));
      const float tail = 400.0f + kLen[j] * mo::snap(mo::clamp01((t - 0.050f) / 0.120f));
      if (head - tail < 28.0f && t > 0.060f) continue;
      const float ang = (j - 2.5f) * 11.5f * 3.14159265f / 180.0f;
      const float dx = (side == 0 ? -1.0f : 1.0f) * std::cos(ang), dy = std::sin(ang);
      const ImVec2 p0(C.x + dx * tail * u, C.y + dy * tail * u), p1(C.x + dx * head * u, C.y + dy * head * u);
      draw_line_clipped(f.dl, p0, p1, (j == 1 || j == 4) ? tok::paper() : tok::signal(), kThick[j] * u);
    }
  }
}

inline const ScreenDef& def() {
  static const ScreenDef d = [] {
    ScreenDef s;
    s.id = Screen::A;
    s.lockup = &lockup;
    s.background = &background;
    s.word = &word;
    s.front = &front;
    s.tag_delay = 0.260f;
    return s;
  }();
  return d;
}

}  // namespace title::a
