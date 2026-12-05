// "Main Stage" match banners, "Open Call" (docs/redesigned-ui/DIRECTION.md 6.9): READY, GO!, GAME!,
// TIME!, SUDDEN DEATH, COMPLETE and FAILURE. Timed by the game's own banner frame counter (60 Hz
// game frames), so they stay locked to the announcer. Hidden entirely with the "no GO text"
// preference. Original clean-room code. SPDX-License-Identifier: GPL-2.0-or-later

namespace gx::redesigned::banners {

namespace mo = gx::redesigned::motion;
using theme::Affine;
using theme::Role;
using theme::TextOpts;
using theme::Type;
namespace tok = theme::tok;

struct BannerState {
  bool ready_seen = false;   // READY was up this match (its ticks fly off as GO lands)
  uint8_t last = MU_RUI_BANNER_NONE;
  int shown = 0;             // frames this banner has been drawn
};

inline void reset(BannerState& s) { s = BannerState{}; }

enum class Caps { Ports, Paper, Ok, Danger, DangerHatch };

// No backing at all: every banner is outlined type with a hard shadow, built like the damage
// digits, standing in the strip between the timer (y 30 to 98) and the fighters. Nothing is drawn
// below y 280 except GAME!'s winner chip, once play has stopped.

// The called word (READY, SUDDEN DEATH, COMPLETE, FAILURE): BC 800 112u, `paper`, tracking 0.14em
// at rest, 6u `void` outline and (6, 6) shadow, centred, baseline y 212 (cap top about y 134).
struct Word {
  Type t;
  TextOpts o;
  float x0 = 0.0f, x1 = 0.0f;   // the run's ends on the baseline (layout space; the shear is about it)
  float base = 0.0f, cap = 0.0f;
};
constexpr float kWordU = 112.0f;
constexpr float kTickGapU = 44.0f;   // word to tick
constexpr float kTickSolidU = 40.0f, kTickSpaceU = 8.0f, kTickStripeU = 8.0f;
constexpr float kTickU = kTickSolidU + kTickSpaceU + kTickStripeU;

inline Word word_layout(const theme::Fonts& f, const theme::SwissGrid& g, const char* text, float tracking_em) {
  Word w;
  w.t = theme::role(f, Role::DisplayL, g.u, kWordU);
  // A long word (SUDDEN DEATH at 4:3) never opens its tracking wider than the picture holds, ticks
  // and 60u margins included.
  const float room = (g.pic_max.x - g.pic_min.x) - 2.0f * (60.0f + kTickGapU + kTickU + 9.0f) * g.u;
  TextOpts o0;
  const float w0 = theme::text_width(w.t.font, w.t.px, text, o0);
  o0.tracking = w.t.em;
  const float per_em = theme::text_width(w.t.font, w.t.px, text, o0) - w0;
  if (per_em > 0.0f && w0 + per_em * tracking_em > room) tracking_em = std::max(0.14f, (room - w0) / per_em);
  w.t.tracking = tracking_em * w.t.em;
  w.o.tracking = w.t.tracking;
  const float width = theme::text_width(w.t.font, w.t.px, text, w.o);
  w.base = std::round(g.uy(212.0f));
  w.cap = theme::cap_height(w.t.font, w.t.px);
  w.x0 = std::round(g.cx - width * 0.5f - w.cap * 0.5f * theme::kTanSlant);
  w.x1 = w.x0 + width;
  return w;
}

inline void draw_word(ImDrawList* dl, const theme::SwissGrid& g, const Word& w, const char* text, float alpha) {
  if (alpha <= 0.0f) return;
  const theme::Ink ink = theme::ink_over_game(6.0f * g.u, 6.0f * g.u);
  theme::draw_text(dl, w.t, ImVec2(w.x0, w.base), tok::paper(alpha), text, w.o, Affine{}, &ink);
}

// The port ticks: today's end-caps, moved from the screen edge to the word. One each side, 44u
// from the word, cap-height tall: 40u solid, 8u gap, 8u stripe (the stripe nearest the word), 3u
// `void` outline, (6, 6) hard shadow, leaning with the word about its baseline. Port colours in
// 1v1 (P1 left, P2 right), `paper` otherwise. `spread` pushes both outward (GO's exit).
inline void draw_ticks(ImDrawList* dl, const MuRedesignedUiSnapshot& snap, const theme::SwissGrid& g, Caps caps,
                       const Word& w, float spread, float alpha) {
  if (alpha <= 0.0f) return;
  const float u = g.u;
  int lp = -1, rp = -1;
  if (caps == Caps::Ports) {
    int n = 0, ports[4];
    for (int i = 0; i < 4; ++i) if (snap.hud_players[i].present) ports[n++] = i;
    if (n == 2) { lp = ports[0]; rp = ports[1]; }
  }
  auto col_for = [&](int port) -> ImU32 {
    switch (caps) {
      case Caps::Ok: return tok::ok(alpha);
      case Caps::Danger:
      case Caps::DangerHatch: return tok::danger(alpha);
      case Caps::Ports:
        if (port >= 0) {
          const auto& hp = snap.hud_players[port];
          return theme::port_bright(port, snap.match_is_teams ? hp.team : -1, false, alpha);
        }
        return tok::paper(alpha);
      default: return tok::paper(alpha);
    }
  };
  const float y0 = std::round(w.base - w.cap), y1 = w.base;
  const float ring = 3.0f * u, sh = 6.0f * u;
  struct Span { float a, b; };
  Span spans[2][2] = {};   // [side][piece]: the solid, then the stripe (SUDDEN DEATH: one hatched block)
  const int pieces = caps == Caps::DangerHatch ? 1 : 2;
  for (int side = 0; side < 2; ++side) {
    // d0, d1: distances in u measured outward from the word's end.
    auto at = [&](float d0, float d1) -> Span {
      if (side == 0) return Span{w.x0 - spread - d1 * u, w.x0 - spread - d0 * u};
      return Span{w.x1 + spread + d0 * u, w.x1 + spread + d1 * u};
    };
    if (pieces == 1) {
      spans[side][0] = at(kTickGapU, kTickGapU + kTickU);
    } else {
      spans[side][0] = at(kTickGapU + kTickStripeU + kTickSpaceU, kTickGapU + kTickU);
      spans[side][1] = at(kTickGapU, kTickGapU + kTickStripeU);
    }
  }
  // Shadows, then outlines, then fills, so no ring cuts into a neighbouring piece.
  for (int side = 0; side < 2; ++side)
    for (int i = 0; i < pieces; ++i)
      theme::blade(dl, ImVec2(spans[side][i].a - ring + sh, y0 - ring + sh), ImVec2(spans[side][i].b + ring + sh, y1 + ring + sh),
                   tok::void_(tok::kHardShadow * alpha), y1 + sh);
  for (int side = 0; side < 2; ++side)
    for (int i = 0; i < pieces; ++i)
      theme::blade(dl, ImVec2(spans[side][i].a - ring, y0 - ring), ImVec2(spans[side][i].b + ring, y1 + ring), tok::void_(alpha), y1);
  for (int side = 0; side < 2; ++side) {
    const ImU32 col = col_for(side == 0 ? lp : rp);
    for (int i = 0; i < pieces; ++i) {
      const ImVec2 p0(spans[side][i].a, y0), p1(spans[side][i].b, y1);
      theme::blade(dl, p0, p1, col, y1);
      if (caps == Caps::DangerHatch) theme::hatch(dl, p0, p1, 5.0f * u, 12.0f * u, tok::void_(alpha), y1);
    }
  }
}

// The call-outs (GO!, GAME!, TIME!): BC 900 200u with the cap top at y 126 (cap box about 126 to
// 266), under the timer and clear of the spawn band. 160u at 4:3 (display over 150u scales by 0.8)
// and whenever more than two players are present, where a fighter can stand on a high platform
// under the timer (cap box about 126 to 238).
inline float callout_size_u(const MuRedesignedUiSnapshot& snap, const theme::SwissGrid& g) {
  int n = 0;
  for (int i = 0; i < 4; ++i) n += snap.hud_players[i].present ? 1 : 0;
  return (g.is_narrow || n > 2) ? 160.0f : 200.0f;
}
// The outline's visible width equals the shadow offset (6.9): 8u at 200u type, 6u at 160u.
inline float callout_outline(const theme::SwissGrid& g, float size_u) { return std::round(8.0f * size_u / 200.0f) * g.u; }

// `frame` counts from the banner's first frame. A call-out that `leaves` (GO!) is never on screen
// past frame 30.
inline void draw_callout(ImDrawList* dl, const theme::Fonts& f, const theme::SwissGrid& g, float size_u, const char* text,
                         ImU32 fill, int frame, bool leaves, ImU32 underline, const char* chip = nullptr) {
  const float u = g.u;
  Type t = theme::role(f, Role::DisplayXXL, u, size_u);
  const float outline = callout_outline(g, size_u);
  const float shadow = outline;
  TextOpts o;
  o.kern = true;
  const float w = theme::text_width(t.font, t.px, text, o);
  const float cap = theme::cap_height(t.font, t.px);
  const float base = std::round(g.uy(126.0f) + cap);
  const float x = std::round(g.cx - w * 0.5f - cap * 0.5f * theme::kTanSlant);
  const ImVec2 pivot(g.cx, base - cap * 0.5f);

  if (leaves && frame >= 30) return;
  float scale = 1.0f, alpha = 1.0f, slide = 0.0f;
  const float fr = (float)frame;
  if (mo::reduced()) {
    // A call-out is a signal: at full strength on its frame 0 (4.7, round 2). Only the exit fades.
    alpha = leaves ? mo::clamp01((30.0f - fr) / 5.0f) : 1.0f;
  } else if (mo::full()) {
    if (fr < 7.0f) scale = 1.5f - 0.5f * mo::snap(fr / 7.0f);
    if (leaves && fr > 22.0f) {
      const float p = mo::clamp01((fr - 22.0f) / 8.0f);
      const float k = mo::exit(p);
      slide = 60.0f * u * k;
      scale = 1.0f + 0.06f * k;
      alpha = 1.0f - p;
    }
  }
  if (alpha <= 0.0f) return;
  const Affine M = Affine::translate(slide, 0.0f).after(Affine::scale_about(pivot, scale, scale));
  const theme::Ink ink = theme::ink_over_game(outline, shadow);
  theme::draw_text(dl, t, ImVec2(x, base), theme::mul_alpha(fill, alpha), text, o, M, &ink);
  if (underline) {
    // A 10u blade in the winner's port colour (8u at 160u type), 10u below the baseline, as wide as
    // the word, with a 3u void outline and the word's hard shadow, leaning with the text.
    const float k = size_u / 200.0f;
    const float uy0 = base + 10.0f * u * k, uy1 = uy0 + 10.0f * u * k;
    const ImVec2 p0(x, uy0), p1(x + w, uy1);
    const Affine MU = M.after(Affine::shear_about(base));
    const float ring = 3.0f * u;
    theme::rect_m(dl, MU, ImVec2(p0.x + shadow, p0.y + shadow), ImVec2(p1.x + shadow, p1.y + shadow), tok::void_(tok::kHardShadow * alpha));
    theme::rect_m(dl, MU, ImVec2(p0.x - ring, p0.y - ring), ImVec2(p1.x + ring, p1.y + ring), tok::void_(alpha));
    theme::rect_m(dl, MU, p0, p1, theme::mul_alpha(underline, alpha));
    if (chip && *chip) {
      // The winner's port chip, tag-style (round 2, B12): 32u high, outlined, docked on the
      // underline's left end and centred on it, so the winner reads in grayscale too.
      Type ct = theme::role(f, Role::Title, u * k, 24.0f);
      ct.font = theme::pick_font(f.bc800);
      ct.tracking = 0.03f * ct.em;
      const float tw = theme::text_width(ct.font, ct.px, chip, TextOpts{});
      const float ch = 32.0f * u * k, cw = tw + 24.0f * u * k;
      const float cy = (uy0 + uy1) * 0.5f;
      const ImVec2 c0(x, cy - ch * 0.5f), c1(x + cw, cy + ch * 0.5f);
      theme::rect_m(dl, MU, ImVec2(c0.x + shadow, c0.y + shadow), ImVec2(c1.x + shadow, c1.y + shadow), tok::void_(tok::kHardShadow * alpha));
      theme::rect_m(dl, MU, ImVec2(c0.x - ring, c0.y - ring), ImVec2(c1.x + ring, c1.y + ring), tok::void_(alpha));
      theme::rect_m(dl, MU, c0, c1, theme::mul_alpha(underline, alpha));
      const float ccap = theme::cap_height(ct.font, ct.px);
      theme::draw_text(dl, ct, ImVec2(std::round(c0.x + 12.0f * u * k), std::round(cy + ccap * 0.5f)), tok::void_(alpha), chip,
                       TextOpts{}, MU, nullptr, true, false);
    }
  }
}

inline void prewarm_go(const MuRedesignedUiSnapshot& snap, const theme::Fonts& f, const theme::SwissGrid& g) {
  const float size_u = callout_size_u(snap, g);
  const Type t = theme::role(f, Role::DisplayXXL, g.u, size_u);
  theme::ink_prewarm(t.font, t.px, "GO!", callout_outline(g, size_u));
}

inline void draw(ImDrawList* dl, const theme::Fonts& f, BannerState& st, const MuRedesignedUiSnapshot& snap,
                 const theme::SwissGrid& g) {
  const uint8_t b = snap.match_banner;
  // The game's banner counter can be a frame ahead of the first frame the overlay draws (its
  // first published value is overwritten before a draw), so a banner is never shown later than
  // its own first drawn frame: GO! is at 1.5x on the frame it first appears.
  st.shown = (b != st.last) ? 0 : st.shown + 1;
  // The prewarm's probe draws a banner at its published frame (review round 4, F16): a band whose
  // first frame draws nothing is still laid out, at its resting frame.
  const int fr = theme::warm_probe() ? (int)snap.match_banner_frame : std::min((int)snap.match_banner_frame, st.shown);
  if (b == MU_RUI_BANNER_READY) st.ready_seen = true;
  st.last = b;
  if (snap.hud_pref_flags & MU_RUI_HUD_PREF_NO_GO_TEXT) return;

  // The word is at full alpha on frame 0 in every mode. Full: its tracking closes from 0.40em to
  // 0.14em by frame 11 (`snap`) and the ticks ride its ends. Reduced and Off: at rest at once.
  auto word_tracking = [&]() {
    if (!mo::full()) return 0.14f;
    return 0.40f + (0.14f - 0.40f) * mo::snap(mo::clamp01(fr / 11.0f));
  };

  switch (b) {
    case MU_RUI_BANNER_READY: {
      const Word w = word_layout(f, g, "READY", word_tracking());
      draw_ticks(dl, snap, g, Caps::Ports, w, 0.0f, 1.0f);
      draw_word(dl, g, w, "READY", 1.0f);
      prewarm_go(snap, f, g);
      break;
    }
    case MU_RUI_BANNER_GO: {
      // The word is gone on GO's frame 0. Its ticks travel 60u outward and fade over 6 frames
      // (`exit`); Reduced: they fade in place over 5; Off: gone.
      if (st.ready_seen && !mo::off()) {
        const Word w = word_layout(f, g, "READY", 0.14f);
        if (mo::reduced()) {
          draw_ticks(dl, snap, g, Caps::Ports, w, 0.0f, 1.0f - fr / 5.0f);
        } else if (fr < 6) {
          const float p = fr / 6.0f;
          draw_ticks(dl, snap, g, Caps::Ports, w, 60.0f * g.u * mo::exit(p), 1.0f - p);
        }
      }
      draw_callout(dl, f, g, callout_size_u(snap, g), "GO!", tok::signal(), fr, true, 0);
      break;
    }
    case MU_RUI_BANNER_GAME:
    case MU_RUI_BANNER_TIME: {
      ImU32 underline = 0;
      char chip[16] = {0};
      if (snap.match_winner_port >= 0 && snap.match_winner_port < 4) {
        const auto& hp = snap.hud_players[snap.match_winner_port];
        // A CPU winner keeps its port colour, never grey (6.9).
        underline = theme::port_bright(snap.match_winner_port, snap.match_is_teams ? hp.team : -1, false);
        if (snap.match_is_teams && hp.team >= 0) hud::team_name(chip, sizeof chip, hp.team);
        else hud::chip_label(chip, sizeof chip, snap, snap.match_winner_port);
      } else if (snap.match_winner_team >= 0) {
        underline = theme::port_bright(0, snap.match_winner_team, false);
        hud::team_name(chip, sizeof chip, snap.match_winner_team);
      }
      // TIME! stands alone: no underline and nothing beneath it (6.9, round 1).
      if (b == MU_RUI_BANNER_TIME) underline = 0;
      draw_callout(dl, f, g, callout_size_u(snap, g), b == MU_RUI_BANNER_TIME ? "TIME!" : "GAME!", tok::paper(), fr, false,
                   underline, chip);
      break;
    }
    case MU_RUI_BANNER_SUDDEN_DEATH:
    case MU_RUI_BANNER_COMPLETE:
    case MU_RUI_BANNER_FAILURE: {
      const Caps caps = b == MU_RUI_BANNER_SUDDEN_DEATH ? Caps::DangerHatch
                      : b == MU_RUI_BANNER_COMPLETE   ? Caps::Ok
                                                      : Caps::Danger;
      const char* text = b == MU_RUI_BANNER_SUDDEN_DEATH ? "SUDDEN DEATH" : b == MU_RUI_BANNER_COMPLETE ? "COMPLETE" : "FAILURE";
      const Word w = word_layout(f, g, text, word_tracking());
      draw_ticks(dl, snap, g, caps, w, 0.0f, 1.0f);
      draw_word(dl, g, w, text, 1.0f);
      break;
    }
    default:
      break;
  }
}

}  // namespace gx::redesigned::banners
