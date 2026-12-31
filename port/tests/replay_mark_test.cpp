// SPDX-License-Identifier: GPL-2.0-or-later
// A player's marks (host/replay_mark.h): what counts as a press, the list, and the replay file that carries them, read
// back by the game's own reader and by a plain UBJSON one (as slippi-js and the launcher read it).
#include "../runtime/host/replay_mark.h"
#include "../runtime/hle/native_replay_stream.h"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
namespace rm = host::replay_mark;

static int g_taken = 0;
static bool press(int port, std::initializer_list<uint16_t> frames) {
  const int before = g_taken;
  for (uint16_t b : frames) { rm::pad_frame(port, b); rm::tick(); }
  rm::pad_frame(port, 0); rm::tick();
  return g_taken != before;
}

int main() {
  rm::handler() = [] { ++g_taken; };
  // The keyboard: F4 unless changed, nothing when off.
  rm::key_down(0x73); rm::tick(); CHECK(g_taken == 1);
  rm::tick(); CHECK(g_taken == 1);                       // one press, one mark
  rm::key_down(0x74); rm::tick(); CHECK(g_taken == 1);   // F5 is not the key
  rm::key = 0; rm::key_down(0x73); rm::tick(); CHECK(g_taken == 1);
  // The controller: off by default; Z + D-pad Down with Z already held; never with Start (the settings' own press).
  CHECK(!press(0, {0x0004}));
  rm::pad = 4;
  CHECK(press(0, {0x0010, 0x0014}));
  CHECK(!press(0, {0x0004, 0x0014}) && !press(0, {0x0004}) && !press(0, {0x0010}));
  CHECK(!press(0, {0x1010, 0x1014}));
  CHECK(press(3, {0x0014}) && !press(4, {0x0014}));
  { const int n = g_taken; rm::pad_frame(1, 0x0014); rm::tick(); for (int i = 0; i < 30; ++i) { rm::pad_frame(1, 0x0014); rm::tick(); } CHECK(g_taken == n + 1); rm::pad_frame(1, 0); }

  std::vector<int32_t> m;
  CHECK(rm::add(&m, 500) && !rm::add(&m, 530) && !rm::add(&m, 441) && rm::add(&m, 440) && rm::add(&m, 9000));
  CHECK((m == std::vector<int32_t>{440, 500, 9000}));
  std::vector<int32_t> full;
  for (int i = 0; i < 200; ++i) rm::add(&full, i * 100);
  CHECK(full.size() == rm::kMax);

  // In a replay: a match with two marks, one of them after Game End; the next match has none.
  slippi::NativeReplayStream s;
  const std::vector<uint8_t> start(0x2F8, 0), codes(8, 0);
  const auto play = [&](int frames) {
    CHECK(s.begin_slippi(start, codes, 1767200000));
    for (int f = 0; f < frames; ++f) {
      uint8_t post[92] = {};   // Slippi's post-frame event
      for (int k = 0; k < 4; ++k) post[k] = (uint8_t)((uint32_t)f >> (24 - 8 * k));
      CHECK(s.append(0x38, post, sizeof post));
      if (f == 700) CHECK(s.add_mark(s.last_frame()));
    }
  };
  play(1500);
  const std::vector<uint8_t> before = s.encode();
  CHECK((rm::decode(before.data(), before.size()) == std::vector<int32_t>{700}));
  CHECK(s.add_mark(s.last_frame()));
  const std::vector<uint8_t> file = s.encode();
  CHECK((rm::decode(file.data(), file.size()) == std::vector<int32_t>{700, 1499}));
  const auto j = nlohmann::json::from_ubjson(file);
  CHECK(j["metadata"]["lastFrame"] == 1499 && j["metadata"]["playedOn"] == "dolphin");
  CHECK((j["metadata"]["muMarks"] == nlohmann::json{700, 1499}));
  play(300);
  const std::vector<uint8_t> next = s.encode();
  CHECK(rm::decode(next.data(), next.size()).empty() && !nlohmann::json::from_ubjson(next)["metadata"].count("muMarks"));
  std::vector<uint8_t> cut(file.begin(), file.end() - 9);   // a file that ends in the middle of the list
  CHECK(rm::decode(cut.data(), cut.size()).size() <= 2);
  std::puts("replay marks: ok");
}
