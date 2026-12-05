// The loopback SessionLink (tests only, MELEE_TEST_CONSOLE_LOOPBACK): two real engines in one process,
// one per thread, over two UDP sockets on 127.0.0.1, exactly as tools/console_pair.py pairs two copies.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "yougame_console_engine.h"
#include "yougame_console_loopback.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

using namespace yougame::console;

static int checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
struct Seat {
  Engine engine;
  std::string ended;
  uint32_t frames = 0;
};

// Each seat advances `frames` bodies with a state built from the frame; `bad_from` changes seat 2's
// state from that frame on (a seat whose memory went its own way).
void play(Seat& seat, int port, uint16_t local, uint16_t peer, uint32_t frames, uint32_t bad_from) {
  std::string error;
  const loopback::Request request{port, local, peer};
  auto link = loopback::open(request, error);
  CHECK(link != nullptr);
  EngineHooks hooks;
  hooks.log = [&seat](const std::string& line) {
    if (line.rfind("console: session ended: ", 0) == 0) seat.ended = line.substr(24);
  };
  hooks.local_sample = [port](MuPadStatus& pad) { pad.button = uint16_t(0x100 * port); };
  CHECK(seat.engine.begin(std::move(link), loopback::config(request), hooks, false));
  for (uint32_t f = 0; f < frames && seat.engine.active(); ++f) {
    MuStatePod state{};
    state.rng = f;
    state.scene_major = 2;
    if (port == 2 && f >= bad_from) state.rng ^= 0x5a5a;
    Pads hardware{};
    if (!seat.engine.advance(hardware, state)) break;
    Pads composed{};
    seat.engine.read(hardware, composed);
    // Both seats see both pads: their own sample and the other seat's, the same at both.
    if (f >= 3) CHECK(composed[0].button == 0x100 && composed[1].button == 0x200);
    seat.frames = f + 1;
  }
}

void session(uint32_t frames, uint32_t bad_from, Seat& a, Seat& b, uint16_t base) {
  std::thread first([&] { play(a, 1, base, uint16_t(base + 1), frames, bad_from); });
  std::thread second([&] { play(b, 2, uint16_t(base + 1), base, frames, bad_from); });
  first.join();
  second.join();
}
}  // namespace

int main() {
  // The switch's value.
  CHECK(loopback::parse("1,47310,47311").has_value());
  CHECK(loopback::parse("2,47311,47310")->my_port == 2);
  CHECK(!loopback::parse("3,47310,47311"));
  CHECK(!loopback::parse("1,47310,47310"));
  CHECK(!loopback::parse("1,80,47311"));
  CHECK(!loopback::parse("1,47310,47311,"));
  CHECK(!loopback::parse(""));
  CHECK(Engine::valid(loopback::config(*loopback::parse("1,47310,47311"))));

  // Same state at both seats: 300 frames, five digests compared, nobody ends the session.
  {
    Seat a, b;
    session(300, ~0u, a, b, 47921);
    CHECK(a.frames == 300 && b.frames == 300);
    CHECK(a.engine.active() && b.engine.active());
    a.engine.end("done");   // closes A's link: B hears it at once
    for (int i = 0; i < 200 && b.engine.active(); ++i) {
      MuStatePod state{};
      state.rng = 300 + i;
      Pads hardware{};
      b.engine.advance(hardware, state);
    }
    CHECK(!b.engine.active());
    CHECK(b.ended == "loopback: the other seat closed the session");
  }
  // Seat 2's state differs from frame 90: the frame-120 digest catches it at both seats.
  {
    Seat a, b;
    session(300, 90, a, b, 47931);
    CHECK(!a.engine.active() || !b.engine.active());
    CHECK(a.ended == "desync" || b.ended == "desync");
    CHECK(a.frames <= 130 && b.frames <= 130);
  }
  std::printf("console loopback: %d checks passed\n", checks);
  return 0;
}
