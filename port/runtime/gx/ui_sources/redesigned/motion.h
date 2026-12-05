// "Main Stage" motion library (docs/redesigned-ui/DIRECTION.md section 4): named curves and
// springs, the duration classes, stagger, and the Motion setting (Full / Reduced / Off).
// Animation only ever decorates a change that has already happened; nothing here delays input
// or a value. Original clean-room code. SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>

namespace gx::redesigned::motion {

// ---- 4.7 The Motion setting ----
enum class Mode : int { Full = 0, Reduced = 1, Off = 2 };

inline std::atomic<int>& mode_storage() {
  static std::atomic<int> m{0};
  return m;
}
inline void set_mode(Mode m) { mode_storage().store((int)m, std::memory_order_relaxed); }
inline Mode mode() { return (Mode)mode_storage().load(std::memory_order_relaxed); }
inline bool full() { return mode() == Mode::Full; }
inline bool reduced() { return mode() == Mode::Reduced; }
inline bool off() { return mode() == Mode::Off; }

// ---- 4.2 Durations (seconds) ----
constexpr float kInstant = 0.0f;
constexpr float kMicro = 0.080f;
constexpr float kFast = 0.120f;
constexpr float kBase = 0.180f;
constexpr float kSlow = 0.260f;
constexpr float kSignature = 0.700f;
constexpr float kExitScale = 0.6f;          // exits run at 60% of the matching entrance
constexpr float kReducedFade = 0.080f;      // Reduced: every transition becomes an 80 ms opacity change
constexpr float kMaxDt = 0.100f;            // host dt is clamped to 100 ms

inline float clamp01(float t) { return std::clamp(t, 0.0f, 1.0f); }

// ---- 4.1 Curves ----
// CSS-style cubic bezier through (0,0), (x1,y1), (x2,y2), (1,1); y for a given x by Newton.
struct Bezier {
  float x1, y1, x2, y2;
  float eval(float x) const {
    x = clamp01(x);
    if (x <= 0.0f || x >= 1.0f) return x;
    auto bx = [&](float t) { const float it = 1.0f - t; return 3.0f * it * it * t * x1 + 3.0f * it * t * t * x2 + t * t * t; };
    auto by = [&](float t) { const float it = 1.0f - t; return 3.0f * it * it * t * y1 + 3.0f * it * t * t * y2 + t * t * t; };
    auto dbx = [&](float t) { const float it = 1.0f - t; return 3.0f * it * it * x1 + 6.0f * it * t * (x2 - x1) + 3.0f * t * t * (1.0f - x2); };
    float t = x;
    for (int i = 0; i < 8; ++i) {
      const float d = dbx(t);
      if (std::fabs(d) < 1e-6f) break;
      t = clamp01(t - (bx(t) - x) / d);
    }
    // A few bisection steps guard the flat ends of steep curves.
    float lo = 0.0f, hi = 1.0f;
    for (int i = 0; i < 12 && std::fabs(bx(t) - x) > 1e-5f; ++i) {
      if (bx(t) < x) lo = t; else hi = t;
      t = 0.5f * (lo + hi);
    }
    return by(t);
  }
};

constexpr Bezier kSnap{0.16f, 1.0f, 0.3f, 1.0f};      // entrances, wipes, anything answering an input
constexpr Bezier kSwift{0.2f, 0.0f, 0.0f, 1.0f};      // between two resting states, draw-on strokes
constexpr Bezier kExit{0.4f, 0.0f, 1.0f, 1.0f};       // everything leaving
constexpr Bezier kPunch{0.34f, 1.56f, 0.64f, 1.0f};   // coin drop, stock pop, delta chip (~10% overshoot)

inline float snap(float t) { return kSnap.eval(t); }
inline float swift(float t) { return kSwift.eval(t); }
inline float exit(float t) { return kExit.eval(t); }
inline float linear(float t) { return clamp01(t); }
// Punch overshoots; Reduced and Off take the overshoot out (4.7).
inline float punch(float t) { return full() ? kPunch.eval(t) : kSnap.eval(t); }

// Normalised progress of `elapsed` through `duration` (1 when the duration is zero or Off).
inline float progress(float elapsed, float duration) {
  if (off() || duration <= 0.0f) return 1.0f;
  return clamp01(elapsed / duration);
}

// An entrance under the Motion setting: alpha and the share of travel left (1 = at the start).
struct Entrance {
  float alpha = 1.0f;
  float travel = 0.0f;   // multiply by the travel distance; 0 at rest
  float t = 1.0f;        // eased progress 0..1 (Full only; 1 otherwise)
};
inline Entrance enter(float elapsed, float duration, const Bezier& curve = kSnap, float delay = 0.0f) {
  Entrance e;
  const float local = elapsed - delay;
  if (off()) return e;
  if (reduced()) {
    e.alpha = clamp01(local / kReducedFade);
    return e;
  }
  const float p = duration > 0.0f ? clamp01(local / duration) : 1.0f;
  const float k = curve.eval(p);
  e.alpha = clamp01(local / std::max(0.001f, duration * 0.6f));
  e.travel = 1.0f - k;
  e.t = k;
  return e;
}
// An entrance for anything that carries a value or answers an input (review round 1, F7): it is
// at full opacity on its first frame and animates travel only. Reduced and Off: at rest at once.
inline Entrance enter_value(float elapsed, float duration, const Bezier& curve = kSnap, float delay = 0.0f) {
  Entrance e;
  if (!full()) return e;
  const float local = elapsed - delay;
  const float p = duration > 0.0f ? clamp01(local / duration) : 1.0f;
  const float k = curve.eval(p);
  e.travel = 1.0f - k;
  e.t = k;
  return e;
}
// The matching exit: 60% of the entrance's duration, on `exit`.
inline Entrance leave(float elapsed, float entrance_duration) {
  Entrance e;
  if (off()) { e.alpha = 0.0f; e.travel = 1.0f; e.t = 0.0f; return e; }
  if (reduced()) { e.alpha = 1.0f - clamp01(elapsed / kReducedFade); return e; }
  const float p = clamp01(elapsed / std::max(0.001f, entrance_duration * kExitScale));
  const float k = kExit.eval(p);
  e.alpha = 1.0f - p;
  e.travel = k;
  e.t = 1.0f - k;
  return e;
}

// ---- 4.3 Stagger: 24 ms per item in reading order, capped at six steps ----
constexpr float kStaggerStep = 0.024f;
constexpr int kStaggerCap = 6;
inline float stagger(int index) {
  if (!full()) return 0.0f;
  return kStaggerStep * (float)std::clamp(index, 0, kStaggerCap - 1);
}

// ---- Springs: fixed 1/240 s substeps, so 60, 120 and 240 Hz behave the same ----
struct SpringParams { float stiffness, damping, mass; };
constexpr SpringParams kSpringUi{600.0f, 40.0f, 1.0f};      // highlight plate following selection
constexpr SpringParams kSpringHeavy{320.0f, 30.0f, 1.0f};   // large panels following a value

struct Spring {
  float x = 0.0f, v = 0.0f;
  float carry = 0.0f;
  bool primed = false;
  void snap_to(float target) { x = target; v = 0.0f; carry = 0.0f; primed = true; }
  float step(float target, float dt, const SpringParams& p = kSpringUi) {
    if (!primed) { snap_to(target); return x; }
    if (!full()) { snap_to(target); return x; }   // Reduced and Off: no travel
    constexpr float h = 1.0f / 240.0f;
    carry += std::clamp(dt, 0.0f, kMaxDt);
    while (carry >= h) {
      const float a = (-p.stiffness * (x - target) - p.damping * v) / p.mass;
      v += a * h;
      x += v * h;
      carry -= h;
    }
    if (std::fabs(x - target) < 0.01f && std::fabs(v) < 0.05f) { x = target; v = 0.0f; }
    return x;
  }
};

// Clamped host dt for timelines (4.1).
inline float clamp_dt(float dt) { return std::clamp(dt, 0.0f, kMaxDt); }

}  // namespace gx::redesigned::motion
