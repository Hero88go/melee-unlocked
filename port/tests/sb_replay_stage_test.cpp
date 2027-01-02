// The custom stage inside a recording (port/runtime/hle/sb_replay_stage.h): its parts, and the game's reads of it.
// SPDX-License-Identifier: GPL-3.0-or-later
#include "sb_replay_stage.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using namespace sb_replay_stage;

static std::vector<uint8_t> part(const std::vector<uint8_t>& json, size_t at) {
  std::vector<uint8_t> e(kEventSize);
  e[0] = 'S'; e[1] = 'B'; e[2] = kVersion;
  for (int i = 0; i < 4; ++i) {
    e[4 + i] = (uint8_t)(json.size() >> (24 - 8 * i));
    e[8 + i] = (uint8_t)(at >> (24 - 8 * i));
  }
  for (size_t i = 0; i < kPart && at + i < json.size(); ++i) e[kHeader + i] = json[at + i];
  return e;
}

int main() {
  for (const size_t size : {size_t(1), kPart, kPart + 1, size_t(8157), sb_stage::kMaxBytes}) {
    std::vector<uint8_t> json(size);
    for (size_t i = 0; i < size; ++i) json[i] = (uint8_t)(i * 31 + 7);
    Assembler a;
    for (size_t at = 0; at < size; at += kPart) {
      CHECK(!a.complete() && a.json().empty());
      const auto e = part(json, at);
      CHECK(a.add(e.data(), e.size()));
      CHECK(!a.add(e.data(), e.size()));   // the same part again
    }
    CHECK(a.json() == json);
    // The game's side: the length, then every byte.
    std::vector<uint8_t> out, got;
    const uint8_t ask[] = {kOpReplayStage};
    CHECK(command(json, ask, 1, out) && out.size() == 5 && out[0] == kVersion && get32(&out[1]) == size);
    for (size_t at = 0; at < size; at += out.size()) {
      const uint8_t read[] = {kOpReplayRead, 0, 0, (uint8_t)(at >> 8), (uint8_t)at};
      CHECK(command(json, read, sizeof read, out) && !out.empty());
      got.insert(got.end(), out.begin(), out.end());
    }
    CHECK(got == json);
  }
  // Refused: a gap, another length, too long, empty, a wrong tag, version or size.
  const std::vector<uint8_t> json(3000, 5);
  Assembler a;
  auto e = part(json, kPart);
  CHECK(!a.add(e.data(), e.size()));
  e = part(json, 0);
  CHECK(!a.add(e.data(), e.size() - 1) && !a.add(nullptr, e.size()));
  for (const int at : {0, 1, 2}) { auto bad = e; ++bad[at]; CHECK(!a.add(bad.data(), bad.size())); }
  CHECK(a.add(e.data(), e.size()));
  e = part(std::vector<uint8_t>(3001, 5), kPart);
  CHECK(!a.add(e.data(), e.size()));
  e = part(std::vector<uint8_t>(sb_stage::kMaxBytes + 1, 5), 0);
  CHECK(!Assembler().add(e.data(), e.size()));
  e = part({}, 0);
  CHECK(!Assembler().add(e.data(), e.size()));
  // No stage in the replay: length 0; other operations are not this one's.
  std::vector<uint8_t> out;
  const uint8_t ask[] = {kOpReplayStage}, other[] = {sb_stage::kOpProbe};
  CHECK(command({}, ask, 1, out) && get32(&out[1]) == 0);
  CHECK(!command({}, other, 1, out) && !command({}, nullptr, 0, out));
  // Which Game Starts name a stage.
  std::vector<uint8_t> start(0x2F8);
  CHECK(!named(start.data(), start.size()));
  start[0x44] = 'S'; start[0x45] = 'B'; start[0x46] = 1;
  CHECK(named(start.data(), start.size()) && !named(start.data(), 0x50) && !named(nullptr, 0x2F8));
  for (int v = 0; v <= 4; ++v) { start[0x46] = (uint8_t)v; CHECK(named(start.data(), start.size()) == (v >= 1 && v <= 3)); }
  std::puts("sb_replay_stage_test: ok");
  return 0;
}
