// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
// Swift returns a validated, explicitly imported grant or zero. No file discovery.
extern "C" int32_t mu_ios_read_slippi_profile(uint8_t *out, int32_t capacity);
