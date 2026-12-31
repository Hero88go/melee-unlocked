// SPDX-License-Identifier: GPL-2.0-or-later
// A LAN room's rules (lan_rules.h) read back by the game's own side of the room (yougame_lobby_wire.h, _setup.h):
// seats, host, CPUs, refusals, Start, two people on one PC, the finish and the next game.
namespace host { void log(const char*, ...) {} }  // No game logger in standalone tests.
#include "../runtime/hle/lan_rules.h"
#include "../runtime/hle/yougame_lobby_setup.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using namespace yougame;
using lan::RoomRules;
using lobby::json;

static uint32_t g_seed = 7;
static uint32_t rnd() { return g_seed = g_seed * 1664525u + 1013904223u; }
static lobby::State read(const json& m) {
  const auto in = lobby::decode(m);
  if (in.why) std::fprintf(stderr, "state: %s\n", in.why);
  CHECK(in.op == lobby::Op::State);
  return in.state;
}
static lobby::State now(const RoomRules& r) { return read(r.state()); }
static std::string error_of(const RoomRules::Out& o) { CHECK(o.sender.size() == 1 && o.all.empty()); return read(o.sender[0]).error; }
static void ok(const RoomRules::Out& o) {
  if (!o.sender.empty()) std::fprintf(stderr, "refused: %s\n", o.sender[0].value("error", "").c_str());
  CHECK(o.sender.empty() && !o.all.empty());
}
static json hello() { return lobby::hello_frame("settings", "card"); }
static json local_seat(int seat, int64_t rev, bool take) {
  json f = lobby::open_seat_frame(seat, rev);
  if (take) f["kind"] = "local";
  return f;
}

static void two_play() {
  RoomRules r(rnd);
  CHECK(r.join("a", "Jape") && r.join("b", "Kirbo") && r.host() == "a" && r.people() == 2);
  CHECK(now(r).host == 0 && now(r).seats[1].name == "Kirbo" && now(r).size == 6);
  ok(r.frame("a", hello()));
  CHECK(now(r).seats[0].ready && !now(r).seats[1].ready && now(r).seats[1].ready_shown);
  ok(r.frame("a", lobby::pick_frame(0, {2, 0, 0}, nullptr)));
  CHECK(error_of(r.frame("a", lobby::pick_frame(1, {2, 0, 0}, nullptr))) == "seat_owner");
  CHECK(error_of(r.frame("a", lobby::start_frame(31, now(r).rev, 2))) == "pick_required");
  ok(r.frame("b", lobby::pick_frame(1, {20, 1, 0}, nullptr)));
  CHECK(error_of(r.frame("a", lobby::start_frame(31, now(r).rev, 2))) == "digest_missing");
  ok(r.frame("b", hello()));
  CHECK(error_of(r.frame("b", lobby::start_frame(31, now(r).rev, 2))) == "host_only");
  CHECK(error_of(r.frame("a", lobby::start_frame(31, now(r).rev + 1, 2))) == "revision");
  const auto o = r.frame("a", lobby::start_frame(31, now(r).rev, 2));
  ok(o);
  CHECK(o.all.size() == 2 && r.playing());
  const auto setup = lobby::decode(o.all[0]);
  CHECK(setup.op == lobby::Op::Setup && setup.setup.stage == 31 && setup.setup.input_delay == 2);
  for (const char* me : {"a", "b"}) {
    const auto p = lobby::plan(setup.setup, me);
    if (!p.ok) std::fprintf(stderr, "plan: %s\n", p.why.c_str());
    CHECK(p.ok && p.ports == 2 && p.humans == 2 && p.machines == 2 && p.local_port == (me[0] == 'a' ? 0 : 1));
  }
  CHECK(error_of(r.frame("b", lobby::unpick_frame(1, nullptr))) == "match_active");
  CHECK(r.finish({{"t", "finish"}, {"matchId", "other"}}).all.empty() && r.playing());
  const auto done = r.finish({{"t", "finish"}, {"matchId", setup.setup.match_id}, {"ranking", {{"b"}, {"a"}}}});
  CHECK(done.all.size() == 2 && done.all[0]["t"] == "result" && !r.playing() && now(r).setup.is_null());
  CHECK(now(r).seats[0].picked);   // the next game: the picks stay
  const auto again = r.frame("a", lobby::start_frame(0, now(r).rev, 2));
  ok(again);
  CHECK(lobby::decode(again.all[0]).setup.match_id != setup.setup.match_id);
  CHECK(!r.end_session({{"t", "end-session"}, {"sessionId", again.all[0]["matchId"]}}).all.empty() && !r.playing());
}

static void host_leaves() {
  RoomRules r(rnd, 4);
  for (const char* id : {"a", "b", "c", "d"}) CHECK(r.join(id, id));
  CHECK(!r.join("e", "e") && r.join("a", "a"));   // full, and a player who is in already
  r.leave("a");
  CHECK(r.host() == "b" && now(r).host == 1 && now(r).seats[0].kind == lobby::Kind::Open && now(r).size == 4);
  CHECK(r.join("e", "e") && r.seat_of("e") == 0 && r.may_kick("b", "e") && !r.may_kick("e", "b") && !r.may_kick("b", "b"));
}

static void cpus_and_rules() {
  RoomRules r(rnd);
  r.join("a", "a"); r.join("b", "b");
  CHECK(error_of(r.frame("b", lobby::cpu_seat_frame(2, 9, now(r).rev))) == "host_only");
  ok(r.frame("a", lobby::cpu_seat_frame(2, 9, now(r).rev)));
  int64_t rev = now(r).rev;
  ok(r.frame("a", lobby::pick_frame(2, {9, 0, 1}, &rev)));
  CHECK(now(r).seats[2].kind == lobby::Kind::Cpu && now(r).seats[2].pick.ch == 9 && now(r).rev == rev + 1);
  CHECK(error_of(r.frame("a", lobby::cpu_seat_frame(1, 9, now(r).rev))) == "seat_occupied");
  lobby::Rules teams; teams.teams = true; teams.stocks = 3;
  ok(r.frame("a", lobby::rules_frame(teams, now(r).rev)));
  CHECK(now(r).rules.teams && now(r).rules.stocks == 3 && now(r).mode == "teams");
  for (const char* id : {"a", "b"}) { ok(r.frame(id, hello())); ok(r.frame(id, lobby::pick_frame(id[0] - 'a', {2, 0, 1}, nullptr))); }
  ok(r.frame("b", lobby::pick_frame(1, {2, 0, 0}, nullptr)));
  const auto o = r.frame("a", lobby::start_frame(31, now(r).rev, 2));
  ok(o);
  const auto p = lobby::plan(lobby::decode(o.all[0]).setup, "b");
  CHECK(p.ok && p.ports == 3 && p.humans == 2 && p.port[2].kind == lobby::Kind::Cpu && p.port[2].pick.team == 1);
}

// Two PCs with two people on each: doubles over LAN, everyone with their own controller.
static void two_pcs_four_people() {
  RoomRules r(rnd);
  r.join("a", "Jape"); r.join("b", "Kirbo");
  CHECK(error_of(r.frame("b", local_seat(3, now(r).rev + 5, true))) == "revision");
  ok(r.frame("b", local_seat(2, now(r).rev, true)));
  ok(r.frame("a", local_seat(3, now(r).rev, true)));
  CHECK(error_of(r.frame("a", local_seat(4, now(r).rev, true))) == "seat_occupied");   // one a PC
  CHECK(now(r).seats[2].kind == lobby::Kind::Local && now(r).seats[2].connection_id == "b" && now(r).seats[2].name == "Kirbo 2");
  CHECK(r.people() == 4);
  CHECK(error_of(r.frame("a", lobby::pick_frame(2, {2, 0, 0}, nullptr))) == "seat_owner");
  lobby::Rules teams; teams.teams = true;
  ok(r.frame("a", lobby::rules_frame(teams, now(r).rev)));
  for (const char* id : {"a", "b"}) ok(r.frame(id, hello()));
  ok(r.frame("a", lobby::pick_frame(0, {2, 0, 0}, nullptr)));
  ok(r.frame("a", lobby::pick_frame(3, {9, 0, 0}, nullptr)));
  ok(r.frame("b", lobby::pick_frame(1, {20, 0, 1}, nullptr)));
  CHECK(error_of(r.frame("a", lobby::start_frame(31, now(r).rev, 2))) == "pick_required");
  ok(r.frame("b", lobby::pick_frame(2, {12, 0, 1}, nullptr)));
  const auto o = r.frame("a", lobby::start_frame(31, now(r).rev, 2));
  ok(o);
  const auto setup = lobby::decode(o.all[0]).setup;
  const auto a = lobby::plan(setup, "a"), b = lobby::plan(setup, "b");
  if (!a.ok || !b.ok) std::fprintf(stderr, "plan: %s / %s\n", a.why.c_str(), b.why.c_str());
  CHECK(a.ok && b.ok && a.humans == 4 && a.machines == 2 && a.local_port == 0 && a.second_local_port == 1);
  CHECK(b.local_port == 2 && b.second_local_port == 3 && b.port[3].pick.ch == 12);
  r.finish({{"t", "finish"}, {"matchId", setup.match_id}});
  ok(r.frame("b", local_seat(2, now(r).rev, false)));      // the partner puts the controller down
  CHECK(now(r).seats[2].kind == lobby::Kind::Open);
  r.leave("a");                                            // a PC that leaves takes both of its people along
  CHECK(r.people() == 1 && now(r).seats[3].kind == lobby::Kind::Open);
}

int main() {
  two_play();
  host_leaves();
  cpus_and_rules();
  two_pcs_four_people();
  std::puts("lan rules: ok");
}
