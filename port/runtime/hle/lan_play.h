// LAN play: Friends rooms between PCs on one network, with no internet and no account.
//
// Online, a Friends room is a socket to YouGame's Rooms, opened with a ticket the launcher (or the app) fetches. On
// a LAN the player who creates the room runs that small server inside their own game (lan_rules.h decides, this file
// carries it), and says so on the network once a second. Every other game that has its LAN page open hears it and
// lists it. Joining opens the same socket to the host's PC instead, and the match itself goes straight between the
// PCs as it always does. The rest of the game asks for tickets as usual: answer() is what replies while LAN is on.
//
// Nothing here ever leaves the local network, and only private addresses are ever used.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <functional>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace yougame::lan {
using json = nlohmann::json;

struct Player { std::string id, name, code; };   // code: "NAME#1234", made from the PC (no account)
struct Found {                                   // a room heard on the network
  std::string id, name, address, room, compat, version;
  uint16_t port = 0;
  json info;                                     // RoomRules::summary
  uint64_t seen = 0;
  bool same_build(const std::string& mine) const { return compat == mine; }
};

void set_log(std::function<void(const char*)> log);
void set_player(const Player& me);
Player player();

// ---- finding rooms ----
void look(bool on);                 // the LAN page opened or closed
std::vector<Found> found();         // rooms heard in the last few seconds, by name

// ---- being in one ----
bool create(const std::string& room, const std::string& compat, const std::string& version, std::string* error);
void join(const Found& where, const std::string& compat);
void leave();                       // back to normal: the room this PC hosts closes
bool on();                          // tickets and names come from here, not from YouGame
bool hosting();
std::string room();
// This PC's address as the others in the room reach it: the one the room's own connection uses.
std::string my_address();

// The launcher's and the app's part while LAN is on: {ok, result | error, code} for one request.
json answer(const json& request);
// True for an address a LAN room may be opened at (a private or loopback IPv4).
bool local_address(const std::string& host);
}  // namespace yougame::lan
