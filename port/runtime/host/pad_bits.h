// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "input_binding_types.h"
namespace host {
inline constexpr uint16_t kActionPadBit[(std::size_t)BindAction::Count] = {
  0x0100, 0x0200, 0x0400, 0x0800, 0x0010, 0x1000, 0x0040, 0x0020, 0x0008, 0x0004, 0x0001, 0x0002,
  0, 0, 0, 0,  // C-stick directions are not buttons (see apply_cstick_actions)
  0, 0, 0, 0,  // control stick directions likewise (see apply_stick_actions)
  0, 0,        // the trigger travel is a value, not a button (see apply_actions)
  0, 0, 0, 0,  // the box buttons shape the sticks and the R travel (see apply_box_actions)
  0            // the stick modifier scales the button-made stick (see apply_stick_actions)
};

}  // namespace host
