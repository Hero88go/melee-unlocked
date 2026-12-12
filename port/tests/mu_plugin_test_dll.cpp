// Test plugins for mu_plugin_test.cpp: one shared library (DLL / .so / .dylib) built twice. MU_TEST_PLUGIN_API 1 stands for SHFFL as it ships (an API 1
// table, every callback set, the API 1 host table expected); 2 for an API 2 plugin in its own folder (tick, the API 2
// callbacks, the API 2 services). Each counts what the game called in `mu_test_counts`.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "mu_plugin.h"

#include <cstring>

#ifndef MU_TEST_PLUGIN_API
#error MU_TEST_PLUGIN_API must be 1 or 2
#endif

// extern: a const at namespace scope is otherwise internal, and would not be exported.
extern "C" { MU_PLUGIN_EXPORT extern const uint32_t mu_plugin_api; }
const uint32_t mu_plugin_api = MU_TEST_PLUGIN_API;
extern "C" {
// 0 init, 1 tick, 2 game_ended, 3 replay_saved, 4 shutdown, 5 last winner, 6 last direct_connect answer,
// 7 the host table's api, 8 the host table's size, 9 a test value read from the host (scene major),
// 10 API 2: plugin_dir_utf8 at init ends in the plugin's own folder name ("Ladder")
MU_PLUGIN_EXPORT int mu_test_counts[11];
MU_PLUGIN_EXPORT const MuPluginHost* mu_test_host;
}

namespace {
const MuPluginHost* g_host = nullptr;
void tick() {
  ++mu_test_counts[1];
#if MU_TEST_PLUGIN_API >= 2
  uint32_t major = 0, minor = 0;
  g_host->scene(&major, &minor);
  mu_test_counts[9] = (int)major;
#endif
}
int panel_open() { return 0; }
void nothing() {}
void panel_open_at(int) {}
void draw_overlay(float, float, float, float, uint32_t, void*) {}
void draw_mini(float, float, float, float) {}
int take_settings_changed() { return 0; }
void media_key(unsigned) {}
void room_message(int, uint8_t, const uint8_t*, size_t) {}
void shutdown() { ++mu_test_counts[4]; }
#if MU_TEST_PLUGIN_API >= 2
void game_ended(const MuGameResult* r) { ++mu_test_counts[2]; mu_test_counts[5] = r->winner; }
void replay_saved(const char* path) { if (path && *path) ++mu_test_counts[3]; }
#endif
}  // namespace

extern "C" MU_PLUGIN_EXPORT int mu_plugin_init(const MuPluginHost* host, MuPlugin* out) {
  ++mu_test_counts[0];
  mu_test_host = host;
  mu_test_counts[7] = (int)host->api;
  mu_test_counts[8] = (int)host->size;
#if MU_TEST_PLUGIN_API == 1
  // As SHFFL 1.0.6 does: an API 1 game only, and it writes the API 1 table (it knows no more).
  if (host->api != 1 || host->size < offsetof(MuPluginHost, game_dir_utf8)) return 0;
  MuPlugin p{};
  p.api = 1;
  p.size = (uint32_t)offsetof(MuPlugin, game_ended);
  p.name = "Test media";
  p.tick = tick; p.panel_open = panel_open; p.panel_toggle = nothing; p.panel_back = nothing; p.panel_open_at = panel_open_at;
  p.draw_overlay = draw_overlay; p.draw_mini = draw_mini; p.take_settings_changed = take_settings_changed;
  p.settings_section = nothing; p.media_key = media_key; p.room_message = room_message; p.shutdown = shutdown;
  std::memcpy(out, &p, offsetof(MuPlugin, game_ended));
#else
  if (host->api < 2) return 0;
  g_host = host;
  MuPlugin p{};
  p.api = MU_PLUGIN_API;
  p.size = sizeof p;
  p.name = "Test plugin";
  p.tick = tick;
  p.shutdown = shutdown;
  p.game_ended = game_ended;
  p.replay_saved = replay_saved;
  *out = p;
  mu_test_counts[6] = host->direct_connect("TEST#123");
  const char* dir = host->plugin_dir_utf8();
  const size_t n = dir ? std::strlen(dir) : 0;
  mu_test_counts[10] = n >= 6 && std::strcmp(dir + n - 6, "Ladder") == 0 && host->game_dir_utf8() && *host->game_dir_utf8();
#endif
  return 1;
}
