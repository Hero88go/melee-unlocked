// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "session_types.h"
#include <cstring>

namespace mu_net {
// The game info block the match starts from, written field by field from the descriptor. The
// layout is the game's own start-of-match structure: a 0x60-byte header and six 0x24-byte player
// entries. Everything a descriptor does not decide is the fixed singles setup (no items, no teams).
inline void build_game_info(const SessionDescriptor& d, uint8_t* b) {
  std::memset(b, 0, 0x138);
  static const uint8_t one[4] = {0x3F, 0x80, 0x00, 0x00};   // 1.0f
  b[0x00] = 0x32; b[0x01] = 0x01;
  b[0x02] = (d.features & kFeaturePauseAllowed) ? 0x86 : 0x8E;   // bit 3 set = pause off
  b[0x03] = 0x4C; b[0x04] = 0xC3;
  b[0x08] = 0;      // not teams
  b[0x0B] = 0xFF;   // item frequency: none
  b[0x0C] = 0xFF; b[0x0D] = 0x6E;
  b[0x0E] = (uint8_t)(d.stage >> 8); b[0x0F] = (uint8_t)d.stage;
  for (int i = 0; i < 4; ++i) b[0x10+i] = uint8_t(d.timer_seconds >> (24-8*i));
  b[0x20] = b[0x21] = b[0x22] = 0xFF;
  b[0x23] = 0xF8; b[0x27] = 0x0F;   // item switch, 0x23..0x2A: every item off
  std::memcpy(b + 0x2C, one, 4); std::memcpy(b + 0x30, one, 4); std::memcpy(b + 0x34, one, 4);
  for (int i = 0; i < 6; ++i) {
    uint8_t* p = b + 0x60 + i * 0x24;
    const bool human = i < kMaxSlots && d.players[i].present;
    p[0x00] = human ? d.players[i].character : (i < 4 ? 0x15 : 0x21);
    p[0x01] = human ? 0 : 3;                    // 0 = human, 3 = empty
    p[0x02] = i < 4 ? d.stocks : 4;
    p[0x03] = human ? d.players[i].color : 0;
    p[0x05] = human ? (uint8_t)i : 0xFF;
    p[0x08] = 0x09;
    p[0x0A] = 0x78;
    p[0x0C] = i < 4 ? 0xC0 : 0x40;
    p[0x0E] = 0x04;
    p[0x0F] = i < 4 ? 0x01 : 0x00;
    std::memcpy(p + 0x18, one, 4); std::memcpy(p + 0x1C, one, 4); std::memcpy(p + 0x20, one, 4);
  }
  // Two players on the same character and color: the second gets the next shade, as the game's
  // own character select does. Sheik counts as Zelda (one fighter, two forms).
  for (int i = 0; i < kMaxSlots; ++i) {
    if (!d.players[i].present) continue;
    uint8_t shade = 0;
    const uint8_t ci = d.players[i].character == 0x13 ? 0x12 : d.players[i].character;
    for (int j = 0; j < i; ++j) {
      if (!d.players[j].present) continue;
      const uint8_t cj = d.players[j].character == 0x13 ? 0x12 : d.players[j].character;
      if (ci == cj && d.players[i].color == d.players[j].color) ++shade;
    }
    b[0x60 + i * 0x24 + 0x07] = shade;
  }
}

} // namespace mu_net
