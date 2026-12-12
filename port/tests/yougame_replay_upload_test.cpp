// Finished replay tickets and outcomes, without sockets or a running game.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "yougame_replay_upload.h"
#include <cstdlib>
#include <iostream>
#define CHECK(x) do { ++checks; if (!(x)) { std::cerr << __LINE__ << ": " << #x << '\n'; std::exit(1); } } while (0)
using namespace yougame::replay_upload;
static int checks;
int main() {
  const std::string room = "abc123";
  const json good{{"url", "wss://rooms.yougame.co/socket"}, {"ticket", "test ticket/+?=&%"}, {"record", "/record/abc123"}};
  Ticket ticket;
  CHECK(validate(good, room, false, ticket));
  CHECK(ticket.host == "rooms.yougame.co");
  CHECK(upload_url(ticket, room) == "https://rooms.yougame.co/record/abc123?ticket=test%20ticket%2F%2B%3F%3D%26%25");
  CHECK(encode("Game_20261211T101500.slp") == "Game_20261211T101500.slp");
  CHECK(encode("a b\r\n/\xC3\xA9.slp") == "a%20b%0D%0A%2F%C3%A9.slp");
  CHECK(encode("AZaz09-_.~") == "AZaz09-_.~");
  CHECK(validate(json{{"ok", true}, {"result", good}}, room, false, ticket));
  CHECK(!validate(json{{"ok", false}, {"result", good}}, room, false, ticket));
  CHECK(!validate(good, "xyz789", false, ticket));
  CHECK(!validate(good, "ABC123", false, ticket));
  CHECK(room_code("a12345") && room_code("abcdefghijkl"));
  CHECK(!room_code("abc12") && !room_code("abcdefghijklm") && !room_code("abc12/") && !room_code("abc12\n"));
  auto answer = good;
  for (const char* key : {"url", "ticket", "record"}) {
    answer = good; answer.erase(key); CHECK(!validate(answer, room, false, ticket));
    answer = good; answer[key] = 7; CHECK(!validate(answer, room, false, ticket));
  }
  for (const char* record : {"/record/xyz789", "/record/abc123/", "abc123", ""}) {
    answer = good; answer["record"] = record; CHECK(!validate(answer, room, false, ticket));
  }
  CHECK(!validate(json::array(), room, false, ticket));
  CHECK(!validate(json{{"result", nullptr}}, room, false, ticket));
  for (const char* url : {"https://rooms.yougame.co", "wss://rooms.yougame.co:443/", "https://rooms.yougame.co:443/path"}) {
    answer = good; answer["url"] = url; CHECK(validate(answer, room, false, ticket));
  }
  for (const char* url : {"http://rooms.yougame.co", "ws://rooms.yougame.co", "https://rooms.yougame.co.evil.test/",
       "https://evil.test/rooms.yougame.co", "https://rooms.yougame.co@evil.test/", "https://user@rooms.yougame.co/",
       "https://rooms.yougame.co:444/", "https://rooms.yougame.co./", "https://rooms.yougame.co\\evil.test/",
       "https://rooms.yougame.co%2Fevil.test/", "https://rooms-staging.yougame.co/", "rooms.yougame.co", ""}) {
    answer = good; answer["url"] = url; CHECK(!validate(answer, room, false, ticket));
  }
  CHECK(!validate(good, room, true, ticket));
  for (const char* url : {"wss://rooms-staging.yougame.co/", "https://rooms-staging.yougame.co:443/"}) {
    answer = good; answer["url"] = url; CHECK(validate(answer, room, true, ticket));
    CHECK(upload_url(ticket, room).rfind("https://rooms-staging.yougame.co/record/abc123?ticket=", 0) == 0);
  }
  for (const char* url : {"https://rooms-staging.yougame.co.evil.test/", "https://rooms-staging.yougame.co:80/"}) {
    answer = good; answer["url"] = url; CHECK(!validate(answer, room, true, ticket));
  }
  answer = good; answer["ticket"] = ""; CHECK(!validate(answer, room, false, ticket));
  answer["ticket"] = std::string(8192, 'a'); CHECK(validate(answer, room, false, ticket));
  answer["ticket"] = std::string(8193, 'a'); CHECK(!validate(answer, room, false, ticket));
  CHECK(build_id("Native_123-build") && build_id(std::string(64, 'a')));
  CHECK(!build_id("") && !build_id("1.2.3") && !build_id("id/next") && !build_id(std::string(65, 'a')));
  CHECK(finished_request({{"type", "mpTicket"}, {"finished", true}}));
  CHECK(!finished_request({{"type", "mpTicket"}}));
  CHECK(!finished_request({{"type", "hello"}, {"finished", true}}));
  CHECK(ticket_status(good) == 200);
  CHECK(ticket_status({{"ok", true}, {"result", good}}) == 200);
  CHECK(ticket_status({{"ok", false}, {"status", 503}}) == 503);
  CHECK(ticket_status({{"ok", false}, {"error", {{"status", 401}}}}) == 401);
  CHECK(ticket_status({{"ok", false}}) == 0);
  CHECK(ticket_status({{"ok", false}, {"status", "503"}}) == 0);
  CHECK(ticket_status({{"ok", false}, {"status", UINT64_MAX}}) == 0);
  for (int status : {200, 201, 204, 299}) {
    CHECK(decide(status, true, true, 0, false).outcome == Outcome::Ready);
    CHECK(decide(status, true, false, 0, false).outcome == Outcome::Sent);
    CHECK(decide(status, false, false, 0, false).outcome == Outcome::Skip);
    CHECK(decide(status, false, true, 0, false).outcome == Outcome::Skip);
  }
  for (bool requesting_ticket : {false, true}) {
    CHECK(decide(409, false, requesting_ticket, 0, false).outcome == Outcome::Already);
    for (int status : {429, 503}) {
      const auto first = decide(status, false, requesting_ticket, 0, false);
      const auto second = decide(status, false, requesting_ticket, 1, false);
      CHECK(first.outcome == Outcome::Retry && first.seconds == 2);
      CHECK(second.outcome == Outcome::Retry && second.seconds == 6);
      CHECK(decide(status, false, requesting_ticket, 2, false).outcome == Outcome::Skip);
    }
    for (int status : {0, 301, 302, 307, 308, 400, 403, 404, 500, 502, 504})
      CHECK(decide(status, false, requesting_ticket, 0, false).outcome == Outcome::Skip);
  }
  CHECK(decide(401, false, true, 0, false).outcome == Outcome::Renew);
  CHECK(decide(401, false, true, 0, true).outcome == Outcome::Skip);
  CHECK(decide(401, false, false, 0, false).outcome == Outcome::Skip);
  CHECK(kMaxSize == 8323072);
  CHECK(allowed_size(0) && allowed_size(kMaxSize));
  CHECK(!allowed_size(kMaxSize + 1) && !allowed_size(UINT64_MAX));
  CHECK(file_name("C:\\Users\\p\\Replays\\Game_20261211T101500.slp") == "Game_20261211T101500.slp");
  CHECK(file_name("/home/p/Replays\\Game_20261211T101500.slp") == "Game_20261211T101500.slp");
  CHECK(file_name("/home/p/Replays/Game_X.slp") == "Game_X.slp" && file_name("Game_X.slp") == "Game_X.slp");
  std::cout << "replay upload: " << checks << " checks passed\n";
}
