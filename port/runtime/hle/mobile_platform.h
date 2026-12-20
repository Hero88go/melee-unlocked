// Display metadata only. Never include it in game state, input frames, names or rule hashes.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>

namespace mu::platform {
#if defined(MU_IOS) && MU_IOS
inline constexpr bool mobile = true;
#else
inline constexpr bool mobile = false;
#endif
// Last unused bit of MU_BUILD's optional fifth capability byte.
inline constexpr uint8_t mobileBit = 0x40;
inline constexpr uint8_t localBit = mobile ? mobileBit : 0;
constexpr bool receivedMobile(bool hasCaps5, uint8_t caps5) {
  return hasCaps5 && (caps5 & mobileBit);
}
// YouGame's shared lobby state can outlive the client that set it.
constexpr bool recent(int64_t timestamp, int64_t now) {
  return timestamp > 0 && timestamp > now - 120 && timestamp < now + 60;
}
constexpr bool refresh(int64_t timestamp, int64_t now) {
  return !recent(timestamp,now) || timestamp <= now - 45;
}
}  // namespace mu::platform
