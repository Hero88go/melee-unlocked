// The start screens' random pick and the title's two entry points (title round 3 random-pick-spec):
// one screen per visit of the title, never the same twice in a row, the last one saved in the settings
// file; picked ahead of the visit so its glyphs and art are warm before its first frame; a screen
// whose art is not in is not in the pool, and a visit whose art is late falls back to A or B (never a
// blank field, never art popping in). The pick uses the host's own generator, never the game's RNG:
// the title changes nothing in the game's state. Original clean-room code.
// SPDX-License-Identifier: GPL-2.0-or-later
// Included by menus.inl inside namespace gx::redesigned::menus.

namespace title {

inline const ScreenDef& screen_def(int s) {
  switch ((Screen)s) {
    case Screen::A: return a::def();
    case Screen::C4a: return c4a::def();
    case Screen::C5a: return c5a::def();
    case Screen::D: return d::def();
    case Screen::E: return e::def();
    default: return b::def();
  }
}

// MELEE_TEST_RUI_TITLE values: A, B, C4a, C5a, D, E (any case). -1: none.
inline int parse_screen(const char* v) {
  if (!v || !*v) return -1;
  for (int s = 0; s < kScreenCount; ++s) {
    const char* c = screen_code(s);
    size_t i = 0;
    while (c[i] && v[i] && std::tolower((unsigned char)c[i]) == std::tolower((unsigned char)v[i])) ++i;
    if (!c[i] && !v[i]) return s;
  }
  return -1;
}

// ---- The pick ----
struct Picker {
  int setting = 0;        // F1 "Title screen": 0 Random, else the screen + 1
  int last = -1;          // the last screen shown (saved as redesigned_ui_title_last)
  int last_fighter = -1;  // the last fighter shown on C4a or C5a (the next visit does not repeat it)
  int forced = -1;        // MELEE_TEST_RUI_TITLE (captures) or a test: this screen, deterministic
  int forced_fighter = -1;  // MELEE_TEST_RUI_TITLE_FIGHTER (captures): C4a's and C5a's first fighter (ckind)
  uint64_t rng = 0;
  bool have_next = false;
  TitleVisit next{};
  unsigned next_pool = 0; // the pool the next visit was picked from (a grown pool picks again)
  int pool_age = 1000;    // frames since the pool was read
  unsigned pool = 0;
};

inline uint32_t rand_u32(Picker& p) {
  if (p.rng == 0) p.rng = 0x9E3779B97F4A7C15ull;
  p.rng ^= p.rng << 13;
  p.rng ^= p.rng >> 7;
  p.rng ^= p.rng << 17;
  return (uint32_t)(p.rng >> 32);
}
inline int rand_below(Picker& p, int n) { return n <= 1 ? 0 : (int)(rand_u32(p) % (uint32_t)n); }

// Uniform over the screens in `allowed`, minus `last` when more than one is allowed. -1: none allowed.
inline int pick_from(Picker& p, unsigned allowed, int last) {
  int n = 0;
  for (int s = 0; s < kScreenCount; ++s) n += (allowed >> s) & 1u;
  if (n == 0) return -1;
  if (n > 1 && last >= 0 && ((allowed >> last) & 1u)) {
    allowed &= ~(1u << last);
    --n;
  }
  int k = rand_below(p, n);
  for (int s = 0; s < kScreenCount; ++s) {
    if (!((allowed >> s) & 1u)) continue;
    if (k-- == 0) return s;
  }
  return -1;
}

// Which screens could show now: A and B always; an art screen once enough of its art is in (C4a and C5a:
// two fighters; D: all 26 busts; E: one stage render). Asking also requests the art (prewarm queue).
inline unsigned read_pool() {
  unsigned pool = (1u << (int)Screen::A) | (1u << (int)Screen::B);
  if (!art_available()) return pool;
  int stills = 0, busts = 0, stills_no_gw = 0;
  for (int ck = 0; ck < 26; ++ck) {
    if (still(ck, false)) { ++stills; if (ck != 3) ++stills_no_gw; }
    if (bust(ck, false)) ++busts;
  }
  int stages = 0;
  for (int i = 0; i < 6; ++i) stages += stage_art(kLegalStages[i], false) ? 1 : 0;
  if (stills >= 2) pool |= 1u << (int)Screen::C4a;
  if (stills_no_gw >= 2) pool |= 1u << (int)Screen::C5a;
  if (busts == 26) pool |= 1u << (int)Screen::D;
  if (stages >= 1) pool |= 1u << (int)Screen::E;
  return pool;
}

// A visit of `screen` with its picks: fighters from those whose still is in (never last visit's first
// fighter), then the next two in the select's order; the cursor's tiles; the stages whose render is in.
inline TitleVisit make_visit(Picker& p, int screen) {
  TitleVisit v;
  v.screen = (uint8_t)screen;
  if (screen == (int)Screen::C4a || screen == (int)Screen::C5a) {
    int cands[26], n = 0;
    for (int ck = 0; ck < 26; ++ck) {
      if (screen == (int)Screen::C5a && ck == 3) continue;   // Mr. Game & Watch is a silhouette already
      if (ck == p.last_fighter) continue;
      if (!art().still || still(ck, false)) cands[n++] = ck;
    }
    int first = n > 0 ? cands[rand_below(p, n)] : (screen == (int)Screen::C5a ? 2 : 19);
    if (p.forced_fighter >= 0 && p.forced_fighter < 26) first = p.forced_fighter;
    int slot = css_slot(first);
    v.fighter[0] = (int8_t)first;
    for (int i = 1; i < 3; ++i) {
      do { slot = (slot + 1) % 26; } while (screen == (int)Screen::C5a && kCssOrder[slot] == 3);
      v.fighter[i] = kCssOrder[slot];
    }
  } else if (screen == (int)Screen::D) {
    int prev = -1;
    for (int i = 0; i < 8; ++i) {
      int t;
      do { t = rand_below(p, 26); } while (t == prev);
      v.tile[i] = (int8_t)t;
      prev = t;
    }
  } else if (screen == (int)Screen::E) {
    int order[6] = {0, 1, 2, 3, 4, 5};
    for (int i = 5; i > 0; --i) std::swap(order[i], order[rand_below(p, i + 1)]);
    int ready_n = 0;
    int8_t ready[6] = {}, rest[6] = {};
    int rest_n = 0;
    for (int i = 0; i < 6; ++i) {
      const int icon = kLegalStages[order[i]];
      if (stage_art(icon, false)) ready[ready_n++] = (int8_t)icon;
      else rest[rest_n++] = (int8_t)icon;
    }
    for (int i = 0; i < 3; ++i) v.stage[i] = i < ready_n ? ready[i] : rest[i - ready_n];
  }
  return v;
}

// The next visit's screen: the test switch, else the setting, else random over the pool.
inline TitleVisit plan_next(Picker& p, unsigned pool) {
  int s;
  if (p.forced >= 0) s = p.forced;
  else if (p.setting > 0 && p.setting <= kScreenCount) s = p.setting - 1;
  else s = pick_from(p, pool, p.last);
  if (s < 0) s = (int)Screen::B;
  return make_visit(p, s);
}

// The visit starts (the title's first frame): take the planned visit; if its art is late, show A or B
// for this visit (B when the setting or the test switch named a screen). Records it as the last shown.
inline TitleVisit begin_visit(Picker& p) {
  if (!p.have_next) {
    p.next = plan_next(p, read_pool());
    p.have_next = true;
  }
  TitleVisit v = p.next;
  p.have_next = false;
  const ScreenDef& d = screen_def(v.screen);
  if (d.ready && !d.ready(v)) {
    int s = (int)Screen::B;
    if (p.forced < 0 && p.setting == 0) s = pick_from(p, (1u << (int)Screen::A) | (1u << (int)Screen::B), p.last);
    v = make_visit(p, s < 0 ? (int)Screen::B : s);
  }
  p.last = v.screen;
  if (v.screen == (int)Screen::C4a || v.screen == (int)Screen::C5a) p.last_fighter = v.fighter[0];
  return v;
}

// Each frame off the title: keep a planned next visit and warm its art. The pool is read every 30
// frames; when it has grown since the plan (art came in), the plan is made again.
inline void tick(Picker& p, bool on_title) {
  if (on_title) return;
  if (++p.pool_age >= 30) {
    p.pool_age = 0;
    p.pool = read_pool();
    if (p.have_next && p.forced < 0 && p.setting == 0 && (p.pool & ~p.next_pool) != 0) p.have_next = false;
  }
  if (!p.have_next) {
    p.next = plan_next(p, p.pool);
    p.next_pool = p.pool;
    p.have_next = true;
  }
  const ScreenDef& d = screen_def(p.next.screen);
  if (d.warm) d.warm(p.next);
}

// ---- The glyphs: the wordmark at its size takes a frame of its own (DIRECTION 5), so A's and B's
// sizes (the fallbacks) and the next screen's are made ahead, one size per frame, and their bakes kept.
inline void prewarm(const theme::Fonts& fonts, ImVec2 pic_min, ImVec2 pic_max, const Picker& p) {
  if (!fonts.bc900) return;
  const theme::SwissGrid g = theme::compute_menu_grid(pic_min, pic_max);
  ImFont* font = theme::pick_font(fonts.bc900);
  ImFontAtlas* atlas = font ? font->OwnerAtlas : nullptr;
  if (!atlas) return;
  const int next = p.have_next ? p.next.screen : (int)Screen::B;
  const float sizes[4] = {a::lockup(g.is_narrow).word_px, b::lockup(g.is_narrow).word_px,
                          screen_def(next).lockup(g.is_narrow).word_px, g.is_narrow ? 96.0f : 124.0f};
  static int turn = 0;
  turn = (turn + 1) % 4;
  for (int i = 0; i < 4; ++i) {
    const Type wt = theme::role(fonts, Role::DisplayXXL, g.u, sizes[i]);
    ImFontBaked* b = font->GetFontBaked(wt.px);
    if (!b) continue;
    if (i == turn) {
      if (i < 3) {
        for (const char c : {'M', 'E', 'L', 'H'}) b->FindGlyph((ImWchar)c);   // H: the cap height
      } else {   // the names' size: the letters of the next visit's names
        auto warm = [&](const char* s) { for (; s && *s; ++s) b->FindGlyph((ImWchar)(unsigned char)*s); };
        if (next == (int)Screen::C4a || next == (int)Screen::C5a || next == (int)Screen::D) {
          for (int k = 0; k < 3; ++k) if (p.next.fighter[k] >= 0) warm(theme::fighter_info(p.next.fighter[k]).upper_name);
          if (next == (int)Screen::C5a) warm("CHALLENGER");
          if (next == (int)Screen::D) for (int k = 0; k < 8; ++k) warm(theme::fighter_info(kCssOrder[p.next.tile[k]]).upper_name);
        } else if (next == (int)Screen::E) {
          for (int k = 0; k < 3; ++k) if (p.next.stage[k] >= 0) warm(theme::stage_info_by_icon(p.next.stage[k]).name);
        }
      }
    }
    if (atlas->Builder) b->LastUsedFrame = atlas->Builder->FrameCount;
  }
}

// ---- One frame of the title's layers ----
inline Frame make_frame(ImDrawList* dl, const theme::Fonts& fonts, const MuRedesignedUiSnapshot& snap, TitleVisit& visit,
                        ImVec2 pic_min, ImVec2 pic_max, const char* start_key, float age, float dt, float exit) {
  Frame f;
  f.dl = dl;
  f.fonts = &fonts;
  f.g = theme::compute_menu_grid(pic_min, pic_max);
  f.snap = &snap;
  f.visit = &visit;
  f.start_key = start_key;
  f.pic_min = pic_min;
  f.pic_max = pic_max;
  f.age = age;
  f.dt = dt;
  f.exit = exit;
  f.live = exit < 0.0f;
  f.u = f.g.u;
  f.narrow = f.g.is_narrow;
  if (f.live) {
    f.alpha = mo::reduced() ? mo::clamp01(age / mo::kReducedFade) : 1.0f;
  } else {
    f.pressed = true;
    if (mo::reduced()) {
      f.alpha = 1.0f - mo::clamp01(exit / mo::kReducedFade);
    } else {
      f.hold = exit < kExitPress;
      f.edge_x = exit_edge_x(pic_min, pic_max, exit);
    }
  }
  return f;
}

inline void draw_layers(Frame& f, const MenuRowDraw* dest, ImVec2* rest_min, ImVec2* rest_max, ImVec2* now_min,
                        ImVec2* now_max) {
  const ScreenDef& d = screen_def(f.visit->screen);
  {
    // The exit's wipe: everything but the plate shows only right of the blade's edge and its stripe.
    const Plane wipe = theme::keep_right_of_slant(f.edge_x + (kEdgeStripe + kEdgeHair) * f.u, (f.pic_min.y + f.pic_max.y) * 0.5f);
    theme::ClipScope ws(&wipe, (!f.live && mo::full()) ? 1 : 0);
    if (d.art) d.art(f);
    const LockupSpec L = d.lockup(f.narrow);
    draw_eyebrow(f, L);
    if (d.word) d.word(f, L);
    else draw_word_flat(f, L);
    draw_tag(f, L, d.tag_delay);
    draw_band(f);
    draw_ticks(f);
    draw_hint(f);
    if (d.front) d.front(f);
  }
  draw_exit_edge(f);
  draw_plate(f, dest, rest_min, rest_max, now_min, now_max);
}

}  // namespace title

inline bool draw_title(ImDrawList* dl, const theme::Fonts& fonts, MenuAnimState& anim, const MuRedesignedUiSnapshot& snap,
                       ImVec2 pic_min, ImVec2 pic_max, float u_legacy, float t, float dt, const char* start_key,
                       title::Picker& picker) {
  (void)u_legacy;
  (void)t;
  // 6.2: intro movie playing (title_intro_active): overlay hidden completely.
  if (snap.title_intro_active != 0) {
    anim.title_active = false;
    return false;
  }
  if (!anim.title_active) {
    anim.title_active = true;
    anim.title_age = 0.0f;
    anim.title_visit = title::begin_visit(picker);
    title::chip_state() = {};
  } else {
    anim.title_age += std::max(0.0f, dt);
  }
  anim.title_exit_age = 10.0f;
  title::Frame f = title::make_frame(dl, fonts, snap, anim.title_visit, pic_min, pic_max, start_key, anim.title_age, dt, -1.0f);
  const title::ScreenDef& d = title::screen_def(anim.title_visit.screen);
  // Background at full opacity on frame 0 (it replaces the 4:3 erase the game no longer draws).
  title::grade_base(dl, pic_min, pic_max);
  if (d.background) d.background(f);
  title::grade_top(dl, f.g, pic_min, pic_max);
  title::draw_layers(f, nullptr, &anim.title_plate_min, &anim.title_plate_max, nullptr, nullptr);
  return true;
}

// The START exit, drawn over the main menu and its void sweep on the menu's first 260 ms (Full) or
// 80 ms (Reduced), on the screen that was shown. The game changed scene on the press frame; this is the
// title's last state riding on top, so nothing waits for it.
inline void draw_title_exit(ImDrawList* dl, const theme::Fonts& fonts, MenuAnimState& anim,
                            const MuRedesignedUiSnapshot& snap, ImVec2 pic_min, ImVec2 pic_max, float dt,
                            const char* start_key = nullptr) {
  namespace mo = gx::redesigned::motion;
  if (anim.title_exit_age >= title::kExitTotal) return;
  if (mo::off() || (mo::reduced() && anim.title_exit_age >= mo::kReducedFade)) {
    anim.title_exit_age = 10.0f;
    return;
  }
  if (anim.title_exit_age <= 0.0f) anim.title_visit.start_port = snap.title_start_port;
  anim.title_exit_drawn = true;
  title::Frame f = title::make_frame(dl, fonts, snap, anim.title_visit, pic_min, pic_max, start_key, anim.title_age, dt,
                                     anim.title_exit_age);
  title::draw_layers(f, &anim.ms_row, nullptr, nullptr, &anim.title_exit_plate_min, &anim.title_exit_plate_max);
  anim.title_exit_age += std::max(0.0f, dt);
}
