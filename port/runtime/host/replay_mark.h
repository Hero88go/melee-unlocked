// Marks a player leaves in a match while playing it (aLF 12-31: "a flag ... showing up in the replay"): one press, on the
// keyboard or the controller, and the replay carries the frame. The viewer shows a flag there on its timeline and its
// jump buttons stop shortly before it; the launcher's list shows which games have one.
//
// The keyboard (window thread) and the pads (simulation thread) only ask; the engine's handler, run once a frame on the
// simulation thread, puts the mark into the recording. Picture and sound of the match are untouched.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <mutex>
#include <vector>

namespace host::replay_mark {
inline constexpr int32_t kLead = 8 * 60;      // a jump to a mark lands this long before it: the press comes after the combo
inline constexpr size_t kMax = 64;            // a match's marks
inline constexpr int32_t kApart = 60;         // a second press within a second is the same mark
inline constexpr double kLateSeconds = 20.0;  // after GAME!: the match just played still takes one

// Settings: the key (0 off, else 1 F4, 2 F5, 3 F10) and the controller's press (0 off).
inline constexpr int kKeys[] = {0, 0x73, 0x74, 0x79};
inline constexpr const char* kKeyNames[] = {"Off", "F4", "F5", "F10"};
inline constexpr uint16_t kPads[] = {0, 0x0001, 0x0002, 0x0004, 0x0014, 0x0018};
inline constexpr const char* kPadNames[] = {"Off", "D-pad Left", "D-pad Right", "D-pad Down", "Z + D-pad Down", "Z + D-pad Up"};
inline constexpr int kKeyCount = 4, kPadCount = 6;
inline std::atomic<int> key{1}, pad{0};

inline std::atomic<bool> asked{false};
inline std::atomic<int32_t> said_frame{0};    // the last mark, for the note under the timer
inline std::atomic<double> said_at{-1000.0};
inline constexpr double kNoteSeconds = 1.6;

inline void key_down(unsigned vk) {
  const int k = std::clamp(key.load(std::memory_order_relaxed), 0, kKeyCount - 1);
  if (k && vk == (unsigned)kKeys[k]) asked.store(true, std::memory_order_relaxed);
}
// One controller's buttons this frame. Start held is the way to the settings (Start + D-pad Down + Z), never a mark. The
// whole press must be new: Z already held for a grab and then D-pad counts, a D-pad held from before does not.
inline void pad_frame(int port, uint16_t now) {
  static uint16_t was[4] = {};
  if (port < 0 || port > 3) return;
  const uint16_t want = kPads[std::clamp(pad.load(std::memory_order_relaxed), 0, kPadCount - 1)];
  const uint16_t fresh = (uint16_t)(now & ~was[port]);
  was[port] = now;
  if (want && !(now & 0x1000) && (now & want) == want && (fresh & want & 0x000F)) asked.store(true, std::memory_order_relaxed);
}
// The engine's part, once a frame.
inline std::function<void()>& handler() { static std::function<void()> h; return h; }
inline void tick() { if (asked.exchange(false, std::memory_order_relaxed) && handler()) handler()(); }

// Puts one into a match's list (in order, never two within a second). False: it was there, or the list is full.
inline bool add(std::vector<int32_t>* marks, int32_t frame) {
  for (int32_t m : *marks) if (frame - m < kApart && m - frame < kApart) return false;
  if (marks->size() >= kMax) return false;
  marks->insert(std::upper_bound(marks->begin(), marks->end(), frame), frame);
  return true;
}
// In the .slp: the metadata key "muMarks", a UBJSON array of int32 frames. Readers that don't know the key pass over it.
inline void encode(const std::vector<int32_t>& marks, std::vector<uint8_t>* out) {
  if (marks.empty()) return;
  static const char k[] = "U\x07muMarks[";
  out->insert(out->end(), k, k + sizeof k - 1);
  for (int32_t m : marks) {
    out->push_back('l');
    for (int s = 24; s >= 0; s -= 8) out->push_back((uint8_t)((uint32_t)m >> s));
  }
  out->push_back(']');
}
inline std::vector<int32_t> decode(const uint8_t* p, size_t n) {
  static const char k[] = "U\x07muMarks[";
  std::vector<int32_t> out;
  const uint8_t* end = p + n;
  const uint8_t* at = std::search(p, end, k, k + sizeof k - 1);
  if (at == end) return out;
  for (at += sizeof k - 1; end - at >= 5 && *at == 'l' && out.size() < kMax; at += 5)
    out.push_back((int32_t)((uint32_t)at[1] << 24 | (uint32_t)at[2] << 16 | (uint32_t)at[3] << 8 | at[4]));
  return out;
}
// The replay being watched: its marks (the loader sets them, the viewer reads them).
inline std::mutex loaded_mutex;
inline std::vector<int32_t> loaded_marks;     // loaded_mutex
inline void set_loaded(std::vector<int32_t> m) { std::lock_guard<std::mutex> lock(loaded_mutex); loaded_marks = std::move(m); }
inline std::vector<int32_t> loaded() { std::lock_guard<std::mutex> lock(loaded_mutex); return loaded_marks; }
}  // namespace host::replay_mark
