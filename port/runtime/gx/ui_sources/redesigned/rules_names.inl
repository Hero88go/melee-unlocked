// "Main Stage" Rules and Name Entry screens (ABI v8: MuRuiRules, MuRuiNameEntry).
// Rules: the seven vanilla rows as slanted plates (the hovered one the signal plate with its value
// arrows), a match card summarising the rule set on the right. Name Entry: the name field with its
// cursor cell, the English keyboard as a 10 x 5 grid of plates, the vanilla button column (back,
// the three key sets, delete, random, OK) and the confirm bar under the keys.
// The game has no draw hook on either screen, so both views are opaque and cover the vanilla one.
// The kana key sets are left to the vanilla screen (the bundled faces have no kana).
// Pure presentation: reads MuRedesignedUiSnapshot, never writes to the game.
// Original clean-room code. SPDX-License-Identifier: GPL-2.0-or-later
// Included by redesigned_ui.cpp after theme.h and menus.inl.

namespace gx::redesigned::rules_names {

namespace mo = gx::redesigned::motion;
namespace tok = theme::tok;
namespace ms = menus::ms;
using theme::Glyph;
using theme::Role;
using theme::TextOpts;
using theme::Type;

struct State {
  uint8_t screen = MU_RUI_SCREEN_NONE;   // the screen the ages belong to
  float age = 0.0f;                      // since the screen appeared
  int sel = -1;                          // the last hovered row / key
  float sel_age = 10.0f;                 // since the hover moved
};

inline void reset(State& s) { s = State{}; }

inline void track(State& st, uint8_t screen, int sel, float dt) {
  const float cdt = mo::clamp_dt(dt);
  if (st.screen != screen) {
    st = State{};
    st.screen = screen;
    st.sel = sel;
    return;
  }
  st.age += cdt;
  st.sel_age += cdt;
  if (st.sel != sel) {
    st.sel = sel;
    st.sel_age = 0.0f;
  }
}

// The content's entrance (alpha, horizontal offset in u) for item `index`.
inline float enter_alpha(const State& st, int index) {
  if (mo::off()) return 1.0f;
  if (mo::reduced()) return mo::clamp01(st.age / mo::kReducedFade);
  return mo::clamp01((st.age - mo::stagger(index)) / 0.16f);
}
inline float enter_dx(const State& st, int index) {
  if (!mo::full()) return 0.0f;
  return (1.0f - mo::snap(mo::clamp01((st.age - mo::stagger(index)) / mo::kBase))) * 28.0f;
}

inline void draw_backdrop(ImDrawList* dl, const theme::SwissGrid& g) {
  ms::draw_radial_backdrop(dl, g.pic_min, g.pic_max, ImVec2(g.pic_min.x + g.W * 0.70f, g.pic_min.y + g.H * 0.44f),
                           g.W * 0.70f, g.H * 0.80f, theme::hex(0x1C2268), theme::hex(0x0F1334), tok::ink900());
  theme::blueprint_grid(dl, g.pic_min, g.pic_max, g.pic_min, g.u, 0.55f);
  ms::draw_vignette(dl, g.pic_min, g.pic_max);
  theme::registration_marks(dl, ImVec2(g.safe_x0, g.pic_min.y), ImVec2(g.safe_x1, g.pic_max.y), g.u, 1.0f);
}

// Eyebrow (signal rule + label) and the slanted screen title under it.
inline void draw_heading(ImDrawList* dl, const theme::Fonts& f, const theme::SwissGrid& g, float x, float eyebrow_y,
                         const char* eyebrow, const char* title, float title_u, float alpha) {
  const float u = g.u;
  const Type et = theme::role(f, Role::LabelL, u);
  TextOpts eo;
  eo.tracking = et.tracking;
  eo.upper = true;
  const float ecap = theme::cap_height(et.font, et.px);
  const float emid = eyebrow_y + ecap * 0.5f;
  dl->AddRectFilled(ImVec2(x, std::round(emid - g.stroke(1.0f))), ImVec2(x + 56.0f * u, std::round(emid + g.stroke(1.0f))),
                    tok::signal(alpha));
  theme::draw_text(dl, et, ImVec2(std::round(x + 72.0f * u), std::round(eyebrow_y + ecap)), tok::haze(alpha), eyebrow, eo);
  Type ht = theme::role(f, Role::DisplayL, u, title_u);
  ht.font = theme::pick_font(f.bc900);
  const float base = std::round(eyebrow_y + ecap + 16.0f * u + theme::cap_height(ht.font, ht.px));
  theme::draw_text(dl, ht, ImVec2(x + 5.0f * u, base + 5.0f * u), tok::void_(0.55f * alpha), title);
  theme::draw_text(dl, ht, ImVec2(x, base), tok::paper(alpha), title);
}

// A small left / right arrow (value stepper), pointing left when `dir` < 0.
inline void draw_arrow(ImDrawList* dl, ImVec2 c, float s, int dir, ImU32 col) {
  const float h = s * 0.5f;
  const ImVec2 tip(c.x + (float)dir * h * 0.75f, c.y);
  const ImVec2 b0(c.x - (float)dir * h * 0.75f, c.y - h), b1(c.x - (float)dir * h * 0.75f, c.y + h);
  dl->AddTriangleFilled(tip, b0, b1, col);
}

// ============================================================================================
// Rules
// ============================================================================================
inline const char* rules_mode_word(int mode) {
  switch (mode) {
    case 0: return "TIME";
    case 1: return "STOCK";
    case 2: return "COIN";
    case 3: return "BONUS";
    default: return "MELEE";
  }
}
inline const char* rules_stage_word(int s) {
  switch (s) {
    case 0: return "ON";
    case 1: return "RANDOM";
    case 2: return "ORDERED";
    case 3: return "TURNS";
    case 4: return "LOSER PICKS";
    default: return "ON";
  }
}
inline const char* rules_item_word(int freq) {
  switch (freq) {
    case 0: return "VERY LOW";
    case 1: return "LOW";
    case 2: return "MEDIUM";
    case 3: return "HIGH";
    case 4: return "VERY HIGH";
    default: return "OFF";
  }
}

inline const char* rules_row_label(const MuRuiRules& r, int row) {
  switch (row) {
    case MU_RUI_RULES_ROW_MODE: return "MODE";
    case MU_RUI_RULES_ROW_LIMIT: return r.mode == 1 ? "STOCK" : "TIME LIMIT";
    case MU_RUI_RULES_ROW_HANDICAP: return "HANDICAP";
    case MU_RUI_RULES_ROW_DAMAGE: return "DAMAGE RATIO";
    case MU_RUI_RULES_ROW_STAGE: return "STAGE SELECTION";
    case MU_RUI_RULES_ROW_ITEMS: return "ITEM SWITCH";
    default: return "ADDITIONAL RULES";
  }
}

inline const char* rules_row_desc(const MuRuiRules& r, int row) {
  switch (row) {
    case MU_RUI_RULES_ROW_MODE:
      switch (r.mode) {
        case 0: return "Most KOs when the clock runs out wins. Falls and self-destructs cost a point.";
        case 1: return "Last fighter with stock left wins.";
        case 2: return "Knock coins loose and collect them. Most coins at the end wins.";
        default: return "Points for style. Highest bonus total at the end wins.";
      }
    case MU_RUI_RULES_ROW_LIMIT:
      return r.mode == 1 ? "Stock each fighter starts with." : "Length of the match. No limit plays until you quit.";
    case MU_RUI_RULES_ROW_HANDICAP:
      return "Auto evens out damage after each match; On uses the handicap set on the select screen.";
    case MU_RUI_RULES_ROW_DAMAGE: return "Scales the knockback every hit deals.";
    case MU_RUI_RULES_ROW_STAGE: return "How the stage for the next match is chosen.";
    case MU_RUI_RULES_ROW_ITEMS: return "Item frequency and which items can appear.";
    default: return "Stock time limit, friendly fire, pause, score display and more.";
  }
}

inline void rules_row_value(const MuRuiRules& r, int row, char* out, size_t n) {
  switch (row) {
    case MU_RUI_RULES_ROW_MODE: std::snprintf(out, n, "%s", rules_mode_word(r.mode)); break;
    case MU_RUI_RULES_ROW_LIMIT:
      if (r.mode == 1) std::snprintf(out, n, "%d", (int)r.stock_count);
      else if (r.time_limit == 0) std::snprintf(out, n, "NO LIMIT");
      else std::snprintf(out, n, "%d MIN", (int)r.time_limit);
      break;
    case MU_RUI_RULES_ROW_HANDICAP:
      std::snprintf(out, n, "%s", r.handicap == 2 ? "ON" : (r.handicap == 1 ? "AUTO" : "OFF"));
      break;
    case MU_RUI_RULES_ROW_DAMAGE:
      std::snprintf(out, n, "\xC3\x97%d.%d", (int)r.damage_ratio / 10, (int)r.damage_ratio % 10);
      break;
    case MU_RUI_RULES_ROW_STAGE: std::snprintf(out, n, "%s", rules_stage_word(r.stage_sel)); break;
    case MU_RUI_RULES_ROW_ITEMS: std::snprintf(out, n, "%s", rules_item_word(r.item_freq == 0xFF ? -1 : r.item_freq)); break;
    default: std::snprintf(out, n, "OPEN"); break;
  }
}

inline void draw_rules(ImDrawList* dl, const theme::Fonts& f, State& st, const MuRedesignedUiSnapshot& snap,
                       ImVec2 pic_min, ImVec2 pic_max, float /*t*/, float dt) {
  if (!dl) return;
  const MuRuiRules& r = snap.rules;
  const int cursor = std::clamp((int)r.cursor_row, 0, MU_RUI_RULES_ROWS - 1);
  track(st, MU_RUI_SCREEN_RULES, cursor, dt);
  const theme::SwissGrid g = theme::compute_menu_grid(pic_min, pic_max);
  const float u = g.u;
  const float a0 = enter_alpha(st, 0);

  draw_backdrop(dl, g);
  ms::draw_top_chrome(dl, f, g, snap, r.is_tournament ? "TOURNAMENT / RULES" : "VS. MODE / RULES", nullptr, false);

  const float x0 = std::round(g.safe_x0 + g.menu_margin);
  const float x_right = std::round(g.safe_x1 - g.menu_margin);
  const bool card = !g.is_narrow;
  const float list_x1 = card ? std::round(g.ux(1160.0f)) : x_right;
  draw_heading(dl, f, g, x0, g.uy(132.0f), r.is_tournament ? "TOURNAMENT RULES" : "MATCH RULES", "RULES", 96.0f, a0);

  // ---- Rows ----
  int rows[MU_RUI_RULES_ROWS];
  int count = 0;
  for (int i = 0; i < MU_RUI_RULES_ROWS; ++i)
    if (!((r.row_hidden_mask >> i) & 1u) || i == cursor) rows[count++] = i;
  const float top = g.uy(296.0f);
  const float bottom = g.uy(g.is_narrow ? 940.0f : 964.0f);
  const float gap = 12.0f * u;
  const float row_h = std::min(84.0f * u, std::floor((bottom - top - gap * (float)(count - 1)) / (float)std::max(1, count)));
  const Type lt = theme::role(f, Role::Title, u, 30.0f);
  const Type vt = theme::role(f, Role::Heading, u, 40.0f);
  TextOpts lo;
  lo.upper = true;
  TextOpts vo;
  vo.tabular = true;
  for (int k = 0; k < count; ++k) {
    const int row = rows[k];
    const bool sel = (row == cursor);
    const float a = enter_alpha(st, k + 1);
    const float dx = enter_dx(st, k + 1) * u;
    const float y0 = std::round(top + (float)k * (row_h + gap));
    const float y1 = std::round(y0 + row_h);
    const float mid = (y0 + y1) * 0.5f;
    const float rx0 = x0 + dx + (sel ? 0.0f : 18.0f * u);
    const float rx1 = list_x1 + dx;
    const bool is_link = (row == MU_RUI_RULES_ROW_ITEMS || row == MU_RUI_RULES_ROW_EXTRA);
    if (sel) {
      ms::draw_signal_plate(dl, rx0, y0, rx1, y1, u, a);
    } else {
      theme::blade_shadowed(dl, ImVec2(rx0, y0), ImVec2(rx1, y1), tok::ink800(0.94f * a), ImVec2(6.0f * u, 6.0f * u),
                            tok::void_(0.45f * a), mid);
      theme::blade_outline(dl, ImVec2(rx0, y0), ImVec2(rx1, y1), tok::ink500(0.7f * a), g.stroke(1.0f), mid);
    }
    const ImU32 label_col = sel ? tok::signal_ink(a) : tok::mist(a);
    const ImU32 value_col = sel ? tok::signal_ink(a) : tok::paper(a);
    const float lcap = theme::cap_height(lt.font, lt.px);
    const float lx = rx0 + 34.0f * u + (y1 - mid) * theme::kTanSlant;
    theme::draw_text(dl, lt, ImVec2(std::round(lx), std::round(mid + lcap * 0.5f)), label_col, rules_row_label(r, row), lo);

    char val[32];
    rules_row_value(r, row, val, sizeof val);
    const float vcap = theme::cap_height(vt.font, vt.px);
    const float vw = theme::text_width(vt.font, vt.px, val, vo);
    const float right_pad = (sel ? 84.0f : 40.0f) * u;
    const float vx = rx1 - right_pad - vw - (y1 - mid) * theme::kTanSlant;
    theme::draw_text(dl, vt, ImVec2(std::round(vx), std::round(mid + vcap * 0.5f)), value_col, val, vo);
    if (sel && !is_link) {
      // The vanilla row wraps both ways: arrows on both sides of the value.
      const float as = 18.0f * u;
      draw_arrow(dl, ImVec2(std::round(vx - 22.0f * u), std::round(mid)), as, -1, tok::signal_ink(a));
      draw_arrow(dl, ImVec2(std::round(vx + vw + 22.0f * u), std::round(mid)), as, +1, tok::signal_ink(a));
    } else if (is_link) {
      // Opens a page: a chevron after the value.
      draw_arrow(dl, ImVec2(std::round(vx + vw + 22.0f * u), std::round(mid)), 16.0f * u, +1,
                 sel ? tok::signal_ink(a) : tok::haze(a));
    }
  }

  // ---- Match card (16:9 and wider) ----
  if (card) {
    const float a = enter_alpha(st, count + 1);
    const float cx0 = std::round(g.ux(1236.0f));
    const float cx1 = x_right;
    const float cy0 = top;
    const float cy1 = std::round(g.uy(964.0f));
    theme::plate(dl, ImVec2(cx0 + 8.0f * u, cy0 + 8.0f * u), ImVec2(cx1 + 8.0f * u, cy1 + 8.0f * u), tok::void_(0.5f * a));
    theme::plate(dl, ImVec2(cx0, cy0), ImVec2(cx1, cy1), tok::ink800(0.96f * a));
    dl->AddRect(ImVec2(cx0, cy0), ImVec2(cx1, cy1), tok::ink600(0.85f * a), 0.0f, 0, g.stroke(1.5f));
    theme::plate(dl, ImVec2(cx0, cy0), ImVec2(cx1, cy0 + 6.0f * u), tok::signal(a));

    const float px = cx0 + 32.0f * u;
    const Type mt = theme::role(f, Role::Mono, u, 15.0f);
    TextOpts mo_o;
    mo_o.upper = true;
    theme::draw_text(dl, mt, ImVec2(px, std::round(cy0 + 50.0f * u)), tok::haze(a), "MATCH CARD", mo_o);

    // The headline: "4 STOCK", "8 MIN TIME", "COIN", "BONUS".
    char big[24], unit[24];
    if (r.mode == 1) {
      std::snprintf(big, sizeof big, "%d", (int)r.stock_count);
      std::snprintf(unit, sizeof unit, "%s", r.stock_count == 1 ? "STOCK" : "STOCKS");
    } else {
      if (r.time_limit == 0) std::snprintf(big, sizeof big, "\xE2\x88\x9E");
      else std::snprintf(big, sizeof big, "%d", (int)r.time_limit);
      std::snprintf(unit, sizeof unit, "MIN %s", rules_mode_word(r.mode));
    }
    Type bt = theme::role(f, Role::DisplayXL, u, 190.0f);
    bt.font = theme::pick_font(f.bc900);
    TextOpts bo;
    bo.tabular = true;
    const float bbase = std::round(cy0 + 240.0f * u);
    const float bw = theme::draw_text(dl, bt, ImVec2(px + 5.0f * u, bbase + 5.0f * u), tok::void_(0.6f * a), big, bo);
    theme::draw_text(dl, bt, ImVec2(px, bbase), tok::signal(a), big, bo);
    const Type ut = theme::role(f, Role::Heading, u, 48.0f);
    theme::draw_text(dl, ut, ImVec2(std::round(px + bw + 18.0f * u), bbase), tok::paper(a), unit);

    // Facts: label left, value right, a hairline between.
    struct Fact { const char* label; char value[28]; };
    Fact facts[5];
    int nf = 0;
    facts[nf].label = "MODE";
    std::snprintf(facts[nf++].value, sizeof facts[0].value, "%s", rules_mode_word(r.mode));
    facts[nf].label = "HANDICAP";
    rules_row_value(r, MU_RUI_RULES_ROW_HANDICAP, facts[nf++].value, sizeof facts[0].value);
    facts[nf].label = "DAMAGE";
    rules_row_value(r, MU_RUI_RULES_ROW_DAMAGE, facts[nf++].value, sizeof facts[0].value);
    if (!r.is_tournament) {
      facts[nf].label = "STAGE";
      rules_row_value(r, MU_RUI_RULES_ROW_STAGE, facts[nf++].value, sizeof facts[0].value);
    }
    facts[nf].label = "ITEMS";
    if (r.item_freq == 0xFF || r.items_on_count == 0) std::snprintf(facts[nf++].value, sizeof facts[0].value, "OFF");
    else std::snprintf(facts[nf++].value, sizeof facts[0].value, "%s \xC2\xB7 %d ON", rules_item_word(r.item_freq), (int)r.items_on_count);
    const Type ft = theme::role(f, Role::LabelL, u);
    TextOpts fo;
    fo.tracking = ft.tracking;
    fo.upper = true;
    const Type fv = theme::role(f, Role::Title, u, 28.0f);
    float fy = cy0 + 300.0f * u;
    const float fcap = theme::cap_height(fv.font, fv.px);
    for (int i = 0; i < nf; ++i) {
      dl->AddRectFilled(ImVec2(px, std::round(fy)), ImVec2(cx1 - 32.0f * u, std::round(fy) + g.stroke(1.0f)), tok::ink500(0.8f * a));
      const float base = std::round(fy + 22.0f * u + fcap);
      theme::draw_text(dl, ft, ImVec2(px, base), tok::haze(a), facts[i].label, fo);
      const float w = theme::text_width(fv.font, fv.px, facts[i].value);
      theme::draw_text(dl, fv, ImVec2(std::round(cx1 - 32.0f * u - w), base), tok::paper(a), facts[i].value);
      fy += 52.0f * u;
    }
    dl->AddRectFilled(ImVec2(px, std::round(fy)), ImVec2(cx1 - 32.0f * u, std::round(fy) + g.stroke(1.0f)), tok::ink500(0.8f * a));

    // The hovered row's description under the facts, in the room left above the card's foot.
    const Type dt_t = theme::role(f, Role::Body, u, 20.0f);
    const float desc_y = std::round(fy + 26.0f * u);
    const int desc_lines = std::clamp((int)((cy1 - 20.0f * u - desc_y) / (28.0f * u)), 1, 3);
    ms::draw_wrapped_text(dl, dt_t, ImVec2(px, desc_y), cx1 - px - 32.0f * u, 28.0f * u, desc_lines,
                          tok::mist(a), rules_row_desc(r, cursor));
  } else {
    // 4:3: the description under the rows.
    const Type dt_t = theme::role(f, Role::Body, u, 20.0f);
    ms::draw_wrapped_text(dl, dt_t, ImVec2(x0, std::round(g.uy(956.0f))), x_right - x0, 26.0f * u, 1,
                          tok::mist(a0), rules_row_desc(r, cursor));
  }

  // ---- Footer ----
  const bool link = (cursor == MU_RUI_RULES_ROW_ITEMS || cursor == MU_RUI_RULES_ROW_EXTRA);
  ms::FooterPrompt prompts[4];
  int np = 0;
  if (link) {
    prompts[np].g1 = Glyph::A;
    prompts[np++].label = "OPEN";
  } else {
    prompts[np].g1 = Glyph::StickLR;
    prompts[np++].label = "CHANGE";
  }
  prompts[np].g1 = Glyph::Stick;
  prompts[np++].label = "MOVE";
  prompts[np].g1 = Glyph::B;
  prompts[np++].label = "BACK";
  prompts[np].g1 = Glyph::Start;
  prompts[np++].label = "DONE";
  ms::draw_footer_bar(dl, f, g, prompts, np, "MAIN STAGE \xC2\xB7 RULES");
}

// ============================================================================================
// Name Entry
// ============================================================================================
inline const char* name_button_label(int sel) {
  switch (sel) {
    case MU_RUI_NAME_SEL_BACK: return "BACK";
    case MU_RUI_NAME_SEL_HIRA: return "HIRAGANA";
    case MU_RUI_NAME_SEL_KATA: return "KATAKANA";
    case MU_RUI_NAME_SEL_ABC: return "ABC";
    case MU_RUI_NAME_SEL_ERASE: return "DELETE";
    case MU_RUI_NAME_SEL_RANDOM: return "RANDOM";
    default: return "OK";
  }
}

inline void draw_name_entry(ImDrawList* dl, const theme::Fonts& f, State& st, const MuRedesignedUiSnapshot& snap,
                            ImVec2 pic_min, ImVec2 pic_max, float t, float dt) {
  if (!dl) return;
  const MuRuiNameEntry& n = snap.name_entry;
  // Kana key sets (and their variant picker) stay vanilla, whole screen (DIRECTION principle 8).
  if (n.mode != 2 || n.variant_open) {
    reset(st);
    return;
  }
  const int sel = (int)n.selection;
  track(st, MU_RUI_SCREEN_NAME_ENTRY, sel, dt);
  const theme::SwissGrid g = theme::compute_menu_grid(pic_min, pic_max);
  const float u = g.u;
  const float a0 = enter_alpha(st, 0);

  draw_backdrop(dl, g);
  ms::draw_top_chrome(dl, f, g, snap, n.code_mode ? "ONLINE / CONNECT CODE" : "VS. MODE / NAME ENTRY", nullptr, false);

  const float x0 = std::round(g.safe_x0 + g.menu_margin);
  const float x_right = std::round(g.safe_x1 - g.menu_margin);
  const float col_w = (g.is_narrow ? 236.0f : 290.0f) * u;
  const float col_x0 = x_right - col_w;
  const float kb_x1 = std::round(col_x0 - 36.0f * u);

  draw_heading(dl, f, g, x0, g.uy(132.0f), n.code_mode ? "ENTER CONNECT CODE" : "NEW NAME TAG",
               n.code_mode ? "CONNECT CODE" : "NAME ENTRY", 72.0f, a0);

  // ---- Name field: one cell per glyph, the cursor cell under a signal bar ----
  const int max_len = std::clamp((int)n.max_len, 1, 8);
  const float field_y0 = g.uy(262.0f), field_y1 = g.uy(392.0f);
  const float cell_gap = 14.0f * u;
  const float cell_w = std::min(120.0f * u, (kb_x1 - x0 - 380.0f * u - cell_gap * (float)(max_len - 1)) / (float)max_len);
  {
    const float a = enter_alpha(st, 1);
    const float fx1 = x0 + cell_w * (float)max_len + cell_gap * (float)(max_len - 1) + 48.0f * u;
    theme::plate(dl, ImVec2(x0 + 8.0f * u, field_y0 + 8.0f * u), ImVec2(fx1 + 8.0f * u, field_y1 + 8.0f * u), tok::void_(0.5f * a));
    theme::plate(dl, ImVec2(x0, field_y0), ImVec2(fx1, field_y1), tok::ink800(0.96f * a));
    dl->AddRect(ImVec2(x0, field_y0), ImVec2(fx1, field_y1), tok::ink600(0.85f * a), 0.0f, 0, g.stroke(1.5f));
    theme::plate(dl, ImVec2(x0, field_y0), ImVec2(x0 + 8.0f * u, field_y1), tok::signal(a));
    Type ct = theme::role(f, Role::DisplayL, u, 84.0f);
    ct.font = theme::pick_font(f.bc800);
    const float ccap = theme::cap_height(ct.font, ct.px);
    const int len = std::clamp((int)n.text_len, 0, max_len);
    const int cur = std::clamp((int)n.cursor_pos, 0, max_len - 1);
    // A full name keeps its cursor on the last cell (the next glyph replaces it).
    const bool blink_on = mo::off() || mo::reduced() || std::fmod(std::max(0.0f, t), 1.0f) < 0.6f;
    for (int i = 0; i < max_len; ++i) {
      const float cx0 = x0 + 24.0f * u + (float)i * (cell_w + cell_gap);
      const float cx1 = cx0 + cell_w;
      const float base = std::round(field_y1 - 34.0f * u);
      const bool is_cur = (i == cur);
      dl->AddRectFilled(ImVec2(cx0, base + 12.0f * u), ImVec2(cx1, base + 12.0f * u + g.stroke(is_cur ? 6.0f : 2.0f)),
                        is_cur ? tok::signal(a * (blink_on ? 1.0f : 0.35f)) : tok::ink500(a));
      if (i < len) {
        char glyph[2] = {n.text[i], 0};
        if (n.glyph_kana_mask & (1u << i)) {
          theme::diamond(dl, ImVec2((cx0 + cx1) * 0.5f, base - ccap * 0.5f), 22.0f * u, tok::mist(a));
        } else {
          const float w = theme::text_width(ct.font, ct.px, glyph);
          theme::draw_text(dl, ct, ImVec2(std::round((cx0 + cx1) * 0.5f - w * 0.5f), base), tok::paper(a), glyph);
        }
      }
    }
    // Saved name tags count to the field's right.
    const Type mt = theme::role(f, Role::Mono, u, 15.0f);
    TextOpts mo_o;
    mo_o.upper = true;
    char cnt[40];
    std::snprintf(cnt, sizeof cnt, "%d / %d", len, max_len);
    theme::draw_text(dl, mt, ImVec2(std::round(fx1 + 24.0f * u), std::round(field_y0 + 40.0f * u)), tok::haze(a), cnt, mo_o);
    if (!n.code_mode) {
      std::snprintf(cnt, sizeof cnt, "%d SAVED TAGS", (int)n.saved_count);
      theme::draw_text(dl, mt, ImVec2(std::round(fx1 + 24.0f * u), std::round(field_y0 + 70.0f * u)), tok::haze(a), cnt, mo_o);
      // The first saved tags as chips under it.
      float chip_x = std::round(fx1 + 24.0f * u);
      const float chip_b = std::round(field_y1 - 4.0f * u);
      for (int i = 0; i < (int)n.saved_shown && i < 8; ++i) {
        char tag[16];
        ms::upper_ascii(tag, sizeof tag, n.saved_names[i]);
        if (!tag[0]) continue;
        const Type ctt = theme::role(f, Role::Title, u, 18.0f);
        const float w = theme::text_width(ctt.font, ctt.px, tag) + 24.0f * u;
        if (chip_x + w > kb_x1) break;
        theme::draw_chip(dl, f, tag, ImVec2(chip_x, chip_b), u, tok::ink600(a), tok::mist(a), 30.0f, 18.0f);
        chip_x += w + 10.0f * u;
      }
    }
  }

  // ---- Keyboard: 10 x 5 plates ----
  const float kb_y0 = g.uy(426.0f);
  const float kb_y1 = g.uy(896.0f);
  const float kgap = 10.0f * u;
  const float key_w = (kb_x1 - x0 - kgap * 9.0f) / 10.0f;
  const float key_h = (kb_y1 - kb_y0 - kgap * 4.0f) / 5.0f;
  Type kt = theme::role(f, Role::Heading, u, 46.0f);
  kt.font = theme::pick_font(f.bc800);
  kt.slant = false;
  const float kcap = theme::cap_height(kt.font, kt.px);
  const int sel_row = sel < MU_RUI_NAME_KEYS ? (int)n.key_row : -1;
  const int sel_col = sel < MU_RUI_NAME_KEYS ? (int)n.key_col : -1;
  for (int row = 0; row < 5; ++row) {
    for (int col = 0; col < 10; ++col) {
      char c = mu_rui_name_key_char(row, col);
      if (row == 2 && col == 9 && n.hash_key) c = '#';
      const bool blank = (c == ' ');
      const bool is_sel = (row == sel_row && col == sel_col);
      const float a = enter_alpha(st, 2 + row);
      const float kx0 = std::round(x0 + (float)col * (key_w + kgap));
      const float ky0 = std::round(kb_y0 + (float)row * (key_h + kgap));
      const ImVec2 ka(kx0, ky0), kb(std::round(kx0 + key_w), std::round(ky0 + key_h));
      if (is_sel) {
        const float pop = mo::full() ? (1.0f - mo::snap(mo::clamp01(st.sel_age / mo::kFast))) * 4.0f * u : 0.0f;
        theme::plate(dl, ImVec2(ka.x + 8.0f * u, ka.y + 8.0f * u), ImVec2(kb.x + 8.0f * u, kb.y + 8.0f * u), tok::signal_deep(a));
        theme::plate(dl, ImVec2(ka.x - pop, ka.y - pop), ImVec2(kb.x + pop, kb.y + pop), tok::signal(a));
      } else if (blank) {
        dl->AddRect(ka, kb, tok::ink600(0.55f * a), 0.0f, 0, g.stroke(1.0f));
      } else {
        theme::plate(dl, ImVec2(ka.x + 5.0f * u, ka.y + 5.0f * u), ImVec2(kb.x + 5.0f * u, kb.y + 5.0f * u), tok::void_(0.45f * a));
        theme::plate(dl, ka, kb, tok::ink800(0.95f * a));
        dl->AddRect(ka, kb, tok::ink500(0.7f * a), 0.0f, 0, g.stroke(1.0f));
      }
      if (!blank) {
        const char s[2] = {c, 0};
        const float w = theme::text_width(kt.font, kt.px, s);
        theme::draw_text(dl, kt, ImVec2(std::round((ka.x + kb.x) * 0.5f - w * 0.5f), std::round((ka.y + kb.y) * 0.5f + kcap * 0.5f)),
                         is_sel ? tok::signal_ink(a) : tok::paper(a), s);
      }
    }
  }

  // ---- Confirm bar under the keys (selection 0x39) ----
  {
    const float a = enter_alpha(st, 7);
    const float by0 = std::round(kb_y1 + 18.0f * u), by1 = std::round(g.uy(978.0f));
    const bool on = (sel == MU_RUI_NAME_SEL_OK + 1);
    const float mid = (by0 + by1) * 0.5f;
    if (on) ms::draw_signal_plate(dl, x0, by0, kb_x1, by1, u, a);
    else {
      theme::blade(dl, ImVec2(x0, by0), ImVec2(kb_x1, by1), tok::ink800(0.94f * a), mid);
      theme::blade_outline(dl, ImVec2(x0, by0), ImVec2(kb_x1, by1), tok::ink500(0.7f * a), g.stroke(1.0f), mid);
    }
    const Type bt = theme::role(f, Role::Title, u, 28.0f);
    TextOpts bo;
    bo.upper = true;
    const float bcap = theme::cap_height(bt.font, bt.px);
    const char* label = n.code_mode ? "CONFIRM CODE" : "CONFIRM NAME";
    const float w = theme::text_width(bt.font, bt.px, label, bo);
    theme::draw_text(dl, bt, ImVec2(std::round((x0 + kb_x1) * 0.5f - w * 0.5f), std::round(mid + bcap * 0.5f)),
                     on ? tok::signal_ink(a) : tok::mist(a), label, bo);
  }

  // ---- Button column: the vanilla order, top to bottom (0x32 .. 0x38) ----
  {
    const int kButtons = 7;
    const float cy0 = kb_y0, cy1 = std::round(g.uy(978.0f));
    const float bgap = 10.0f * u;
    const float bh = (cy1 - cy0 - bgap * (float)(kButtons - 1)) / (float)kButtons;
    const Type bt = theme::role(f, Role::Title, u, 26.0f);
    TextOpts bo;
    bo.upper = true;
    const float bcap = theme::cap_height(bt.font, bt.px);
    for (int i = 0; i < kButtons; ++i) {
      const int id = MU_RUI_NAME_SEL_BACK + i;
      const bool on = (sel == id);
      const bool is_mode = (id >= MU_RUI_NAME_SEL_HIRA && id <= MU_RUI_NAME_SEL_ABC);
      const bool mode_cur = is_mode && (id - MU_RUI_NAME_SEL_HIRA) == (int)n.mode;
      const float a = enter_alpha(st, 2 + i);
      const float by0 = std::round(cy0 + (float)i * (bh + bgap));
      const float by1 = std::round(by0 + bh);
      const float mid = (by0 + by1) * 0.5f;
      const float bx0 = col_x0 + (on ? 0.0f : 14.0f * u);
      if (on) {
        ms::draw_signal_plate(dl, bx0, by0, x_right, by1, u, a);
      } else if (id == MU_RUI_NAME_SEL_OK) {
        theme::blade(dl, ImVec2(bx0, by0), ImVec2(x_right, by1), tok::paper(0.92f * a), mid);
      } else {
        theme::blade(dl, ImVec2(bx0, by0), ImVec2(x_right, by1), tok::ink800(0.94f * a), mid);
        theme::blade_outline(dl, ImVec2(bx0, by0), ImVec2(x_right, by1), mode_cur ? tok::signal(0.9f * a) : tok::ink500(0.7f * a),
                             g.stroke(mode_cur ? 2.5f : 1.0f), mid);
      }
      const ImU32 col = on ? tok::signal_ink(a) : (id == MU_RUI_NAME_SEL_OK ? tok::void_(a) : (mode_cur ? tok::signal(a) : tok::mist(a)));
      theme::draw_text(dl, bt, ImVec2(std::round(bx0 + 26.0f * u + (by1 - mid) * theme::kTanSlant), std::round(mid + bcap * 0.5f)), col,
                       name_button_label(id), bo);
      if (mode_cur && !on) {
        theme::diamond(dl, ImVec2(std::round(x_right - 30.0f * u), std::round(mid)), 10.0f * u, tok::signal(a));
      }
    }
  }

  // ---- Footer ----
  ms::FooterPrompt prompts[4];
  int np = 0;
  prompts[np].g1 = Glyph::A;
  prompts[np++].label = "ENTER";
  prompts[np].g1 = Glyph::B;
  prompts[np++].label = "DELETE";
  prompts[np].g1 = Glyph::Stick;
  prompts[np++].label = "MOVE";
  prompts[np].g1 = Glyph::Start;
  prompts[np++].label = "CONFIRM";
  char right[48];
  if (n.port < 4) std::snprintf(right, sizeof right, "P%d \xC2\xB7 MAIN STAGE", (int)n.port + 1);
  else std::snprintf(right, sizeof right, "MAIN STAGE \xC2\xB7 NAME ENTRY");
  ms::draw_footer_bar(dl, f, g, prompts, np, right);
}

}  // namespace gx::redesigned::rules_names
