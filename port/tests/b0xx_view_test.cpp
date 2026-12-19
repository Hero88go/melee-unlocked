// b0xx_view.h: the B0XX overlay's button states, checked against box_melee.h itself: every combination of a box's
// buttons is run through the real stick maths and the view must read the directions and the modifiers back.
// SPDX-License-Identifier: GPL-2.0-or-later
#include <cstdio>
#include <cstdlib>
#include <string>

#include "b0xx_view.h"

namespace {
int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while (0)

using gx::b0xx_view::Raw;
using gx::b0xx_view::view_of;
namespace box = host::box;

Raw raw_of(const box::Result& r) {
  Raw p;
  p.stick_x = r.stick_x; p.stick_y = r.stick_y; p.sub_x = r.c_x; p.sub_y = r.c_y;
  return p;
}

void plain_buttons() {
  Raw p;
  p.button = 0x0100 | 0x0200 | 0x0400 | 0x0800 | 0x0010 | 0x1000 | 0x0040;
  gx::b0xx_view::View v = view_of(p);
  CHECK(v.a && v.b && v.x && v.y && v.z && v.start && v.l && !v.r);
  p.button = 0x0020; v = view_of(p);
  CHECK(v.r && !v.a && !v.l);
  CHECK(!view_of(Raw{}).left && !view_of(Raw{}).c_up && !view_of(Raw{}).mod_x);
}

void shields() {
  Raw p; p.trig_r = box::kLightShield;
  CHECK(view_of(p).light_shield && !view_of(p).mid_shield);
  p.trig_r = box::kMidShield;
  CHECK(view_of(p).mid_shield && !view_of(p).light_shield);
  p.trig_r = 255; p.button = 0x0020;   // the click of R: neither shield button
  CHECK(!view_of(p).light_shield && !view_of(p).mid_shield && view_of(p).r);
  p.trig_r = 100; p.button = 0;
  CHECK(!view_of(p).light_shield && !view_of(p).mid_shield);
}

void sticks() {
  Raw p; p.stick_x = -80; p.stick_y = 80; p.sub_x = 80; p.sub_y = -80;
  auto v = view_of(p);
  CHECK(v.left && !v.right && v.up && !v.down && v.c_right && !v.c_left && v.c_down && !v.c_up);
  p = {}; p.stick_x = 22; p.stick_y = -22; p.sub_x = 22; p.sub_y = -22;   // inside Melee's dead zone: nothing held
  v = view_of(p);
  CHECK(!v.left && !v.right && !v.up && !v.down && !v.c_left && !v.c_right && !v.c_up && !v.c_down);
  p.stick_x = 23; v = view_of(p); CHECK(v.right);
}

// Every combination of the box's twelve buttons that shape the sticks, through the real maths.
void every_combination() {
  int lit = 0, wrong = 0;
  for (unsigned bits = 0; bits < (1u << 12); ++bits) {
    box::Buttons in;
    in.left = bits & 1; in.right = bits & 2; in.down = bits & 4; in.up = bits & 8;
    in.c_left = bits & 16; in.c_right = bits & 32; in.c_down = bits & 64; in.c_up = bits & 128;
    in.mod_x = bits & 256; in.mod_y = bits & 512; in.shield = bits & 1024; in.b = bits & 2048;
    box::State state;
    const box::Result r = box::melee(in, state);
    const auto v = view_of(raw_of(r));
    // A direction held with nothing opposing it reads back; the opposing pairs and the D-pad layer are the box's
    // own rules (box_melee.h), checked there.
    if (in.left != in.right) { CHECK(v.left == in.left && v.right == in.right); }
    if (in.up != in.down) { CHECK(v.up == in.up && v.down == in.down); }
    // The C buttons read back too, with the C-stick at rest in the D-pad layer (Mod X + Mod Y); Mod X + Up + C-Right
    // sends the C-stick tilted (kCModXSide), which must not light C-Up.
    if (!(in.mod_x && in.mod_y)) {
      if (in.c_left != in.c_right) { CHECK(v.c_left == in.c_left && v.c_right == in.c_right); }
      if (in.c_up != in.c_down) { CHECK(v.c_up == in.c_up && v.c_down == in.c_down); }
      if (in.c_left != in.c_right && in.c_up == in.c_down) { CHECK(!v.c_up && !v.c_down); }
      if (in.c_up != in.c_down && in.c_left == in.c_right) { CHECK(!v.c_left && !v.c_right); }
    }
    // Never a modifier that was not held. (A modifier is seen only with a direction, and not on every coordinate: see
    // the counts below.)
    if (v.mod_x) { CHECK(in.mod_x && !in.mod_y); ++lit; }
    if (v.mod_y) { CHECK(in.mod_y); ++lit; }
    if (in.mod_x != in.mod_y && (in.left != in.right || in.up != in.down) && !(v.mod_x || v.mod_y)) {
      ++wrong;
      CHECK(in.mod_y && in.b);   // the one blind spot: Mod Y with B, whose full speed 80 is no modifier coordinate
    }
  }
  CHECK(lit > 100);
  std::printf("modifier lit %d times; held with a direction but not seen %d times\n", lit, wrong);
}

// Mod X + Up (or Down) + C-Right (or Left) tilts the C-stick to kCModXSide, where only the sideways C button is down.
void mod_x_c_tilt() {
  for (int up = 0; up < 2; ++up)
    for (int side = 0; side < 2; ++side) {
      box::Buttons in;
      in.mod_x = true; in.up = up == 0; in.down = up == 1; in.c_right = side == 0; in.c_left = side == 1;
      box::State state;
      const box::Result r = box::melee(in, state);
      CHECK(std::abs((int)r.c_x) == box::kCModXSide.x && std::abs((int)r.c_y) == box::kCModXSide.y);   // really tilted
      const auto v = view_of(raw_of(r));
      CHECK(v.c_right == in.c_right && v.c_left == in.c_left && !v.c_up && !v.c_down);
    }
  // A real C diagonal is (42, 68): both buttons.
  box::Buttons d; d.c_up = true; d.c_right = true;
  box::State state;
  const auto v = view_of(raw_of(box::melee(d, state)));
  CHECK(v.c_up && v.c_right);
}

void stick_values() {
  char s[32];
  gx::b0xx_view::stick_text(80, 0, s, sizeof s);   CHECK(std::string(s) == "1.0000 0.0000");
  gx::b0xx_view::stick_text(56, 56, s, sizeof s);  CHECK(std::string(s) == "0.7000 0.7000");   // not 0.7071
  gx::b0xx_view::stick_text(127, 127, s, sizeof s); CHECK(std::string(s) == "0.7000 0.7000");  // past the rim: pulled back
  gx::b0xx_view::stick_text(-53, 43, s, sizeof s); CHECK(std::string(s) == "-0.6625 0.5375");
  gx::b0xx_view::stick_text(0, 0, s, sizeof s);    CHECK(std::string(s) == "0.0000 0.0000");
}

void modifier_tables() {
  CHECK(gx::b0xx_view::modifier_of(53, 0) == 1 && gx::b0xx_view::modifier_of(0, 43) == 1);
  CHECK(gx::b0xx_view::modifier_of(27, 0) == 2 && gx::b0xx_view::modifier_of(0, 59) == 2);
  CHECK(gx::b0xx_view::modifier_of(80, 0) == 0 && gx::b0xx_view::modifier_of(56, 56) == 0 && gx::b0xx_view::modifier_of(0, 0) == 0);
  CHECK(gx::b0xx_view::modifier_of(51, 30) == 1 && gx::b0xx_view::modifier_of(40, 68) == 2 && gx::b0xx_view::modifier_of(38, 70) == 2);
  CHECK(gx::b0xx_view::modifier_of(73, 31) == 1 && gx::b0xx_view::modifier_of(47, 57) == 2);
}
}  // namespace

int main() {
  mod_x_c_tilt(); stick_values(); plain_buttons(); shields(); sticks(); every_combination(); modifier_tables();
  if (g_failures == 0) std::printf("b0xx_view_test: all passed\n");
  return g_failures == 0 ? 0 : 1;
}
