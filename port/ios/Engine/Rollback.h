// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace mu_rollback {
// Called synchronously on the engine thread. Only native capture/load are handled.
int32_t command(uint8_t, const uint8_t*, uint32_t, uint8_t*, uint32_t, uint32_t*);
void reset();
}
