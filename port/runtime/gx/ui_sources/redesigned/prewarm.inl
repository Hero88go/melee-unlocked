// Match glyph prewarm (docs/redesigned-ui/DIRECTION.md 3.2, round 3; review round 3, F15).
//
// Every glyph a match can show (READY, GO!, GAME!, TIME!, SUDDEN DEATH, COMPLETE, FAILURE, the
// damage and timer digits, the plate and chip words, the pause and Training rows) is rasterised,
// and its ink outline queued, while the overlay is on another screen, so no frame between READY and
// the results pays for it. The match screen itself finds out what it needs: it is drawn into a
// scratch list from a set of synthetic states under a theme::WarmProbe, which records every glyph
// and outline the atlas does not hold yet without rasterising anything. The records are then
// rasterised a few at a time (about 0.2 ms a frame). A probe pass that finds nothing new ends it;
// words whose letters depend on the players (names, characters) get the whole capital alphabet at
// every text size under 100u. The bakes it made are held across frames, so the font atlas never
// drops them as unused before the match uses them.
// Original clean-room code. SPDX-License-Identifier: GPL-2.0-or-later

namespace gx::redesigned::prewarm {

using theme::WarmNeed;
using theme::WarmProbe;

constexpr int kStates = 16;        // synthetic match states per probe pass
constexpr int kMaxPasses = 4;      // a pass that finds nothing new ends the prewarm sooner
constexpr double kSliceUs = 200.0; // rasterising per frame (at least one glyph)
constexpr float kAlphabetUnderU = 100.0f;

struct Key {
  float w = 0.0f, h = 0.0f, fb = 0.0f;   // fb: the framebuffer scale (masks are built in screen pixels)
  const void* fonts = nullptr;
  uint64_t ink_gen = 0;
  int layout = -1, motion = -1, size = -1;
  uint32_t flags = 0, prefs = 0;
  float stock_scale = 0.0f, dmg_scale = 0.0f;
  uint8_t chars[4] = {0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t costumes[4] = {0, 0, 0, 0};
  bool operator==(const Key& o) const {
    return w == o.w && h == o.h && fb == o.fb && fonts == o.fonts && ink_gen == o.ink_gen && layout == o.layout && motion == o.motion && size == o.size &&
           flags == o.flags && prefs == o.prefs && stock_scale == o.stock_scale && dmg_scale == o.dmg_scale &&
           std::memcmp(chars, o.chars, 4) == 0 && std::memcmp(costumes, o.costumes, 4) == 0;
  }
};

struct Stats {
  int passes = 0, glyphs = 0, outlines = 0, frames = 0;
  double max_slice_us = 0.0;
  bool done = false;
};

struct State {
  Key key{};
  bool keyed = false, keyed_before = false;
  int pass = 0, step = 0;
  int ring_phase = 0;   // lens ring masks made so far (16 quarter-pixel phases)
  bool found = false;
  bool done = false;
  bool last_pass = false;
  std::vector<WarmNeed> queue;
  size_t head = 0;
  std::unordered_set<uint64_t> seen;
  std::unordered_set<uint64_t> alphabet;
  std::vector<std::pair<ImFont*, float>> keep;
  std::unordered_set<uint64_t> keep_keys;
  match::MatchState scratch;
  std::unique_ptr<ImDrawList> dl;
  uint32_t frame = 0;
  uint8_t chars[4] = {0xFF, 0xFF, 0xFF, 0xFF};
  uint8_t costumes[4] = {0, 0, 0, 0};
  Stats stats;
};

inline State& state() {
  static State s;
  return s;
}

inline uint64_t need_key(ImFont* font, float px, unsigned int cp, float radius) {
  const uint64_t f = (uint64_t)(uintptr_t)font;
  return (f * 0x9E3779B97F4A7C15ull) ^ ((uint64_t)std::lround(px * 4.0f) << 40) ^
         ((uint64_t)std::lround(radius * 4.0f) << 24) ^ (uint64_t)(cp & 0xFFFFFFu);
}

// One synthetic player: present, alive, `stocks` left, at `dmg`%.
inline MuRuiHudPlayer player(uint8_t ck, uint8_t costume, int stocks, int dmg, bool cpu, int team) {
  MuRuiHudPlayer p{};
  p.present = 1;
  p.alive = 1;
  p.char_kind = ck;
  p.costume = costume;
  p.stocks = (uint8_t)stocks;
  p.damage = (int16_t)dmg;
  p.damage_exact = (float)dmg;
  p.nana_damage = -1;
  p.is_cpu = cpu ? 1 : 0;
  p.cpu_level = cpu ? 9 : 0;
  p.team = (int8_t)team;
  p.tag_x = 200.0f + 80.0f * (float)(stocks % 4);
  p.tag_y = 260.0f;
  p.tag_visible = 1;
  p.offscreen_x = p.offscreen_y = std::nanf("");
  return p;
}

// Synthetic state `idx` at iteration `it` (0 or 1; the second lets per-frame state move on, e.g. a
// damage rise for the delta chip). Returns false when the state has no second iteration.
inline bool make_state(int idx, int it, const MuRedesignedUiSnapshot& live, const State& S, MuRedesignedUiSnapshot& s) {
  s = MuRedesignedUiSnapshot{};
  s.valid = 1;
  s.snapshot_version = MU_RUI_SNAPSHOT_VERSION;
  s.screen = MU_RUI_SCREEN_MATCH;
  s.active_flags = live.active_flags;
  s.match_active = 1;
  s.match_is_stock = 1;
  s.timer_enabled = 1;
  s.timer_seconds = 480;
  s.match_pauser = -1;
  s.match_winner_port = -1;
  s.match_winner_team = -1;
  s.match_frame = 123456;
  s.hud_pref_flags = live.hud_pref_flags & ~(uint32_t)MU_RUI_HUD_PREF_NO_GO_TEXT;
  s.hud_stock_scale = live.hud_stock_scale > 0.05f ? live.hud_stock_scale : 1.0f;
  s.hud_damage_scale = live.hud_damage_scale > 0.05f ? live.hud_damage_scale : 1.0f;
  for (int i = 0; i < 4; ++i) {
    s.hud_ext[i].lens_x = s.hud_ext[i].lens_y = std::nanf("");
    s.hud_ext[i].hp = -1;
  }
  auto ck = [&](int i) { return S.chars[i]; };
  auto cos = [&](int i) { return S.costumes[i]; };
  auto two = [&](int d0, int d1) {
    s.hud_players[0] = player(ck(0), cos(0), 4, d0, false, -1);
    s.hud_players[1] = player(ck(1), cos(1), 4, d1, true, -1);
  };
  auto four = [&](int d0, int d1, int d2, int d3, bool teams) {
    s.match_is_teams = teams ? 1 : 0;
    s.hud_players[0] = player(ck(0), cos(0), 4, d0, false, teams ? 0 : -1);
    s.hud_players[1] = player(ck(1), cos(1), 7, d1, true, teams ? 0 : -1);
    s.hud_players[2] = player(ck(2), cos(2), 1, d2, true, teams ? 1 : -1);
    s.hud_players[3] = player(ck(3), cos(3), 2, d3, false, teams ? 2 : -1);
  };
  bool more = false;
  switch (idx) {
    case 0:   // READY over the 1v1 plates at 0%
      two(0, 0);
      s.match_banner = MU_RUI_BANNER_READY;
      s.match_banner_frame = (uint8_t)(1 + it);
      more = it == 0;
      break;
    case 1:   // GO! frame 0
      two(0, 0);
      s.match_banner = it == 0 ? MU_RUI_BANNER_READY : MU_RUI_BANNER_GO;
      s.match_banner_frame = (uint8_t)(it == 0 ? 60 : 0);
      more = it == 0;
      break;
    case 2:   // the 1v1 HUD, a hit (delta chip), the digits 1 to 9, P1 over five stocks (its outlined
              // count) and P2 down to its last stock
      two(it ? 147 : 123, 58 + 31 * it);
      s.hud_players[0].stocks = 12;
      s.hud_players[1].stocks = (uint8_t)(it ? 1 : 2);
      s.timer_seconds = 754;
      s.timer_centiseconds = 69;
      more = it == 0;
      break;
    case 3:   // four players, free for all, a hit, digits and the 3-digit damage
      four(it ? 999 : 980, 456, 7, 38 + 24 * it, false);
      s.hud_players[2].stocks = (uint8_t)(it ? 1 : 2);   // LAST STOCK at the column scale
      s.timer_seconds = 478;
      s.timer_centiseconds = 21;
      more = it == 0;
      break;
    case 4:   // teams, under 10 seconds
      four(123, 0, 89, 64, true);
      s.timer_seconds = 9;
      s.timer_centiseconds = 50;
      break;
    case 5:   // three players
      four(12, 34, 56, 0, false);
      s.hud_players[3] = MuRuiHudPlayer{};
      break;
    case 6:   // GAME! with the winner's chip
      two(80, 120);
      s.match_banner = MU_RUI_BANNER_GAME;
      s.match_winner_port = 0;
      break;
    case 7:   // GAME! for a team
      four(80, 120, 10, 20, true);
      s.match_banner = MU_RUI_BANNER_GAME;
      s.match_winner_team = 1;
      break;
    case 8:   // TIME!
      two(80, 120);
      s.match_banner = MU_RUI_BANNER_TIME;
      s.timer_seconds = 0;
      break;
    case 9:   // SUDDEN DEATH (stamina-like 300% start), COMPLETE, FAILURE (F16: 2 iterations so Full motion reveals text)
    case 10:
    case 11:
      two(300, 300);
      s.match_banner = idx == 9 ? MU_RUI_BANNER_SUDDEN_DEATH : idx == 10 ? MU_RUI_BANNER_COMPLETE : MU_RUI_BANNER_FAILURE;
      s.match_banner_frame = (uint8_t)(it == 0 ? 1 : 20);
      more = (it == 0);
      break;
    case 12:   // pause by P1, every row
      two(52, 117);
      s.match_paused = 1;
      s.match_pauser = 0;
      s.match_pause_flags = 7;
      more = it == 0;
      break;
    case 13:   // pause by a CPU with Z retry, then nobody's pause in four-player
      if (it == 0) {
        two(52, 117);
        s.match_pauser = 1;
        s.match_pause_z_is_retry = 1;
        s.match_pause_flags = 5;
      } else {
        four(5, 6, 7, 8, true);
        s.match_pauser = -1;
        s.match_pause_flags = 7;
      }
      s.match_paused = 1;
      more = it == 0;
      break;
    case 14: {   // the Training pause, every kind of value
      two(0, 42);
      s.match_is_training = 1;
      s.match_is_training_pause = 1;
      s.training_row_count = 8;
      s.training_cursor = (uint8_t)(it ? 4 : 0);
      s.training_row_is_action = (1u << 6) | (1u << 7);
      static const char* const kRows[2][8][2] = {
          {{"SPEED", "\xC3\x97" "1.5"}, {"ITEM", "MOTION-SENSOR BOMB"}, {"NO. OF CPUS", "1"}, {"CPU", "ATTACK"},
           {"CPU DAMAGE", "999%"}, {"CAMERA", "NORMAL"}, {"RESET", ""}, {"FINISH", ""}},
          {{"SPEED", "2/3"}, {"ITEM", "POK\xC3\x89 BALL"}, {"NO. OF CPUS", "3"}, {"CPU", "HUMAN"},
           {"CPU DAMAGE", "0%"}, {"CAMERA", "ZOOM"}, {"RESET", ""}, {"FINISH", ""}}};
      for (int i = 0; i < 8; ++i) {
        std::snprintf(s.training_labels[i], sizeof s.training_labels[i], "%s", kRows[it][i][0]);
        std::snprintf(s.training_values[i], sizeof s.training_values[i], "%s", kRows[it][i][1]);
      }
      more = it == 0;
      break;
    }
    default: {   // stamina, Nana, hours, counting up, a set score, a lens and its chip
      two(37, 64);
      s.match_is_stamina = it == 0 ? 1 : 0;
      s.match_is_stock = it == 0 ? 0 : 1;
      s.hud_ext[0].hp = 113;
      s.hud_ext[0].hp_max = 150;
      s.hud_ext[1].hp = 86;
      s.hud_ext[1].hp_max = 150;
      s.hud_players[0].nana_damage = 29;
      s.hud_pref_flags |= MU_RUI_HUD_PREF_NANA_PERCENT;
      s.timer_shows_hours = (uint8_t)it;
      s.timer_counts_up = (uint8_t)it;
      s.timer_seconds = it ? 3725 : 61;
      s.set_best_of = 3;
      s.hud_ext[0].set_games_won = 1;
      s.hud_players[1].tag_visible = 0;
      s.hud_ext[1].lens_x = 320.0f;
      s.hud_ext[1].lens_y = 300.0f;
      s.hud_ext[1].lens_r = MU_RUI_LENS_RADIUS_480;
      s.hud_ext[1].lens_edge = MU_RUI_EDGE_BOTTOM;
      more = it == 0;
      break;
    }
  }
  return more;
}

inline void reset(State& S, const Key& k) {
  // F17 (DIRECTION 3.2 round 4): keep already-rasterised bakes held across re-keys (e.g. a CSS
  // character lock-in or rule change) unless resolution, framebuffer scale, font set, or ink cache
  // generation changed.
  const bool drop_keep = !S.keyed || S.key.w != k.w || S.key.h != k.h || S.key.fb != k.fb || S.key.fonts != k.fonts ||
                         S.key.ink_gen != k.ink_gen;
  S.key = k;
  S.keyed = true;
  S.pass = S.step = 0;
  S.found = false;
  S.done = false;
  S.last_pass = false;
  S.queue.clear();
  S.head = 0;
  S.seen.clear();
  S.alphabet.clear();
  if (drop_keep) {
    S.keep.clear();
    S.keep_keys.clear();
    // The masks of the old picture size are never drawn again (review round 5, H30).
    if (S.keyed_before) theme::ink_detail::ring_tiles().clear();
    S.ring_phase = 0;
  }
  S.keyed_before = true;
  match::reset(S.scratch);
  S.stats = Stats{};
}

// Holds every bake the prewarm made (the atlas drops bakes unused for two frames when it needs room).
inline void hold(State& S) {
  for (auto& k : S.keep) {
    ImFont* font = theme::pick_font(k.first);
    ImFontAtlas* atlas = font ? font->OwnerAtlas : nullptr;
    if (!atlas || !atlas->Builder) continue;
    if (ImFontBaked* b = font->GetFontBaked(k.second)) b->LastUsedFrame = atlas->Builder->FrameCount;
  }
}

inline void add_need(State& S, const WarmNeed& n, float u) {
  const uint64_t key = need_key(n.font, n.px, n.cp, n.radius);
  if (!S.seen.insert(key).second) return;
  S.found = true;
  S.queue.push_back(n);
  const uint64_t fk = need_key(n.font, n.px, 0, 0.0f);
  if (S.keep_keys.insert(fk).second) S.keep.emplace_back(n.font, n.px);
  // Numbers (damage, the timer, the pause's frame count): every digit, outlined as drawn.
  if (n.radius > 0.0f && S.alphabet.insert(need_key(n.font, n.px, 1, n.radius)).second) {
    for (const char* c = "0123456789%"; *c; ++c) {
      const WarmNeed d{n.font, n.px, (unsigned int)(unsigned char)*c, n.radius};
      if (S.seen.insert(need_key(d.font, d.px, d.cp, d.radius)).second) S.queue.push_back(d);
    }
  }
  // Names and characters: the whole alphabet at every text size under 100u.
  if (n.px < kAlphabetUnderU * u * 1.3f && S.alphabet.insert(fk).second) {
    static const char kSet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789%+-.:!/'&?#()";
    for (const char* c = kSet; *c; ++c) {
      const WarmNeed g{n.font, n.px, (unsigned int)(unsigned char)*c, 0.0f};
      if (S.seen.insert(need_key(g.font, g.px, g.cp, 0.0f)).second) S.queue.push_back(g);
    }
  }
}

// One synthetic state through the match screen under a probe.
inline void probe_state(State& S, int idx, const theme::Fonts& fonts, assets::DiscAssetBank& bank,
                        const MuRedesignedUiSnapshot& live, ImVec2 pic_min, ImVec2 pic_max, const hud::Presentation& pres,
                        float lift, float ws) {
  if (!S.dl) S.dl = std::make_unique<ImDrawList>(ImGui::GetDrawListSharedData());
  const theme::SwissGrid g = theme::compute_swiss_grid(pic_min, pic_max);
  WarmProbe probe;
  theme::warm_probe() = &probe;
  const std::string names[4];
  // The lens is drawn with its stand-in too, so the stand-in's masks are made here (round 5, H29).
  hud::Presentation probe_pres = pres;
  probe_pres.lens_stand_in = true;
  // The state's last snapshot is drawn twice (review round 4, F16): anything with an entrance that
  // draws nothing on its first frame (a band wipe, a chip growing in) lays out its text on the second.
  bool settled = false;
  for (int it = 0;;) {
    MuRedesignedUiSnapshot s;
    const bool more = make_state(idx, it, live, S, s);
    s.frame_counter = ++S.frame;
    S.dl->_ResetForNewFrame();
    S.dl->PushClipRectFullScreen();
    S.dl->PushTexture(ImGui::GetIO().Fonts->TexRef);
    match::draw_match_screen(S.dl.get(), fonts, bank, S.scratch, s, names, pic_min, pic_max, 1.0f / 60.0f, probe_pres, lift, ws);
    if (more) ++it;
    else if (settled) break;
    else settled = true;
  }
  theme::warm_probe() = nullptr;
  S.dl->_ResetForNewFrame();
  for (const WarmNeed& n : probe.needs) add_need(S, n, g.u);
}

// Rasterises queued glyphs (and queues their outlines) for about kSliceUs.
inline void warm_slice(State& S) {
  const auto t0 = std::chrono::steady_clock::now();
  while (S.head < S.queue.size()) {
    const WarmNeed w = S.queue[S.head++];
    ImFont* font = theme::pick_font(w.font);
    if (ImFontBaked* b = font ? font->GetFontBaked(w.px) : nullptr) {
      b->FindGlyph((ImWchar)w.cp);
      ++S.stats.glyphs;
      if (w.radius > 0.0f) {
        theme::ink_detail::cache().get(font, w.px, w.cp, w.radius);
        ++S.stats.outlines;
      }
    }
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
    if (us >= kSliceUs) break;
  }
  const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
  S.stats.max_slice_us = std::max(S.stats.max_slice_us, us);
  if (S.head >= S.queue.size()) { S.queue.clear(); S.head = 0; }
}

// Once per drawn frame, on every screen. Outside a match it moves the prewarm on by one step.
inline void frame(const theme::Fonts& fonts, assets::DiscAssetBank& bank, const MuRedesignedUiSnapshot& live,
                  ImVec2 pic_min, ImVec2 pic_max, const hud::Presentation& pres, float lift, float ws) {
  State& S = state();
  // The HD workers leave the art prewarm's queues alone while a match is on screen (assets.inl).
  assets::HdAssetWorker::set_background_paused(live.screen == MU_RUI_SCREEN_MATCH);
  if (!(live.active_flags & (MU_RUI_FLAG_HUD | MU_RUI_FLAG_PAUSE)) || !fonts.bc800) return;
  if (live.screen == MU_RUI_SCREEN_CSS) {
    // The fighters whose stock icons the plates will draw: a port's character once it is locked in
    // (a hovering hand changes it every few frames, which would start the prewarm over each time).
    for (int i = 0; i < 4; ++i) {
      const MuRuiCssPort& p = live.css_ports[i];
      if (p.kind == 3) { S.chars[i] = 0xFF; S.costumes[i] = 0; continue; }
      if (p.locked && p.char_kind < 26) { S.chars[i] = p.char_kind; S.costumes[i] = p.costume; }
    }
  }
  if (S.keyed && S.key.fonts == fonts.bc800) hold(S);
  if (live.screen == MU_RUI_SCREEN_MATCH) return;   // the prewarm never runs inside a match

  Key k;
  k.w = pic_max.x - pic_min.x;
  k.h = pic_max.y - pic_min.y;
  k.fb = theme::ink_detail::ui_fb_scale();
  k.fonts = fonts.bc800;
  k.ink_gen = theme::ink_generation();
  k.layout = (int)pres.layout;
  k.size = (int)pres.size;   // Compact draws other sizes (80u digits, 22u icons, the 50u timer)
  k.motion = (int)motion::mode();
  k.flags = live.active_flags & (MU_RUI_FLAG_HUD | MU_RUI_FLAG_PAUSE);
  k.prefs = live.hud_pref_flags;
  k.stock_scale = live.hud_stock_scale;
  k.dmg_scale = live.hud_damage_scale;
  std::memcpy(k.chars, S.chars, 4);
  std::memcpy(k.costumes, S.costumes, 4);
  if (!S.keyed || !(k == S.key)) {
    // Keep what is already warm: only the bookkeeping starts over (the passes find nothing new
    // for what the atlas already holds).
    reset(S, k);
  }
  if (S.done) return;
  ++S.stats.frames;
  if (S.ring_phase < 16) {   // one quarter-pixel phase of the lens ring's masks a frame (round 5, H30)
    hud::warm_lens_ring(theme::compute_swiss_grid(pic_min, pic_max), S.ring_phase++);
    return;
  }
  if (S.head < S.queue.size()) { warm_slice(S); return; }
  if (S.last_pass) {
    if (theme::ink_pending() == 0) S.done = S.stats.done = true;
    return;
  }
  probe_state(S, S.step, fonts, bank, live, pic_min, pic_max, pres, lift, ws);
  if (++S.step >= kStates) {
    S.step = 0;
    ++S.pass;
    S.stats.passes = S.pass;
    // A pass that found nothing new: everything it draws is warm (once the ink queue drains too).
    // Otherwise one more pass, since text measured with real glyphs can fit differently from the probe's estimates.
    if (!S.found) {
      if (theme::ink_pending() == 0) S.done = S.stats.done = true;
      else S.last_pass = true;
    } else if (S.pass >= kMaxPasses) {
      S.last_pass = true;
    }
    S.found = false;
  }
}

inline Stats stats() { return state().stats; }
inline void forget() {
  State& S = state();
  S.keyed = false;
  S.done = false;
  S.ring_phase = 0;
  S.dl.reset();
  S.queue.clear();
  S.head = 0;
  S.keep.clear();
  S.keep_keys.clear();
}

}  // namespace gx::redesigned::prewarm
