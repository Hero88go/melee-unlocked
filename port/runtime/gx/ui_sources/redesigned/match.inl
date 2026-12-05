// The match screen of the "Main Stage" Redesigned UI: HUD, banners and pause, in draw order.
// Original clean-room code. SPDX-License-Identifier: GPL-2.0-or-later

namespace gx::redesigned::match {

struct MatchState {
  hud::HudState hud;
  banners::BannerState banners;
  pause::PauseState pause;
  uint32_t last_frame_counter = 0;
  bool active = false;
};

inline void reset(MatchState& s) {
  hud::reset(s.hud);
  banners::reset(s.banners);
  pause::reset(s.pause);
  s.last_frame_counter = 0;
  s.active = false;
}

// More simulation frames than this between two drawn frames means the overlay was not drawing
// (switched off, or the host showed something else: lab view, full-window settings, a spectate
// view): the HUD's held values are stale.
constexpr uint32_t kResyncFrames = 12;

// Re-seeds the HUD from the next snapshot without animation: what changed while nothing was drawn
// (damage, stocks, the clock) is the state to show, not hits, delta chips or stock slashes.
inline void resync(MatchState& s) {
  for (auto& p : s.hud.plate) p = hud::PlateState{};   // seen = false: update_plate seeds it quietly
  s.hud.timer_last_sec = -1;
  s.hud.timer_tick_age = 10.0f;
}

inline void draw_match_screen(ImDrawList* dl, const theme::Fonts& fonts, assets::DiscAssetBank& bank, MatchState& st,
                              const MuRedesignedUiSnapshot& snap, const std::string (&online)[4], ImVec2 pic_min,
                              ImVec2 pic_max, float dt, const hud::Presentation& pres, float lift_px, float ws_factor) {
  const theme::SwissGrid g = theme::compute_swiss_grid(pic_min, pic_max);
  if (!st.active || snap.frame_counter < st.last_frame_counter) {
    reset(st);
    st.active = true;
  } else if (snap.frame_counter - st.last_frame_counter > kResyncFrames) {
    resync(st);
  }
  st.last_frame_counter = snap.frame_counter;
  dt = motion::clamp_dt(dt);

  const bool hud_on = (snap.active_flags & MU_RUI_FLAG_HUD) != 0;
  const bool pause_on = (snap.active_flags & MU_RUI_FLAG_PAUSE) != 0;
  const bool training_pause = snap.match_is_training_pause != 0;
  const bool z_hidden = snap.match_paused != 0 && snap.match_pause_hud_hidden != 0;
  const bool paused = snap.match_paused != 0;
  // The Training pause is drawn by us once the game publishes its rows (snapshot v4); the game
  // then hides its own menu (gm_1884.c). Without the rows it stays the game's own screen.
  const bool training_sheet = training_pause && pause_on && snap.snapshot_version >= 4 && snap.training_row_count > 0;
  const bool pause_owned = (paused && pause_on && !training_pause && !z_hidden) || training_sheet;

  // Pause freezes the HUD: its own clocks stop with the game.
  const float hud_dt = (paused || training_pause) ? 0.0f : dt;
  for (int i = 0; i < 4; ++i) {
    if (snap.hud_players[i].present) hud::update_plate(st.hud.plate[i], snap.hud_players[i], snap.match_is_stock != 0, hud_dt);
    else st.hud.plate[i] = hud::PlateState{};
  }
  hud::update_fade(st.hud, snap, g, ws_factor, hud_dt);
  pause::update(st.pause, snap, pause_owned, dt);

  // Holding Z in pause hides everything; the training pause menu is the game's own screen.
  if (z_hidden || (training_pause && !training_sheet)) return;

  const bool frozen = paused || training_pause;
  pause::draw_scrim(dl, st.pause, g);
  pause::draw(dl, fonts, st.pause, g, true);
  // Layer order over the game (6.10, round 2), bottom to top: lens rings and their docked chips,
  // over-fighter chips, timer, plates, delta chips, banners, pause. A chip never covers the timer
  // or a plate, and the game's own lens picture is under all of it.
  if (hud_on) {
    if (!frozen) hud::draw_fighter_tags(dl, fonts, snap, online, g, ws_factor, true, &bank, pres.lens_fallback, pres.colorblind_ports, pres.lens_stand_in);
    if (!frozen) hud::draw_fighter_tags(dl, fonts, snap, online, g, ws_factor, false, &bank, pres.lens_fallback, pres.colorblind_ports);
    hud::draw_timer(dl, fonts, st.hud, snap, g, hud_dt, frozen, pres.size == hud::Size::Compact);
    hud::draw_plates(dl, fonts, bank, st.hud, snap, online, g, pres, lift_px);
    hud::draw_delta_chips(dl, fonts, st.hud);
    if (!frozen) banners::draw(dl, fonts, st.banners, snap, g);
  }
  pause::draw(dl, fonts, st.pause, g, false, dt, hud_on ? &st.hud : nullptr);
}

}  // namespace gx::redesigned::match
