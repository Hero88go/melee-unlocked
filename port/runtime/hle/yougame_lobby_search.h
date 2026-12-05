// Declared-mode searches and game-owned selection agreement in their matched rooms.
#pragma once
#include "yougame_lobby_setup.h"
#include <map>

namespace yougame::lobby {
struct SearchParty {
  std::string generation, mode, queue;
  int humans = 0, players = 0, min_players = 0;
  bool playing = false;
  bool observe(const json& m) {
    if (!m.is_object() || !m.count("party") || !m["party"].is_object()) return false;
    const auto& p = m["party"];
    playing = p.value("playing", json()) == true;
    const auto q = p.value("queueing", json());
    generation.clear(); mode.clear(); queue.clear(); humans = players = min_players = 0;
    if (!q.is_object() || !q.count("id") || !q["id"].is_string() ||
        !digest_ok(q["id"].get<std::string>()) || !integer_at(q, "n", 1, kSeatsMax) ||
        !q.count("mode") || !q["mode"].is_string() || !q.count("queue") ||
        (q["queue"] != "casual" && q["queue"] != "ranked")) return true;
    const auto d = native_friends_declaration();
    const auto* declared = find_friends_mode(d, q["mode"].get<std::string>());
    if (!declared || (q["queue"] == "ranked" && !declared->options.value("ranked", true)) ||
        q.value("players", json()) != declared->max_players ||
        q.value("minPlayers", json()) != declared->min_players) return true;
    generation = q["id"].get<std::string>(); mode = declared->id;
    queue = q["queue"].get<std::string>(); humans = q["n"].get<int>();
    players = declared->max_players; min_players = declared->min_players;
    return true;
  }
};
enum class QueueNews { None, Searching, Matched, Refused };
struct QueueMessage { QueueNews news = QueueNews::None; std::string room, code; int waiting = -1; };
inline QueueMessage queue_message(const json& m) {
  QueueMessage out;
  if (!m.is_object()) return out;
  const auto t = m.value("t", json());
  if (t == "matched" && m.count("room") && m["room"].is_string() && !m["room"].get<std::string>().empty()) {
    out.news = QueueNews::Matched; out.room = m["room"].get<std::string>();
  } else if (t == "search-error" || t == "error") {
    out.news = QueueNews::Refused;
    out.code = m.value("code", json()).is_string() ? m["code"].get<std::string>().substr(0, 64) : "error";
  } else if (t == "searching") {
    out.news = QueueNews::Searching;
    if (integer_at(m, "waiting", 0, 1000000)) out.waiting = m["waiting"].get<int>();
  }
  return out;
}
inline bool lone_welcome(const json& m) {
  if (!m.count("players") || !m["players"].is_array()) return false;
  for (const auto& p : m["players"])
    if (!p.is_object() || p.value("id", json()) != m.value("me", json())) return false;
  return true;
}
inline bool doubles_frame(const json& m) { return m.value("mode", json()) == "doubles"; }

// A matched casual room holds this device's extra seats until its first welcome can claim them.
inline int local_players_to_add(const json& m, int local_players) {
  if (m.value("t", json()) != "welcome" || local_players <= 1 ||
      !m.value("me", json()).is_string() || m["me"].get<std::string>().empty()) return 0;
  int present = 1;
  if (m.count("participants") && m["participants"].is_array())
    for (const auto& p : m["participants"])
      if (p.value("connectionId", json()) == m["me"] && integer_at(p, "localIndex", 1, local_players - 1)) ++present;
  return std::max(0, local_players - present);
}

// Only room-authored seats assign teams and owners. Each connection contributes its own picks through
// room.send; the host begins after every arriving participant has supplied a valid selection.
class SelectionAgreement {
 public:
  std::string mode;
  State home;
  std::string settings, card, budget;
  json seats = json::array();
  json participants = json::array();
  std::string me, host, match_id;
  int64_t revision = -1;
  uint32_t seed = 0;
  bool started = false;

  json own_picks() const {
    json picks = json::array();
    int local = 0, cpu = 0;
    for (const auto& s : home.seats) {
      if (s.kind == Kind::Human && s.id != own_home_id()) continue;
      if (s.kind == Kind::Local && s.connection_id != home_connection) continue;
      if (s.kind != Kind::Human && s.kind != Kind::Local && s.kind != Kind::Cpu) continue;
      if (s.kind == Kind::Cpu && home.host != own_home_seat()) continue;
      json x = {{"local", s.kind == Kind::Cpu ? 2 + cpu++ : local++},
                {"char", s.pick.ch}, {"color", s.pick.color}, {"team", s.pick.team}, {"level", s.level}};
      if (!s.lineup.empty()) x["lineup"] = lineup_json(s.lineup);
      picks.push_back(std::move(x));
    }
    return {{"kind", "mu-selection"}, {"v", 1}, {"mode", mode}, {"picks", picks},
            {"settingsDigest", settings}, {"cardDigest", card}, {"squadBudget", budget}};
  }
  // Set by the caller from the home's participant, since match connection ids are new.
  std::string home_id, home_connection;
  void observe(const json& m) {
    if (!m.is_object()) return;
    const auto t = m.value("t", json());
    if (t == "welcome") {
      if (m.value("me", json()).is_string()) me = m["me"].get<std::string>();
      if (m.count("room") && m["room"].is_object() && m["room"].count("seats") && m["room"]["seats"].is_array())
        seats = m["room"]["seats"];
    }
    if (m.count("participants") && m["participants"].is_array()) {
      participants = m["participants"];
      for (auto it = picks_.begin(); it != picks_.end();) {
        bool present = false;
        for (const auto& p : participants) if (p.value("connectionId", json()) == it->first) present = true;
        if (!present) it = picks_.erase(it); else ++it;
      }
    }
    if (m.count("host") && m["host"].is_string()) host = m["host"].get<std::string>();
    if (integer_at(m, "revision", 0, INT64_MAX)) revision = m["revision"].get<int64_t>();
    if (t == "msg" && m.count("d") && m["d"].is_object() && m.value("from", json()).is_string())
      accept(m["from"].get<std::string>(), m["d"]);
    if ((t == "start" || t == "ready") && m.value("matchId", json()).is_string() && integer_at(m, "seed", 0, UINT32_MAX)) {
      match_id = m["matchId"].get<std::string>(); seed = m["seed"].get<uint32_t>(); started = true;
    }
  }
  json announcement() {
    auto d = own_picks(); accept(me, d);
    return {{"t", "msg"}, {"d", std::move(d)}};
  }
  bool ready() const { Setup s; return build(&s, false); }
  bool setup(Setup* out) const { return started && build(out, true); }
 private:
  std::map<std::string, json> picks_;
  std::string own_home_id() const { return home_id; }
  int own_home_seat() const {
    for (const auto& s : home.seats) if (s.kind == Kind::Human && s.id == home_id) return s.seat;
    return -1;
  }
  void accept(const std::string& from, const json& d) {
    if (from.empty() || d.value("kind", json()) != "mu-selection" || d.value("v", json()) != 1 ||
        d.value("mode", json()) != mode || !d.count("picks") || !d["picks"].is_array() || d["picks"].size() > 6 ||
        !digest_at(d, "settingsDigest") || !digest_at(d, "cardDigest")) return;
    for (const auto& p : d["picks"]) {
      Pick pick;
      if (!integer_at(p, "local", 0, 7) || !read_pick(p, &pick)) return;
    }
    bool seated = from == me;
    for (const auto& p : participants) if (p.value("connectionId", json()) == from) seated = true;
    if (seated) picks_[from] = d;
  }
  bool build(Setup* out, bool match) const {
    const auto declaration = native_friends_declaration();
    const auto* declared = find_friends_mode(declaration, mode);
    if (!declared || seats.empty() || seats.size() > 6 || participants.empty()) return false;
    Setup s;
    s.mode = mode; s.rules = mode == "doubles" ? doubles_rules() : Rules{};
    s.rules.squad = declared->squad;
    s.rules.teams = declared->options.count("queueTeams") != 0;
    if (s.rules.squad) { s.rules.stocks = 4; s.rules.time = false; s.squad_version = 3; s.squad_budget = budget; }
    s.seed = seed; s.rev = revision; s.match_id = match_id;
    s.stage = mode == "doubles" ? kDoublesStages[seed % kDoublesStages.size()] : kRandomStages[seed % kRandomStages.size()];
    s.input_delay = kInputDelayDefault;
    std::vector<SetupSeat> cpus;
    std::set<std::pair<std::string, int>> found;
    for (const auto& seat : seats) {
      if (!seat.is_object()) return false;
      const auto kind = seat.value("kind", json());
      if (kind == "open" && mode != "doubles") continue;
      SetupSeat x;
      const bool cpu = kind == "game" || kind == "open";
      if (!cpu && kind != "player") return false;
      if (s.rules.teams && !integer_at(seat, "team", 0, kTeamMax)) return false;
      x.pick.team = s.rules.teams ? seat["team"].get<int>() : 0;
      if (cpu) { x.kind = Kind::Cpu; x.level = 9; x.pick.ch = 1; }
      const auto owner = seat.value("of", json());
      if (kind != "open") {
        if (!owner.is_string() || !integer_at(seat, "local", 0, 7)) return false;
        const auto conn = owner.get<std::string>();
        const int index = seat["local"].get<int>();
        const auto it = picks_.find(conn);
        if (it == picks_.end()) return false;
        const auto& d = it->second;
        if (d["settingsDigest"] != settings) return false;
        const json* selection = nullptr;
        for (const auto& p : d["picks"]) if (p["local"] == index || (cpu && p["local"] == 2)) selection = &p;
        if (!selection) return false;
        x.pick.ch = (*selection)["char"].get<int>(); x.pick.color = (*selection)["color"].get<int>();
        if (!s.rules.teams) x.pick.team = 0;
        if (!cpu) {
          const json* participant = nullptr;
          for (const auto& p : participants) if (p.value("connectionId", json()) == conn && p.value("localIndex", json()) == index) participant = &p;
          if (!participant || !found.insert({conn, index}).second) return false;
          x.kind = Kind::Human; x.connection_id = conn; x.local_index = index;
          x.id = participant->value("id", std::string()); x.name = participant->value("name", std::string("Player"));
          x.settings_digest = d["settingsDigest"].get<std::string>(); x.card_digest = d["cardDigest"].get<std::string>();
          if (s.rules.squad) {
            if (d.value("squadBudget", json()) != budget || !selection->count("lineup") || !read_lineup((*selection)["lineup"], &x.lineup) || x.lineup.size() != 4) return false;
            x.squad_version = 3; x.squad_budget = budget;
          }
        } else if (integer_at(*selection, "level", 1, 9)) x.level = (*selection)["level"].get<int>();
      }
      if (cpu) cpus.push_back(x); else s.seats.push_back(x);
    }
    if (found.size() != participants.size()) return false;
    // Keep each couch player immediately after its owner regardless of the room's seat order.
    std::sort(s.seats.begin(), s.seats.end(), [](const SetupSeat& a, const SetupSeat& b) {
      if (a.pick.team != b.pick.team) return a.pick.team < b.pick.team;
      if (a.connection_id != b.connection_id) return a.connection_id < b.connection_id;
      return a.local_index < b.local_index;
    });
    for (auto& x : cpus) s.seats.push_back(x);
    if (s.seats.size() < size_t(declared->min_players) || s.seats.size() > size_t(declared->max_players)) return false;
    for (size_t i = 0; i < s.seats.size(); ++i) {
      auto& x = s.seats[i]; x.seat = x.port = int(i);
      if (x.kind == Kind::Cpu) { x.id = "cpu:" + std::to_string(i); x.name = "CPU"; }
    }
    // The setup hash checks this game-owned agreement on every peer before netplay begins.
    s.frozen = {{"mode", mode}, {"seed", seed}, {"stage", s.stage}, {"selections", picks_}, {"seats", seats}};
    if (match && match_id.empty()) return false;
    *out = std::move(s); return true;
  }
};
} // namespace yougame::lobby
