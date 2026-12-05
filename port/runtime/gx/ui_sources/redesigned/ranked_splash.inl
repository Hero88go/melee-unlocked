// "Main Stage" Ranked Set, Rank Reveal, and Online VS Splash (docs/redesigned-ui/DIRECTION.md 6.8).
// - Ranked Set Screen: facing 520u doors, 300u legal stage strike strip (STRUCK / DSR / DRAFT /
//   FROZEN), 54u instruction line + tabular countdown tick, seamless Loading Band hand-off.
// - Rank Reveal: centered 1.2x Player Card, 700ms tabular rating roll, punch delta blade,
//   slanted rank-name swap wipe, skippable from frame 0.
// - VS Splash: full-height port blades meeting on an 18u paper diagonal, 620u HD 3D fighters
//   with hard drop shadow, giant center VS (220u + 12u void outline), 1v1 and 2v2 Doubles.
// Pure presentation: reads MuRedesignedUiSnapshot, never writes to the game.
// Original clean-room code. SPDX-License-Identifier: GPL-2.0-or-later
// Included by redesigned_ui.cpp after theme.h, assets.inl, and menus.inl.

namespace gx::redesigned::ranked {

namespace mo = gx::redesigned::motion;
namespace tok = theme::tok;
namespace ms = menus::ms;
using theme::Affine;
using theme::Role;
using theme::TextOpts;
using theme::Type;

struct RankedAnimState {
  uint8_t active_screen = MU_RUI_SCREEN_NONE;
  float age = 0.0f;
  int last_seconds_left = -1;
  float tick_age = 10.0f;
};

inline void reset(RankedAnimState& s) { s = RankedAnimState{}; }

inline void step_anim(RankedAnimState& st, uint8_t screen, int seconds_left, float dt) {
  const float cdt = mo::clamp_dt(dt);
  if (st.active_screen != screen) {
    st.active_screen = screen;
    st.age = 0.0f;
    st.last_seconds_left = seconds_left;
    st.tick_age = 10.0f;
  } else {
    st.age += cdt;
    if (seconds_left >= 0 && seconds_left != st.last_seconds_left) {
      st.last_seconds_left = seconds_left;
      st.tick_age = 0.0f;
    } else if (st.tick_age < 10.0f) {
      st.tick_age += cdt;
    }
  }
}

inline void format_ranked_name(char* out, size_t n, const MuRuiRankedPlayer& p, int fallback_idx) {
  if (p.name[0]) {
    ms::upper_ascii(out, n, p.name);
    return;
  }
  if (p.code[0]) {
    ms::upper_ascii(out, n, p.code);
    return;
  }
  std::snprintf(out, n, "PLAYER %d", fallback_idx + 1);
}

inline void draw_ranked_door(ImDrawList* dl, const theme::Fonts& fonts, assets::DiscAssetBank& bank,
                             const MuRuiRankedPlayer& rp, int seat_idx, bool is_turn, bool any_turn,
                             bool is_right, ImVec2 a, ImVec2 b, float u, float alpha) {
  const int port = (rp.port < 4) ? (int)rp.port : seat_idx;
  const int team = (rp.team >= 0) ? (int)rp.team : -1;
  const float door_a = alpha * ((any_turn && !is_turn) ? 0.70f : 1.0f);

  const ImU32 c_top = theme::port_bright(port, team, false, door_a);
  const ImU32 c_bot = theme::port_deep(port, team, false, door_a);

  // Hard drop shadow
  theme::plate(dl, ImVec2(a.x + 8.0f * u, a.y + 8.0f * u), ImVec2(b.x + 8.0f * u, b.y + 8.0f * u),
               tok::void_(0.55f * door_a));

  // Port gradient fill + halftone
  ms::draw_port_gradient_rect(dl, a, b, c_top, c_bot);
  theme::halftone(dl, ImVec2(a.x, a.y + (b.y - a.y) * 0.45f), b, u, 0.14f * door_a, true);

  // Ghost numeral behind portrait
  {
    char num[4];
    std::snprintf(num, sizeof num, "%d", port + 1);
    Type gt = theme::role(fonts, Role::DisplayXL, u, 300.0f);
    gt.font = theme::pick_font(fonts.bc900);
    const float nw = theme::text_width(gt.font, gt.px, num);
    const float gx = is_right ? (b.x - nw - 18.0f * u) : (a.x + 18.0f * u);
    theme::draw_text(dl, gt, ImVec2(gx, a.y + 286.0f * u), tok::void_(0.15f * door_a), num);
  }

  // HD 3D fighter portrait with hard (10,10)u silhouette shadow
  if (rp.char_kind < 26) {
    ImTextureData* tex = bank.csp_portrait(rp.char_kind, rp.costume);
    const float px0 = is_right ? (a.x + 16.0f * u) : (a.x + 110.0f * u);
    const float px1 = is_right ? (b.x - 110.0f * u) : (b.x - 16.0f * u);
    ms::draw_fighter_portrait_shadowed(dl, tex, ImVec2(px0, a.y + 18.0f * u),
                                       ImVec2(px1, b.y - 72.0f * u), u, door_a, 10.0f);
  }

  // Top bar: Port chip + Rank label + rating
  {
    const float bar_h = 46.0f * u;
    theme::plate(dl, a, ImVec2(b.x, a.y + bar_h), tok::void_(0.42f * door_a));
    const float chip_bot = a.y + 38.0f * u;
    const char* pl = theme::port_label(port, false);
    float cx = a.x + 16.0f * u;
    cx += theme::draw_chip(dl, fonts, pl, ImVec2(cx, chip_bot), u,
                           tok::void_(door_a), tok::paper(door_a), 30.0f, 20.0f) + 10.0f * u;
    if (rp.rank_label[0]) {
      char rlbl[32];
      ms::upper_ascii(rlbl, sizeof rlbl, rp.rank_label);
      cx += theme::draw_chip(dl, fonts, rlbl, ImVec2(cx, chip_bot), u,
                             tok::signal(door_a), tok::signal_ink(door_a), 30.0f, 18.0f) + 10.0f * u;
    }
    if (std::isfinite(rp.rating) && rp.rating > 0.0f) {
      char rbuf[24];
      std::snprintf(rbuf, sizeof rbuf, "%.0f ELO", rp.rating);
      const Type mt = theme::role(fonts, Role::Mono, u, 16.0f);
      TextOpts to; to.tabular = true;
      const float rw = theme::text_width(mt.font, mt.px, rbuf, to);
      theme::draw_text(dl, mt, ImVec2(std::round(b.x - 16.0f * u - rw), std::round(a.y + 30.0f * u)),
                       tok::paper(door_a), rbuf, to);
    }
  }

  // Fighter series eyebrow + slanted display name above bottom bar
  {
    const float bar_h = 74.0f * u;
    const float name_y = b.y - bar_h - 14.0f * u;
    const char* fname = (rp.char_kind < 26) ? theme::fighter_info(rp.char_kind).upper_name : "SELECTING";
    const char* series = (rp.char_kind < 26) ? theme::fighter_info(rp.char_kind).series_name : "RANKED SET";

    const Type eb = theme::role(fonts, Role::Mono, u, 15.0f);
    Type nt = theme::role(fonts, Role::DisplayXL, u, 68.0f);
    nt.font = theme::pick_font(fonts.bc900);
    const float max_w = (b.x - a.x) - 36.0f * u;
    const float nw = theme::text_width(nt.font, nt.px, fname);
    if (nw > max_w && nw > 1.0f) {
      nt = theme::role(fonts, Role::DisplayXL, u, std::max(34.0f, 68.0f * (max_w / nw)));
      nt.font = theme::pick_font(fonts.bc900);
    }
    const float tx = a.x + 20.0f * u;
    theme::draw_text(dl, eb, ImVec2(tx, name_y - 60.0f * u), tok::void_(0.78f * door_a), series);
    theme::draw_text(dl, nt, ImVec2(tx + 5.0f * u, name_y + 5.0f * u), tok::void_(0.55f * door_a), fname);
    theme::draw_text(dl, nt, ImVec2(tx, name_y), tok::paper(door_a), fname);

    // Bottom identity strip: player tag + connect code + turn pill
    const ImVec2 bot_a(a.x, b.y - bar_h);
    theme::plate(dl, bot_a, b, tok::ink900(0.94f * door_a));
    theme::plate(dl, bot_a, ImVec2(b.x, bot_a.y + 2.0f * u),
                 is_turn ? tok::signal(door_a) : tok::ink500(0.75f * door_a));

    char pname[32];
    format_ranked_name(pname, sizeof pname, rp, seat_idx);
    const Type pt = theme::role(fonts, Role::Title, u, 28.0f);
    const Type ct = theme::role(fonts, Role::Mono, u, 16.0f);
    theme::draw_text(dl, pt, ImVec2(a.x + 20.0f * u, bot_a.y + 34.0f * u), tok::paper(door_a), pname);
    if (rp.code[0]) {
      theme::draw_text(dl, ct, ImVec2(a.x + 20.0f * u, bot_a.y + 58.0f * u), tok::haze(door_a), rp.code);
    }
    if (is_turn) {
      const char* act_txt = "ACTIVE TURN";
      const float aw = 136.0f * u;
      theme::draw_chip(dl, fonts, act_txt, ImVec2(b.x - aw - 16.0f * u, b.y - 18.0f * u), u,
                       tok::signal(door_a), tok::signal_ink(door_a), 32.0f, 18.0f);
    }
  }

  // Outer frame: 6u signal edge on active turn, 2u ink-500 otherwise
  if (is_turn) {
    dl->AddRect(a, b, tok::signal(door_a), 0.0f, 0, 6.0f * u);
  } else {
    dl->AddRect(a, b, tok::ink500(0.85f * door_a), 0.0f, 0, 2.0f * u);
  }
}

// =================================================================================================
// 6.8A — Ranked Set Screen (Stage Strikes & Counterpicks)
// =================================================================================================
inline void draw_ranked_setup(ImDrawList* dl, const theme::Fonts& fonts, assets::DiscAssetBank& bank,
                              RankedAnimState& st, const MuRedesignedUiSnapshot& snap,
                              ImVec2 pic_min, ImVec2 pic_max, float t, float dt) {
  if (!dl) return;
  const MuRuiRankedSet& rs = snap.ranked_set;
  step_anim(st, MU_RUI_SCREEN_RANKED_SETUP, (int)rs.seconds_left, dt);

  const theme::SwissGrid g = theme::compute_menu_grid(pic_min, pic_max);
  const float u = g.u;
  const float enter_a = mo::off() ? 1.0f : mo::clamp01(st.age / mo::kFast);

  // Architectural ground + blueprint grid
  theme::plate(dl, pic_min, pic_max, tok::ink900());
  theme::blueprint_grid(dl, pic_min, pic_max, pic_min, u, 0.55f);
  theme::registration_marks(dl, ImVec2(g.safe_x0, pic_min.y), ImVec2(g.safe_x1, pic_max.y), u, 0.85f);

  // ---- 1. Top Set Header Bar (GAME N · BEST OF M + Score Pips) ----
  {
    const float hy0 = g.uy(28.0f);
    const float hy1 = g.uy(92.0f);
    const float hx0 = g.ux(64.0f);
    const float hx1 = g.ux(g.is_narrow ? 1376.0f : 1856.0f);
    const float hcx = (hx0 + hx1) * 0.5f;

    theme::draw_chip(dl, fonts, "RANKED SET", ImVec2(hx0, hy1 - 12.0f * u), u,
                     tok::signal(enter_a), tok::signal_ink(enter_a), 38.0f, 22.0f);

    char game_lbl[48];
    const int gnum = (rs.game_num > 0) ? (int)rs.game_num : 1;
    const int bo = (rs.best_of > 0) ? (int)rs.best_of : 3;
    std::snprintf(game_lbl, sizeof game_lbl, "GAME %d  ·  BEST OF %d", gnum, bo);
    const Type gt = theme::role(fonts, Role::Heading, u, 34.0f);
    const float gw = theme::text_width(gt.font, gt.px, game_lbl);
    theme::draw_text(dl, gt, ImVec2(std::round(hcx - gw * 0.5f), std::round(hy0 + 42.0f * u)),
                     tok::paper(enter_a), game_lbl);

    // Score pips flanking the center game label
    const int to_win = (bo / 2) + 1;
    for (int side = 0; side < 2; ++side) {
      const ImU32 scol = theme::port_bright(rs.players[side].port < 4 ? rs.players[side].port : side,
                                            -1, false, enter_a);
      for (int k = 0; k < to_win; ++k) {
        const float offset = gw * 0.5f + 26.0f * u + (float)k * 24.0f * u;
        const float px = (side == 0) ? (hcx - offset - 18.0f * u) : (hcx + offset);
        const bool won = (k < (int)rs.score[side]);
        theme::blade(dl, ImVec2(px, hy0 + 18.0f * u), ImVec2(px + 18.0f * u, hy0 + 40.0f * u),
                     won ? scol : tok::ink700(enter_a), hy0 + 40.0f * u);
        if (!won) {
          theme::blade_outline(dl, ImVec2(px, hy0 + 18.0f * u), ImVec2(px + 18.0f * u, hy0 + 40.0f * u),
                               tok::ink500(enter_a), 1.5f * u, hy0 + 40.0f * u);
        }
      }
    }

    // Right-side set score numerals
    char score_txt[24];
    std::snprintf(score_txt, sizeof score_txt, "%d — %d", (int)rs.score[0], (int)rs.score[1]);
    const Type st_t = theme::role(fonts, Role::Heading, u, 36.0f);
    TextOpts to; to.tabular = true;
    const float sw = theme::text_width(st_t.font, st_t.px, score_txt, to);
    theme::draw_text(dl, st_t, ImVec2(std::round(hx1 - sw), std::round(hy0 + 42.0f * u)),
                     tok::paper(enter_a), score_txt, to);
  }

  // ---- 2. Facing 520u Doors (DIRECTION 6.8) ----
  {
    const float door_y0 = g.uy(108.0f);
    const float door_h = 460.0f * u; // fits cleanly above the 300u strike strip at y 594u
    const float door_y1 = door_y0 + door_h;
    const float margin_x = g.ux(64.0f);
    const float right_x = g.ux(g.is_narrow ? 1376.0f : 1856.0f);
    const float center_gap = (g.is_narrow ? 88.0f : 140.0f) * u;
    const float door_w = ((right_x - margin_x) - center_gap) * 0.5f;

    const bool any_turn = (rs.whose_turn == 0 || rs.whose_turn == 1);
    draw_ranked_door(dl, fonts, bank, rs.players[0], 0, rs.whose_turn == 0, any_turn, false,
                     ImVec2(margin_x, door_y0), ImVec2(margin_x + door_w, door_y1), u, enter_a);
    draw_ranked_door(dl, fonts, bank, rs.players[1], 1, rs.whose_turn == 1, any_turn, true,
                     ImVec2(right_x - door_w, door_y0), ImVec2(right_x, door_y1), u, enter_a);

    // Center "VS" medallion between the two facing doors
    const float mid_x = (margin_x + right_x) * 0.5f;
    const float mid_y = (door_y0 + door_y1) * 0.5f;
    Type vst = theme::role(fonts, Role::DisplayXL, u, 76.0f);
    vst.font = theme::pick_font(fonts.bc900);
    const float vw = theme::text_width(vst.font, vst.px, "VS");
    const float vcap = theme::cap_height(vst.font, vst.px);
    theme::draw_text(dl, vst, ImVec2(std::round(mid_x - vw * 0.5f + 5.0f * u), std::round(mid_y + vcap * 0.5f + 5.0f * u)),
                     tok::void_(0.6f * enter_a), "VS");
    theme::draw_text(dl, vst, ImVec2(std::round(mid_x - vw * 0.5f), std::round(mid_y + vcap * 0.5f)),
                     tok::paper(enter_a), "VS");
  }

  // ---- 3. Enlarged 300u Legal Stage Strike Strip ----
  {
    const int count = std::clamp((int)rs.stage_count, 1, 6);
    const float sx0 = g.ux(64.0f);
    const float sx1 = g.ux(g.is_narrow ? 1376.0f : 1856.0f);
    const float sy0 = g.uy(594.0f);
    const float strip_h = 286.0f * u;
    const float sy1 = sy0 + strip_h;
    const float gap = 16.0f * u;
    const float card_w = ((sx1 - sx0) - (float)(count - 1) * gap) / (float)count;

    for (int k = 0; k < count; ++k) {
      const uint8_t stkind = rs.stage_kinds[k];
      const int icon = ms::stage_icon_from_stkind(stkind);
      const auto& sinfo = theme::stage_info_by_icon(icon >= 0 ? icon : 29);

      const bool struck0 = (rs.struck_mask[0] & (1u << k)) != 0;
      const bool struck1 = (rs.struck_mask[1] & (1u << k)) != 0;
      const bool struck = struck0 || struck1 || ((rs.struck_all_mask & (1u << k)) != 0);
      const bool dsr = (rs.dsr_mask & (1u << k)) != 0;
      const bool draft = (rs.draft_mask & (1u << k)) != 0;
      const bool hovered = (rs.stage_cursor == k);
      const bool frozen = (rs.frozen_stadium != 0 && stkind == 0x03);
      const bool picked = (rs.picked_stage_kind != 0xFF && rs.picked_stage_kind == stkind);

      const float cx0 = sx0 + (float)k * (card_w + gap);
      const float lift = hovered ? (-8.0f * u) : 0.0f;
      const ImVec2 a(cx0, sy0 + lift), b(cx0 + card_w, sy1 + lift);

      // Hard shadow
      theme::plate(dl, ImVec2(a.x + (hovered ? 10.0f : 6.0f) * u, a.y + (hovered ? 10.0f : 6.0f) * u),
                   ImVec2(b.x + (hovered ? 10.0f : 6.0f) * u, b.y + (hovered ? 10.0f : 6.0f) * u),
                   tok::void_(0.55f * enter_a));

      // Stage artwork thumbnail
      const float card_a = (struck || dsr) ? (0.36f * enter_a) : enter_a;
      ImTextureData* tex = (icon >= 0 && icon < 29) ? bank.stage_preview(icon) : nullptr;
      theme::plate(dl, a, b, tok::ink800(enter_a));
      if (tex && tex->Width > 0) {
        ms::draw_image_clipped_cover(dl, tex, a, ImVec2(b.x, b.y - 54.0f * u), tok::paper(card_a));
      } else {
        ms::draw_port_gradient_rect(dl, a, ImVec2(b.x, b.y - 54.0f * u),
                                    theme::rgba(sinfo.r1, sinfo.g1, sinfo.b1, card_a),
                                    theme::rgba(sinfo.r2, sinfo.g2, sinfo.b2, card_a));
      }

      // Bottom dark name ribbon
      const ImVec2 rib_a(a.x, b.y - 54.0f * u);
      theme::plate(dl, rib_a, b, tok::ink900(0.95f * enter_a));
      Type nt = theme::role(fonts, Role::Title, u, 24.0f);
      const float n_max = card_w - 20.0f * u;
      if (theme::text_width(nt.font, nt.px, sinfo.short_name) > n_max) {
        nt = theme::role(fonts, Role::Title, u, 19.0f);
      }
      const float ncap = theme::cap_height(nt.font, nt.px);
      theme::draw_text(dl, nt, ImVec2(a.x + 12.0f * u, std::round((rib_a.y + b.y) * 0.5f + ncap * 0.5f)),
                       (struck || dsr) ? tok::haze(enter_a) : tok::paper(enter_a), sinfo.short_name);

      // Top-left chips: STARTER / CP / FROZEN / DRAFT
      float chip_x = a.x + 10.0f * u;
      const float chip_bot = a.y + 34.0f * u;
      if (frozen) {
        chip_x += theme::draw_chip(dl, fonts, "FROZEN", ImVec2(chip_x, chip_bot), u,
                                   tok::frost(enter_a), tok::void_(enter_a), 24.0f, 15.0f) + 6.0f * u;
      } else if (stkind == 0x03) {
        chip_x += theme::draw_chip(dl, fonts, "CP", ImVec2(chip_x, chip_bot), u,
                                   tok::blueprint(enter_a), tok::paper(enter_a), 24.0f, 15.0f) + 6.0f * u;
      }
      if (draft && !struck) {
        theme::draw_chip(dl, fonts, "DRAFT", ImVec2(chip_x, chip_bot), u,
                         tok::signal(enter_a), tok::signal_ink(enter_a), 24.0f, 15.0f);
      }

      // DSR hatch + badge
      if (dsr && !struck) {
        theme::hatch(dl, a, rib_a, 4.0f * u, 14.0f * u, tok::warn(0.32f * enter_a));
        theme::draw_chip(dl, fonts, "DSR", ImVec2(a.x + (card_w - 64.0f * u) * 0.5f, (a.y + rib_a.y) * 0.5f + 16.0f * u),
                         u, tok::warn(enter_a), tok::void_(enter_a), 32.0f, 20.0f);
      }

      // STRUCK slash in striker's port colour + STRUCK stamp
      if (struck) {
        const int striker = struck0 ? 0 : (struck1 ? 1 : -1);
        const ImU32 slash_col = (striker >= 0)
            ? theme::port_bright(rs.players[striker].port < 4 ? rs.players[striker].port : striker, -1, false, enter_a)
            : tok::danger(enter_a);
        dl->AddLine(ImVec2(a.x + 14.0f * u, rib_a.y - 14.0f * u),
                    ImVec2(b.x - 14.0f * u, a.y + 14.0f * u), tok::void_(0.85f * enter_a), 14.0f * u);
        dl->AddLine(ImVec2(a.x + 14.0f * u, rib_a.y - 14.0f * u),
                    ImVec2(b.x - 14.0f * u, a.y + 14.0f * u), slash_col, 8.0f * u);
        const float stamp_w = 104.0f * u;
        theme::draw_chip(dl, fonts, "STRUCK",
                         ImVec2(a.x + (card_w - stamp_w) * 0.5f, (a.y + rib_a.y) * 0.5f + 16.0f * u),
                         u, slash_col, tok::void_(enter_a), 32.0f, 20.0f);
      }

      // Border priority: picked -> ok, hovered/draft -> signal, default -> ink500
      if (picked) {
        dl->AddRect(a, b, tok::ok(enter_a), 0.0f, 0, 5.0f * u);
      } else if (hovered || draft) {
        dl->AddRect(a, b, tok::signal(enter_a), 0.0f, 0, 4.0f * u);
      } else {
        dl->AddRect(a, b, tok::ink500(0.85f * enter_a), 0.0f, 0, 1.5f * u);
      }
    }
  }

  // ---- 4. Bottom Instruction Line (54u) + Tabular Countdown Tick ----
  {
    const float iy0 = g.uy(908.0f);
    const float iy1 = g.uy(1008.0f);
    const float ix0 = g.ux(64.0f);
    const float ix1 = g.ux(g.is_narrow ? 1376.0f : 1856.0f);

    theme::plate(dl, ImVec2(ix0 + 6.0f * u, iy0 + 6.0f * u), ImVec2(ix1 + 6.0f * u, iy1 + 6.0f * u),
                 tok::void_(0.50f * enter_a));
    theme::plate(dl, ImVec2(ix0, iy0), ImVec2(ix1, iy1), tok::ink800(0.96f * enter_a));
    dl->AddRect(ImVec2(ix0, iy0), ImVec2(ix1, iy1), tok::ink500(0.85f * enter_a), 0.0f, 0, 1.5f * u);

    const int turn = (rs.whose_turn == 0 || rs.whose_turn == 1) ? (int)rs.whose_turn : 0;
    const ImU32 edge_col = (rs.action == MU_RUI_RANKED_ACT_DISCONNECT)
        ? tok::danger(enter_a)
        : theme::port_bright(rs.players[turn].port < 4 ? rs.players[turn].port : turn, -1, false, enter_a);
    theme::plate(dl, ImVec2(ix0, iy0), ImVec2(ix0 + 10.0f * u, iy1), edge_col);

    char actor[32];
    format_ranked_name(actor, sizeof actor, rs.players[turn], turn);
    char instr[128];
    ImU32 instr_col = tok::paper(enter_a);
    switch (rs.action) {
      case MU_RUI_RANKED_ACT_STRIKE: {
        const int n = std::max(1, (int)rs.strikes_left);
        std::snprintf(instr, sizeof instr, "%s STRIKES %d %s", actor, n, n == 1 ? "STAGE" : "STAGES");
        break;
      }
      case MU_RUI_RANKED_ACT_PICK_STAGE:
        std::snprintf(instr, sizeof instr, "%s PICKS STAGE", actor);
        break;
      case MU_RUI_RANKED_ACT_PICK_CHAR:
        std::snprintf(instr, sizeof instr, "%s COUNTERPICKS FIGHTER", actor);
        break;
      case MU_RUI_RANKED_ACT_PICK_COLOR:
        std::snprintf(instr, sizeof instr, "RESOLVE COSTUME COLLISION");
        break;
      case MU_RUI_RANKED_ACT_DISCONNECT:
        std::snprintf(instr, sizeof instr, "OPPONENT DISCONNECTED");
        instr_col = tok::danger(enter_a);
        break;
      default:
        std::snprintf(instr, sizeof instr, "WAITING FOR OPPONENT");
        instr_col = tok::mist(enter_a);
        break;
    }

    Type it = theme::role(fonts, Role::Heading, u, 52.0f);
    it.font = theme::pick_font(fonts.bc800);
    const float icap = theme::cap_height(it.font, it.px);
    const float imid = (iy0 + iy1) * 0.5f;
    theme::draw_text(dl, it, ImVec2(ix0 + 30.0f * u, std::round(imid + icap * 0.5f)), instr_col, instr);

    // Tabular countdown on the right: warn <10s, danger + 1.12x beat tick <5s
    if (rs.seconds_left >= 0) {
      char tbuf[16];
      std::snprintf(tbuf, sizeof tbuf, "%02d", (int)rs.seconds_left);
      const bool is_danger = (rs.seconds_left < 5);
      const bool is_warn = (rs.seconds_left < 10);
      const ImU32 tcol = is_danger ? tok::danger(enter_a) : (is_warn ? tok::warn(enter_a) : tok::paper(enter_a));
      const float beat = (is_danger && !mo::off() && !mo::reduced() && st.tick_age < 0.18f)
          ? (1.0f + 0.12f * (1.0f - mo::snap(st.tick_age / 0.18f))) : 1.0f;
      Type tt = theme::role(fonts, Role::DisplayXL, u, 60.0f * beat);
      tt.font = theme::pick_font(fonts.bc900);
      TextOpts to; to.tabular = true;
      const float tw = theme::text_width(tt.font, tt.px, tbuf, to);
      const float tcap = theme::cap_height(tt.font, tt.px);
      theme::draw_text(dl, tt, ImVec2(std::round(ix1 - 28.0f * u - tw), std::round(imid + tcap * 0.5f)),
                       tcol, tbuf, to);
    }

    // Footer button legend
    const float fy = g.uy(1042.0f);
    float px = ix0;
    const auto draw_prompt = [&](theme::Glyph gl, const char* txt) {
      px += theme::draw_glyph(dl, fonts, gl, ImVec2(px, fy), u, enter_a) + 8.0f * u;
      const Type pt = theme::role(fonts, Role::Mono, u, 16.0f);
      const float cap = theme::cap_height(pt.font, pt.px);
      px += theme::draw_text(dl, pt, ImVec2(px, std::round(fy + cap * 0.5f)), tok::mist(enter_a), txt) + 22.0f * u;
    };
    draw_prompt(theme::Glyph::StickLR, "SELECT STAGE");
    draw_prompt(theme::Glyph::A, rs.action == MU_RUI_RANKED_ACT_PICK_STAGE ? "PICK" : "STRIKE");
    draw_prompt(theme::Glyph::B, "UNDO DRAFT");
  }

  // ---- 5. Seamless Loading Band Hand-off when Stage is Picked ----
  if (rs.picked_stage_kind != 0xFF) {
    const int icon = ms::stage_icon_from_stkind(rs.picked_stage_kind);
    ms::draw_loading_band_screen(dl, fonts, bank, snap, icon >= 0 ? icon : 24,
                                 std::max(0.0f, st.age - 0.1f), t, pic_min, pic_max);
  }
}

// =================================================================================================
// 6.8B — Post-Set Rank Reveal (1.2x Centered Player Card)
// =================================================================================================
inline void draw_rank_reveal(ImDrawList* dl, const theme::Fonts& fonts, assets::DiscAssetBank& bank,
                             RankedAnimState& st, const MuRedesignedUiSnapshot& snap,
                             ImVec2 pic_min, ImVec2 pic_max, float /*t*/, float dt) {
  if (!dl) return;
  const MuRuiRankedSet& rs = snap.ranked_set;
  step_anim(st, MU_RUI_SCREEN_RANK_REVEAL, -1, dt);

  const theme::SwissGrid g = theme::compute_menu_grid(pic_min, pic_max);
  const float u = g.u;

  theme::plate(dl, pic_min, pic_max, tok::ink900());
  theme::blueprint_grid(dl, pic_min, pic_max, pic_min, u, 0.55f);
  theme::registration_marks(dl, ImVec2(g.safe_x0, pic_min.y), ImVec2(g.safe_x1, pic_max.y), u, 0.85f);

  const float enter_t = mo::off() ? 1.0f
      : (mo::reduced() ? mo::clamp01(st.age / mo::kReducedFade) : mo::snap(mo::clamp01(st.age / mo::kSlow)));
  const float card_a = mo::reduced() ? enter_t : 1.0f;

  // Determine direction (promotion / gain / drop / neutral)
  const bool has_ratings = std::isfinite(rs.reveal_old_rating) && std::isfinite(rs.reveal_new_rating);
  const float delta_f = has_ratings ? (rs.reveal_new_rating - rs.reveal_old_rating) : 0.0f;
  const int delta_i = (int)std::lround(delta_f);
  const bool promoted = (rs.reveal_new_rank_id > rs.reveal_old_rank_id);
  const bool demoted = (rs.reveal_new_rank_id < rs.reveal_old_rank_id);
  const ImU32 accent = promoted ? tok::signal(card_a)
                     : (delta_i > 0 ? tok::ok(card_a)
                     : (delta_i < 0 ? tok::danger(card_a) : tok::blueprint(card_a)));

  // Decorative slanted diagonal band behind the card
  {
    const float by0 = g.uy(360.0f);
    const float by1 = g.uy(720.0f);
    theme::plate(dl, ImVec2(pic_min.x, by0), ImVec2(pic_max.x, by1), tok::ink800(0.45f * card_a));
    theme::plate(dl, ImVec2(pic_min.x, by0), ImVec2(pic_max.x, by0 + 2.0f * u), theme::mul_alpha(accent, 0.45f));
    theme::plate(dl, ImVec2(pic_min.x, by1 - 2.0f * u), ImVec2(pic_max.x, by1), theme::mul_alpha(accent, 0.45f));
  }

  // Centered 1.2x Player Card
  const float card_w = (g.is_narrow ? 820.0f : 920.0f) * u;
  const float card_h = 480.0f * u;
  const float cx = (pic_min.x + pic_max.x) * 0.5f;
  const float cy = (pic_min.y + pic_max.y) * 0.5f;
  const float slide_y = mo::reduced() ? 0.0f : (1.0f - enter_t) * 44.0f * u;
  const ImVec2 a(std::round(cx - card_w * 0.5f), std::round(cy - card_h * 0.5f + slide_y));
  const ImVec2 b(a.x + card_w, a.y + card_h);

  // Hard shadow + card plate + 8u left accent bar
  theme::plate(dl, ImVec2(a.x + 14.0f * u, a.y + 14.0f * u), ImVec2(b.x + 14.0f * u, b.y + 14.0f * u),
               tok::void_(0.60f * card_a));
  theme::plate(dl, a, b, tok::ink800(0.98f * card_a));
  dl->AddRect(a, b, tok::ink500(0.9f * card_a), 0.0f, 0, 2.0f * u);
  theme::plate(dl, a, ImVec2(a.x + 10.0f * u, b.y), accent);

  // Local player portrait column on the left side of the card
  const int lp_idx = (rs.local_port < 4 && rs.players[rs.local_port].present) ? (int)rs.local_port : 0;
  const MuRuiRankedPlayer& lp = rs.players[lp_idx];
  const float left_w = 270.0f * u;
  {
    const ImVec2 pa(a.x + 10.0f * u, a.y), pb(a.x + 10.0f * u + left_w, b.y);
    const int port = (lp.port < 4) ? (int)lp.port : 0;
    ms::draw_port_gradient_rect(dl, pa, pb, theme::port_bright(port, -1, false, card_a),
                                theme::port_deep(port, -1, false, card_a));
    theme::halftone(dl, ImVec2(pa.x, pa.y + card_h * 0.4f), pb, u, 0.14f * card_a, true);
    if (lp.char_kind < 26) {
      ImTextureData* tex = bank.csp_portrait(lp.char_kind, lp.costume);
      ms::draw_fighter_portrait_shadowed(dl, tex, ImVec2(pa.x + 8.0f * u, pa.y + 16.0f * u),
                                         ImVec2(pb.x - 8.0f * u, pb.y - 68.0f * u), u, card_a, 10.0f);
    }
    char pname[32];
    format_ranked_name(pname, sizeof pname, lp, lp_idx);
    theme::plate(dl, ImVec2(pa.x, pb.y - 64.0f * u), pb, tok::void_(0.72f * card_a));
    const Type pt = theme::role(fonts, Role::Title, u, 26.0f);
    theme::draw_text(dl, pt, ImVec2(pa.x + 16.0f * u, pb.y - 34.0f * u), tok::paper(card_a), pname);
    if (lp.code[0]) {
      const Type ct = theme::role(fonts, Role::Mono, u, 15.0f);
      theme::draw_text(dl, ct, ImVec2(pa.x + 16.0f * u, pb.y - 12.0f * u), tok::haze(card_a), lp.code);
    }
  }

  // Right data column: Eyebrow, 700ms tabular rating roll, punch delta blade, rank-name swap wipe
  const float rx0 = a.x + left_w + 46.0f * u;
  const float rx1 = b.x - 36.0f * u;
  {
    const char* eyebrow = rs.reveal_note[0] ? rs.reveal_note
        : (promoted ? "PROMOTED" : (demoted ? "RANK UPDATED" : "RANKED RESULT"));
    char eb_up[64];
    ms::upper_ascii(eb_up, sizeof eb_up, eyebrow);
    const Type ebt = theme::role(fonts, Role::Mono, u, 18.0f);
    theme::draw_text(dl, ebt, ImVec2(rx0, a.y + 52.0f * u), accent, eb_up);

    // 700ms tabular rating roll (DIRECTION 6.8)
    const float roll_t = mo::off() ? 1.0f : mo::snap(mo::clamp01((st.age - 0.14f) / 0.70f));
    const float shown_r = has_ratings
        ? (rs.reveal_old_rating + (rs.reveal_new_rating - rs.reveal_old_rating) * roll_t)
        : 0.0f;
    char rbuf[32];
    if (has_ratings) std::snprintf(rbuf, sizeof rbuf, "%.0f", shown_r);
    else std::snprintf(rbuf, sizeof rbuf, "UNRATED");

    Type rt = theme::role(fonts, Role::DisplayXL, u, 128.0f);
    rt.font = theme::pick_font(fonts.bc900);
    TextOpts to; to.tabular = true;
    const float rbase = a.y + 194.0f * u;
    theme::draw_text(dl, rt, ImVec2(rx0 + 6.0f * u, rbase + 6.0f * u), tok::void_(0.55f * card_a), rbuf, to);
    const float rw = theme::draw_text(dl, rt, ImVec2(rx0, rbase), tok::paper(card_a), rbuf, to);

    // Delta blade pops with punch after roll settles
    if (has_ratings) {
      const float pop_t = mo::off() ? 1.0f
          : (mo::reduced() ? mo::clamp01((st.age - 0.2f) / mo::kReducedFade) : mo::punch(mo::clamp01((st.age - 0.52f) / 0.22f)));
      if (pop_t > 0.01f) {
        char dbuf[20];
        std::snprintf(dbuf, sizeof dbuf, "%+d", delta_i);
        const ImU32 dcol = (delta_i >= 0) ? tok::ok(card_a * pop_t) : tok::danger(card_a * pop_t);
        theme::draw_chip(dl, fonts, dbuf, ImVec2(rx0 + rw + 22.0f * u, rbase - 14.0f * u), u,
                         dcol, tok::void_(card_a * pop_t), 48.0f, 34.0f);
      }
    }

    // Slanted rank-name swap wipe (DIRECTION 6.8: signal up, haze down)
    const float swap_y0 = a.y + 244.0f * u;
    const float swap_h = 84.0f * u;
    const float swap_y1 = swap_y0 + swap_h;
    const float swap_t = mo::off() ? 1.0f : mo::clamp01((st.age - 0.65f) / 0.34f);
    const bool show_new = (swap_t >= 0.5f) || (rs.reveal_old_label[0] == '\0');
    const char* shown_rank = show_new
        ? (rs.reveal_new_label[0] ? rs.reveal_new_label : (lp.rank_label[0] ? lp.rank_label : "RANKED"))
        : rs.reveal_old_label;
    char rank_up[32];
    ms::upper_ascii(rank_up, sizeof rank_up, shown_rank);

    theme::blade(dl, ImVec2(rx0, swap_y0), ImVec2(rx1, swap_y1), tok::ink900(0.95f * card_a), swap_y1);
    theme::blade_outline(dl, ImVec2(rx0, swap_y0), ImVec2(rx1, swap_y1),
                         show_new ? accent : tok::ink500(card_a), 2.0f * u, swap_y1);

    Type rnt = theme::role(fonts, Role::DisplayXL, u, 56.0f);
    rnt.font = theme::pick_font(fonts.bc900);
    const float rncap = theme::cap_height(rnt.font, rnt.px);
    theme::draw_text(dl, rnt, ImVec2(rx0 + 24.0f * u, std::round((swap_y0 + swap_y1) * 0.5f + rncap * 0.5f)),
                     show_new ? (promoted ? tok::signal(card_a) : tok::paper(card_a)) : tok::mist(card_a),
                     rank_up);

    // Wipe bar sweeps across during swap (Full motion only)
    if (!mo::off() && !mo::reduced() && swap_t > 0.0f && swap_t < 1.0f &&
        (promoted || demoted || std::strcmp(rs.reveal_old_label, rs.reveal_new_label) != 0)) {
      const float wx = rx0 + (rx1 - rx0) * mo::snap(swap_t);
      const float ww = 42.0f * u;
      const ImU32 wcol = demoted ? tok::haze(0.95f) : tok::signal(0.95f);
      theme::blade(dl, ImVec2(wx - ww * 0.5f, swap_y0), ImVec2(wx + ww * 0.5f, swap_y1), wcol, swap_y1);
    }

    // Placement or rank progress bar
    const float bar_y = a.y + 368.0f * u;
    const Type lt = theme::role(fonts, Role::Mono, u, 16.0f);
    char sub[64];
    if (!rs.reveal_placed && rs.reveal_matches > 0) {
      std::snprintf(sub, sizeof sub, "PLACEMENT MATCHES  %d / 5", (int)rs.reveal_matches);
    } else if (rs.reveal_old_label[0] && rs.reveal_new_label[0] &&
               std::strcmp(rs.reveal_old_label, rs.reveal_new_label) != 0) {
      std::snprintf(sub, sizeof sub, "%s  ->  %s", rs.reveal_old_label, rs.reveal_new_label);
    } else {
      std::snprintf(sub, sizeof sub, "SLIPPI RANKED  ·  SET COMPLETE");
    }
    theme::draw_text(dl, lt, ImVec2(rx0, bar_y), tok::haze(card_a), sub);

    const float pb_y0 = bar_y + 18.0f * u;
    const float pb_h = 12.0f * u;
    theme::plate(dl, ImVec2(rx0, pb_y0), ImVec2(rx1, pb_y0 + pb_h), tok::ink700(card_a));
    const float prog = !rs.reveal_placed
        ? std::clamp((float)rs.reveal_matches / 5.0f, 0.0f, 1.0f)
        : std::clamp(std::fmod(std::max(0.0f, shown_r), 100.0f) / 100.0f, 0.08f, 1.0f);
    theme::plate(dl, ImVec2(rx0, pb_y0), ImVec2(rx0 + (rx1 - rx0) * prog, pb_y0 + pb_h), accent);

    // Skip prompt (skippable from frame 0)
    const float py = b.y - 30.0f * u;
    float px = rx0;
    px += theme::draw_glyph(dl, fonts, theme::Glyph::A, ImVec2(px, py), u, card_a) + 8.0f * u;
    const float cap = theme::cap_height(lt.font, lt.px);
    px += theme::draw_text(dl, lt, ImVec2(px, std::round(py + cap * 0.5f)), tok::mist(card_a), "CONTINUE") + 24.0f * u;
    px += theme::draw_glyph(dl, fonts, theme::Glyph::Start, ImVec2(px, py), u, card_a) + 8.0f * u;
    theme::draw_text(dl, lt, ImVec2(px, std::round(py + cap * 0.5f)), tok::mist(card_a), "SKIP");
  }
}

// =================================================================================================
// 6.8C — Online VS Splash (Diagonal Paper Split Blades + 620u HD 3D Fighters + Giant VS)
// =================================================================================================
inline void draw_vs_splash(ImDrawList* dl, const theme::Fonts& fonts, assets::DiscAssetBank& bank,
                           RankedAnimState& st, const MuRedesignedUiSnapshot& snap,
                           ImVec2 pic_min, ImVec2 pic_max, float /*t*/, float dt) {
  if (!dl) return;
  const MuRuiRankedSet& rs = snap.ranked_set;
  step_anim(st, MU_RUI_SCREEN_VS_SPLASH, -1, dt);

  const theme::SwissGrid g = theme::compute_menu_grid(pic_min, pic_max);
  const float u = g.u;
  const float cx = (pic_min.x + pic_max.x) * 0.5f;
  const float cy = (pic_min.y + pic_max.y) * 0.5f;

  // Slide in from both sides (slow/snap with 6u overshoot in Full motion)
  const float raw_t = mo::off() ? 1.0f
      : (mo::reduced() ? mo::clamp01(st.age / mo::kReducedFade) : mo::clamp01(st.age / mo::kSlow));
  const float slide_t = (mo::off() || mo::reduced()) ? raw_t : mo::snap(raw_t);
  const float overshoot = (!mo::off() && !mo::reduced() && raw_t > 0.72f && raw_t < 1.0f)
      ? (6.0f * u * std::sin(((raw_t - 0.72f) / 0.28f) * 3.14159265f)) : 0.0f;
  const float alpha = mo::reduced() ? raw_t : 1.0f;
  const float dx_in = mo::reduced() ? 0.0f : ((1.0f - slide_t) * 620.0f * u - overshoot);

  // Base ink-900 backdrop
  theme::plate(dl, pic_min, pic_max, tok::ink900());

  const bool doubles = (rs.is_teams != 0 && rs.player_count >= 4);
  const MuRuiRankedPlayer& pL0 = rs.players[0];
  const MuRuiRankedPlayer& pR0 = rs.players[doubles ? 2 : 1];

  const int portL = (pL0.port < 4) ? (int)pL0.port : 0;
  const int teamL = (doubles && pL0.team >= 0) ? (int)pL0.team : -1;
  const int portR = (pR0.port < 4) ? (int)pR0.port : 1;
  const int teamR = (doubles && pR0.team >= 0) ? (int)pR0.team : -1;

  const float slant_half = (pic_max.y - pic_min.y) * theme::kTanSlant * 0.5f;
  const float sep_top = cx + slant_half;
  const float sep_bot = cx - slant_half;

  // ---- 1. Left & Right Full-Height Port Blades ----
  auto draw_half_blade = [&](bool is_right, ImU32 c_top, ImU32 c_bot, float dx_shift) {
    ImVec2 pts[4];
    if (!is_right) {
      pts[0] = ImVec2(pic_min.x - 20.0f - dx_shift, pic_min.y);
      pts[1] = ImVec2(sep_top - dx_shift, pic_min.y);
      pts[2] = ImVec2(sep_bot - dx_shift, pic_max.y);
      pts[3] = ImVec2(pic_min.x - 20.0f - dx_shift, pic_max.y);
    } else {
      pts[0] = ImVec2(sep_top + dx_shift, pic_min.y);
      pts[1] = ImVec2(pic_max.x + 20.0f + dx_shift, pic_min.y);
      pts[2] = ImVec2(pic_max.x + 20.0f + dx_shift, pic_max.y);
      pts[3] = ImVec2(sep_bot + dx_shift, pic_max.y);
    }
    dl->PrimReserve(6, 4);
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    const ImDrawIdx idx = (ImDrawIdx)dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(pts[0], uv, c_top);
    dl->PrimWriteVtx(pts[1], uv, c_top);
    dl->PrimWriteVtx(pts[2], uv, c_bot);
    dl->PrimWriteVtx(pts[3], uv, c_bot);
    dl->PrimWriteIdx(idx + 0); dl->PrimWriteIdx(idx + 1); dl->PrimWriteIdx(idx + 2);
    dl->PrimWriteIdx(idx + 0); dl->PrimWriteIdx(idx + 2); dl->PrimWriteIdx(idx + 3);
  };

  draw_half_blade(false, theme::port_bright(portL, teamL, false, alpha),
                  theme::port_deep(portL, teamL, false, alpha), dx_in);
  draw_half_blade(true, theme::port_bright(portR, teamR, false, alpha),
                  theme::port_deep(portR, teamR, false, alpha), dx_in);

  // Halftones in lower outer corners
  theme::halftone(dl, ImVec2(pic_min.x, pic_min.y + 460.0f * u), ImVec2(sep_bot - dx_in, pic_max.y),
                  u, 0.14f * alpha, true);
  theme::halftone(dl, ImVec2(sep_top + dx_in, pic_min.y + 460.0f * u), pic_max,
                  u, 0.14f * alpha, true);

  // Ghost numerals behind portraits
  {
    Type gt = theme::role(fonts, Role::DisplayXL, u, 560.0f);
    gt.font = theme::pick_font(fonts.bc900);
    char nL[4], nR[4];
    std::snprintf(nL, sizeof nL, "%d", portL + 1);
    std::snprintf(nR, sizeof nR, "%d", portR + 1);
    theme::draw_text(dl, gt, ImVec2(g.ux(36.0f) - dx_in, g.uy(540.0f)), tok::void_(0.14f * alpha), nL);
    const float nrw = theme::text_width(gt.font, gt.px, nR);
    theme::draw_text(dl, gt, ImVec2(g.ux(g.is_narrow ? 1400.0f : 1884.0f) - nrw + dx_in, g.uy(540.0f)),
                     tok::void_(0.14f * alpha), nR);
  }

  // ---- 2. 620u HD 3D Fighters with Hard (14,14)u Silhouette Shadows ----
  {
    const float fig_h = 620.0f * u;
    const float fig_y0 = g.uy(108.0f);
    const float fig_y1 = fig_y0 + fig_h;
    if (!doubles) {
      const float lw = (g.is_narrow ? 520.0f : 620.0f) * u;
      // Motion Full: the fighters loop their idle (384x480 sheet cells for the 620u figures); the
      // stills hold while a sheet bakes, and always under Reduced / Off
      if (pL0.char_kind < 26) {
        ms::draw_fighter_animated_shadowed(dl, bank, pL0.char_kind, pL0.costume,
                                           ImVec2(g.ux(110.0f) - dx_in, fig_y0),
                                           ImVec2(g.ux(110.0f) + lw - dx_in, fig_y1), u, alpha, 14.0f,
                                           0, true, true, 4);
      }
      if (pR0.char_kind < 26) {
        const float rx1 = g.ux(g.is_narrow ? 1330.0f : 1810.0f) + dx_in;
        ms::draw_fighter_animated_shadowed(dl, bank, pR0.char_kind, pR0.costume, ImVec2(rx1 - lw, fig_y0),
                                           ImVec2(rx1, fig_y1), u, alpha, 14.0f, 0, true, true, 5);
      }
    } else {
      // 2v2 Doubles: two fighters per side
      const float fw = (g.is_narrow ? 340.0f : 420.0f) * u;
      for (int s = 0; s < 2; ++s) {
        const auto& pa = rs.players[s * 2 + 0];
        const auto& pb = rs.players[s * 2 + 1];
        const float shift = (s == 0) ? (-dx_in) : dx_in;
        const float base_x = (s == 0) ? g.ux(48.0f) : g.ux(g.is_narrow ? 780.0f : 1080.0f);
        if (pb.char_kind < 26) {
          ms::draw_fighter_animated_shadowed(dl, bank, pb.char_kind, pb.costume,
                                             ImVec2(base_x + 190.0f * u + shift, fig_y0 + 36.0f * u),
                                             ImVec2(base_x + 190.0f * u + fw + shift, fig_y1), u, 0.92f * alpha, 12.0f,
                                             0, true, true, 4 + s * 2 + 1);
        }
        if (pa.char_kind < 26) {
          ms::draw_fighter_animated_shadowed(dl, bank, pa.char_kind, pa.costume,
                                             ImVec2(base_x + shift, fig_y0),
                                             ImVec2(base_x + fw + shift, fig_y1), u, alpha, 14.0f, 0, true, true,
                                             4 + s * 2);
        }
      }
    }
  }

  // ---- 3. 18u Paper Diagonal Split + Void Shadow ----
  {
    const float edge_w = 18.0f * u;
    ImVec2 sh[4] = {
      ImVec2(sep_top - edge_w * 0.5f + 10.0f * u, pic_min.y),
      ImVec2(sep_top + edge_w * 0.5f + 10.0f * u, pic_min.y),
      ImVec2(sep_bot + edge_w * 0.5f + 10.0f * u, pic_max.y),
      ImVec2(sep_bot - edge_w * 0.5f + 10.0f * u, pic_max.y),
    };
    dl->AddConvexPolyFilled(sh, 4, tok::void_(0.55f * alpha));

    ImVec2 bar[4] = {
      ImVec2(sep_top - edge_w * 0.5f, pic_min.y),
      ImVec2(sep_top + edge_w * 0.5f, pic_min.y),
      ImVec2(sep_bot + edge_w * 0.5f, pic_max.y),
      ImVec2(sep_bot - edge_w * 0.5f, pic_max.y),
    };
    dl->AddConvexPolyFilled(bar, 4, tok::paper(alpha));
  }

  // ---- 4. 200u Fighter Names + Tags & Rank Chips ----
  auto draw_side_identity = [&](bool is_right, const MuRuiRankedPlayer& p, int idx, float shift) {
    const char* fname = (p.char_kind < 26) ? theme::fighter_info(p.char_kind).upper_name : "FIGHTER";
    const float max_w = (g.is_narrow ? 520.0f : 720.0f) * u;
    float sz_u = g.is_narrow ? 148.0f : 196.0f;
    Type nt = theme::role(fonts, Role::DisplayXL, u, sz_u);
    nt.font = theme::pick_font(fonts.bc900);
    const float raw_w = theme::text_width(nt.font, nt.px, fname);
    if (raw_w > max_w && raw_w > 1.0f) {
      sz_u = std::max(68.0f, sz_u * (max_w / raw_w));
      nt = theme::role(fonts, Role::DisplayXL, u, sz_u);
      nt.font = theme::pick_font(fonts.bc900);
    }
    const float nw = theme::text_width(nt.font, nt.px, fname);
    const float nx = is_right
        ? (g.ux(g.is_narrow ? 1384.0f : 1856.0f) - nw + shift)
        : (g.ux(64.0f) - shift);
    const float ny = g.uy(874.0f);
    theme::draw_text(dl, nt, ImVec2(nx + 10.0f * u, ny + 10.0f * u), tok::void_(0.55f * alpha), fname);
    theme::draw_text(dl, nt, ImVec2(nx, ny), tok::paper(alpha), fname);

    char pname[32];
    format_ranked_name(pname, sizeof pname, p, idx);
    const float chip_bot = g.uy(952.0f);
    if (!is_right) {
      float tx = g.ux(64.0f) - shift;
      tx += theme::draw_chip(dl, fonts, pname, ImVec2(tx, chip_bot), u,
                             tok::void_(alpha), tok::paper(alpha), 44.0f, 26.0f) + 10.0f * u;
      if (p.rank_label[0]) {
        char rlbl[32]; ms::upper_ascii(rlbl, sizeof rlbl, p.rank_label);
        theme::draw_chip(dl, fonts, rlbl, ImVec2(tx, chip_bot), u,
                         tok::signal(alpha), tok::signal_ink(alpha), 44.0f, 24.0f);
      }
    } else {
      const float right_edge = g.ux(g.is_narrow ? 1384.0f : 1856.0f) + shift;
      const Type ct = theme::role(fonts, Role::Title, u, 26.0f);
      const float pw = theme::text_width(ct.font, ct.px, pname) + 32.0f * u;
      float tx = right_edge - pw;
      theme::draw_chip(dl, fonts, pname, ImVec2(tx, chip_bot), u,
                       tok::void_(alpha), tok::paper(alpha), 44.0f, 26.0f);
      if (p.rank_label[0]) {
        char rlbl[32]; ms::upper_ascii(rlbl, sizeof rlbl, p.rank_label);
        const Type rt = theme::role(fonts, Role::Title, u, 24.0f);
        const float rw = theme::text_width(rt.font, rt.px, rlbl) + 30.0f * u;
        theme::draw_chip(dl, fonts, rlbl, ImVec2(tx - rw - 10.0f * u, chip_bot), u,
                         tok::signal(alpha), tok::signal_ink(alpha), 44.0f, 24.0f);
      }
    }
  };
  draw_side_identity(false, pL0, 0, dx_in);
  draw_side_identity(true, pR0, doubles ? 2 : 1, dx_in);

  // ---- 5. Giant Center "VS" (BC 900 220u paper + 12u void outline + (12,12)u hard shadow) ----
  {
    const float pop = (mo::off() || mo::reduced()) ? 1.0f : mo::punch(mo::clamp01((st.age - 0.08f) / 0.24f));
    const float vs_scale = 0.88f + 0.12f * pop;
    Type vst = theme::role(fonts, Role::DisplayXL, u, 220.0f * vs_scale);
    vst.font = theme::pick_font(fonts.bc900);
    const float vw = theme::text_width(vst.font, vst.px, "VS");
    const float vcap = theme::cap_height(vst.font, vst.px);
    const ImVec2 vpos(std::round(cx - vw * 0.5f), std::round(cy + vcap * 0.45f));

    // Hard drop shadow
    theme::draw_text(dl, vst, ImVec2(vpos.x + 12.0f * u, vpos.y + 12.0f * u), tok::void_(0.60f * alpha), "VS");
    // 12u void ink outline around VS
    const float out_r = 12.0f * u;
    static constexpr float kDirs[8][2] = {
      {1.0f, 0.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f},
      {0.707f, 0.707f}, {-0.707f, 0.707f}, {0.707f, -0.707f}, {-0.707f, -0.707f},
    };
    for (const auto& d : kDirs) {
      theme::draw_text(dl, vst, ImVec2(vpos.x + d[0] * out_r, vpos.y + d[1] * out_r), tok::void_(alpha), "VS");
    }
    theme::draw_text(dl, vst, vpos, tok::paper(alpha), "VS");
  }

  // ---- 6. Bottom Centered Stage & Set Chip ----
  if (rs.picked_stage_kind != 0xFF || rs.best_of > 0) {
    const int icon = ms::stage_icon_from_stkind(rs.picked_stage_kind);
    const char* st_name = (icon >= 0 && icon < 29) ? theme::stage_info_by_icon(icon).name : "ONLINE MATCH";
    char chip[96];
    if (rs.best_of > 0) {
      std::snprintf(chip, sizeof chip, "%s  ·  GAME %d / BO%d",
                    st_name, std::max(1, (int)rs.game_num), (int)rs.best_of);
    } else {
      std::snprintf(chip, sizeof chip, "%s", st_name);
    }
    const Type ct = theme::role(fonts, Role::Title, u, 24.0f);
    const float cw = theme::text_width(ct.font, ct.px, chip) + 34.0f * u;
    theme::draw_chip(dl, fonts, chip, ImVec2(std::round(cx - cw * 0.5f), g.uy(1038.0f)), u,
                     tok::ink900(0.95f * alpha), tok::paper(alpha), 40.0f, 22.0f);
  }
}

}  // namespace gx::redesigned::ranked
