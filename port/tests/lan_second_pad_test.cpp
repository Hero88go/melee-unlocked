// SPDX-License-Identifier: GPL-2.0-or-later
// Two people on one PC in a LAN room: each game's own session (yougame_lobby.h) talking to the room (lan_rules.h),
// through the view the character select reads (mu_lobby_wire.h). A second controller takes an open door, picks,
// leaves again; two asking at once both get one; the host's Start waits for everybody's fighter.
namespace host { void log(const char*, ...) {} }  // No game logger in standalone tests.
#include "../runtime/hle/lan_rules.h"
#include "../runtime/hle/yougame_lobby_screen.h"
#include "../runtime/hle/yougame_lobby_setup.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using namespace yougame;
using lobby::json;

static uint32_t rnd() { static uint32_t s = 7; return s = s * 1664525u + 1013904223u; }
static uint64_t g_now = 1000;

struct Room;
struct Pc {
  lobby::Session session;
  lobby::Control control;
  std::string id;
  explicit Pc(const std::string& who, bool second_pads) : session(options(who, second_pads)), id(who) {}
  static lobby::Session::Options options(const std::string& who, bool second_pads) {
    lobby::Session::Options o;
    o.me = who; o.connection_id = who; o.settings_digest = "s"; o.card_digest = "c"; o.party_home = true; o.second_pads = second_pads;
    return o;
  }
  // What the character select reads, over the wire it reads it by.
  MuLobbyView view() {
    control.run(session);
    lobby::ScreenFlags f; f.armed = true;
    const MuLobbyView v = lobby::screen_view(control.view(), f);
    unsigned char wire[MU_LOBBY_VIEW_SIZE];
    MuLobbyView back;
    CHECK(mu_lobby_view_encode(&v, wire, sizeof wire) == sizeof wire && mu_lobby_view_decode(wire, sizeof wire, &back));
    return back;
  }
};
struct Room {
  lan::RoomRules rules{rnd};
  std::vector<Pc*> pcs;
  void enter(Pc& p) {
    CHECK(rules.join(p.id, p.id == "a" ? "Jape" : "Kirbo"));
    pcs.push_back(&p);
    for (Pc* x : pcs) x->session.receive(rules.state());
    settle();
  }
  void deliver(Pc& from, const lan::RoomRules::Out& out) {
    for (const auto& m : out.sender) from.session.receive(m);
    for (const auto& m : out.all) for (Pc* x : pcs) x->session.receive(m);
  }
  void settle() {
    for (int turn = 0; turn < 12; ++turn) {
      g_now += 200;
      for (Pc* p : pcs) for (const auto& f : p->session.due(g_now)) {
        if (f.value("t", "") == lobby::kType) deliver(*p, rules.frame(p->id, f));
        else if (f.value("t", "") == "msg") for (Pc* x : pcs) if (x != p) x->session.receive({{"t", "msg"}, {"from", p->id}, {"d", f["d"]}});
      }
    }
  }
};

int main() {
  Pc a("a", true), b("b", true);
  Room r;
  r.enter(a); r.enter(b);
  const auto roster = [] { return json::array({{{"id", "a"}, {"connectionId", "a"}, {"localIndex", 0}}, {{"id", "b"}, {"connectionId", "b"}, {"localIndex", 0}}}); };
  for (Pc* p : {&a, &b}) { p->session.set_host_connection("a"); p->session.set_room_participants(roster()); }
  MuLobbyView v = a.view();
  CHECK(mu_lobby_lan_room(&v) && mu_lobby_local_door(&v) == -1 && v.my_seat == 0 && v.seats[1].kind == MU_LOBBY_KIND_HUMAN);
  CHECK(!a.session.owns_local() && !a.session.local_seat(false) && !a.session.local_pick({2, 0, 0}));

  // Both ask at once: the room gives one the first open door, refuses the other's old revision, and the second goes again.
  CHECK(b.session.local_seat(true) && a.session.local_seat(true));
  r.settle();
  CHECK(a.session.local_index() >= 2 && b.session.local_index() >= 2 && a.session.local_index() != b.session.local_index());
  CHECK(!a.session.local_seat(true));   // one a PC
  v = a.view();
  CHECK(mu_lobby_local_door(&v) == a.session.local_index() && mu_lobby_local_played(&v) == mu_lobby_local_door(&v));
  CHECK(v.seats[b.session.local_index()].kind == MU_LOBBY_KIND_LOCAL && !(v.seats[b.session.local_index()].flags & MU_LOBBY_S_PADS));   // the other PC's
  CHECK(std::string(v.seats[a.session.local_index()].name) == "Jape 2");

  // Its hover and pick are its own door's, and everyone sees them.
  a.session.local_hover({9, 1, 0});
  r.settle();
  v = b.view();
  CHECK((v.seats[a.session.local_index()].flags & MU_LOBBY_S_HOVERING) && v.seats[a.session.local_index()].hover_ch == 9);
  a.session.pick({2, 0, 0}); b.session.pick({20, 0, 0});
  CHECK(a.session.local_pick({9, 1, 0}));
  r.settle();
  CHECK(a.session.can_start() == lobby::StartBlock::PickRequired);   // Kirbo's second player has none yet
  CHECK(b.session.local_pick({12, 0, 0}));
  r.settle();
  b.session.local_hover({5, 0, 0}); r.settle();
  CHECK(b.session.local_unpick()); r.settle();
  v = a.view();
  CHECK(!(v.seats[b.session.local_index()].flags & (MU_LOBBY_S_PICKED | MU_LOBBY_S_HOVERING)));   // empty for everyone
  CHECK(a.session.can_start() == lobby::StartBlock::PickRequired);
  CHECK(b.session.local_pick({12, 0, 0})); r.settle();

  // Start: each PC plays two ports side by side, whatever doors they sat at.
  CHECK(a.session.set_rules_x(lobby::Session::RulesX{{0xFF, 0, 0, 0, 0, 0, 0, 0, 0, 10, 0}}));   // the host's items and damage
  r.settle();
  if (a.session.can_start() != lobby::StartBlock::None) std::fprintf(stderr, "start: %d\n", (int)a.session.can_start());
  CHECK(a.session.can_start() == lobby::StartBlock::None && a.session.start(31));
  r.settle();
  CHECK(a.session.has_setup() && b.session.has_setup());
  const auto pa = lobby::plan(a.session.setup(), "a"), pb = lobby::plan(b.session.setup(), "b");
  CHECK(pa.ok && pb.ok && pa.ports == 4 && pa.machines == 2);
  CHECK(pa.second_local_port == pa.local_port + 1 && pb.second_local_port == pb.local_port + 1);
  CHECK(pa.port[pa.second_local_port].pick.ch == 9 && pb.port[pb.second_local_port].pick.ch == 12);
  v = a.view();
  CHECK(mu_lobby_local_door(&v) >= 2);    // through the match

  // An online Friends room takes no second controllers.
  Pc c("c", false);
  Room online;
  online.enter(c);
  v = c.view();
  CHECK(!mu_lobby_lan_room(&v) && !c.session.local_seat(true));
  std::puts("lan second pad: ok");
}
