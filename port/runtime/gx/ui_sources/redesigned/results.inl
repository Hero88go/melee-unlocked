// "Main Stage" Post-Match Results Screen (docs/redesigned-ui/DIRECTION.md 6.12, mockups/results.html).
// Full-height slanted port winner blade, ghost "1", HD 3D winner portrait with hard drop shadow,
// 300u display name, placing rows, 1v1 centre-out split bars (KOs, damage dealt, self-destructs),
// Teams / NO CONTEST states, ranked rating delta, and SUMMARY | ADVANCED (L/R) analytics tabs.
// Pure presentation: reads MuRedesignedUiSnapshot, never writes to the game.
// Original clean-room code. SPDX-License-Identifier: GPL-2.0-or-later
// Included by redesigned_ui.cpp after theme.h, assets.inl, and menus.inl.

namespace gx::redesigned::results {

namespace mo = gx::redesigned::motion;
namespace tok = theme::tok;
namespace ms = menus::ms;
using theme::Affine;
using theme::Role;
using theme::TextOpts;
using theme::Type;

struct ResultsState {
  bool active = false;
  float age = 0.0f;
  int tab = 0;               // 0 = SUMMARY, 1 = ADVANCED (Replay Coach analytics structure)
  uint32_t last_frame = 0;
  uint8_t seen_l = 0;        // the game's L / R press counts (ABI v8) last applied to `tab`
  uint8_t seen_r = 0;
};

inline void reset(ResultsState& s) { s = ResultsState{}; }

inline const char* match_mode_label(uint8_t mode) {
  switch (mode) {
    case 0: return "TIME";
    case 1: return "STOCK";
    case 2: return "COIN";
    case 3: return "STAMINA";
    case 4: return "BONUS";
    default: return "MELEE";
  }
}

inline const char* ordinal_label(int placing) {
  switch (placing) {
    case 0: return "1ST";
    case 1: return "2ND";
    case 2: return "3RD";
    default: return "4TH";
  }
}

// The tag, else the fighter, else "PLAYER n". The port (or CPU) is said by the chip or the sub line.
inline void format_player_name(char* out, size_t n, const MuRuiResultsPlayer& p) {
  if (p.name[0]) {
    ms::upper_ascii(out, n, p.name);
    return;
  }
  if (p.char_kind < 26) {
    std::snprintf(out, n, "%s", theme::fighter_info(p.char_kind).upper_name);
    return;
  }
  std::snprintf(out, n, "PLAYER %d", (int)p.port + 1);
}

inline void draw_stock_row(ImDrawList* dl, assets::DiscAssetBank& bank,
                           int char_kind, int costume, int stocks, int port, int team, bool is_cpu,
                           ImVec2 start, float size, float gap, float alpha) {
  const int shown = std::clamp(stocks, 0, 8);
  ImTextureData* tex = (char_kind >= 0 && char_kind < 26) ? bank.stock_icon(char_kind, costume) : nullptr;
  for (int i = 0; i < shown; ++i) {
    const float x0 = start.x + (float)i * (size + gap);
    const ImVec2 a(x0, start.y), b(x0 + size, start.y + size);
    if (tex && tex->Width > 0) {
      dl->AddImage(tex->GetTexRef(), ImVec2(a.x + 2.0f, a.y + 2.0f), ImVec2(b.x + 2.0f, b.y + 2.0f),
                   ImVec2(0, 0), ImVec2(1, 1), tok::void_(0.55f * alpha));
      dl->AddImage(tex->GetTexRef(), a, b, ImVec2(0, 0), ImVec2(1, 1), tok::paper(alpha));
    } else {
      const ImVec2 c(a.x + size * 0.5f, a.y + size * 0.5f);
      dl->AddCircleFilled(ImVec2(c.x + 2.0f, c.y + 2.0f), size * 0.44f, tok::void_(0.55f * alpha), 20);
      dl->AddCircleFilled(c, size * 0.44f, theme::port_bright(port, team, is_cpu, alpha), 20);
      dl->AddCircle(c, size * 0.44f, tok::void_(alpha), 20, std::max(1.5f, size * 0.08f));
    }
  }
}

inline void draw_results(ImDrawList* dl, const theme::Fonts& fonts, assets::DiscAssetBank& bank,
                         ResultsState& st, const MuRedesignedUiSnapshot& snap,
                         ImVec2 pic_min, ImVec2 pic_max, float /*t*/, float dt) {
  if (!dl) return;
  const float cdt = mo::clamp_dt(dt);
  if (!st.active) {
    st.active = true;
    st.age = 0.0f;
    st.tab = 0;
    st.seen_l = snap.results_l_presses;
    st.seen_r = snap.results_r_presses;
  } else {
    st.age += cdt;
  }
  // L or R toggles SUMMARY | ADVANCED (the footer's L TAB). The game only counts the presses (v8);
  // the tab is the overlay's own, so nothing is written back.
  if (snap.snapshot_version >= 8u) {
    const int presses = (uint8_t)(snap.results_l_presses - st.seen_l) + (uint8_t)(snap.results_r_presses - st.seen_r);
    if (presses & 1) st.tab ^= 1;
    st.seen_l = snap.results_l_presses;
    st.seen_r = snap.results_r_presses;
  }
  st.last_frame = snap.frame_counter;

  const theme::SwissGrid g = theme::compute_menu_grid(pic_min, pic_max);
  const float u = g.u;
  const MuRuiResults& res = snap.results;

  // Enter animation timings (DIRECTION 6.12: winner blade wipes from left slow/snap)
  const float blade_t = mo::off() ? 1.0f
      : (mo::reduced() ? mo::clamp01(st.age / mo::kReducedFade) : mo::snap(mo::clamp01(st.age / mo::kSlow)));
  const float content_a = mo::off() ? 1.0f
      : (mo::reduced() ? mo::clamp01(st.age / mo::kReducedFade) : mo::clamp01((st.age - 0.06f) / 0.16f));

  // ---- 1. Architectural ink-900 ground + 55% blueprint grid ----
  theme::plate(dl, pic_min, pic_max, tok::ink900());
  theme::blueprint_grid(dl, pic_min, pic_max, pic_min, u, 0.55f);
  theme::registration_marks(dl, ImVec2(g.safe_x0, pic_min.y), ImVec2(g.safe_x1, pic_max.y), u, 0.85f);

  // Gather participating players sorted by placing (then port)
  int order[4] = {-1, -1, -1, -1};
  int pcount = 0;
  for (int i = 0; i < 4; ++i) {
    if (res.players[i].present) order[pcount++] = i;
  }
  std::sort(order, order + pcount, [&](int a, int b) {
    if (res.players[a].placing != res.players[b].placing) {
      return res.players[a].placing < res.players[b].placing;
    }
    return a < b;
  });

  // Identify winner(s)
  const bool no_contest = (res.no_contest != 0) || pcount == 0;
  const bool is_teams = (res.is_teams != 0);
  int win_ports[2] = {-1, -1};
  int win_count = 0;
  if (!no_contest) {
    if (is_teams && res.winner_team >= 0) {
      for (int k = 0; k < pcount && win_count < 2; ++k) {
        const int p = order[k];
        if (res.players[p].team == res.winner_team) win_ports[win_count++] = p;
      }
    }
    if (win_count == 0 && res.winner_port >= 0 && res.winner_port < 4 && res.players[res.winner_port].present) {
      win_ports[win_count++] = res.winner_port;
    }
    if (win_count == 0 && pcount > 0) {
      win_ports[win_count++] = order[0];
    }
  }

  // Winner voice colour
  ImU32 win_bright = tok::ink700();
  ImU32 win_deep = tok::ink800();
  int win_port_primary = (win_count > 0) ? win_ports[0] : -1;
  int win_team_primary = (is_teams && res.winner_team >= 0) ? (int)res.winner_team : -1;
  bool win_cpu = (win_port_primary >= 0) ? (res.players[win_port_primary].is_cpu != 0) : false;
  if (!no_contest && win_port_primary >= 0) {
    win_bright = theme::port_bright(win_port_primary, win_team_primary, win_cpu);
    win_deep = theme::port_deep(win_port_primary, win_team_primary, win_cpu);
  }

  // ---- 2. Left Full-Height Winner Blade ----
  const float blade_bot_x = g.is_narrow ? g.ux(645.0f) : g.ux(875.0f);
  const float slant_dx = (pic_max.y - pic_min.y) * theme::kTanSlant;
  const float slide_dx = mo::reduced() ? 0.0f : -(1.0f - blade_t) * (blade_bot_x - pic_min.x + 220.0f * u);
  const float blade_alpha = mo::reduced() ? blade_t : 1.0f;

  const float bx_bot = blade_bot_x + slide_dx;
  const float bx_top = bx_bot + slant_dx;

  // Hard 18u void shadow beside the 18u paper edge
  {
    const float edge_w = 18.0f * u;
    const float sh_w = 18.0f * u;
    ImVec2 sh_pts[4] = {
      ImVec2(bx_top + edge_w, pic_min.y),
      ImVec2(bx_top + edge_w + sh_w, pic_min.y),
      ImVec2(bx_bot + edge_w + sh_w, pic_max.y),
      ImVec2(bx_bot + edge_w, pic_max.y),
    };
    dl->AddConvexPolyFilled(sh_pts, 4, tok::void_(tok::kHardShadow * blade_alpha));

    // Winner blade main quad with vertical gradient (port bright -> deep)
    ImVec2 b_pts[4] = {
      ImVec2(pic_min.x - 16.0f, pic_min.y),
      ImVec2(bx_top, pic_min.y),
      ImVec2(bx_bot, pic_max.y),
      ImVec2(pic_min.x - 16.0f, pic_max.y),
    };
    const ImU32 c_top = theme::mul_alpha(win_bright, blade_alpha);
    const ImU32 c_bot = theme::mul_alpha(win_deep, blade_alpha);
    dl->PrimReserve(6, 4);
    const ImVec2 uv = dl->_Data->TexUvWhitePixel;
    const ImDrawIdx idx = (ImDrawIdx)dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(b_pts[0], uv, c_top);
    dl->PrimWriteVtx(b_pts[1], uv, c_top);
    dl->PrimWriteVtx(b_pts[2], uv, c_bot);
    dl->PrimWriteVtx(b_pts[3], uv, c_bot);
    dl->PrimWriteIdx(idx + 0); dl->PrimWriteIdx(idx + 1); dl->PrimWriteIdx(idx + 2);
    dl->PrimWriteIdx(idx + 0); dl->PrimWriteIdx(idx + 2); dl->PrimWriteIdx(idx + 3);

    // Subtle halftone texture inside the winner blade
    theme::halftone(dl, ImVec2(pic_min.x, pic_min.y + 420.0f * u),
                    ImVec2(bx_bot, pic_max.y), u, 0.14f * blade_alpha, true);

    // 18u paper edge along the leaning cut
    ImVec2 edge_pts[4] = {
      ImVec2(bx_top, pic_min.y),
      ImVec2(bx_top + edge_w, pic_min.y),
      ImVec2(bx_bot + edge_w, pic_max.y),
      ImVec2(bx_bot, pic_max.y),
    };
    dl->AddConvexPolyFilled(edge_pts, 4, tok::paper(blade_alpha));
  }

  // Giant ghost "1" behind winner portrait (omitted on NO CONTEST)
  if (!no_contest) {
    Type gt = theme::role(fonts, Role::DisplayXL, u, g.is_narrow ? 520.0f : 640.0f);
    gt.font = theme::pick_font(fonts.bc900);
    theme::draw_text(dl, gt, ImVec2(g.ux(24.0f) + slide_dx, g.uy(560.0f)),
                     tok::void_(0.14f * blade_alpha), "1");
  }

  // Top-left match meta line: GAME SET — STAGE — MM:SS.CC — MODE
  {
    const int stage_icon = ms::stage_icon_from_stkind(res.stage_kind);
    const char* st_name = (stage_icon >= 0 && stage_icon < 29)
        ? theme::stage_info_by_icon(stage_icon).name : "STAGE";
    const uint32_t cs = res.duration_centiseconds;
    const uint32_t mins = cs / 6000u;
    const uint32_t secs = (cs / 100u) % 60u;
    const uint32_t rem_cs = cs % 100u;
    char meta[128];
    std::snprintf(meta, sizeof meta, "%s  —  %s  —  %02u:%02u.%02u  —  %s",
                  no_contest ? "NO CONTEST" : "GAME SET", st_name,
                  (unsigned)mins, (unsigned)secs, (unsigned)rem_cs,
                  match_mode_label(res.match_mode));
    const Type mt = theme::role(fonts, Role::Mono, u, 18.0f);
    theme::draw_text(dl, mt, ImVec2(g.ux(48.0f) + slide_dx, g.uy(58.0f)),
                     no_contest ? tok::haze(content_a) : tok::void_(0.78f * content_a), meta);
  }

  // Winner HD 3D portrait(s) with hard (12,12)u silhouette shadow
  if (!no_contest && win_count > 0) {
    const float port_x0 = g.ux(g.is_narrow ? 80.0f : 170.0f) + slide_dx;
    const float port_x1 = bx_bot - 10.0f * u;
    const float port_y0 = g.uy(86.0f);
    const float port_y1 = g.uy(920.0f);
    if (win_count == 1) {
      const auto& wp = res.players[win_ports[0]];
      ImTextureData* tex = (wp.char_kind < 26) ? bank.csp_portrait(wp.char_kind, wp.costume) : nullptr;
      ms::draw_fighter_portrait_shadowed(dl, tex, ImVec2(port_x0, port_y0), ImVec2(port_x1, port_y1),
                                         u, content_a, 12.0f);
    } else {
      // Teams: draw teammate behind-left and primary winner front-right
      const auto& p_back = res.players[win_ports[1]];
      const auto& p_front = res.players[win_ports[0]];
      ImTextureData* t_back = (p_back.char_kind < 26) ? bank.csp_portrait(p_back.char_kind, p_back.costume) : nullptr;
      ImTextureData* t_front = (p_front.char_kind < 26) ? bank.csp_portrait(p_front.char_kind, p_front.costume) : nullptr;
      const float mid_x = (port_x0 + port_x1) * 0.5f;
      ms::draw_fighter_portrait_shadowed(dl, t_back, ImVec2(port_x0 - 30.0f * u, port_y0 + 30.0f * u),
                                         ImVec2(mid_x + 120.0f * u, port_y1), u, 0.92f * content_a, 10.0f);
      ms::draw_fighter_portrait_shadowed(dl, t_front, ImVec2(mid_x - 80.0f * u, port_y0),
                                         ImVec2(port_x1 + 20.0f * u, port_y1), u, content_a, 12.0f);
    }
  }

  // Winner typography + chips over lower-left of the blade
  {
    const float tx = g.ux(56.0f) + slide_dx;
    const float max_name_w = std::max(260.0f * u, bx_bot - tx - 32.0f * u);
    const char* eyebrow = no_contest ? "MATCH ENDED" : (win_count > 1 ? "WINNING TEAM" : "WINNER");
    Type eb = theme::role(fonts, Role::Heading, u, 42.0f);
    eb.font = theme::pick_font(fonts.bc800);
    theme::draw_text(dl, eb, ImVec2(tx, g.uy(664.0f)),
                     no_contest ? tok::signal(content_a) : tok::void_(0.90f * content_a), eyebrow);

    char hero_name[64];
    if (no_contest) {
      std::snprintf(hero_name, sizeof hero_name, "NO CONTEST");
    } else if (win_count > 1 && win_team_primary >= 0) {
      static constexpr const char* kTeamNames[3] = {"RED TEAM", "BLUE TEAM", "GREEN TEAM"};
      std::snprintf(hero_name, sizeof hero_name, "%s",
                    (win_team_primary >= 0 && win_team_primary < 3) ? kTeamNames[win_team_primary] : "WINNERS");
    } else if (win_port_primary >= 0 && res.players[win_port_primary].char_kind < 26) {
      std::snprintf(hero_name, sizeof hero_name, "%s",
                    theme::fighter_info(res.players[win_port_primary].char_kind).upper_name);
    } else {
      std::snprintf(hero_name, sizeof hero_name, "VICTORY");
    }

    float name_u = g.is_narrow ? 190.0f : 260.0f;
    Type nt = theme::role(fonts, Role::DisplayXL, u, name_u);
    nt.font = theme::pick_font(fonts.bc900);
    const float raw_w = theme::text_width(nt.font, nt.px, hero_name);
    if (raw_w > max_name_w && raw_w > 1.0f) {
      name_u = std::max(72.0f, name_u * (max_name_w / raw_w));
      nt = theme::role(fonts, Role::DisplayXL, u, name_u);
      nt.font = theme::pick_font(fonts.bc900);
    }
    const float name_base = g.uy(878.0f);
    theme::draw_text(dl, nt, ImVec2(tx + 10.0f * u, name_base + 10.0f * u),
                     tok::void_(0.55f * content_a), hero_name);
    theme::draw_text(dl, nt, ImVec2(tx, name_base), tok::paper(content_a), hero_name);

    // Winner port + tag chips + remaining stocks
    if (!no_contest && win_count > 0) {
      float cx = tx;
      const float chip_bot = g.uy(954.0f);
      for (int w = 0; w < win_count; ++w) {
        const auto& wp = res.players[win_ports[w]];
        const char* pl = theme::port_label(wp.port, wp.is_cpu != 0);
        cx += theme::draw_chip(dl, fonts, pl, ImVec2(cx, chip_bot), u,
                               tok::void_(content_a), tok::paper(content_a), 42.0f, 26.0f) + 10.0f * u;
        // The name chip only when it says something the big name does not (6.12).
        char pname[32];
        format_player_name(pname, sizeof pname, wp);
        if (std::strcmp(pname, hero_name) != 0) {
          cx += theme::draw_chip(dl, fonts, pname, ImVec2(cx, chip_bot), u,
                                 tok::paper(content_a), tok::void_(content_a), 42.0f, 26.0f) + 14.0f * u;
        } else {
          cx += 4.0f * u;
        }
        if (w == 0 && res.match_mode == 1 && wp.stocks_left > 0) {
          draw_stock_row(dl, bank, wp.char_kind, wp.costume, wp.stocks_left,
                         wp.port, wp.team, wp.is_cpu != 0,
                         ImVec2(cx + 6.0f * u, chip_bot - 36.0f * u), 32.0f * u, 6.0f * u, content_a);
        }
      }
    }
  }

  // ---- 3. Right Column: Set Pips, Rating Delta, RESULTS + Tabs, Standings ----
  const float rx0 = g.is_narrow ? g.ux(785.0f) : g.ux(1110.0f);
  const float rx1 = g.is_narrow ? g.ux(1395.0f) : g.ux(1864.0f);
  const float rw = rx1 - rx0;
  float ry = g.uy(56.0f);

  // Top utility strip: Set score pips + Ranked rating delta blade
  {
    float ux = rx0;
    if (snap.set_best_of > 0) {
      const int to_win = (int)(snap.set_best_of / 2) + 1;
      char set_lbl[32];
      std::snprintf(set_lbl, sizeof set_lbl, "BEST OF %d", (int)snap.set_best_of);
      ux += theme::draw_chip(dl, fonts, set_lbl, ImVec2(ux, ry + 32.0f * u), u,
                             tok::ink700(content_a), tok::mist(content_a), 32.0f, 18.0f) + 12.0f * u;
      for (int side = 0; side < 2; ++side) {
        const int won = snap.hud_ext[side].set_games_won;
        for (int k = 0; k < to_win; ++k) {
          const ImU32 col = (k < won) ? theme::port_bright(side, -1, false, content_a)
                                      : tok::ink600(0.8f * content_a);
          theme::blade(dl, ImVec2(ux, ry + 8.0f * u), ImVec2(ux + 16.0f * u, ry + 26.0f * u),
                       col, ry + 26.0f * u);
          ux += 20.0f * u;
        }
        ux += 8.0f * u;
      }
    }

    if (res.is_ranked && std::isfinite(res.rating_before) && std::isfinite(res.rating_after)) {
      const float roll_t = mo::off() ? 1.0f : mo::snap(mo::clamp01((st.age - 0.12f) / 0.65f));
      const float shown_r = res.rating_before + (res.rating_after - res.rating_before) * roll_t;
      const int delta = (int)std::lround(res.rating_after - res.rating_before);
      char rbuf[48], dbuf[20];
      std::snprintf(rbuf, sizeof rbuf, "RATING  %.0f", shown_r);
      std::snprintf(dbuf, sizeof dbuf, "%+d", delta);
      const ImU32 dcol = (delta >= 0) ? tok::ok(content_a) : tok::danger(content_a);

      const Type rt = theme::role(fonts, Role::Mono, u, 18.0f);
      TextOpts to; to.tabular = true;
      const float rtw = theme::text_width(rt.font, rt.px, rbuf, to);
      const float chip_w = 78.0f * u;
      const float bx = rx1 - chip_w;
      theme::draw_text(dl, rt, ImVec2(std::round(bx - rtw - 14.0f * u), std::round(ry + 24.0f * u)),
                       tok::paper(content_a), rbuf, to);
      theme::draw_chip(dl, fonts, dbuf, ImVec2(bx, ry + 32.0f * u), u, dcol, tok::void_(content_a), 32.0f, 22.0f);
    }
    ry += 56.0f * u;
  }

  // Heading "RESULTS" + [L] SUMMARY | ADVANCED [R] switcher
  {
    Type ht = theme::role(fonts, Role::DisplayXL, u, g.is_narrow ? 68.0f : 86.0f);
    ht.font = theme::pick_font(fonts.bc900);
    const float hbase = ry + 64.0f * u;
    theme::draw_text(dl, ht, ImVec2(rx0 + 5.0f * u, hbase + 5.0f * u), tok::void_(0.55f * content_a), "RESULTS");
    theme::draw_text(dl, ht, ImVec2(rx0, hbase), tok::paper(content_a), "RESULTS");

    // Tab pills on the right
    const float tab_h = 34.0f * u;
    const float tab_y1 = hbase - 4.0f * u;
    const float tab_y0 = tab_y1 - tab_h;
    const float t2_w = 132.0f * u;
    const float t1_w = 122.0f * u;
    const float t2_x0 = rx1 - t2_w;
    const float t1_x0 = t2_x0 - t1_w - 8.0f * u;

    const auto draw_tab = [&](float tx0, float tw, const char* label, bool active) {
      const ImVec2 a(tx0, tab_y0), b(tx0 + tw, tab_y1);
      if (active) {
        theme::blade(dl, ImVec2(a.x + 4.0f * u, a.y + 4.0f * u), ImVec2(b.x + 4.0f * u, b.y + 4.0f * u),
                     tok::void_(0.50f * content_a), b.y + 4.0f * u);
      }
      theme::blade(dl, a, b, active ? tok::signal(content_a) : tok::ink800(content_a), b.y);
      if (!active) theme::blade_outline(dl, a, b, tok::ink500(0.8f * content_a), 1.5f * u, b.y);
      const Type tt = theme::role(fonts, Role::Title, u, 19.0f);
      const float tw_px = theme::text_width(tt.font, tt.px, label);
      const float cap = theme::cap_height(tt.font, tt.px);
      theme::draw_text(dl, tt, ImVec2(std::round(tx0 + (tw - tw_px) * 0.5f), std::round(tab_y1 - (tab_h - cap) * 0.5f)),
                       active ? tok::signal_ink(content_a) : tok::haze(content_a), label);
    };
    draw_tab(t1_x0, t1_w, "SUMMARY", st.tab == 0);
    draw_tab(t2_x0, t2_w, "ADVANCED", st.tab == 1);

    ry = hbase + 22.0f * u;
    theme::plate(dl, ImVec2(rx0, ry), ImVec2(rx1, ry + 2.0f * u), tok::ink500(0.8f * content_a));
    ry += 20.0f * u;
  }

  if (st.tab == 0) {
    // ---- SUMMARY TAB: Placing Rows ----
    // Column headers
    {
      const Type ct = theme::role(fonts, Role::Mono, u, 15.0f);
      const float cbase = ry + 14.0f * u;
      theme::draw_text(dl, ct, ImVec2(rx0 + 8.0f * u, cbase), tok::haze(0.85f * content_a), "PLACING / FIGHTER");
      const float col_dmg = rx1 - 24.0f * u;
      const float col_sd = rx1 - 118.0f * u;
      const float col_fall = rx1 - 188.0f * u;
      const float col_ko = rx1 - 260.0f * u;
      auto draw_hdr = [&](float x_right, const char* s) {
        const float w = theme::text_width(ct.font, ct.px, s);
        theme::draw_text(dl, ct, ImVec2(std::round(x_right - w), cbase), tok::haze(0.85f * content_a), s);
      };
      draw_hdr(col_ko, "KO");
      draw_hdr(col_fall, "FALL");
      draw_hdr(col_sd, "SD");
      draw_hdr(col_dmg, "DMG");
      ry += 24.0f * u;
    }

    const float row_h = (pcount <= 2) ? (88.0f * u) : (76.0f * u);
    const float row_gap = 10.0f * u;
    for (int idx = 0; idx < pcount; ++idx) {
      const MuRuiResultsPlayer& p = res.players[order[idx]];
      const bool is_winner = !no_contest && (p.placing == 0);
      const int pteam = is_teams ? (int)p.team : -1;
      const ImU32 pcol = theme::port_bright(p.port, pteam, p.is_cpu != 0, content_a);

      const float row_delay = 0.06f * (float)idx;
      const float row_t = mo::off() ? 1.0f
          : (mo::reduced() ? mo::clamp01(st.age / mo::kReducedFade) : mo::snap(mo::clamp01((st.age - row_delay) / 0.18f)));
      const float dx = mo::reduced() ? 0.0f : (1.0f - row_t) * 32.0f * u;
      const float ra = content_a * row_t;

      const ImVec2 a(rx0 + dx, ry), b(rx1 + dx, ry + row_h);
      // Hard shadow
      theme::plate(dl, ImVec2(a.x + 6.0f * u, a.y + 6.0f * u), ImVec2(b.x + 6.0f * u, b.y + 6.0f * u),
                   tok::void_(0.50f * ra));
      // Row plate
      theme::plate(dl, a, b, is_winner ? tok::ink700(0.96f * ra) : tok::ink800(0.94f * ra));
      dl->AddRect(a, b, is_winner ? theme::mul_alpha(pcol, 0.70f * ra) : tok::ink600(0.75f * ra), 0.0f, 0, 1.5f * u);
      // 8u port left edge
      theme::plate(dl, a, ImVec2(a.x + 8.0f * u, b.y), theme::mul_alpha(pcol, ra));

      // Ordinal numeral (1ST / 2ND / 3RD / 4TH)
      Type ot = theme::role(fonts, Role::Heading, u, 30.0f);
      ot.font = theme::pick_font(fonts.bc900);
      const float mid_y = (a.y + b.y) * 0.5f;
      const float ocap = theme::cap_height(ot.font, ot.px);
      theme::draw_text(dl, ot, ImVec2(a.x + 22.0f * u, std::round(mid_y + ocap * 0.5f)),
                       is_winner ? tok::signal(ra) : tok::mist(ra),
                       no_contest ? "—" : ordinal_label(p.placing));

      // Fighter stock / mini icon
      const float ic_sz = 42.0f * u;
      const ImVec2 ic_a(a.x + 88.0f * u, std::round(mid_y - ic_sz * 0.5f));
      ImTextureData* icon_tex = (p.char_kind < 26) ? bank.stock_icon(p.char_kind, p.costume) : nullptr;
      if (icon_tex && icon_tex->Width > 0) {
        dl->AddImage(icon_tex->GetTexRef(), ic_a, ImVec2(ic_a.x + ic_sz, ic_a.y + ic_sz),
                     ImVec2(0, 0), ImVec2(1, 1), tok::paper(ra));
      } else {
        dl->AddCircleFilled(ImVec2(ic_a.x + ic_sz * 0.5f, ic_a.y + ic_sz * 0.5f),
                            ic_sz * 0.45f, theme::mul_alpha(pcol, ra), 20);
      }

      // Player name + fighter subtitle
      char pname[32];
      format_player_name(pname, sizeof pname, p);
      const Type nt = theme::role(fonts, Role::Title, u, 28.0f);
      const Type stt = theme::role(fonts, Role::Mono, u, 15.0f);
      const float nx = a.x + 144.0f * u;
      // The name and subtitle end before the KO column (its widest value, two digits, right-aligned
      // at b.x - 260u): "MR. GAME & WATCH" or a long tag otherwise runs under the stats in a 4:3 column.
      const float name_w = (b.x - 260.0f * u - 44.0f * u) - nx;
      auto draw_fit = [&](const Type& t, const char* s, float y, ImU32 col) {
        char fit[64];
        Type tf = t;
        tf.px = theme::fit_text(t, s, TextOpts{}, name_w, fit, sizeof fit);
        tf.tracking = t.tracking * tf.px / t.px;
        theme::draw_text(dl, tf, ImVec2(nx, y), col, fit);
      };
      draw_fit(nt, pname, std::round(mid_y - 2.0f * u), tok::paper(ra));
      // The sub line prints only what the name line did not: the port, and the fighter when the
      // name is a tag.
      char sub[48];
      if (p.name[0] && p.char_kind < 26) {
        std::snprintf(sub, sizeof sub, "%s · %s", theme::port_label(p.port, p.is_cpu != 0),
                      theme::fighter_info(p.char_kind).upper_name);
      } else {
        std::snprintf(sub, sizeof sub, "%s", theme::port_label(p.port, p.is_cpu != 0));
      }
      draw_fit(stt, sub, std::round(mid_y + 22.0f * u), tok::haze(ra));

      // Right-aligned tabular stats: KO, FALL, SD, DMG
      const Type stat_t = theme::role(fonts, Role::Title, u, 28.0f);
      TextOpts to; to.tabular = true;
      const float stat_cap = theme::cap_height(stat_t.font, stat_t.px);
      const float stat_base = std::round(mid_y + stat_cap * 0.5f);
      auto draw_stat = [&](float x_right, const char* txt, ImU32 col) {
        const float sw = theme::text_width(stat_t.font, stat_t.px, txt, to);
        theme::draw_text(dl, stat_t, ImVec2(std::round(x_right - sw), stat_base), col, txt, to);
      };
      char b_ko[16], b_fall[16], b_sd[16], b_dmg[16];
      std::snprintf(b_ko, sizeof b_ko, "%d", (int)p.kos);
      std::snprintf(b_fall, sizeof b_fall, "%d", (int)p.falls);
      std::snprintf(b_sd, sizeof b_sd, "%d", (int)p.self_destructs);
      std::snprintf(b_dmg, sizeof b_dmg, "%u%%", (unsigned)p.damage_dealt);

      draw_stat(b.x - 260.0f * u, b_ko, tok::paper(ra));
      draw_stat(b.x - 188.0f * u, b_fall, tok::mist(ra));
      draw_stat(b.x - 118.0f * u, b_sd, (p.self_destructs > 0) ? tok::warn(ra) : tok::haze(ra));
      draw_stat(b.x - 24.0f * u, b_dmg, is_winner ? tok::signal(ra) : tok::paper(ra));

      ry += row_h + row_gap;
    }
  } else {
    // ---- ADVANCED TAB: Replay Coach Analytics Structure ----
    const float card_gap = 12.0f * u;
    const float card_w = (rw - card_gap) * 0.5f;
    const float card_h = 132.0f * u;

    const MuRuiResultsPlayer* p0 = (pcount > 0) ? &res.players[order[0]] : nullptr;
    const MuRuiResultsPlayer* p1 = (pcount > 1) ? &res.players[order[1]] : nullptr;

    auto draw_metric_card = [&](int idx, const char* title, const char* val_l, const char* val_r,
                                const char* note) {
      const int col = idx % 2;
      const int row = idx / 2;
      const float cx0 = rx0 + (float)col * (card_w + card_gap);
      const float cy0 = ry + (float)row * (card_h + card_gap);
      const ImVec2 a(cx0, cy0), b(cx0 + card_w, cy0 + card_h);
      theme::plate(dl, ImVec2(a.x + 6.0f * u, a.y + 6.0f * u), ImVec2(b.x + 6.0f * u, b.y + 6.0f * u),
                   tok::void_(0.45f * content_a));
      theme::plate(dl, a, b, tok::ink800(0.95f * content_a));
      dl->AddRect(a, b, tok::ink600(0.8f * content_a), 0.0f, 0, 1.5f * u);
      theme::plate(dl, a, ImVec2(a.x + 5.0f * u, b.y), tok::blueprint(content_a));

      const Type tt = theme::role(fonts, Role::Mono, u, 15.0f);
      const Type vt = theme::role(fonts, Role::Heading, u, 38.0f);
      const Type nt = theme::role(fonts, Role::BodyS, u, 15.0f);
      TextOpts to; to.tabular = true;
      theme::draw_text(dl, tt, ImVec2(a.x + 18.0f * u, a.y + 26.0f * u), tok::haze(content_a), title);
      theme::draw_text(dl, vt, ImVec2(a.x + 18.0f * u, a.y + 78.0f * u), tok::paper(content_a), val_l, to);
      if (val_r && *val_r) {
        const float vrw = theme::text_width(vt.font, vt.px, val_r, to);
        theme::draw_text(dl, vt, ImVec2(std::round(b.x - 18.0f * u - vrw), a.y + 78.0f * u),
                         tok::mist(content_a), val_r, to);
      }
      theme::draw_text(dl, nt, ImVec2(a.x + 18.0f * u, b.y - 16.0f * u), tok::haze(0.9f * content_a), note);
    };

    char dpk0[24] = "—", dpk1[24] = "—";
    char ratio0[24] = "—", ratio1[24] = "—";
    char net0[24] = "—", net1[24] = "—";
    if (p0) {
      if (p0->kos > 0) std::snprintf(dpk0, sizeof dpk0, "%.0f%%", (double)p0->damage_dealt / (double)p0->kos);
      if (p0->damage_taken > 0) std::snprintf(ratio0, sizeof ratio0, "%.2fx", (double)p0->damage_dealt / (double)p0->damage_taken);
      std::snprintf(net0, sizeof net0, "%+d", (int)p0->kos - (int)p0->falls - (int)p0->self_destructs);
    }
    if (p1) {
      if (p1->kos > 0) std::snprintf(dpk1, sizeof dpk1, "%.0f%%", (double)p1->damage_dealt / (double)p1->kos);
      if (p1->damage_taken > 0) std::snprintf(ratio1, sizeof ratio1, "%.2fx", (double)p1->damage_dealt / (double)p1->damage_taken);
      std::snprintf(net1, sizeof net1, "%+d", (int)p1->kos - (int)p1->falls - (int)p1->self_destructs);
    }

    draw_metric_card(0, "DAMAGE PER KO", dpk0, p1 ? dpk1 : "", "Average damage dealt per stock taken");
    draw_metric_card(1, "DAMAGE EFFICIENCY", ratio0, p1 ? ratio1 : "", "Damage dealt divided by damage taken");
    draw_metric_card(2, "NET STOCK DELTA", net0, p1 ? net1 : "", "KOs minus falls and self-destructs");
    // Replay Coach (host/replay_coach.h via gx::redesigned_ui::set_coach_stats): L-cancels in the card,
    // techs and unsafe shield hits in its note. Placeholders until the host has counted any.
    const gx::redesigned_ui::CoachStats coach = gx::redesigned_ui::coach_stats();
    const auto coach_port = [&](const MuRuiResultsPlayer* p) { return p ? std::clamp((int)p->port, 0, 3) : -1; };
    const int c0 = coach_port(p0), c1 = coach_port(p1);
    const bool coach_on = coach.valid && c0 >= 0 &&
                          (coach.lcancel_total[c0] + coach.tech_total[c0] + coach.unsafe[c0] +
                           (c1 >= 0 ? coach.lcancel_total[c1] + coach.tech_total[c1] + coach.unsafe[c1] : 0)) > 0;
    if (coach_on) {
      char lc0[24] = "—", lc1[24] = "—", note[96];
      if (coach.lcancel_total[c0] > 0) std::snprintf(lc0, sizeof lc0, "%d/%d", coach.lcancel_hit[c0], coach.lcancel_total[c0]);
      if (c1 >= 0 && coach.lcancel_total[c1] > 0) std::snprintf(lc1, sizeof lc1, "%d/%d", coach.lcancel_hit[c1], coach.lcancel_total[c1]);
      if (c1 >= 0)
        std::snprintf(note, sizeof note, "Techs %d/%d · %d/%d   Unsafe on shield %d · %d", coach.tech_hit[c0],
                      coach.tech_total[c0], coach.tech_hit[c1], coach.tech_total[c1], coach.unsafe[c0], coach.unsafe[c1]);
      else
        std::snprintf(note, sizeof note, "Techs %d/%d   Unsafe on shield %d (%d punished)", coach.tech_hit[c0],
                      coach.tech_total[c0], coach.unsafe[c0], coach.punished[c0]);
      draw_metric_card(3, "REPLAY COACH  ·  L-CANCELS", lc0, p1 ? lc1 : "", note);
    } else {
      draw_metric_card(3, "REPLAY COACH TELEMETRY", "READY", "", "Openings, L-Cancel & Punish stats hook");
    }
  }

  // ---- 4. Footer Prompts ----
  {
    const float fy = g.uy(1038.0f);
    float px = rx0;
    const auto draw_prompt = [&](theme::Glyph gl, const char* txt) {
      px += theme::draw_glyph(dl, fonts, gl, ImVec2(px, fy), u, content_a) + 8.0f * u;
      const Type pt = theme::role(fonts, Role::Mono, u, 16.0f);
      const float cap = theme::cap_height(pt.font, pt.px);
      px += theme::draw_text(dl, pt, ImVec2(px, std::round(fy + cap * 0.5f)), tok::mist(content_a), txt) + 24.0f * u;
    };
    draw_prompt(theme::Glyph::A, "CONTINUE");
    draw_prompt(theme::Glyph::Start, "SKIP");
    draw_prompt(theme::Glyph::L, "TAB");

    const char* right_meta = res.is_online
        ? (res.is_ranked ? "RANKED SET  ·  REPLAY SAVED" : "ONLINE MATCH  ·  REPLAY SAVED")
        : "LOCAL MATCH  ·  MAIN STAGE";
    const Type rm = theme::role(fonts, Role::Mono, u, 15.0f);
    const float rmw = ms::measure_type(rm, right_meta);
    const float rcap = theme::cap_height(rm.font, rm.px);
    // A 4:3 results column is too narrow for the prompts and the match tag on one row: the tag is the
    // part to lose (the prompts are how the screen is left).
    if (rx1 - rmw >= px)
      theme::draw_text(dl, rm, ImVec2(std::round(rx1 - rmw), std::round(fy + rcap * 0.5f)),
                       tok::haze(0.85f * content_a), right_meta);
  }
}

}  // namespace gx::redesigned::results
