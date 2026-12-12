// The public Rooms finished-file protocol. Kept apart from the bridge and HTTP calls so the room,
// destination and retry rules can be checked without opening a connection or starting the game.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <string>
#include <nlohmann/json.hpp>

namespace yougame::replay_upload {
using json = nlohmann::json;
constexpr uint64_t kMaxSize = 8 * 1024 * 1024 - 64 * 1024;
inline bool allowed_size(uint64_t size) { return size <= kMaxSize; }
inline bool room_code(const std::string& room) {
  return room.size() >= 6 && room.size() <= 12 &&
      room.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789") == std::string::npos;
}
inline bool build_id(const std::string& build) {
  return !build.empty() && build.size() <= 64 &&
      build.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string::npos;
}
inline bool finished_request(const json& body) {
  return body.is_object() && body.value("type", json()) == "mpTicket" && body.value("finished", json()) == true;
}
inline std::string encode(const std::string& value) {
  static const char* hex = "0123456789ABCDEF";
  std::string out;
  for (unsigned char c : value) {
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
        c == '-' || c == '_' || c == '.' || c == '~') out += (char)c;
    else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
  }
  return out;
}
// The file's own name. The Slippi recorder joins its folder with a backslash on every OS, so on Mac and Linux
// std::filesystem would keep "Replays\\Game_X.slp" as one name, which Rooms refuses (bad_name).
inline std::string file_name(const std::string& path) {
  const size_t cut = path.find_last_of("/\\");
  return cut == std::string::npos ? path : path.substr(cut + 1);
}
struct Ticket { std::string host, ticket; };
inline bool validate(const json& answer, const std::string& room, bool staging, Ticket& out) {
  if (!room_code(room) || !answer.is_object() || answer.value("ok", json()) == false) return false;
  const json& result = answer.count("result") ? answer["result"] : answer;
  if (!result.is_object()) return false;
  for (const char* key : {"url", "ticket", "record"})
    if (!result.count(key) || !result[key].is_string()) return false;
  const std::string ticket = result["ticket"], url = result["url"];
  if (result["record"] != "/record/" + room || ticket.empty() || ticket.size() > 8192) return false;
  size_t begin = 0;
  if (url.rfind("wss://", 0) == 0) begin = 6;
  else if (url.rfind("https://", 0) == 0) begin = 8;
  else return false;
  const std::string host = staging ? "rooms-staging.yougame.co" : "rooms.yougame.co";
  const std::string authority = url.substr(begin, url.find_first_of("/?#", begin) - begin);
  if (authority != host && authority != host + ":443") return false;
  out = {host, ticket};
  return true;
}
inline std::string upload_url(const Ticket& ticket, const std::string& room) {
  return "https://" + ticket.host + "/record/" + room + "?ticket=" + encode(ticket.ticket);
}
// Bridges carry HTTP failures as status, sometimes inside their error object. A delivered ticket
// has no status in the older bridge envelope; its fields are still checked separately above.
inline int ticket_status(const json& answer) {
  if (!answer.is_object()) return 0;
  const json& error = answer.count("error") && answer["error"].is_object() ? answer["error"] : answer;
  for (const json* value : {&answer, &error}) {
    const auto status = value->find("status");
    if (status != value->end() && status->is_number_integer() && *status >= 100 && *status <= 599)
      return status->get<int>();
  }
  return answer.value("ok", json()) == false ? 0 : 200;
}
enum class Outcome { Skip, Ready, Sent, Already, Retry, Renew };
struct Decision { Outcome outcome; int seconds = 0; };
inline Decision decide(int status, bool ok, bool ticket, unsigned retries, bool renewed) {
  if (status >= 200 && status < 300 && ok) return {ticket ? Outcome::Ready : Outcome::Sent};
  if (status == 409) return {Outcome::Already};
  if ((status == 503 || status == 429) && retries < 2) return {Outcome::Retry, retries ? 6 : 2};
  if (ticket && status == 401 && !renewed) return {Outcome::Renew};
  return {Outcome::Skip};
}
} // namespace yougame::replay_upload
