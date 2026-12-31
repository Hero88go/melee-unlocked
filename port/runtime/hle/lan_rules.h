// A LAN room's rules: what YouGame's Rooms decides for a Friends room online, decided here by the host's own game,
// so players on one network meet in the same room with no internet (lan_play.h carries it). It speaks the same
// frames (yougame_lobby_wire.h, yougame_lobby.h), so the select, Teams, CPUs, Pro AIs and rematches work as online.
// No sockets and no clock here: the caller feeds frames in and sends what comes back.
//
// One addition: a second controller on a PC (kind "local"). Any seated player may hold one open seat for the
// person beside them; the two share that PC's connection, on neighbouring ports.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "yougame_lobby_wire.h"
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace yougame::lan {
using lobby::json;

inline constexpr int kRandomStages[] = {2, 3, 8, 28, 31, 32};   // the six a random stage draws from

class RoomRules {
 public:
  using Random = uint32_t (*)();
  // What one frame led to: frames for its sender alone, then frames for everyone.
  struct Out { std::vector<json> sender, all; std::string kicked; };

  explicit RoomRules(Random random, int size = lobby::kSeatsMax) : random_(random), size_(size) {
    seats_.resize((size_t)size_);
  }

  // ---- people ----
  bool join(const std::string& id, const std::string& name) {
    if (seat_of(id) >= 0) return true;
    for (int i = 0; i < size_; ++i) {
      if (seats_[i].kind != lobby::Kind::Open) continue;
      seats_[i] = {};
      seats_[i].kind = lobby::Kind::Human; seats_[i].id = id; seats_[i].name = name;
      if (host_.empty()) host_ = id;
      ++rev_;
      return true;
    }
    return false;
  }
  void leave(const std::string& id) {
    const int seat = seat_of(id);
    if (seat < 0) return;
    for (auto& s : seats_) if ((s.kind == lobby::Kind::Human && s.id == id) || (s.kind == lobby::Kind::Local && s.owner == id)) s = {};
    hellos_.erase(id);
    if (host_ == id) {
      host_.clear();
      for (const auto& s : seats_) if (s.kind == lobby::Kind::Human) { host_ = s.id; break; }
    }
    ++rev_;
  }
  const std::string& host() const { return host_; }
  bool playing() const { return !setup_.is_null(); }
  int people() const {
    int n = 0;
    for (const auto& s : seats_) n += s.kind == lobby::Kind::Human || s.kind == lobby::Kind::Local;
    return n;
  }
  int size() const { return size_; }
  int seat_of(const std::string& id) const {
    for (int i = 0; i < size_; ++i) if (seats_[i].kind == lobby::Kind::Human && seats_[i].id == id) return i;
    return -1;
  }
  // For the list on other PCs: "Teams", stocks or minutes, and who is in (their fighter, -1 none yet).
  json summary() const {
    json who = json::array();
    int open = 0;
    for (const auto& s : seats_) {
      if (s.kind == lobby::Kind::Open) { ++open; continue; }
      if (s.kind == lobby::Kind::Closed) continue;
      who.push_back({{"n", s.kind == lobby::Kind::Cpu ? std::string("CPU") : s.name}, {"c", s.picked ? s.pick.ch : -1}});
    }
    return {{"mode", mode_}, {"teams", rules_.teams}, {"time", rules_.time}, {"stocks", rules_.stocks},
            {"minutes", rules_.minutes}, {"open", open}, {"size", size_}, {"playing", playing()}, {"who", std::move(who)}};
  }

  // ---- views ----
  json state() const {
    json seats = json::array();
    const bool any_hello = !hellos_.empty();
    int host_seat = -1;
    for (int i = 0; i < size_; ++i) {
      const auto& s = seats_[i];
      json e = {{"seat", i}, {"kind", kind_name(s.kind)}};
      if (s.kind == lobby::Kind::Human) {
        if (s.id == host_) host_seat = i;
        e["id"] = s.id; e["name"] = s.name;
        if (any_hello) e["ready"] = hellos_.count(s.id) != 0;
        const auto h = hellos_.find(s.id);
        if (h != hellos_.end() && !h->second.budget.empty()) { e["squadVersion"] = 3; e["squadBudget"] = h->second.budget; }
        if (!s.lineup.empty()) e["lineup"] = lobby::lineup_json(s.lineup);
      } else if (s.kind == lobby::Kind::Local) {
        e["localIndex"] = 1; e["owner"] = s.owner; e["name"] = s.name;
        if (any_hello) e["ready"] = hellos_.count(s.owner) != 0;
      } else if (s.kind == lobby::Kind::Cpu) {
        e["level"] = s.level;
      }
      if (s.kind != lobby::Kind::Open && s.kind != lobby::Kind::Closed) {
        if (s.picked) e["pick"] = pick_json(s.pick);
        if (s.hovering) e["hover"] = pick_json(s.hover);
      }
      seats.push_back(std::move(e));
    }
    json m = lobby::envelope("state");
    m["rev"] = rev_; m["host"] = host_seat < 0 ? json() : json(host_seat); m["seats"] = std::move(seats);
    m["rules"] = lobby::rules_json(rules_); m["mode"] = mode_; m["friends"] = lobby::friends_declaration_json();
    m["squadProtocol"] = 1; m["setup"] = setup_; m["stageSelect"] = stage_select_;
    return m;
  }

  // ---- a lobby frame from `id` ----
  Out frame(const std::string& id, const json& m) {
    const std::string op = m.is_object() && m.count("op") && m["op"].is_string() ? m["op"].get<std::string>() : std::string();
    const auto refuse = [&](const char* why) {
      Out out;
      json s = state(); s["error"] = why; s["action"] = op.substr(0, 16);
      out.sender.push_back(std::move(s));
      return out;
    };
    const auto changed = [&](bool shared) { if (shared) ++rev_; Out out; out.all.push_back(state()); return out; };
    if (!lobby::valid_outgoing(m)) return refuse("shape");
    const int seat = seat_of(id);
    if (op == "leave") { leave(id); return changed(false); }
    if (seat < 0) return refuse("not_seated");
    if (op == "hello") {
      Hello h{m["settingsDigest"].get<std::string>(), m["cardDigest"].get<std::string>(), {}};
      if (m.count("squadBudget")) h.budget = m["squadBudget"].get<std::string>();
      hellos_[id] = std::move(h);
      return changed(false);
    }
    if (op == "cancel") return {};
    if (playing()) return op == "hover" ? Out{} : refuse("match_active");
    const bool with_rev = m.count("rev") != 0;
    const bool current = with_rev && m["rev"].get<int64_t>() == rev_;
    const bool is_host = id == host_;
    if (op == "hover" || op == "pick" || op == "unpick") {
      const int target = m["seat"].get<int>();
      if (target >= size_) return refuse("shape");
      auto& s = seats_[target];
      const bool mine = target == seat || (s.kind == lobby::Kind::Local && s.owner == id);
      if (!mine) {   // a CPU's fighter is the host's to pick, on the room's current revision
        if (s.kind != lobby::Kind::Cpu) return refuse("seat_owner");
        if (!is_host) return refuse("host_only");
        if (op != "hover" && !current) return refuse("revision");
      }
      if (op == "unpick") s.picked = s.hovering = false;   // and off the fighters: the door is empty for everyone
      else {
        lobby::Pick p;
        if (!lobby::read_pick(m, &p)) return refuse("shape");
        if (op == "pick") { s.pick = p; s.picked = true; } else { s.hover = p; s.hovering = true; }
      }
      return changed(!mine && op != "hover");
    }
    if (op == "lineup") {
      if (m["seat"].get<int>() != seat) return refuse("seat_owner");
      if (!current) return refuse("revision");
      if (!lobby::read_lineup(m["members"], &seats_[seat].lineup)) return refuse("shape");
      seats_[seat].picked = seats_[seat].lineup.size() == 4;
      if (seats_[seat].picked) seats_[seat].pick = seats_[seat].lineup.front();
      return changed(false);
    }
    if (op == "seat") {
      const int target = m["seat"].get<int>();
      const std::string kind = m["kind"].get<std::string>();
      if (target >= size_) return refuse("shape");
      auto& s = seats_[target];
      const bool own_local = s.kind == lobby::Kind::Local && s.owner == id;
      if (kind == "local" || (own_local && kind == "open")) {   // the person beside this player comes or goes
        if (!current) return refuse("revision");
        if (kind == "open") { s = {}; return changed(true); }
        if (s.kind != lobby::Kind::Open || local_of(id) >= 0) return refuse("seat_occupied");
        s.kind = lobby::Kind::Local; s.owner = id; s.name = partner_name(seats_[seat].name);
        return changed(true);
      }
      if (!is_host) return refuse("host_only");
      if (!current) return refuse("revision");
      if (s.kind == lobby::Kind::Human || s.kind == lobby::Kind::Local) return refuse("seat_occupied");
      if (kind == "cpu") {
        if (s.kind != lobby::Kind::Cpu) s = {};
        s.kind = lobby::Kind::Cpu; s.level = m["level"].get<int>();
      } else {
        s = {};
        s.kind = kind == "closed" ? lobby::Kind::Closed : lobby::Kind::Open;
      }
      return changed(true);
    }
    if (!is_host) return refuse("host_only");
    if (!current) return refuse("revision");
    if (op == "rules") {
      lobby::Rules r;
      const std::string mode = m["mode"].get<std::string>();
      if (!lobby::read_rules(m["rules"], &r, true)) return refuse("shape");
      const bool squad_change = r.squad != rules_.squad;
      rules_ = r; mode_ = mode;
      if (squad_change) for (auto& s : seats_) { s.picked = false; s.lineup.clear(); }
      return changed(true);
    }
    if (op == "stageSelect") { stage_select_ = m["open"].get<bool>(); return changed(true); }
    if (op == "start") return start(m, refuse);
    return refuse("shape");
  }

  // ---- the match's end ----
  // The first machine's finish settles the running match: its result, then the select again.
  Out finish(const json& m) {
    if (!playing() || !m.is_object() || m.value("matchId", json()) != match_id_) return {};
    Out out;
    out.all.push_back({{"t", "result"}, {"matchId", match_id_}, {"ranking", m.value("ranking", json())}, {"void", m.value("void", json(false))}});
    end();
    out.all.push_back(state());
    return out;
  }
  // The host calls a started match off (it never began, or it was left).
  Out end_session(const json& m) {
    if (!playing() || !m.is_object() || m.value("sessionId", json()) != match_id_) return {};
    Out out;
    out.all.push_back({{"t", "sessionEnded"}, {"sessionId", match_id_}, {"reason", "host_ended"}});
    end();
    out.all.push_back(state());
    return out;
  }
  bool may_kick(const std::string& by, const std::string& who) const { return by == host_ && who != by && seat_of(who) >= 0; }

 private:
  struct Hello { std::string settings, card, budget; };
  struct Place {
    lobby::Kind kind = lobby::Kind::Open;
    std::string id, name, owner;   // owner: a local partner's player
    int level = 9;
    bool picked = false, hovering = false;
    lobby::Pick pick, hover;
    std::vector<lobby::Pick> lineup;
  };

  static const char* kind_name(lobby::Kind k) {
    switch (k) {
      case lobby::Kind::Human: return "human";
      case lobby::Kind::Cpu: return "cpu";
      case lobby::Kind::Local: return "local";
      case lobby::Kind::Closed: return "closed";
      default: return "open";
    }
  }
  static json pick_json(const lobby::Pick& p) { return {{"char", p.ch}, {"color", p.color}, {"team", p.team}}; }
  static std::string partner_name(const std::string& owner) { return owner.substr(0, 13) + " 2"; }
  int local_of(const std::string& id) const {
    for (int i = 0; i < size_; ++i) if (seats_[i].kind == lobby::Kind::Local && seats_[i].owner == id) return i;
    return -1;
  }
  void end() { setup_ = json(); match_id_.clear(); ++rev_; }

  template <class Refuse> Out start(const json& m, const Refuse& refuse) {
    // Ports: each person with the partner on their PC right behind them, then the CPUs (yougame_lobby_setup.h plan).
    std::vector<int> order;
    int humans = 0;
    for (int i = 0; i < size_; ++i) {
      if (seats_[i].kind != lobby::Kind::Human) continue;
      ++humans;
      order.push_back(i);
      const int partner = local_of(seats_[i].id);
      if (partner >= 0) order.push_back(partner);
    }
    for (int i = 0; i < size_; ++i) if (seats_[i].kind == lobby::Kind::Cpu) order.push_back(i);
    std::string budget;
    if (rules_.squad) {
      if (humans != 2 || order.size() != 2) return refuse("squad_two_players");
      for (int i : order) {
        if (seats_[i].lineup.size() != 4) return refuse("pick_required");
        const auto h = hellos_.find(seats_[i].id);
        if (h == hellos_.end() || h->second.budget.empty()) return refuse("squad_capability");
        if (!budget.empty() && budget != h->second.budget) return refuse("squad_budget");
        budget = h->second.budget;
      }
    }
    for (int i : order) if (!seats_[i].picked) return refuse("pick_required");
    if (order.size() < 2) return refuse("players_required");
    if (humans < 2) return refuse("humans_required");   // one PC alone plays in VS Mode
    for (int i : order) if (seats_[i].kind == lobby::Kind::Human && !hellos_.count(seats_[i].id)) return refuse("digest_missing");
    // Everyone in one colour is fine: every machine then deals the teams from the seed (yougame_lobby_setup.h plan).
    int stage = 0;
    if (m.count("stage") && m["stage"].is_number_integer()) stage = m["stage"].get<int>();
    else stage = kRandomStages[random_() % (sizeof kRandomStages / sizeof *kRandomStages)];
    json rows = json::array();
    for (size_t port = 0; port < order.size(); ++port) {
      const auto& s = seats_[order[port]];
      json e = {{"seat", order[port]}, {"port", port}, {"char", s.pick.ch}, {"color", s.pick.color}, {"team", rules_.teams ? s.pick.team : 0}};
      if (s.kind == lobby::Kind::Cpu) {
        e["kind"] = "cpu"; e["id"] = "cpu:" + std::to_string(order[port]);
        e["name"] = "CPU " + std::to_string(order[port] + 1); e["level"] = s.level;
      } else {
        const std::string& connection = s.kind == lobby::Kind::Local ? s.owner : s.id;
        const auto h = hellos_.find(connection);
        e["kind"] = "human"; e["connectionId"] = connection; e["localIndex"] = s.kind == lobby::Kind::Local ? 1 : 0;
        e["id"] = s.kind == lobby::Kind::Local ? "couch:" + connection : s.id;
        e["name"] = s.name.empty() ? "Player" : s.name;
        if (h != hellos_.end()) { e["settingsDigest"] = h->second.settings; e["cardDigest"] = h->second.card; }
        if (rules_.squad) { e["lineup"] = lobby::lineup_json(s.lineup); e["squadVersion"] = 3; e["squadBudget"] = budget; }
      }
      rows.push_back(std::move(e));
    }
    setup_ = {{"seed", random_()}, {"seats", std::move(rows)}, {"rules", lobby::rules_json(rules_)}, {"stage", stage}, {"mode", mode_}};
    if (rules_.squad) { setup_["squadVersion"] = 3; setup_["squadBudget"] = budget; }
    if (m.count("inputDelay")) setup_["inputDelay"] = m["inputDelay"];
    match_id_ = "lan-" + std::to_string(random_()) + "-" + std::to_string(++matches_);
    stage_select_ = false;
    ++rev_;
    Out out;
    json frame = setup_;
    frame.update(lobby::envelope("setup"));
    frame["matchId"] = match_id_; frame["rev"] = rev_;
    out.all.push_back(std::move(frame));
    out.all.push_back(state());
    return out;
  }

  Random random_;
  int size_;
  std::vector<Place> seats_;
  std::map<std::string, Hello> hellos_;
  std::string host_, mode_ = "ffa", match_id_;
  lobby::Rules rules_;
  json setup_;
  int64_t rev_ = 0;
  int matches_ = 0;
  bool stage_select_ = false;
};
}  // namespace yougame::lan
