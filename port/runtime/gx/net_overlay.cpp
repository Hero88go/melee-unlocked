// SPDX-License-Identifier: GPL-2.0-or-later
#include "test_env.h"
#include "net_overlay.h"
#include "net_trace.h"
#include "host.h"
#include "host_skin.h"
#include "pc_settings_lang.h"
#include "redesigned_ui.h"
#include <imgui.h>
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>

namespace net_overlay {
namespace {

constexpr size_t kWindow = 600;        // 10 seconds of ticks
constexpr float kFrameMs = 16.683f;    // one tick at the game's rate
constexpr float kTimeScaleMs = 50.0f;  // top of the frame time plot
constexpr float kPingScaleMs = 200.0f; // top of the ping line's scale
constexpr int kDepthScale = 7;         // deepest rollback the game makes

std::atomic<bool> g_enabled{false};
std::atomic<bool> g_replay{false};   // a replay shown as it was played: see set_replay
std::mutex g_note_mutex;
std::string g_note;
double g_note_until = 0.0;

bool test_mode() {
  static const bool on = host::test_env::getenv("MELEE_TEST_NET_OVERLAY") != nullptr;
  return on;
}

// Sample data for screenshots (MELEE_TEST_NET_OVERLAY): a match with a hitch, a wait for the other
// player, a spread of rollbacks, one shed and one advanced frame.
size_t sample(net_trace::Record* out) {
  for (size_t i = 0; i < kWindow; ++i) {
    net_trace::Record r;
    r.frame = (int32_t)(1000 + i);
    r.wall = i * (kFrameMs / 1000.0) + (i >= 200 ? 0.020 : 0.0);
    r.sim_ms = 2.0f + (float)(i % 7) * 0.3f + (i == 200 ? 24.0f : 0.0f);
    r.ping_ms = (uint16_t)(48 + (i * 13) % 9 + (i > 330 && i < 420 ? 60 : 0));
    r.presents = 1;
    if (i >= 340 && i < 372) { r.flags |= net_trace::kWait; r.wait_frames = (uint16_t)(i - 339); }
    if (i % 23 == 5) { r.rollbacks = 1; r.rollback_depth = (uint8_t)(1 + (i / 23) % kDepthScale); }
    if (i == 90) r.flags |= net_trace::kShed;
    if (i == 480) r.flags |= net_trace::kAdvance;
    if (i == 120) r.flags |= net_trace::kMark;
    if (i == 200) r.flags |= net_trace::kMarkVisual;
    if (i == 355) r.flags |= net_trace::kMarkInput;
    if (i == 450) r.flags |= net_trace::kMarkAudio;
    out[i] = r;
  }
  return kWindow;
}

// The newest second of `recs` (oldest first) in the 6.15 terms.
Summary summarize(const net_trace::Record* recs, size_t n) {
  Summary s;
  if (n == 0) return s;
  s.live = true;
  s.ping_ms = recs[n - 1].ping_ms;
  for (size_t i = n > 60 ? n - 60 : 0; i < n; ++i) {
    s.rollbacks += recs[i].rollbacks;
    s.deepest = std::max<int>(s.deepest, recs[i].rollback_depth);
    if (recs[i].flags & net_trace::kWait) ++s.waited;
  }
  if (s.waited > 6 || s.deepest >= 6 || s.ping_ms > 140) s.stability = 2;
  else if (s.waited > 0 || s.deepest >= 4 || s.ping_ms > 85) s.stability = 1;
  return s;
}

// Redesigned UI (DIRECTION.md 6.15): "28 MS · 2F · RB 1" in outlined mono under the match timer,
// warn or danger by threshold with the word changing too.
//
// Steady (owner 2026-12-05: the line stuttered and moved about): the numbers are read once a second
// and held, as the classic ping line does, and the line is placed from its fixed-width part in the
// mono face, so a number that gains or loses a digit, or the status word, never moves the rest. The
// fixed part is centred under the timer; the status word hangs off its right end.
void draw_compact(const Summary& now_s) {
  ImVec2 p0(0, 0), p1 = ImGui::GetIO().DisplaySize;
  gx::host_skin::picture(&p0, &p1);
  const float u = (p1.y - p0.y) / 1080.0f;
  if (u <= 0.0f) return;
  static Summary s;
  static int delay = -1;
  static double read_at = -1.0;
  const double now = host::now_seconds();
  if (read_at < 0.0 || now - read_at >= 1.0 || now < read_at) {
    s = now_s;
    const gx::redesigned_ui::NetTelemetry t = gx::redesigned_ui::net_telemetry();
    delay = t.valid ? t.input_delay_frames : -1;
    read_at = now;
  }
  char line[96];
  int at = std::snprintf(line, sizeof line, "%3d MS", std::clamp(s.ping_ms, 0, 999));
  if (delay >= 0) at += std::snprintf(line + at, sizeof line - (size_t)at, "  \xC2\xB7  %dF", std::min(delay, 9));
  at += std::snprintf(line + at, sizeof line - (size_t)at, "  \xC2\xB7  RB %d", std::min(s.deepest, 9));
  const std::string fixed(line, (size_t)at);   // every field above has a fixed width
  if (s.stability == 2) std::snprintf(line + at, sizeof line - (size_t)at, "  \xC2\xB7  UNSTABLE");
  else if (s.stability == 1) std::snprintf(line + at, sizeof line - (size_t)at, "  \xC2\xB7  WARN");
  const ImU32 fill = s.stability == 2 ? gx::host_skin::col::danger()
                     : s.stability == 1 ? gx::host_skin::col::warn() : gx::host_skin::col::paper();
  const float px = std::round(24.0f * u);
  const ImVec2 size = gx::host_skin::text_size(gx::host_skin::Face::MonoBold, px, fixed.c_str());
  const ImVec2 pos(std::round((p0.x + p1.x - size.x) * 0.5f), std::round(p0.y + 102.0f * u));
  // The background list, as the overlay's own HUD: under the F1 settings and every host window,
  // never over them.
  gx::host_skin::outlined_text(ImGui::GetBackgroundDrawList(), gx::host_skin::Face::MonoBold, px, pos, fill, line,
                               std::max(1.5f, 2.5f * u));
}

}  // namespace

Summary summary() {
  static thread_local net_trace::Record recs[60];
  const size_t n = net_trace::snapshot(recs, 60);
  if (n == 0 || g_replay.load(std::memory_order_relaxed) || host::now_seconds() - recs[n - 1].wall > 2.0) return Summary{};
  return summarize(recs, n);
}

void set_enabled(bool on) { g_enabled.store(on, std::memory_order_relaxed); }
bool enabled() { return g_enabled.load(std::memory_order_relaxed); }
void set_replay(bool on) { g_replay.store(on, std::memory_order_relaxed); }
void set_replay_note(const char* text, double seconds) {
  std::lock_guard<std::mutex> lock(g_note_mutex);
  g_note = text ? text : "";
  g_note_until = host::now_seconds() + seconds;
}

void draw(float width, float height) {
  net_trace::note_present();
  const bool test = test_mode();
  const bool replay = g_replay.load(std::memory_order_relaxed);
  const bool skin = gx::host_skin::active();   // Redesigned UI: Main Stage tokens (6.15)
  const bool graph = test || replay || g_enabled.load(std::memory_order_relaxed);
  if (!graph && !skin) return;
  static net_trace::Record recs[kWindow];   // UI thread only
  size_t n = net_trace::snapshot(recs, kWindow);
  // Between matches the ring keeps the last match's end; the overlay leaves with the match. A
  // replay's records carry the session's clock, not this run's, and stay while the replay plays.
  if (!replay && n > 0 && host::now_seconds() - recs[n - 1].wall > 2.0) n = 0;
  if (n == 0 && test) n = sample(recs);
  if (n == 0) return;
  if (skin && !replay) draw_compact(summarize(recs, n));
  if (!graph) return;
  // The graph keeps its layout; with the skin its colours go through the palette pass, its plate is
  // a Main Stage plate and its words are in JetBrains Mono.
  ImFont* const font = skin ? gx::host_skin::font(gx::host_skin::Face::Mono) : ImGui::GetFont();
  const float font_px = ImGui::GetFontSize();
  auto measure = [&](const char* s) { return font->CalcTextSizeA(font_px, FLT_MAX, 0.0f, s); };
  std::string note;
  if (replay) {
    std::lock_guard<std::mutex> lock(g_note_mutex);
    if (host::now_seconds() < g_note_until) note = g_note;
  }

  const float text_h = ImGui::GetTextLineHeight();
  const float panel_w = std::min(640.0f, width - 24.0f);
  const char* const labels[] = {"frame time", "work", "wait", "rollback (top: 7)",
      "shed", "advanced", "ping (top: 200 ms)", "mark", "visual", "input", "audio"};
  int legend_rows = 1;
  float legend_used = 0;
  for (const char* label : labels) {
    const float size = 21.0f + measure(settings_lang::text(label)).x;
    if (legend_used > 0 && legend_used + size > panel_w - 16.0f) { ++legend_rows; legend_used = 0; }
    legend_used += size;
  }
  const float panel_h = 3.0f * text_h + 116.0f + (legend_rows - 1) * (text_h + 3.0f)
                        + (note.empty() ? 0.0f : text_h + 4.0f);
  if (panel_w < 240.0f || height < panel_h + 24.0f) return;
  const ImVec2 o(width - panel_w - 12.0f, 12.0f);   // top right: the FPS and ping lines are top left
  const float plot_x = o.x + 8.0f, plot_w = panel_w - 16.0f;
  const float time_y = o.y + 8.0f + 2.0f * text_h + 4.0f, time_h = 64.0f;   // frame time, waits, sync, ping
  const float roll_y = time_y + time_h + 4.0f, roll_h = 24.0f;       // rollbacks
  const float col_w = plot_w / (float)kWindow;
  const float bar_w = std::max(1.0f, col_w);

  const ImU32 back = IM_COL32(10, 12, 18, 175), plot_back = IM_COL32(20, 22, 28, 170);
  const ImU32 text = IM_COL32(236, 240, 246, 255), dim = IM_COL32(160, 168, 184, 255);
  const ImU32 interval_col = IM_COL32(90, 110, 140, 255), work_col = IM_COL32(120, 220, 140, 255);
  const ImU32 slow_col = IM_COL32(250, 214, 60, 255), wait_col = IM_COL32(230, 70, 70, 220);
  const ImU32 shed_col = IM_COL32(250, 214, 60, 255), advance_col = IM_COL32(120, 200, 255, 255);
  const ImU32 roll_col = IM_COL32(255, 150, 60, 255), ping_col = IM_COL32(0, 255, 255, 200);
  const ImU32 mark_colors[] = {text, IM_COL32(220, 130, 255, 255), IM_COL32(100, 180, 255, 255), IM_COL32(240, 130, 180, 255)};
  const uint8_t mark_flags[] = {net_trace::kMark, net_trace::kMarkVisual, net_trace::kMarkInput, net_trace::kMarkAudio};

  ImDrawList* dl = ImGui::GetForegroundDrawList();
  if (skin) gx::host_skin::plate(dl, o, ImVec2(o.x + panel_w, o.y + panel_h), 0.92f, 6.0f);
  else dl->AddRectFilled(o, ImVec2(o.x + panel_w, o.y + panel_h), back, 6.0f);
  gx::host_skin::Recolor palette(dl);   // no-op without the skin
  dl->AddRectFilled(ImVec2(plot_x, time_y), ImVec2(plot_x + plot_w, time_y + time_h), plot_back);
  dl->AddRectFilled(ImVec2(plot_x, roll_y), ImVec2(plot_x + plot_w, roll_y + roll_h), plot_back);

  // Newest tick at the right edge; a match younger than the window fills in from the right.
  auto column = [&](size_t i) { return plot_x + col_w * (float)(kWindow - n + i); };
  unsigned rollbacks = 0, deepest = 0, waited = 0, shed = 0, advanced = 0, marks = 0;
  float prev_ping_x = 0, prev_ping_y = 0;
  for (size_t i = 0; i < n; ++i) {
    const net_trace::Record& r = recs[i];
    const float x = column(i);
    if (r.flags & net_trace::kWait) {
      // The game stood still on this tick: nothing else to say about it.
      ++waited;
      dl->AddRectFilled(ImVec2(x, time_y), ImVec2(x + bar_w, time_y + time_h), wait_col);
    } else {
      // Time since the tick before (a late tick is a tall bar), and inside it the tick's own work.
      const float interval = i > 0 ? (float)((r.wall - recs[i - 1].wall) * 1000.0) : kFrameMs;
      const float ih = time_h * std::clamp(interval / kTimeScaleMs, 0.0f, 1.0f);
      const float wh = time_h * std::clamp(r.sim_ms / kTimeScaleMs, 0.0f, 1.0f);
      dl->AddRectFilled(ImVec2(x, time_y + time_h - ih), ImVec2(x + bar_w, time_y + time_h),
                        interval > kFrameMs * 1.5f ? slow_col : interval_col);
      dl->AddRectFilled(ImVec2(x, time_y + time_h - wh), ImVec2(x + bar_w, time_y + time_h), work_col);
    }
    if (r.flags & (net_trace::kShed | net_trace::kAdvance)) {
      const bool is_shed = (r.flags & net_trace::kShed) != 0;
      ++(is_shed ? shed : advanced);
      const ImU32 col = is_shed ? shed_col : advance_col;
      dl->AddRectFilled(ImVec2(x - 1.0f, time_y), ImVec2(x + 2.0f, time_y + 10.0f), col);
      dl->AddTriangleFilled(ImVec2(x - 4.0f, time_y + 10.0f), ImVec2(x + 5.0f, time_y + 10.0f),
                            ImVec2(x + 0.5f, time_y + 16.0f), col);
    }
    if (r.rollbacks) {
      rollbacks += r.rollbacks;
      deepest = std::max<unsigned>(deepest, r.rollback_depth);
      // Height is the depth in frames; a rollback of unknown depth is a short mark.
      const float depth = r.rollback_depth ? (float)std::min<int>(r.rollback_depth, kDepthScale) : 0.5f;
      const float rh = roll_h * depth / (float)kDepthScale;
      dl->AddRectFilled(ImVec2(x, roll_y + roll_h - rh), ImVec2(x + std::max(2.0f, bar_w), roll_y + roll_h), roll_col);
    }
    const float px = x + bar_w * 0.5f;
    const float py = time_y + time_h - time_h * std::clamp((float)r.ping_ms / kPingScaleMs, 0.0f, 1.0f);
    if (i > 0) dl->AddLine(ImVec2(prev_ping_x, prev_ping_y), ImVec2(px, py), ping_col, 1.0f);
    prev_ping_x = px; prev_ping_y = py;
  }
  // Marks cross both plots so a reported visual, input or audio problem can
  // be lined up with its timing and rollback history.
  for (size_t i = 0; i < n; ++i) {
    for (size_t m = 0; m < 4; ++m) if (recs[i].flags & mark_flags[m]) {
      ++marks;
      const float x = column(i);
      dl->AddLine(ImVec2(x, time_y), ImVec2(x, roll_y + roll_h), mark_colors[m], 1.0f);
      dl->AddTriangleFilled(ImVec2(x - 3, roll_y + roll_h - 5), ImVec2(x + 3, roll_y + roll_h - 5),
                            ImVec2(x, roll_y + roll_h), mark_colors[m]);
    }
  }
  // One tick at the game's rate, as a guide across the frame time plot.
  const float guide_y = time_y + time_h - time_h * (kFrameMs / kTimeScaleMs);
  dl->AddLine(ImVec2(plot_x, guide_y), ImVec2(plot_x + plot_w, guide_y), IM_COL32(210, 215, 225, 90), 1.0f);

  const net_trace::Record& last = recs[n - 1];
  char line[320];
  std::snprintf(line, sizeof line, settings_lang::text("%s   ping %u ms   rollbacks %u (deepest %u)"),
                settings_lang::text(replay ? "As it was played" : "Network and timing"),
                (unsigned)last.ping_ms, rollbacks, deepest);
  dl->PushClipRect(o, ImVec2(o.x + panel_w, o.y + panel_h), true);
  dl->AddText(font, font_px, ImVec2(plot_x, o.y + 6.0f), text, line);
  std::snprintf(line, sizeof line, settings_lang::text("waited %u ticks   shed %u   advanced %u   marks %u"), waited, shed, advanced, marks);
  dl->AddText(font, font_px, ImVec2(plot_x, o.y + 6.0f + text_h), dim, line);
  // Legend, each word beside the color of its mark.
  const ImU32 colors[] = {interval_col, work_col, wait_col, roll_col, shed_col, advance_col, ping_col,
                         mark_colors[0], mark_colors[1], mark_colors[2], mark_colors[3]};
  float kx = plot_x;
  float ky = roll_y + roll_h + 4.0f;
  for (size_t i = 0; i < sizeof labels / sizeof labels[0]; ++i) {
    const char* label = settings_lang::text(labels[i]);
    const float size = 21.0f + measure(label).x;
    if (kx > plot_x && kx + size > plot_x + plot_w) { kx = plot_x; ky += text_h + 3.0f; }
    dl->AddRectFilled(ImVec2(kx, ky + 3.0f), ImVec2(kx + 8.0f, ky + text_h - 3.0f), colors[i]);
    dl->AddText(font, font_px, ImVec2(kx + 11.0f, ky), dim, label);
    kx += size;
  }
  if (!note.empty()) dl->AddText(font, font_px, ImVec2(plot_x, ky + text_h + 4.0f), slow_col, note.c_str());
  dl->PopClipRect();
}

}  // namespace net_overlay
