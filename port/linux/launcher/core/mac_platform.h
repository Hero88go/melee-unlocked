// macOS halves of the launcher core's Linux calls (port/mac/launcher builds the Linux launcher for Apple Silicon).
// The launcher's own folder (launcher.ini, Replays, User/, the logs) is ~/Library/Application Support/MeleeUnlocked,
// the folder the Mac game already uses; the game is MeleeUnlocked.app's x86_64 host, started through Rosetta.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <climits>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace mac_platform {
// This executable's real path (Linux reads /proc/self/exe).
inline std::string self_exe() {
  char buf[PATH_MAX];
  uint32_t size = sizeof buf;
  if (_NSGetExecutablePath(buf, &size) != 0) return {};
  std::error_code ec;
  const auto real = std::filesystem::canonical(buf, ec);
  return ec ? std::string(buf) : real.string();
}
// launcher.ini and everything the launcher writes. MELEE_LAUNCHER_DIR overrides it (tests, a portable copy).
inline std::string data_dir() {
  if (const char* d = std::getenv("MELEE_LAUNCHER_DIR"); d && *d) return d;
  const char* home = std::getenv("HOME");
  const std::string dir = std::string(home && *home ? home : "/tmp") + "/Library/Application Support/MeleeUnlocked";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  return dir;
}
// The Mac game: MELEE_MAC_APP, else /Applications/MeleeUnlocked.app.
inline std::string game_app() {
  if (const char* a = std::getenv("MELEE_MAC_APP"); a && *a) return a;
  return "/Applications/MeleeUnlocked.app";
}
inline std::string game_exe() { return game_app() + "/Contents/MacOS/MeleeUnlocked"; }
// Sys/, lang/ and melee_game.so beside the host.
inline std::string game_resources() { return game_app() + "/Contents/Resources"; }
}  // namespace mac_platform
// mac_platform.mm (Foundation, libproc): kept out of the compat-included sources' way.
bool mac_trash(const std::filesystem::path& file, std::string* why);   // to the user's Trash
bool mac_game_running();                                                // any process running the Mac game's host
#endif
