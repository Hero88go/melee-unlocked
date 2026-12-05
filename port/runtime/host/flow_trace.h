// Test-only per-frame flow trace for tools/flow_audit.py (MELEE_TEST_FLOW_TRACE=1).
// One "flow:" log line per simulation frame: the wall time since the last frame, the game thread's
// own time for it, the scene, and (with the Redesigned UI on, which is when the game publishes its
// snapshot) the screen, the menu row and every character select door. A test reads the lines back
// to assert on game state and to find stalls; nothing here changes the game.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "test_env.h"
#include "../abi/mu_redesigned_ui.h"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "host.h"

namespace host::flow_trace {

inline bool enabled() {
  static const bool on = [] {
    const char* v = host::test_env::getenv("MELEE_TEST_FLOW_TRACE");
    return v && v[0] && v[0] != '0';
  }();
  return on;
}

struct State {
  std::mutex lock;
  bool have = false;
  uint32_t snap_frame = 0;   // the snapshot's own frame counter (stale when it stops moving)
  char text[256] = {};
  char zones[200] = {};
};
inline State& state() { static State s; return s; }

// Game thread, MuHostApi.redesigned_ui_snapshot: keeps a compact copy of the fields a flow asserts on.
inline void snapshot(const MuRedesignedUiSnapshot* s) {
  if (!enabled() || !s) return;
  char buf[256];
  int n = std::snprintf(buf, sizeof buf, "scr=%u mk=%u sel=%u rows=%u op=%u on=%u css=%u",
                        s->screen, s->menu_kind, s->menu_selection, s->menu_item_count, s->menu_online_page,
                        s->menu_online_connected, s->css_active);
  for (int p = 0; p < 4 && n > 0 && n < (int)sizeof buf; ++p) {
    const MuRuiCssPort& d = s->css_ports[p];
    // kind / character / locked / CPU level / team / holding the coin / slider or tag list open
    n += std::snprintf(buf + n, sizeof buf - n, " p%d=%u,%d,%u,%u,%u,%u,%u%u", p + 1, d.kind,
                       d.char_kind == 0xFF ? -1 : (int)d.char_kind, d.locked, d.cpu_level, d.team,
                       d.holding_puck, d.cpu_slider_open, d.tag_dropdown_open);
  }
  if (n > 0 && n < (int)sizeof buf)
    std::snprintf(buf + n, sizeof buf - n, " sss=%u,%u,%u mt=%u,%u,%u", s->sss_active, s->sss_hovered_index,
                  s->sss_confirmed, s->match_active, s->match_paused, s->match_is_training_pause);
  State& st = state();
  std::lock_guard<std::mutex> g(st.lock);
  if (s->css_rects_valid) {
    // The game's own hit boxes for each door's kind toggle (world units, left right top bottom),
    // logged when they change: the overlay draws the toggle where its layout puts it.
    char z[200];
    int m = 0;
    for (int p = 0; p < 4 && m >= 0 && m < (int)sizeof z; ++p) {
      const float* r = s->css_door_zones[p].toggle;
      m += std::snprintf(z + m, sizeof z - m, " d%d=%.2f,%.2f,%.2f,%.2f", p + 1, r[0], r[1], r[2], r[3]);
    }
    if (std::strcmp(z, st.zones) != 0) {
      std::memcpy(st.zones, z, sizeof z);
      host::log("flow-doors:%s", z);
    }
  }
  std::memcpy(st.text, buf, sizeof buf);
  st.snap_frame = s->frame_counter;
  st.have = true;
}

// Once per simulation frame (gx_core.cpp, where the scene line is logged).
inline void frame(uint64_t seq, unsigned major, unsigned minor) {
  if (!enabled()) return;
  using clock = std::chrono::steady_clock;
  static clock::time_point last{};
  const clock::time_point now = clock::now();
  const double wall = last.time_since_epoch().count() ? std::chrono::duration<double, std::milli>(now - last).count() : 0.0;
  last = now;
  State& st = state();
  char text[256] = {};
  uint32_t sf = 0;
  {
    std::lock_guard<std::mutex> g(st.lock);
    if (st.have) std::memcpy(text, st.text, sizeof text);
    sf = st.snap_frame;
  }
  host::PadState pads[4] = {};
  host::input_last_pads(pads);   // what the game read on its last PADRead (scripted or live)
  host::log("flow: f=%llu rt=%u wall=%.2f sim=%.2f sc=%02X:%02X pad=%04X,%04X sf=%u %s", (unsigned long long)seq,
            host::retrace_count(), wall, host::last_sim_frame_ms(), major, minor, pads[0].button, pads[1].button, sf, text);
}

} // namespace host::flow_trace
