// The Mac game's GameCube adapter and YouGame, from the Apple Silicon launcher (port/mac/launcher).
// The Mac host (x86_64, under Rosetta) has no adapter driver of its own: it reads YGPM reports from a shared mapping
// handed to it over its YouGame stdio channel (YOUGAME_STDIO=1, see port/mac/orca_bridge.h). In stdio mode every
// YouGame request the game makes also arrives on that pipe, so this relays them to the launcher's own loopback
// bridge (launcher_yougame's bridge_url) and writes the answers back.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifdef __APPLE__
#include <string>
#include <sys/types.h>
#include <vector>

namespace mac_game_bridge {
// An official GameCube adapter (057e:0337) is plugged in and free to open.
bool adapter_present();
// Starts argv[0] in `cwd` with `env` (YouGame bridge variables are dropped, YOUGAME_STDIO=1 added), stderr to
// `stderr_log`, the adapter mirrored to it and its YouGame requests sent to `bridge_url` with `token` (both empty
// when the launcher is not signed in by code: the game is then told to sign in here). Returns the game's pid; the
// caller waits for it. 0 on failure, with the reason in `why`.
pid_t spawn(const std::vector<std::string>& argv, std::vector<std::string> env, const std::string& cwd,
            const std::string& stderr_log, const std::string& bridge_url, const std::string& token, std::string* why);
}  // namespace mac_game_bridge
#endif
