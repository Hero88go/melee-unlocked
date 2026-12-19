// The B0XX controller overlay's view of a pad: which of a box's twenty buttons are down, worked out from the state the
// game read (the same PadState the GameCube overlay draws), so it follows any device: a box sending plain buttons that
// the PC turns into stick positions (box_melee.h), a box in its normal mode, a keyboard set up as a box, or a pad.
//
// The stick and C-stick are read as the four buttons each is made of. Mod X and Mod Y have no state of their own once
// the stick has been worked out, so they are recognised by the coordinates only they produce (box_melee.h): a
// modifier held with a direction is lit, a modifier held alone is not seen. The light and mid shield buttons are the
// two trigger values the box sends (box_melee.h).
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#include "box_melee.h"

namespace gx::b0xx_view {

// The state the overlay reads: the fields of host::PadState it uses, so this header needs no other.
struct Raw {
  uint16_t button = 0;   // GameCube button bits (0x0100 A ... 0x1000 Start)
  int8_t stick_x = 0, stick_y = 0, sub_x = 0, sub_y = 0;
  uint8_t trig_r = 0;
};

// A stick reading at or past this many units (of 80) counts as that direction held. Melee's own dead zone ends at
// 22, and the smallest coordinate a box sends for a held direction is 25 (Mod Y on an up-B diagonal).
inline constexpr int kPressed = 23;

struct View {
  bool left = false, right = false, up = false, down = false;
  bool c_left = false, c_right = false, c_up = false, c_down = false;
  bool mod_x = false, mod_y = false;
  bool a = false, b = false, x = false, y = false, z = false, l = false, r = false, start = false;
  bool light_shield = false, mid_shield = false;
};

// Whether the control stick at (ax, ay) (magnitudes) is one a modifier makes: 1 Mod X, 2 Mod Y, 0 neither.
inline int modifier_of(int ax, int ay) {
  const bool across = ax >= kPressed, vertical = ay >= kPressed;
  if (across != vertical) {   // one axis held: the modifier alone gives its own single value
    if (across) return ax == host::box::kModX.x ? 1 : ax == host::box::kModY.x ? 2 : 0;
    return ay == host::box::kModX.y ? 1 : ay == host::box::kModY.y ? 2 : 0;
  }
  if (!across) return 0;
  auto same = [&](host::box::Coord c) { return c.x == ax && c.y == ay; };
  if (same(host::box::kModXShield)) return 1;
  if (same(host::box::kModYShieldUp) || same(host::box::kModYShieldDown)) return 2;
  for (int row = 0; row < 2; ++row)
    for (int angle = 0; angle < 5; ++angle) {
      if (same(host::box::kModXDiagonal[row][angle])) return 1;
      if (same(host::box::kModYDiagonal[row][angle])) return 2;
    }
  return 0;
}

// A stick as the game works with it, "x y" in steps of 1/80 with the vector clamped to length 1 and cut off, not rounded,
// the way the game's own clamp does: a full diagonal is 56, 56 and reads 0.7000 0.7000, not 0.7071.
inline void stick_text(int8_t sx, int8_t sy, char* out, std::size_t size) {
  float fx = sx / 80.f, fy = sy / 80.f;
  const float mag = std::sqrt(fx * fx + fy * fy);
  if (mag > 1.f) { fx = std::trunc(fx / mag * 80.f) / 80.f; fy = std::trunc(fy / mag * 80.f) / 80.f; }
  std::snprintf(out, size, "%.4f %.4f", fx, fy);
}

// The buttons down for one read of a pad.
inline View view_of(const Raw& pad) {
  View v;
  v.left = pad.stick_x <= -kPressed; v.right = pad.stick_x >= kPressed;
  v.down = pad.stick_y <= -kPressed; v.up = pad.stick_y >= kPressed;
  v.c_left = pad.sub_x <= -kPressed; v.c_right = pad.sub_x >= kPressed;
  v.c_down = pad.sub_y <= -kPressed; v.c_up = pad.sub_y >= kPressed;
  // Mod X with a C button sideways tilts the C-stick by the control stick's up or down (an angled forward smash): the
  // box sends (68, 42) for it, whose vertical 42 is no C-Up or C-Down press. A C diagonal is (42, 68) instead.
  if (std::abs((int)pad.sub_x) == host::box::kCModXSide.x && std::abs((int)pad.sub_y) == host::box::kCModXSide.y)
    v.c_up = v.c_down = false;
  const int mod = modifier_of(std::abs((int)pad.stick_x), std::abs((int)pad.stick_y));
  v.mod_x = mod == 1; v.mod_y = mod == 2;
  v.a = (pad.button & 0x0100) != 0; v.b = (pad.button & 0x0200) != 0;
  v.x = (pad.button & 0x0400) != 0; v.y = (pad.button & 0x0800) != 0;
  v.z = (pad.button & 0x0010) != 0; v.start = (pad.button & 0x1000) != 0;
  v.l = (pad.button & 0x0040) != 0; v.r = (pad.button & 0x0020) != 0;
  // The shield buttons press R that deep and no further; the click of R itself sends the full travel.
  v.light_shield = !v.r && pad.trig_r == host::box::kLightShield;
  v.mid_shield = !v.r && pad.trig_r == host::box::kMidShield;
  return v;
}

}  // namespace gx::b0xx_view
