// "Main Stage" pause (docs/redesigned-ui/DIRECTION.md 6.11). Melee's pause is a camera, so the
// signature is a viewfinder: four brackets snap around the frozen frame while one blade in the
// pauser's port colour slides in from the left. The HUD stays above the scrim, frozen.
//
// Melee's pause is not a menu: START continues, L R A START ends the match, the stick moves the
// camera, Z hides the HUD or retries. So the blade carries a command sheet: each row is an action
// with its own buttons beside it, nothing looks selectable, and rows the game does not allow are
// left out. The Training pause is the exception: a real menu with a cursor (training_sheet).
// Original clean-room code. SPDX-License-Identifier: GPL-2.0-or-later

namespace gx::redesigned::pause {

namespace mo = gx::redesigned::motion;
using theme::Affine;
using theme::Role;
using theme::TextOpts;
using theme::Type;
namespace tok = theme::tok;

struct PauseState {
  bool was_paused = false;
  float age = 10.0f;        // since the pause opened
  float out_age = 10.0f;    // since it closed (everything leaves in 100 ms)
  int pauser = -1;
  MuRedesignedUiSnapshot last{};   // the last paused snapshot, drawn while leaving
  mo::Spring training_cursor;      // the Training menu's highlight plate, in rows
  // P21 (DIRECTION 6.11): blade hides while pauser rotates pause camera, restores 400 ms after release.
  bool cam_active = false;
  bool cam_hidden = false;
  float cam_release_age = 10.0f;
  float cam_slide_t = 0.0f;        // 0 = at rest, 1 = slid completely out
};

inline void reset(PauseState& s) { s = PauseState{}; }

constexpr float kLeave = 0.100f;
constexpr float kCamRestoreDelay = 0.400f;   // 400 ms after stick release (6.11)

inline void update(PauseState& st, const MuRedesignedUiSnapshot& snap, bool owned, float dt) {
  if (owned) {
    if (!st.was_paused) {
      st.age = 0.0f;
      st.was_paused = true;
      st.cam_active = false;
      st.cam_hidden = false;
      st.cam_release_age = 10.0f;
      st.cam_slide_t = 0.0f;
    } else {
      st.age += dt;
    }
    st.out_age = 10.0f;
    st.last = snap;

    const bool cam_now = (snap.snapshot_version >= 7u && snap.match_pause_camera_active != 0 &&
                          snap.match_is_training_pause == 0);
    if (cam_now) {
      st.cam_active = true;
      st.cam_hidden = true;
      st.cam_release_age = 0.0f;
    } else {
      if (st.cam_active) {
        st.cam_active = false;
        st.cam_release_age = 0.0f;
      } else {
        st.cam_release_age += dt;
      }
      if (st.cam_hidden && st.cam_release_age >= kCamRestoreDelay) {
        st.cam_hidden = false;
      }
    }
    const float kCamOut = mo::kBase * mo::kExitScale;   // base * 0.6 (108 ms)
    const float kCamIn = mo::kBase;                     // base (180 ms)
    if (mo::off()) {
      st.cam_slide_t = st.cam_hidden ? 1.0f : 0.0f;
    } else if (st.cam_hidden) {
      st.cam_slide_t = std::min(1.0f, st.cam_slide_t + dt / kCamOut);
    } else {
      st.cam_slide_t = std::max(0.0f, st.cam_slide_t - dt / kCamIn);
    }
  } else {
    if (st.was_paused) { st.was_paused = false; st.out_age = 0.0f; }
    else st.out_age += dt;
    st.cam_active = false;
    st.cam_hidden = false;
    st.cam_release_age = 10.0f;
    st.cam_slide_t = 0.0f;
  }
}

// Visibility of the whole pause layer: 1 while open, falling to 0 over 100 ms after it closes.
inline float leave_alpha(const PauseState& st) {
  if (st.was_paused) return 1.0f;
  if (mo::off()) return 0.0f;
  return 1.0f - mo::clamp01(st.out_age / kLeave);
}

// Visibility multiplier for the blade while the pause camera is rotating (P21).
inline float cam_blade_alpha(const PauseState& st) {
  if (mo::off()) return st.cam_hidden ? 0.0f : 1.0f;
  if (mo::reduced()) return 1.0f - mo::clamp01(st.cam_slide_t);
  return (st.cam_slide_t >= 0.999f) ? 0.0f : 1.0f;
}

inline void draw_scrim(ImDrawList* dl, const PauseState& st, const theme::SwissGrid& g) {
  float a = st.was_paused ? (mo::off() ? 1.0f : mo::clamp01(st.age / mo::kFast)) : leave_alpha(st);
  if (a <= 0.0f) return;
  // Lighten scrim while rotating pause camera so the frozen stage is clear under the viewfinder.
  a *= (1.0f - 0.65f * mo::clamp01(st.cam_slide_t));
  if (a <= 0.005f) return;
  dl->AddRectFilled(g.pic_min, g.pic_max, tok::void_(tok::kScrimOverGame * a));
}

// Groups digits in threes with a space: 24102 -> "24 102".
inline void group_digits(char* out, size_t n, uint32_t v) {
  char raw[16];
  std::snprintf(raw, sizeof raw, "%u", v);
  const int len = (int)std::strlen(raw);
  size_t o = 0;
  for (int i = 0; i < len && o + 2 < n; ++i) {
    if (i > 0 && (len - i) % 3 == 0) out[o++] = ' ';
    out[o++] = raw[i];
  }
  out[o] = '\0';
}

// The blade's geometry (6.11) in u from the picture's left edge. Its edge leans with the slant, so
// its x depends on the height. 16:9: 760u at mid-height (665u at the bottom edge, 855u at the top).
// 4:3: 400u at the bottom edge (590u at the top), content from x 60 at 0.8 scale. Glyphs are at 1.0
// on every aspect (round 2, P18). The Training pause is 900u wide at mid-height (wider on 4:3 too:
// it is a menu, not a sheet).
struct Sheet {
  float s = 1.0f;          // content scale
  float gs = 1.0f;         // glyph scale
  float bottom_x = 665.0f; // edge x at the picture's bottom edge
  float content_x = 110.0f;
  float btn_x = 630.0f;    // the first row's buttons end here (and never closer than 40u to the edge)
  float plate_x = 690.0f;  // the Continue plate's right end (and never closer than 24u to the edge)
  float chip_y = 178.0f, title_y = 315.0f, title_u = 150.0f;
  float rows_y = 362.0f, row_h = 84.0f;
  float legend_y = 0.0f;   // the legend line's middle (Training only)
  float edge_x(float y_u) const { return bottom_x + (1080.0f - y_u) * theme::kTanSlant; }
  // The buttons' right ends lie on one line parallel to the blade's edge (round 2, P19): the first
  // row's ends at btn_x, at least 40u inside the edge, and every row below on the same slant.
  float btn_inset() const { return std::max(40.0f, edge_x(rows_y + row_h * 0.5f) - btn_x); }
  float btn_right(float mid_u) const { return edge_x(mid_u) - btn_inset(); }
};
inline Sheet sheet_for(const theme::SwissGrid& g, bool training) {
  Sheet k;
  if (g.is_narrow) {
    k.s = 0.8f; k.bottom_x = 400.0f; k.content_x = 60.0f;
    k.btn_x = 1e9f; k.plate_x = 1e9f;
    k.chip_y = 172.0f; k.title_y = 292.0f; k.title_u = 120.0f; k.rows_y = 330.0f; k.row_h = 68.0f;
  }
  if (training) {
    k.bottom_x = (g.is_narrow ? 480.0f : 805.0f);   // 900u at mid-height; 4:3 keeps the frame's centre clear
    k.btn_x = g.is_narrow ? 1e9f : 770.0f;
    k.plate_x = g.is_narrow ? 1e9f : 830.0f;
    // Eight rows and the legend line end above y 800 (nothing on the blade in the HUD band).
    k.chip_y = 160.0f;
    k.title_y = g.is_narrow ? 248.0f : 256.0f;
    k.title_u = g.is_narrow ? 88.0f : 104.0f;
    k.rows_y = g.is_narrow ? 264.0f : 280.0f;
    k.row_h = g.is_narrow ? 56.0f : 58.0f;
    k.legend_y = 778.0f;
  }
  return k;
}

// How far the blade has slid (px, negative = to the left of its rest). It starts its slide 40% in
// (round 2, P12), so frame 0 already shows its edge and the start of the words; it leaves with
// `exit` over 100 ms. Reduced and Off: no travel.
inline float blade_slide(const PauseState& st, const theme::SwissGrid& g, const Sheet& K) {
  const float u = g.u;
  const bool leaving = !st.was_paused;
  const float rest_mid = (g.safe_x0 - g.pic_min.x) + K.edge_x(540.0f) * u;   // edge at mid-height, from the picture's left
  const float reach_in = 0.6f * rest_mid;
  const float reach_out = (g.safe_x0 - g.pic_min.x) + (K.bottom_x + 1080.0f * theme::kTanSlant + 160.0f) * u;
  if (!leaving) {
    float slide = -reach_in * mo::enter(st.age, mo::kBase, mo::kSnap).travel;
    if (st.cam_slide_t > 0.0f && mo::full()) {
      const float k = st.cam_hidden ? mo::exit(st.cam_slide_t) : (1.0f - mo::snap(1.0f - st.cam_slide_t));
      slide -= reach_out * k;
    }
    return slide;
  }
  if (mo::full()) return -reach_out * mo::exit(mo::clamp01(st.out_age / kLeave));
  return 0.0f;
}

// The blade itself, sheared about the picture's bottom edge. In the HUD band (below y 820) its 14u
// edge is drawn in void, cut on a horizontal, so no digit ever sits on a saturated stripe (round 2,
// P13).
inline void draw_blade(ImDrawList* dl, const theme::SwissGrid& g, const Sheet& K, ImU32 pc, float vis, float slide) {
  const float u = g.u;
  const float top = g.pic_min.y - 40.0f * u, bot = g.pic_max.y + 40.0f * u;
  // Content sits in the 16:9 safe frame (3.3); the blade itself bleeds to the picture's left edge.
  const float bx0 = std::min(g.pic_min.x, 0.0f) - 400.0f * u + slide, bx1 = g.safe_x0 + K.bottom_x * u + slide;
  const Affine B = Affine::shear_about(g.pic_max.y);
  const float band = g.uy(820.0f);
  theme::rect_m(dl, B, ImVec2(bx1 + 14.0f * u, top), ImVec2(bx1 + 26.0f * u, bot), tok::void_(0.5f * vis));
  theme::rect_m(dl, B, ImVec2(bx1, top), ImVec2(bx1 + 14.0f * u, band), theme::mul_alpha(pc, vis));
  theme::rect_m(dl, B, ImVec2(bx1, band), ImVec2(bx1 + 14.0f * u, bot), tok::void_(vis));
  theme::rect_m(dl, B, ImVec2(bx0, top), ImVec2(bx1, bot), tok::ink900(0.95f * vis));
  theme::blueprint_grid_m(dl, ImVec2(bx0, top), ImVec2(bx1, bot), ImVec2(g.pic_min.x - 400.0f * u + slide, top), u,
                          0.5f * vis, B);
}

// Pauser chip and the display word, all at full opacity from frame 0 (P11).
inline void draw_heading(ImDrawList* dl, const theme::Fonts& f, const MuRedesignedUiSnapshot& snap, const theme::SwissGrid& g,
                         const Sheet& K, float cx, float vis, ImU32 pc, int pauser, const char* word) {
  const float u = g.u, su = u * K.s;
  const auto* php = pauser >= 0 ? &snap.hud_players[pauser] : nullptr;
  // The chip alone: it reads with the title as "P1 PAUSED", and the HUD tag below maps the port
  // to the name. No chip when the pauser is unknown.
  if (php) {
    char chip_label[8];
    if (php->is_cpu) std::snprintf(chip_label, sizeof chip_label, "CPU");
    else std::snprintf(chip_label, sizeof chip_label, "%s", theme::port_label(pauser, false));
    theme::draw_chip(dl, f, chip_label, ImVec2(cx, g.uy(K.chip_y)), su, theme::mul_alpha(pc, vis), tok::void_(vis));
  }
  Type t = theme::role(f, Role::DisplayXL, u, K.title_u);
  TextOpts o;
  o.kern = true;
  theme::draw_text(dl, t, ImVec2(cx, std::round(g.uy(K.title_y))), tok::paper(vis), word, o);
}

// The Training pause (6.11): the same blade, wider, with the game's options as rows that carry
// their values in the 6.3 slider style. This one is a real menu: the plate follows the cursor, and
// every row's text is drawn in the plate's style inside the plate's current shape and in its resting
// style outside it (4.7, round 2: F9, P15), so no frame shows a row's text in the plate's colours
// off the plate.
inline void draw_training_rows(ImDrawList* dl, const theme::Fonts& f, PauseState& st, const MuRedesignedUiSnapshot& snap,
                               const theme::SwissGrid& g, const Sheet& K, float cx, float vis, ImU32 pc, ImU32 pdeep,
                               float dt, float slide) {
  const float u = g.u;
  const int n = std::clamp((int)snap.training_row_count, 0, 8);
  const int cur = std::clamp((int)snap.training_cursor, 0, std::max(0, n - 1));
  const float plate_row = st.training_cursor.step((float)cur, dt);
  auto X = [&](float x_u) { return g.safe_x0 + x_u * u + slide; };
  const float plate_top = g.uy(K.rows_y + K.row_h * plate_row), plate_bot = plate_top + K.row_h * u;
  const float plate_mid = (plate_top + plate_bot) * 0.5f;
  const float plate_x1 = std::min(X(K.plate_x), X(K.edge_x(K.rows_y + K.row_h * (plate_row + 1.0f)) - 24.0f));
  {
    const float px0 = g.pic_min.x - 150.0f * u;
    theme::blade(dl, ImVec2(px0 + 8.0f * u, plate_top + 8.0f * u), ImVec2(plate_x1 + 8.0f * u, plate_bot + 8.0f * u),
                 theme::mul_alpha(pdeep, vis), plate_mid + 8.0f * u);
    theme::blade(dl, ImVec2(px0, plate_top), ImVec2(plate_x1, plate_bot), theme::mul_alpha(pc, vis), plate_mid);
  }
  // The plate's current shape: between its top and bottom edges, left of its leaning right end.
  const theme::Plane plate[3] = {theme::keep_below(plate_top), theme::keep_above(plate_bot),
                                 theme::keep_left_of_slant(plate_x1, plate_mid)};
  for (int i = 0; i < n; ++i) {
    const float row_top_u = K.rows_y + K.row_h * (float)i, mid_u = row_top_u + K.row_h * 0.5f;
    const float mid = g.uy(mid_u);
    const bool sel = i == cur;
    const mo::Entrance e = mo::enter(st.age, mo::kBase, mo::kSnap, mo::stagger(i));
    // Rows are what the menu says: at full strength from frame 0 in Reduced and Off (4.7, round 2).
    const float ra = (sel || !mo::full() ? 1.0f : e.alpha) * vis;
    const float dx = -22.0f * u * e.travel;
    const float rx = X(K.btn_right(mid_u)) + dx;
    char label[20], value[24];
    hud::upper_ascii(label, sizeof label, snap.training_labels[i]);
    hud::upper_ascii(value, sizeof value, snap.training_values[i]);
    const bool action = (snap.training_row_is_action >> i) & 1u;
    // Value in the slider style (round 2, P20): BC 800 32u between 14u arrows, right-aligned at rx.
    Type vt = theme::role(f, Role::Title, u, 32.0f);
    vt.font = theme::pick_font(f.bc800);
    vt.tracking = 0.01f * vt.em;
    TextOpts vo;
    vo.tracking = vt.tracking;   // measured as drawn
    // A damage value carries its sign at 0.6 of the value's size, on the value's baseline
    // (round 3, ruling 3): "0%" to "999%".
    Type sgn = theme::role(f, Role::Title, u, 32.0f * 0.6f);
    sgn.font = vt.font;
    sgn.tracking = 0.0f;
    const size_t vlen = std::strlen(value);
    const bool sign = !action && vlen > 1 && value[vlen - 1] == '%';
    if (sign) value[vlen - 1] = '\0';
    const float sign_gap = 2.0f * u;
    const float value_w = theme::text_width(vt.font, vt.px, value, vo);
    const float sign_w = sign ? sign_gap + theme::text_width(sgn.font, sgn.px, "%", TextOpts{}) : 0.0f;
    const float arrow_h = 14.0f * u, arrow_w = 8.0f * u, pad = 12.0f * u;
    float vw = 0.0f;
    if (!action && value[0]) vw = value_w + sign_w + 2.0f * (arrow_w + pad);
    else if (sel) vw = theme::glyph_width(f, theme::Glyph::A, u * K.gs);
    Type nt = sel ? theme::role(f, Role::DisplayL, u, 56.0f * K.s) : theme::role(f, Role::DisplayM, u, 46.0f * K.s);
    nt.tracking = 0.0f;
    char fitted[24];
    Type nf = nt;
    nf.px = theme::fit_text(nt, label, TextOpts{}, (rx - vw - 24.0f * u) - (cx + slide + dx), fitted, sizeof fitted);
    const float ncap = theme::cap_height(nf.font, nf.px);
    auto row_text = [&](bool on_plate) {
      if (!action && value[0]) {
        const ImU32 vc = on_plate ? tok::void_(ra) : tok::paper(ra);
        const ImU32 cc = on_plate ? tok::void_(ra) : tok::haze(ra);
        const float x0 = rx - vw;
        auto arrow = [&](float x_tip, float dir) {
          const ImVec2 pts[3] = {ImVec2(x_tip, mid), ImVec2(x_tip - dir * arrow_w, mid - arrow_h * 0.5f),
                                 ImVec2(x_tip - dir * arrow_w, mid + arrow_h * 0.5f)};
          theme::poly_n(dl, pts, 3, cc);
        };
        arrow(x0, -1.0f);
        arrow(rx, 1.0f);
        const float cap = theme::cap_height(vt.font, vt.px);
        const float vx = std::round(x0 + arrow_w + pad), vbase = std::round(mid + cap * 0.5f);
        theme::draw_text(dl, vt, ImVec2(vx, vbase), vc, value, vo);
        if (sign) theme::draw_text(dl, sgn, ImVec2(std::round(vx + value_w + sign_gap), vbase), vc, "%");
      }
      theme::draw_text(dl, nf, ImVec2(std::round(cx + slide + dx), std::round(mid + ncap * 0.5f)),
                       on_plate ? tok::void_(ra) : tok::mist(ra), fitted);
    };
    const float rt = g.uy(row_top_u), rb = rt + K.row_h * u;
    if (rb <= plate_top || rt >= plate_bot) row_text(false);   // the plate is nowhere near this row
    else theme::draw_split(plate, 3, row_text);
    if (action && sel) theme::draw_glyph(dl, f, theme::Glyph::A, ImVec2(rx - vw, mid), u * K.gs, ra);
  }
  // The legend line at the blade's foot (round 2, P16): a real menu says how to drive it.
  if (K.legend_y > 0.0f) {
    struct Item { theme::Glyph g; const char* text; };
    static const Item kItems[4] = {{theme::Glyph::Stick, "SELECT"}, {theme::Glyph::StickLR, "CHANGE"},
                                   {theme::Glyph::A, "CONFIRM"}, {theme::Glyph::Start, "CLOSE"}};
    Type lt = theme::role(f, Role::Label, u, 15.0f);
    const float cap = theme::cap_height(lt.font, lt.px);
    const float gap = 8.0f * u, between = 26.0f * u;
    float item_w[4], total = 0.0f;
    for (int k = 0; k < 4; ++k) {
      TextOpts lo;
      lo.tracking = lt.tracking;
      item_w[k] = theme::glyph_width(f, kItems[k].g, u * K.gs) + gap + theme::text_width(lt.font, lt.px, kItems[k].text, lo);
      total += item_w[k] + (k ? between : 0.0f);
    }
    // One line when it fits 40u inside the blade's edge; on the narrow 4:3 blade, two lines.
    const float x0 = cx + slide;
    const bool two = x0 + total > X(K.btn_right(K.legend_y));
    for (int k = 0; k < 4; ++k) {
      const int line = two ? (k < 2 ? 0 : 1) : 0;
      const float ly = g.uy(K.legend_y - (two && line == 0 ? 40.0f : 0.0f));
      float x = x0;
      for (int j = two ? (k & ~1) : 0; j < k; ++j) x += item_w[j] + between;
      x += theme::draw_glyph(dl, f, kItems[k].g, ImVec2(x, ly), u * K.gs, vis) + gap;
      theme::draw_text(dl, lt, ImVec2(std::round(x), std::round(ly + cap * 0.5f)), tok::haze(vis), kItems[k].text);
    }
  }
}

// Drawn in two layers so the frozen HUD sits between them: `back` is the blade itself, the rest is
// the blade's content, the viewfinder and the readout. `hud` gives the plates' rects (P14).
inline void draw(ImDrawList* dl, const theme::Fonts& f, PauseState& st, const theme::SwissGrid& g, bool back, float dt = 0.0f,
                 const hud::HudState* hud = nullptr) {
  const float vis = leave_alpha(st);
  if (vis <= 0.0f) return;
  const MuRedesignedUiSnapshot& snap = st.last;
  const float u = g.u;
  const bool training = snap.match_is_training_pause != 0 && snap.training_row_count > 0;
  const Sheet K = sheet_for(g, training);
  const float su = u * K.s;
  const int pauser = training ? 0 : ((snap.match_pauser >= 0 && snap.match_pauser < 4) ? snap.match_pauser : -1);
  const int team = (pauser >= 0 && snap.match_is_teams) ? snap.hud_players[pauser].team : -1;
  // A CPU pauser keeps its port colour (3.1); with no pauser the edge and plate are paper.
  const ImU32 pc = pauser >= 0 ? theme::port_bright_for(pauser, team, false) : tok::paper();
  const ImU32 pdeep = pauser >= 0 ? theme::port_deep_for(pauser, team, false) : tok::void_(tok::kHardShadow);
  const bool leaving = !st.was_paused;
  const float bvis = vis * cam_blade_alpha(st);
  const float slide = blade_slide(st, g, K);
  auto X = [&](float x_u) { return g.safe_x0 + x_u * u + slide; };

  if (back) {
    if (bvis > 0.005f) draw_blade(dl, g, K, pc, bvis, slide);
    return;
  }

  if (bvis > 0.005f) {
    // Everything on the blade rides with it and is clipped to its current shape on every frame of
    // the open and the close (round 2, P12): nothing is drawn on the bare picture right of its edge.
    const float edge_bottom = g.safe_x0 + K.bottom_x * u + slide;
    theme::ClipScope on_blade{theme::keep_left_of_slant(edge_bottom, g.pic_max.y)};

    // Values and the primary action are at full opacity from the first frame and only travel (F7,
    // P11); the other rows may fade in, in Full only.
    const mo::Entrance ev = leaving ? mo::Entrance{} : mo::enter_value(st.age, mo::kBase, mo::kSnap);
    const float lead = -22.0f * u * ev.travel;
    const float cx = X(K.content_x) + lead;
    draw_heading(dl, f, snap, g, K, cx, bvis, pc, pauser, training ? "TRAINING" : "PAUSED");

    if (training) {
      draw_training_rows(dl, f, st, snap, g, K, g.safe_x0 + K.content_x * u, bvis, pc, pdeep, dt, slide);
    } else {
      // ---- Rows: only the actions the game allows, each with its own buttons ----
      enum Kind { Continue, Camera, ZRow, Quit };
      Kind rows[4];
      int n = 0;
      rows[n++] = Continue;
      if (snap.match_pause_flags & 4u) rows[n++] = Camera;
      if ((snap.match_pause_flags & 2u) || snap.match_pause_z_is_retry) rows[n++] = ZRow;
      if (snap.match_pause_flags & 1u) rows[n++] = Quit;
      const bool z_retry = snap.match_pause_z_is_retry != 0;
      const float gu = u * K.gs;
      for (int i = 0; i < n; ++i) {
        const float row_top_u = K.rows_y + K.row_h * (float)i;
        const float mid_u = row_top_u + K.row_h * 0.5f;
        const float row_top = g.uy(row_top_u), row_h = K.row_h * u, mid = g.uy(mid_u);
        const bool primary = rows[i] == Continue;
        const mo::Entrance e = leaving ? mo::Entrance{} : mo::enter(st.age, mo::kBase, mo::kSnap, mo::stagger(i));
        const float ra = (primary || leaving || !mo::full()) ? bvis : e.alpha * bvis;
        const float dx = primary ? lead : -22.0f * u * e.travel;
        const float rx = X(K.btn_right(mid_u)) + dx;   // the buttons' right ends, parallel to the edge
        const float gap = 6.0f * gu;
        const ImU32 bcol = primary ? pc : tok::mist(ra);
        if (primary) {
          // The primary action: a plate in the pauser's colour with a (8, 8) deep shadow. It never moves.
          const float px0 = std::min(g.pic_min.x, 0.0f) - 150.0f * u + dx + slide;
          const float px1 = std::min(X(K.plate_x), X(K.edge_x(row_top_u + K.row_h) - 24.0f)) + dx;
          theme::blade(dl, ImVec2(px0 + 8.0f * u, row_top + 8.0f * u), ImVec2(px1 + 8.0f * u, row_top + row_h + 8.0f * u),
                       theme::mul_alpha(pdeep, bvis), mid + 8.0f * u);
          theme::blade(dl, ImVec2(px0, row_top), ImVec2(px1, row_top + row_h), theme::mul_alpha(pc, bvis), mid);
        }
        // Buttons right-aligned at rx, an optional label after them.
        auto glyph_row = [&](const theme::Glyph* gl, int count, const char* label) {
          Type lt = theme::role(f, Role::Label, su);
          float w = 0.0f;
          for (int k = 0; k < count; ++k) w += theme::glyph_width(f, gl[k], gu) + (k ? gap : 0.0f);
          TextOpts lo;
          lo.tracking = lt.tracking;   // measured as drawn, so the label ends on the line (P19)
          const float lw = label ? theme::text_width(lt.font, lt.px, label, lo) + 10.0f * su : 0.0f;
          float x = rx - w - lw;
          for (int k = 0; k < count; ++k) {
            const bool outlined = gl[k] == theme::Glyph::L || gl[k] == theme::Glyph::R || gl[k] == theme::Glyph::Start;
            // On the Continue plate the START capsule is solid void with port-colour text (P18).
            const ImU32 solid = (primary && gl[k] == theme::Glyph::Start) ? tok::void_(ra) : 0;
            x += theme::draw_glyph(dl, f, gl[k], ImVec2(x, mid), gu, ra, nullptr, outlined ? bcol : 0, solid) + gap;
          }
          if (label) {
            const float cap = theme::cap_height(lt.font, lt.px);
            theme::draw_text(dl, lt, ImVec2(std::round(rx - lw + 10.0f * su), std::round(mid + cap * 0.5f)),
                             primary ? tok::void_(ra) : tok::haze(ra), label);
          }
          return w + lw;
        };
        const char* name = "CONTINUE";
        Type nt = theme::role(f, Role::DisplayM, u, 56.0f * K.s);
        ImU32 ncol = tok::mist(ra);
        float bw = 0.0f;
        switch (rows[i]) {
          case Continue: {
            const theme::Glyph gl[1] = {theme::Glyph::Start};
            bw = glyph_row(gl, 1, nullptr);
            nt = theme::role(f, Role::DisplayL, u, 68.0f * K.s);
            ncol = tok::void_(ra);
            break;
          }
          case Camera: {
            const theme::Glyph gl[1] = {theme::Glyph::C};
            bw = glyph_row(gl, 1, "ROTATE");
            name = "CAMERA";
            break;
          }
          case ZRow: {
            const theme::Glyph gl[1] = {theme::Glyph::Z};
            bw = glyph_row(gl, 1, z_retry ? nullptr : "HOLD");
            name = z_retry ? "RETRY" : "HIDE HUD";
            break;
          }
          case Quit: {
            const theme::Glyph gl[4] = {theme::Glyph::L, theme::Glyph::R, theme::Glyph::A, theme::Glyph::Start};
            bw = glyph_row(gl, 4, nullptr);
            name = "QUIT MATCH";
            ncol = tok::danger(ra);
            break;
          }
        }
        nt.tracking = 0.0f;
        // A name shrinks to fit before it comes within 24u of its buttons.
        const float nx = X(K.content_x) + dx;
        char fitted[24];
        Type nf = nt;
        nf.px = theme::fit_text(nt, name, TextOpts{}, (rx - bw - 24.0f * u) - nx, fitted, sizeof fitted);
        const float ncap = theme::cap_height(nf.font, nf.px);
        theme::draw_text(dl, nf, ImVec2(std::round(nx), std::round(mid + ncap * 0.5f)), ncol, fitted);
      }
    }
  }

  // ---- Viewfinder: four 64u brackets, 4u paper, inset 44u, snapping from 1.05 to 1 ----
  {
    float k = 1.0f, a = vis;
    if (!leaving) {
      const mo::Entrance e = mo::enter(st.age, mo::kBase, mo::kSnap);
      k = 1.0f + 0.05f * e.travel;
      a = e.alpha;
    }
    const ImVec2 c((g.pic_min.x + g.pic_max.x) * 0.5f, (g.pic_min.y + g.pic_max.y) * 0.5f);
    const Affine S = Affine::scale_about(c, k, k);
    const float in = 44.0f * u, arm = 64.0f * u, w = std::max(1.0f, std::round(4.0f * u));
    const ImU32 col = tok::paper(a * vis);
    const ImVec2 f0(g.pic_min.x + in, g.pic_min.y + in), f1(g.pic_max.x - in, g.pic_max.y - in);
    // When any plate comes within 12u of a bottom bracket, both bottom brackets rise so their corner
    // sits at y 800 (round 2, P14).
    float bottom_y = f1.y;
    if (hud) {
      const float grow = 12.0f * u;
      auto plate_near = [&](float x0, float x1, float y0, float y1) {
        for (int i = 0; i < 4; ++i) {
          const hud::PlateState& ps = hud->plate[i];
          if (!snap.hud_players[i].present || ps.bounds_max.x <= ps.bounds_min.x) continue;
          if (ps.bounds_min.x - grow < x1 && ps.bounds_max.x + grow > x0 && ps.bounds_min.y - grow < y1 && ps.bounds_max.y + grow > y0)
            return true;
        }
        return false;
      };
      if (plate_near(f0.x, f0.x + arm, f1.y - arm, f1.y) || plate_near(f1.x - arm, f1.x, f1.y - arm, f1.y)) bottom_y = g.uy(800.0f);
    }
    auto bracket = [&](ImVec2 corner, float sx, float sy) {
      theme::rect_m(dl, S, ImVec2(std::min(corner.x, corner.x + sx * arm), std::min(corner.y, corner.y + sy * w)),
                    ImVec2(std::max(corner.x, corner.x + sx * arm), std::max(corner.y, corner.y + sy * w)), col);
      theme::rect_m(dl, S, ImVec2(std::min(corner.x, corner.x + sx * w), std::min(corner.y, corner.y + sy * arm)),
                    ImVec2(std::max(corner.x, corner.x + sx * w), std::max(corner.y, corner.y + sy * arm)), col);
    };
    bracket(f0, 1, 1);
    bracket(ImVec2(f1.x, f0.y), -1, 1);
    bracket(ImVec2(f0.x, bottom_y), 1, -1);
    bracket(ImVec2(f1.x, bottom_y), -1, -1);

    // Top right: two pause bars and "FRAME n", with a 2u void outline: they sit on the
    // frozen picture beyond the blade (P10). A value: at full strength from frame 0 in every mode.
    const ImU32 rcol = tok::paper(vis);
    Type mt = theme::role(f, Role::MonoL, u);
    mt.font = theme::pick_font(f.jb500);
    char frame_txt[40];
    char grouped[24];
    group_digits(grouped, sizeof grouped, snap.match_frame);
    std::snprintf(frame_txt, sizeof frame_txt, "FRAME %s", grouped);
    const float w2 = theme::text_width(mt.font, mt.px, frame_txt, TextOpts{});
    const float right = g.pic_max.x - 84.0f * u;
    const float mid = g.uy(81.0f);
    const float cap = theme::cap_height(mt.font, mt.px);
    const float tx = std::round(right - w2);
    const float base = std::round(mid + cap * 0.5f);
    theme::Ink ink = theme::ink_over_game(std::max(1.0f, 2.0f * u), 0.0f);
    ink.shadow_col = 0;
    theme::draw_text(dl, mt, ImVec2(tx, base), rcol, frame_txt, TextOpts{}, Affine{}, &ink);
    const float bw = std::round(7.0f * u), bh = std::round(22.0f * u), gap = std::round(5.0f * u);
    const float o = std::max(1.0f, std::round(2.0f * u));
    const float bx = std::round(tx - 14.0f * u - bw * 2 - gap), by = std::round(mid - bh * 0.5f);
    dl->AddRectFilled(ImVec2(bx - o, by - o), ImVec2(bx + bw + o, by + bh + o), tok::void_(vis));
    dl->AddRectFilled(ImVec2(bx + bw + gap - o, by - o), ImVec2(bx + bw * 2 + gap + o, by + bh + o), tok::void_(vis));
    dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw, by + bh), rcol);
    dl->AddRectFilled(ImVec2(bx + bw + gap, by), ImVec2(bx + bw * 2 + gap, by + bh), rcol);
  }
}

}  // namespace gx::redesigned::pause
