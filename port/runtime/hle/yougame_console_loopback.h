// Tests only: a console session between two processes on this machine, over 127.0.0.1.
//
// MELEE_TEST_CONSOLE_LOOPBACK=<my port 1|2>,<my UDP port>,<peer UDP port> makes the host boot into a
// two-seat Friends console session (yougame_console.h) whose SessionLink is a plain UDP socket bound
// to 127.0.0.1, with no room, no broker and no link helper. Both seats use the same fixed session
// (id, seed, boot clock, input delay) from loopback_config(), so the engine, the lockstep menus, the
// frame-0 barrier and the digest exchange are exactly a real session's. tools/console_pair.py drives
// two hidden copies through it. Unset (the default), nothing here runs. Never leaves localhost: the
// socket is bound to and only accepts datagrams from 127.0.0.1.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "yougame_console.h"
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace yougame::console::loopback {

struct Request {
  int my_port = 1;           // session port, 1 or 2 (port 1 is the room's host)
  uint16_t local = 0;        // UDP port this process binds on 127.0.0.1
  uint16_t peer = 0;         // UDP port the other process binds on 127.0.0.1
};

// Parses the switch's value; nullopt for anything malformed.
std::optional<Request> parse(const char* value);
// The session both seats agree on: two ports, a fixed id, seed, boot clock and delay, the default card.
SessionConfig config(const Request&);
// Binds the socket and starts the link's service thread. nullptr and a reason on failure.
std::unique_ptr<SessionLink> open(const Request&, std::string& error);

}  // namespace yougame::console::loopback
