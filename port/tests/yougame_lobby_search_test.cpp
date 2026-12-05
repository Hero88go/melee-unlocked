// Two computers agree picks in a declared room: one CPU partner and one couch partner.
#include "yougame_lobby_search.h"
#include <cstdio>
#include <cstdlib>
using namespace yougame::lobby;
static int checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
static SelectionAgreement game(const char* connection, const char* old_connection, const char* id, bool cpu) {
  SelectionAgreement g;
  g.mode = "doubles"; g.me = connection; g.host = "a"; g.home_id = id; g.home_connection = old_connection;
  g.settings = "settings"; g.card = "native";
  g.home.host = 0; g.home.mode = "doubles";
  auto& player = g.home.seats[0]; player.kind = Kind::Human; player.seat = 0; player.id = id; player.picked = true; player.pick = {2, 1, 0};
  auto& partner = g.home.seats[1]; partner.seat = 1; partner.kind = cpu ? Kind::Cpu : Kind::Local;
  partner.connection_id = old_connection; partner.pick = {5, 0, 0}; partner.level = cpu ? 8 : 0; partner.picked = true;
  return g;
}
int main() {
  auto a = game("a", "old-a", "home-a", true), b = game("b", "old-b", "home-b", false);
  json participants = {{{"id", "pa"}, {"connectionId", "a"}, {"localIndex", 0}, {"name", "A"}},
                       {{"id", "pb"}, {"connectionId", "b"}, {"localIndex", 0}, {"name", "B"}},
                       {{"id", "local:b:1"}, {"connectionId", "b"}, {"localIndex", 1}, {"name", "Guest"}}};
  json seats = {{{"kind", "player"}, {"of", "a"}, {"local", 0}, {"team", 0}},
                {{"kind", "game"}, {"of", "a"}, {"local", 1}, {"team", 0}},
                {{"kind", "player"}, {"of", "b"}, {"local", 0}, {"team", 1}},
                {{"kind", "player"}, {"of", "b"}, {"local", 1}, {"team", 1}}};
  auto welcome = [&](const char* me) { return json{{"t", "welcome"}, {"me", me}, {"host", "a"}, {"revision", 4},
                                                {"participants", participants}, {"room", {{"seats", seats}}}}; };
  CHECK(local_players_to_add(welcome("a"), 1) == 0);
  CHECK(local_players_to_add(welcome("a"), 2) == 1);
  CHECK(local_players_to_add(welcome("b"), 2) == 0);
  auto roster = welcome("a"); roster["t"] = "lobby";
  CHECK(local_players_to_add(roster, 2) == 0);
  a.observe(welcome("a")); b.observe(welcome("b"));
  auto am = a.announcement(), bm = b.announcement();
  CHECK(!a.ready() && !b.ready());
  a.observe({{"t", "msg"}, {"from", "b"}, {"d", bm["d"]}});
  b.observe({{"t", "msg"}, {"from", "a"}, {"d", am["d"]}});
  CHECK(a.ready() && b.ready());
  Setup sa, sb;
  CHECK(!a.setup(&sa)); // begin and the room's seed must arrive first
  json ready = {{"t", "start"}, {"matchId", "match-1"}, {"seed", 7}, {"revision", 4}, {"participants", participants}};
  a.observe(ready); b.observe(ready);
  CHECK(a.setup(&sa) && b.setup(&sb));
  CHECK(sa.frozen == sb.frozen && sa.stage == sb.stage && sa.seats.size() == 4);
  CHECK(sa.seats[0].pick.team == 0 && sa.seats[1].pick.team == 1 && sa.seats[2].pick.team == 1 && sa.seats[3].pick.team == 0);
  CHECK(sa.seats[3].kind == Kind::Cpu && sa.seats[3].level == 8 && sa.seats[3].pick.ch == 5);
  auto pa = plan(sa, "pa", "settings", "native"), pb = plan(sb, "pb", "settings", "native");
  CHECK(pa.ok && pb.ok && pa.machines == 2 && pa.humans == 3 && pb.second_local_port == 2);
  pa.declared_match = pb.declared_match = true;
  Outcome result; result.winner = 0;
  auto report = finish_report(pa, result);
  CHECK(!report.count("setup"));
  // A lobby room accepts only a full ranking of the match's players; the teams ride beside it.
  CHECK(report["ranking"] == json({"pa", "pb", "local:b:1"}));
  CHECK(report["teams"] == json({json({"pa"}), json({"pb", "local:b:1"})}));
  // A different connection cannot supply a seated player's selection.
  auto missing = game("a", "old-a", "home-a", true); missing.observe(welcome("a")); missing.announcement();
  missing.observe({{"t", "msg"}, {"from", "intruder"}, {"d", bm["d"]}}); CHECK(!missing.ready());
  auto wrong = bm["d"]; wrong["settingsDigest"] = "other";
  missing.observe({{"t", "msg"}, {"from", "b"}, {"d", wrong}}); CHECK(!missing.ready());
  wrong = bm["d"]; wrong["picks"][0]["char"] = 26;
  missing.observe({{"t", "msg"}, {"from", "b"}, {"d", wrong}}); CHECK(!missing.ready());
  // A short room's open fourth seat becomes the game's CPU, without an extra human participant.
  seats[1] = {{"kind", "open"}, {"team", 0}};
  auto short_game = game("a", "old-a", "home-a", true); short_game.observe(welcome("a")); short_game.announcement();
  short_game.observe({{"t", "msg"}, {"from", "b"}, {"d", bm["d"]}}); short_game.observe(ready);
  CHECK(short_game.setup(&sa) && sa.seats.size() == 4 && sa.seats[3].kind == Kind::Cpu);
  // Interleaved owners in the room's seats still assign each couch player the port after its owner.
  a = game("a", "old-a", "home-a", false); b = game("b", "old-b", "home-b", false);
  participants.push_back({{"id", "local:a:1"}, {"connectionId", "a"}, {"localIndex", 1}, {"name", "Guest A"}});
  CHECK(local_players_to_add(welcome("a"), 2) == 0);
  seats = {{{"kind", "player"}, {"of", "a"}, {"local", 0}, {"team", 0}},
           {{"kind", "player"}, {"of", "b"}, {"local", 0}, {"team", 1}},
           {{"kind", "player"}, {"of", "a"}, {"local", 1}, {"team", 0}},
           {{"kind", "player"}, {"of", "b"}, {"local", 1}, {"team", 1}}};
  a.observe(welcome("a")); b.observe(welcome("b"));
  am = a.announcement(); bm = b.announcement();
  a.observe({{"t", "msg"}, {"from", "b"}, {"d", bm["d"]}});
  b.observe({{"t", "msg"}, {"from", "a"}, {"d", am["d"]}});
  ready["participants"] = participants;
  a.observe(ready); b.observe(ready);
  CHECK(a.setup(&sa) && b.setup(&sb));
  pa = plan(sa, "pa", "settings", "native"); pb = plan(sb, "pb", "settings", "native");
  CHECK(pa.ok && pb.ok && pa.machines == 2 && pa.humans == 4);
  CHECK(pa.local_port == 0 && pa.second_local_port == 1 && pb.local_port == 2 && pb.second_local_port == 3);
  CHECK(sa.frozen == sb.frozen);
  std::printf("%d checks passed\n", checks);
}
