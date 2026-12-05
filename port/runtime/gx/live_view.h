// The live 3D fighter's views (docs/redesigned-ui/live-3d.md 3.1 B and C).
//
// The native game draws a door's fighter into a corner of its frame buffer and copies it out behind
// private token 0xF9 (shim/mu_live3d.c). A backend that can resolve that copy keeps one texture per
// door slot here, at the size the overlay asks for, and the overlay draws it in the door when its tag
// matches the door's fighter and it is fresh. Everything here runs on the presentation thread (the
// backend's frame and the overlay it builds); the mutex only keeps tests and odd threading honest.
// The game's side reads one word, game_flags(), with one atomic load and never this mutex (live-3d.md
// rule 5.13): it is rewritten under the mutex wherever what it says can change.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>

#include "../abi/mu_redesigned_ui.h"

namespace gx::live_view {

constexpr int kSlots = 4;

struct View {
  uint64_t texture = 0;   // ImTextureID (0: none)
  int width = 0, height = 0;
  uint8_t kind = 0xFF, costume = 0, seq = 0;
  uint32_t age = ~0u;     // game frames since the last resolve (0: this game frame); repeated presents count nothing
};

// A slot with no texture, or a redraw request unanswered, for this many game frames in a row is given
// up for the visit (live-3d.md rule 5.14).
constexpr uint32_t kGiveUpFrames = 8;

struct Registry {
  std::mutex mutex;
  std::atomic<bool> supported{false};
  // What the game reads (MuHostApi.redesigned_ui_flags): the seat's flags, the redraw bits, and the live
  // flag taken away while a slot is given up. One atomic load on the game's side (rule 5.13).
  std::atomic<uint32_t> game_word{0};
  uint32_t host_flags = 0;   // the seat's flags as the overlay last set them (redesigned_ui::set_flags)
  uint64_t frame = 0;
  uint64_t game_sequence = 0;   // the last game frame seen (note_game_frame)
  uint64_t game_frames = 0;     // game frames seen: a view's age counts these
  struct Slot {
    int want_w = 0, want_h = 0;   // the overlay's request, pixels
    View view;
    uint64_t resolved_frame = 0;
    uint64_t resolved_game_frame = 0;
    bool resolved = false;          // the texture holds a picture (cleared whenever the texture changes)
    uint32_t resolve_us_x100 = 0;  // budget line: the last resolve's recording time
    // What the overlay last expected this slot to show (the snapshot's ready model and its tag).
    bool expect_ready = false;
    uint8_t expect_kind = 0xFF, expect_costume = 0, expect_seq = 0;
    // The give-up (rule 5.14): game frames in a row with the slot wanted and no texture, and with its
    // redraw bit set. Given up, the backend stops making its texture and the game loses the live flag,
    // until the overlay stops asking for the slot (the select is left).
    uint32_t frames_without_texture = 0, frames_unanswered = 0;
    bool given_up = false;
    // The backend is still making the textures the slot's model needs (decoded off the frame,
    // decision 18): no redraw is asked for and none counts as unanswered until they are ready.
    bool pending = false;
  } slots[kSlots];
  // Budget line (live-3d.md 6): render-thread time this frame between each slot's two tagged copies,
  // resolve included, and the GPU time of the same spans (timestamps, read back a few frames late).
  double rt_us = 0.0, rt_us_last = 0.0;   // this frame's (still recording), the last whole frame's
  uint32_t rt_draws = 0, rt_draws_last = 0;   // the draws inside those spans
  double gpu_us = 0.0;
  bool gpu_valid = false;
  double frame_us_last = 0.0;   // the backend's whole last frame on the render side, overlay included (l3rtf)
  // The simulation thread's last completed frame (host::last_sim_frame_parts): its own work without the
  // hand-over (l3simf), the hand-over (l3sub: the queue's push, or the whole render when the renderer
  // runs on that thread), and its GX decode outside the hand-over (l3dec, inside l3simf).
  double sim_own_us = 0.0, sim_handover_us = 0.0, sim_decode_us = 0.0;
  int tokens = 0;   // copies tagged with token 0xF9 in the frame being drawn (tests: the session rule)
};

inline Registry& registry() {
  static Registry r;
  return r;
}

namespace detail {

// The slots whose ready model has no current picture here (no texture yet, a texture that was
// recreated or lost, or a picture with another tag): bit i for slot i. Mutex held.
inline uint32_t redraw_mask_locked() {
  uint32_t m = 0;
  for (int i = 0; i < kSlots; ++i) {
    const auto& s = registry().slots[i];
    if (s.given_up || s.pending || !s.expect_ready || s.want_w <= 0 || s.want_h <= 0) continue;
    if (!s.resolved || !s.view.texture || s.view.kind != s.expect_kind || s.view.costume != s.expect_costume ||
        s.view.seq != s.expect_seq) {
      m |= 1u << i;
    }
  }
  return m;
}

// Rewrites the game's word from the state it follows. Mutex held; called wherever that state changes.
inline void publish_locked() {
  Registry& r = registry();
  uint32_t w = r.host_flags;
  if (w & MU_RUI_FLAG_LIVE3D) {
    bool given_up = false;
    for (const auto& s : r.slots) given_up = given_up || s.given_up;
    if (given_up) {
      w &= ~(MU_RUI_FLAG_LIVE3D | MU_RUI_FLAG_LIVE3D_STILL | MU_RUI_FLAG_LIVE3D_REDRAW_ALL);
    } else {
      w = (w & ~MU_RUI_FLAG_LIVE3D_REDRAW_ALL) |
          ((redraw_mask_locked() * MU_RUI_FLAG_LIVE3D_REDRAW0) & MU_RUI_FLAG_LIVE3D_REDRAW_ALL);
    }
  }
  r.game_word.store(w, std::memory_order_release);
}

}  // namespace detail

// ---- the game's side ----

// The word the game reads on every mu_rui_*_active() call, in matches too: one atomic load, no lock.
inline uint32_t game_flags() { return registry().game_word.load(std::memory_order_acquire); }

// The seat's flags (redesigned_ui::set_flags: the overlay, every drawn frame).
inline void set_host_flags(uint32_t flags) {
  std::lock_guard<std::mutex> lock(registry().mutex);
  registry().host_flags = flags;
  detail::publish_locked();
}

// ---- backend ----

// The running backend can resolve tagged copies (D3D12 in phase L-A, and only outside the render
// modes that keep per-present history: path tracing, RTX, the Remix layer, DLSS 5, frame generation).
inline void set_supported(bool on) { registry().supported.store(on, std::memory_order_relaxed); }
inline bool supported() { return registry().supported.load(std::memory_order_relaxed); }

// One game frame is about to be drawn and presented (before the overlay is built).
inline void begin_frame() {
  std::lock_guard<std::mutex> lock(registry().mutex);
  ++registry().frame;
  registry().rt_us_last = registry().rt_us;   // the overlay built next reports the frame just recorded
  registry().rt_us = 0.0;
  registry().rt_draws_last = registry().rt_draws;
  registry().rt_draws = 0;
}

// The size the overlay last asked for (0 x 0: nothing asked).
inline void requested_size(int slot, int* w, int* h) {
  if (slot < 0 || slot >= kSlots) { *w = *h = 0; return; }
  std::lock_guard<std::mutex> lock(registry().mutex);
  *w = registry().slots[slot].want_w;
  *h = registry().slots[slot].want_h;
}

// The slot's texture as the backend now has it (texture 0 drops it). A different texture or size holds
// no picture yet: it must not inherit the old one's freshness (review L4).
inline void set_texture(int slot, uint64_t texture, int w, int h) {
  if (slot < 0 || slot >= kSlots) return;
  std::lock_guard<std::mutex> lock(registry().mutex);
  auto& s = registry().slots[slot];
  const int nw = texture ? w : 0, nh = texture ? h : 0;
  if (!texture || texture != s.view.texture || nw != s.view.width || nh != s.view.height) s.resolved = false;
  s.view.texture = texture;
  s.view.width = nw;
  s.view.height = nh;
  detail::publish_locked();
}

// The backend recreated the slot's texture object (same id, new resource): it holds nothing yet.
inline void invalidate(int slot) {
  if (slot < 0 || slot >= kSlots) return;
  std::lock_guard<std::mutex> lock(registry().mutex);
  registry().slots[slot].resolved = false;
  detail::publish_locked();
}

// This frame's copies resolve into the slot, showing what the token said.
inline void note_resolve(int slot, uint8_t kind, uint8_t costume, uint8_t seq) {
  if (slot < 0 || slot >= kSlots) return;
  std::lock_guard<std::mutex> lock(registry().mutex);
  auto& s = registry().slots[slot];
  s.view.kind = kind;
  s.view.costume = costume;
  s.view.seq = seq;
  s.resolved_frame = registry().frame;
  s.resolved_game_frame = registry().game_frames;
  s.resolved = true;
  detail::publish_locked();
}

inline void note_resolve_time(int slot, double us) {
  if (slot < 0 || slot >= kSlots) return;
  std::lock_guard<std::mutex> lock(registry().mutex);
  registry().slots[slot].resolve_us_x100 = (uint32_t)std::clamp(us * 100.0, 0.0, 4.0e9);
}

// The frame being drawn carries this many tagged copies (clear-only ones included).
inline void note_tokens(int n) {
  std::lock_guard<std::mutex> lock(registry().mutex);
  registry().tokens = n;
}

// Render thread: a slot's span (from its clear-only copy to the end of its resolve) took this long.
inline void note_render_time(double us, uint32_t draws) {
  std::lock_guard<std::mutex> lock(registry().mutex);
  registry().rt_us += us;
  registry().rt_draws += draws;
}

// The backend's whole frame (its submit, from the frame's setup to its present), for the budget line:
// on minus off of it is what the live fighter costs the render side, the spans included (review M2).
inline void note_frame_time(double us) {
  std::lock_guard<std::mutex> lock(registry().mutex);
  registry().frame_us_last = us;
}

inline void note_sim_frame(double own_us, double handover_us, double decode_us) {
  std::lock_guard<std::mutex> lock(registry().mutex);
  registry().sim_own_us = own_us;
  registry().sim_handover_us = handover_us;
  registry().sim_decode_us = decode_us;
}

// GPU time of the live spans of a frame read back from the timestamp queries (valid false: no
// timestamps on this device).
inline void note_gpu_time(double us, bool valid) {
  std::lock_guard<std::mutex> lock(registry().mutex);
  registry().gpu_us = us;
  registry().gpu_valid = valid;
}

// ---- overlay ----

// The door's model rectangle in pixels; the backend sizes the slot texture to it. Nothing asked (0 x 0:
// the select is left, or shows no live view) ends the visit for the slot and lifts a give-up.
inline void request(int slot, int w, int h) {
  if (slot < 0 || slot >= kSlots) return;
  std::lock_guard<std::mutex> lock(registry().mutex);
  auto& s = registry().slots[slot];
  s.want_w = std::clamp(w, 0, 4096);
  s.want_h = std::clamp(h, 0, 4096);
  if (w <= 0 || h <= 0) {
    s.expect_ready = false;
    s.given_up = false;
    s.pending = false;
    s.frames_without_texture = s.frames_unanswered = 0;
  }
  detail::publish_locked();
}

// What the snapshot says the slot's model is (the overlay, every select frame it draws the door).
inline void expect(int slot, bool ready, uint8_t kind, uint8_t costume, uint8_t seq) {
  if (slot < 0 || slot >= kSlots) return;
  std::lock_guard<std::mutex> lock(registry().mutex);
  auto& s = registry().slots[slot];
  s.expect_ready = ready;
  s.expect_kind = kind;
  s.expect_costume = costume;
  s.expect_seq = seq;
  detail::publish_locked();
}

// The slots whose ready model has no current picture here (no texture yet, a texture that was
// recreated or lost, or a picture with another tag): bit i for slot i. The game draws a still model
// once and again only for these (MU_RUI_FLAG_LIVE3D_REDRAW0 << i, live-3d.md 3.1 C), which it reads in
// game_flags(); this one is for tests.
inline uint32_t redraw_mask() {
  std::lock_guard<std::mutex> lock(registry().mutex);
  return detail::redraw_mask_locked();
}

// ---- the give-up (live-3d.md rule 5.14) ----

// The backend, once per game frame it draws (the frame's sequence: a repeated present of the same game
// frame counts nothing), before this frame's textures are made. A slot that has been wanted with no
// texture, or whose redraw bit has stood unanswered, for kGiveUpFrames game frames in a row is given up
// for the visit: the backend stops making its texture, and the game loses the live flag, so the
// module stops through its own guard.
inline void note_game_frame(uint64_t sequence) {
  std::lock_guard<std::mutex> lock(registry().mutex);
  Registry& r = registry();
  if (sequence == r.game_sequence) return;
  r.game_sequence = sequence;
  ++r.game_frames;
  const uint32_t mask = detail::redraw_mask_locked();
  const bool on = r.supported.load(std::memory_order_relaxed);
  bool changed = false;
  for (int i = 0; i < kSlots; ++i) {
    auto& s = r.slots[i];
    if (s.given_up) continue;
    const bool wanted = on && s.want_w > 0 && s.want_h > 0;
    s.frames_without_texture = wanted && !s.view.texture ? s.frames_without_texture + 1 : 0;
    s.frames_unanswered = wanted && (mask & (1u << i)) ? s.frames_unanswered + 1 : 0;
    if (s.frames_without_texture >= kGiveUpFrames || s.frames_unanswered >= kGiveUpFrames) {
      s.given_up = true;
      changed = true;
    }
  }
  if (changed) detail::publish_locked();
}

// The backend: the slot's model waits for textures being made off the frame (true), or no longer.
inline void set_pending(int slot, bool pending) {
  if (slot < 0 || slot >= kSlots) return;
  std::lock_guard<std::mutex> lock(registry().mutex);
  if (registry().slots[slot].pending == pending) return;
  registry().slots[slot].pending = pending;
  detail::publish_locked();
}

inline bool given_up(int slot) {
  if (slot < 0 || slot >= kSlots) return false;
  std::lock_guard<std::mutex> lock(registry().mutex);
  return registry().slots[slot].given_up;
}

inline bool get(int slot, View* out) {
  if (slot < 0 || slot >= kSlots || !out) return false;
  std::lock_guard<std::mutex> lock(registry().mutex);
  const auto& s = registry().slots[slot];
  *out = s.view;
  out->age = s.resolved ? (uint32_t)std::min<uint64_t>(registry().game_frames - s.resolved_game_frame, 0xFFFFFFFFu) : ~0u;
  return s.view.texture != 0 && s.resolved;
}

// The frame's whole cost on both threads, for the budget line (live-3d.md 6, review M2).
struct FrameCost { double sim_own_us = 0.0, sim_handover_us = 0.0, sim_decode_us = 0.0, render_us = 0.0; };
inline FrameCost frame_cost() {
  std::lock_guard<std::mutex> lock(registry().mutex);
  const Registry& r = registry();
  return FrameCost{r.sim_own_us, r.sim_handover_us, r.sim_decode_us, r.frame_us_last};
}

// Budget line: the slots resolved this frame and the time their resolves took to record; the render
// thread's time over the live spans of the last recorded frame; the last GPU reading (-1: none on this device).
inline void budget(int* slots, double* resolve_us, double* rt_us = nullptr, double* gpu_us = nullptr,
                   int* tokens = nullptr, int* rt_draws = nullptr) {
  std::lock_guard<std::mutex> lock(registry().mutex);
  if (rt_draws) *rt_draws = (int)registry().rt_draws_last;
  if (tokens) *tokens = registry().tokens;
  if (rt_us) *rt_us = registry().rt_us_last;
  if (gpu_us) *gpu_us = registry().gpu_valid ? registry().gpu_us : -1.0;
  int n = 0;
  double us = 0.0;
  for (const auto& s : registry().slots) {
    if (s.resolved && s.resolved_frame == registry().frame) {
      ++n;
      us += s.resolve_us_x100 / 100.0;
    }
  }
  *slots = n;
  *resolve_us = us;
}

}  // namespace gx::live_view
