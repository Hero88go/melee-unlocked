// SPDX-License-Identifier: GPL-2.0-or-later
// LAN play over real sockets on 127.0.0.1: a host's room is found on the network, two games come in by the same
// WebSocket the online rooms use, talk, start, finish; a wrong version, a full room and a removed player are refused.
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#define SOCKET int
#define closesocket close
#endif
namespace host { void log(const char*, ...) {} }  // No game logger in standalone tests.
#include "../runtime/hle/lan_play.h"
#include "../runtime/hle/yougame_lobby_setup.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

using namespace yougame;
using nlohmann::json;

static void nap(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// A game's end of the room socket, as small as it can be.
struct Game {
  SOCKET s = 0;
  std::string id, in, status;
  bool open(const std::string& url, const std::string& room, const std::string& ticket, const char* path = "/room/") {
    const size_t colon = url.rfind(':');
    sockaddr_in a{};
    a.sin_family = AF_INET; a.sin_port = htons((uint16_t)std::atoi(url.c_str() + colon + 1));
    inet_pton(AF_INET, url.substr(5, colon - 5).c_str(), &a.sin_addr);
    s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    CHECK(connect(s, (sockaddr*)&a, sizeof a) == 0);
#ifdef _WIN32
    DWORD t = 3000; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&t, sizeof t);
#else
    timeval t{3, 0}; setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t);
#endif
    // RFC 6455's own example key: the answer is known.
    const std::string req = std::string("GET ") + path + room + "?ticket=" + ticket + " HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                            "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";
    send(s, req.data(), (int)req.size(), 0);
    std::string head;
    char c;
    while (head.find("\r\n\r\n") == std::string::npos && recv(s, &c, 1, 0) == 1) head += c;
    status = head.substr(9, 3);
    if (status == "101") { CHECK(head.find("s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") != std::string::npos); return true; }
    char buf[512];
    const auto n = recv(s, buf, sizeof buf, 0);
    if (n > 0) in.assign(buf, (size_t)n);
    return false;
  }
  void say(const json& m) {
    const std::string b = m.dump();
    std::string f = "\x81";
    if (b.size() < 126) f += (char)(0x80 | b.size());
    else { f += (char)(0x80 | 126); f += (char)(b.size() >> 8); f += (char)b.size(); }
    const char mask[4] = {1, 2, 3, 4};
    f.append(mask, 4);
    for (size_t i = 0; i < b.size(); ++i) f += (char)(b[i] ^ mask[i & 3]);
    CHECK(send(s, f.data(), (int)f.size(), 0) == (int)f.size());
  }
  bool get(void* p, size_t n) {
    char* c = (char*)p;
    while (n) { const auto g = recv(s, c, (int)n, 0); if (g <= 0) return false; c += g; n -= (size_t)g; }
    return true;
  }
  json hear() {   // the next message; {"t":"closed"} when the room closed the socket
    for (;;) {
      uint8_t h[2];
      if (!get(h, 2)) return {{"t", "closed"}, {"code", 0}};
      uint64_t n = h[1] & 127;
      uint8_t x[8];
      if (n == 126) { CHECK(get(x, 2)); n = (uint64_t)x[0] << 8 | x[1]; }
      else if (n == 127) { CHECK(get(x, 8)); n = 0; for (uint8_t v : x) n = n << 8 | v; }
      std::string b((size_t)n, '\0');
      CHECK(get(b.data(), b.size()));
      if ((h[0] & 15) == 8) return {{"t", "closed"}, {"code", (uint8_t)b[0] << 8 | (uint8_t)b[1]}, {"why", b.substr(2)}};
      if ((h[0] & 15) == 1) return json::parse(b);
    }
  }
  json until(const std::string& t, const char* op = nullptr) {
    for (;;) {
      json m = hear();
      if (m["t"] == t && (!op || m.value("op", "") == op)) return m;
      CHECK(m["t"] != "closed");
    }
  }
  lobby::State state() { const auto in = lobby::decode(until(lobby::kType, "state")); CHECK(in.op == lobby::Op::State); return in.state; }
};

static std::string ticket_of(const lan::Player& who, const std::string& compat) {
  // Another PC's ticket, made the way its own game makes it.
  const lan::Player mine = lan::player();
  lan::set_player(who);
  lan::Found f; f.address = "127.0.0.1"; f.port = 1; f.room = "r";
  (void)compat;
  const std::string t = lan::answer({{"type", "mpTicket"}, {"room", "x"}})["result"]["ticket"].get<std::string>();
  lan::set_player(mine);
  return t;
}

int main() {
#ifdef _WIN32
  _putenv_s("MELEE_TEST_LAN_LOOPBACK", "1");
#else
  setenv("MELEE_TEST_LAN_LOOPBACK", "1", 1);
#endif
  for (const char* ok : {"127.0.0.1", "10.4.5.6", "172.16.0.9", "172.31.1.1", "192.168.1.20", "169.254.7.7"}) CHECK(lan::local_address(ok));
  for (const char* no : {"8.8.8.8", "172.32.0.1", "192.169.0.1", "yougame.co", "", "::1", "11.0.0.1"}) CHECK(!lan::local_address(no));

  lan::set_player({"pc-a", "Jape", "JAPE#1"});
  CHECK(!lan::on() && !lan::answer({{"type", "mpFriend"}, {"hold", true}}).value("ok", true));
  std::string error;
  CHECK(lan::create("mfabcdefghij", "key-1", "1.1.24", &error) && lan::on() && lan::hosting() && lan::room() == "mfabcdefghij");
  CHECK(lan::answer({{"type", "hello"}})["result"]["player"]["name"] == "Jape");

  // Found on the network by a game that is not the host.
  lan::set_player({"pc-b", "Kirbo", "KIRB#2"});
  lan::look(true);
  std::vector<lan::Found> f;
  for (int i = 0; i < 40 && f.empty(); ++i) { nap(50); f = lan::found(); }
  CHECK(f.size() == 1 && f[0].name == "Jape" && f[0].address == "127.0.0.1" && f[0].room == "mfabcdefghij" && f[0].same_build("key-1"));
  CHECK(f[0].info["open"] == 6 && f[0].info["who"].empty());
  lan::set_player({"pc-a", "Jape", "JAPE#1"});

  const json t = lan::answer({{"type", "mpFriend"}, {"hold", true}})["result"];
  const std::string url = t["url"], room = t["room"];
  Game a, b, c;
  a.id = "pc-a"; b.id = "pc-b";
  CHECK(a.open(url, room, t["ticket"]));
  json w = a.until("welcome");
  CHECK(w["me"] == "pc-a" && w["host"] == "pc-a" && lobby::decode(w["muLobby"]).op == lobby::Op::State);
  CHECK(b.open("ws://127.0.0.1:" + std::to_string(f[0].port), f[0].room, ticket_of({"pc-b", "Kirbo", ""}, "key-1")));
  w = b.until("welcome");
  CHECK(w["participants"].size() == 2 && w["host"] == "pc-a");
  CHECK(a.until("join")["participants"].size() == 2 && a.state().seats[1].name == "Kirbo");

  // Refused: another version, a wrong room, no ticket.
  CHECK(!c.open(url, room, "61.62.63") && c.status == "403" && c.in.find("lobby_mismatch") != std::string::npos); closesocket(c.s);
  CHECK(!c.open(url, "other", t["ticket"]) && c.status == "404"); closesocket(c.s);
  CHECK(!c.open(url, room, "") && c.status == "403"); closesocket(c.s);

  // The players' own messages: to one, to everyone else.
  b.say({{"t", "msg"}, {"to", "pc-a"}, {"d", {{"kind", "x"}}}});
  json m = a.until("msg");
  CHECK(m["from"] == "pc-b" && m["d"]["kind"] == "x");
  b.say({{"t", "ping"}, {"at", 5}});
  CHECK(b.until("pong")["at"] == 5);

  // A game: both ready, picked, started, finished.
  for (Game* g : {&a, &b}) {
    g->say(lobby::hello_frame("s", "c"));
    g->say(lobby::pick_frame(g == &a ? 0 : 1, {g == &a ? 2 : 20, 0, 0}, nullptr));
  }
  lobby::State s;
  do s = a.state(); while (!s.seats[0].picked || !s.seats[1].picked || !s.seats[0].ready || !s.seats[1].ready);
  a.say(lobby::start_frame(31, s.rev, 2));
  const auto sa = lobby::decode(a.until(lobby::kType, "setup")).setup, sb = lobby::decode(b.until(lobby::kType, "setup")).setup;
  CHECK(sa.match_id == sb.match_id && lobby::plan(sa, "pc-a").ok && lobby::plan(sb, "pc-b").ok);
  lan::set_player({"pc-c", "Rin", "RIN#3"});   // as another PC sees it (a host never lists its own room)
  f.clear();
  for (int i = 0; i < 60 && (f.empty() || !f[0].info["playing"].get<bool>()); ++i) { nap(50); f = lan::found(); }
  CHECK(!f.empty() && f[0].info["playing"] == true && f[0].info["who"].size() == 2 && f[0].info["who"][1]["c"] == 20);
  // Someone who watches gets the host's recording from its start, not the other player's copy, then the next match's.
  Game w1, w2;
  const json lw = lan::answer({{"type", "liveWatch"}, {"room", room}})["result"];
  CHECK(lw["watch"] == "/watch/" + room);
  CHECK(!w1.open(url, "other", lw["ticket"], "/watch/") && w1.status == "404"); closesocket(w1.s);
  CHECK(w1.open(url, room, lw["ticket"], "/watch/"));
  a.say({{"t", "rs"}, {"b", "WUdSUwEAAAA="}}); a.say({{"t", "rs"}, {"b", "AAAA"}});
  CHECK(w1.until("rs")["b"] == "WUdSUwEAAAA=" && w1.until("rs")["b"] == "AAAA");
  b.say({{"t", "rs"}, {"b", "WUdSUwEAAAA="}}); b.say({{"t", "rs"}, {"b", "BBBB"}});
  b.say({{"t", "ping"}, {"at", 6}}); b.until("pong");
  a.say({{"t", "rs"}, {"b", "CCCC"}});
  CHECK(w1.until("rs")["b"] == "CCCC");
  CHECK(w2.open(url, room, lw["ticket"], "/watch/"));   // in the middle: all of it so far
  CHECK(w2.until("rs")["b"] == "WUdSUwEAAAA=" && w2.until("rs")["b"] == "AAAA" && w2.until("rs")["b"] == "CCCC");
  closesocket(w2.s);
  b.say({{"t", "finish"}, {"matchId", sb.match_id}, {"ranking", {"pc-a", "pc-b"}}});
  CHECK(a.until("result")["matchId"] == sa.match_id && a.state().setup.is_null());
  a.say({{"t", "rs"}, {"b", "DDDD"}});             // late, from the match before
  b.say({{"t", "rs"}, {"b", "WUdSUwEAAAA="}});   // the next match: whoever starts first
  CHECK(w1.hear()["t"] == "reset" && w1.until("rs")["b"] == "WUdSUwEAAAA=");
  closesocket(w1.s);

  // The host removes a player, who can't come back.
  a.say({{"t", "kick"}, {"id", "pc-b"}});
  do m = b.hear(); while (m["t"] != "closed");
  CHECK(m["code"] == 4003 && m["why"] == "kicked"); closesocket(b.s);
  CHECK(a.until("leave")["participants"].size() == 1);
  CHECK(!b.open(url, room, ticket_of({"pc-b", "Kirbo", ""}, "key-1")) && b.status == "403" && b.in.find("removed you from this room") != std::string::npos);
  closesocket(b.s);

  // Six PCs fill it; the seventh hears that it is full. The host leaving closes the room for everyone.
  Game more[6];
  for (int i = 0; i < 6; ++i) {
    const std::string id = "pc-" + std::to_string(i);
    const bool in = more[i].open(url, room, ticket_of({id, id, ""}, "key-1"));
    CHECK(in == (i < 5));
    if (!in) CHECK(more[i].status == "409");
  }
  lan::leave();
  CHECK(!lan::on() && !lan::hosting());
  do m = more[0].hear(); while (m["t"] != "closed");
  CHECK(m["code"] == 4004);
  for (int i = 0; i < 120 && !lan::found().empty(); ++i) nap(50);
  CHECK(lan::found().empty());
  lan::look(false);
  std::puts("lan play: ok");
}
