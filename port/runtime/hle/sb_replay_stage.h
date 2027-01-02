// A Stage Builder custom stage inside a replay and its live copies, so a viewer needs no stage file.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A match on a custom stage names it in Game Start (sourceport/game/mexstages/stagebuilder_fork/sb_replay.c). Its
// recording then also carries the stage's stage.json, in events of their own right after Game Start and the code list,
// before the first frame. The command table declares the event, which is how Slippi's readers know to step over one
// they do not know. A recording that names no custom stage has neither the event nor its table entry.
//
// The event (kEvent, always kEventSize bytes): 'S' 'B' version 0, total u32, offset u32 (big-endian), then kPart bytes
// of the stage.json from that offset, zeros after its end. Offsets go up from 0 in steps of kPart.
//
// The game sends the events (sb_online.c, sb_online_record_stage) and, for a replay, asks for the stage they made
// (kOpReplayStage, kOpReplayRead below) through the stage transfer's private command, sb_stage::kCommand.
#pragma once
#include "sb_stage_wire.h"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace sb_replay_stage {

constexpr uint8_t kEvent = 0x70;   // Slippi's own events are 0x10 and 0x35 up; 0x55 ends a recording for its reader
constexpr uint8_t kVersion = 1;
constexpr size_t kPart = 1024;
constexpr size_t kHeader = 12;
constexpr size_t kEventSize = kHeader + kPart;

// Operations of sb_stage::kCommand, after the transfer's own (kOp*).
constexpr uint8_t kOpReplayStage = 11;   // reply: kVersion, the replay's stage.json length u32 (0: none)
constexpr uint8_t kOpReplayRead = 12;    // offset u32; reply: up to sb_stage::kChunk bytes

inline uint32_t get32(const uint8_t* p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

// Whether a Game Start payload (no command byte: the version word, then the game info block) names a custom stage.
inline bool named(const uint8_t* start, size_t size) {
  constexpr size_t at = 4 + 0x40;
  return start && size >= at + 28 && start[at] == 'S' && start[at + 1] == 'B' &&
         start[at + 2] >= 1 && start[at + 2] <= 3;
}

// The stage.json from a recording's events, handed in as they come.
class Assembler {
 public:
  // One event's payload. False (and nothing kept from it) when it is malformed or not the next part; a part already
  // here is no error to skip, which is what a second copy of the same game sends.
  bool add(const uint8_t* p, size_t n) {
    if (!p || n != kEventSize || p[0] != 'S' || p[1] != 'B' || p[2] != kVersion) return false;
    const uint32_t total = get32(p + 4), offset = get32(p + 8);
    if (total == 0 || total > sb_stage::kMaxBytes || (total_ && total != total_)) return false;
    if (offset != json_.size() || offset >= total) return false;
    total_ = total;
    const size_t len = total - offset < kPart ? total - offset : kPart;
    json_.insert(json_.end(), p + kHeader, p + kHeader + len);
    return true;
  }
  bool complete() const { return total_ && json_.size() == total_; }
  // The whole stage.json, empty until every part is in.
  std::vector<uint8_t> json() const { return complete() ? json_ : std::vector<uint8_t>(); }

 private:
  uint32_t total_ = 0;
  std::vector<uint8_t> json_;
};

// The game's kOpReplayStage and kOpReplayRead, answered from `json` (empty: the replay carries no stage).
inline bool command(const std::vector<uint8_t>& json, const uint8_t* p, size_t n, std::vector<uint8_t>& out) {
  if (!p || n < 1) return false;
  if (p[0] == kOpReplayStage && n == 1) {
    const uint32_t len = (uint32_t)json.size();
    out = {kVersion, (uint8_t)(len >> 24), (uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len};
    return true;
  }
  return p[0] == kOpReplayRead && sb_stage::read_chunk(json, p + 1, n - 1, out);
}

}  // namespace sb_replay_stage
