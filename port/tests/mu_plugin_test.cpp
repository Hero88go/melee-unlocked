// The plugin loader (host/mu_plugin.cpp): an API 1 media plugin (SHFFL as it ships) still loads and sees the API 1
// table; an API 2 plugin in its own folder loads beside it with only the callbacks it sets; a folder that is off, a
// half-installed one and a DLL for an unknown API do not load. argv[1]: the folder holding the two test DLLs.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "mu_plugin.h"

#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

// ---- what mu_plugin.cpp takes from the rest of the game ----
namespace host {
void log(const char* fmt, ...) {
  va_list a; va_start(a, fmt);
  std::printf("  log: "); std::vprintf(fmt, a); std::printf("\n");
  va_end(a);
}
void* window_native() { return nullptr; }
uint32_t retrace_count() { return 0; }
void current_scene(uint32_t* major, uint32_t* minor, uint32_t* frame) { *major = 0x08; *minor = 0x02; *frame = 0; }
int audio_volume() { return 70; }
void audio_set_volume(int) {}
}  // namespace host
namespace slippi::jukebox {
int user_volume() { return 50; }
void set_user_volume(int) {}
void set_music_duck(float) {}
}  // namespace slippi::jukebox

namespace {
int g_fail = 0;
void check(bool ok, const char* what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) ++g_fail;
}
int* counts(HMODULE m) { return m ? (int*)(void*)GetProcAddress(m, "mu_test_counts") : nullptr; }
std::string g_direct;
int fake_mode() { return 2; }
int fake_connect(const char* code) { g_direct = code; return MU_DIRECT_SUGGESTED; }
void fake_cancel() { g_direct.clear(); }
}  // namespace

// The table layouts a plugin in another language mirrors (x64): API 1 ends where API 2 begins.
static_assert(sizeof(void*) != 8 || offsetof(MuPluginHost, scene) == 208, "API 1 host table: 208 bytes on x64");
static_assert(sizeof(void*) != 8 || sizeof(MuPluginHost) == 272, "API 2 host table: 272 bytes on x64");
static_assert(sizeof(void*) != 8 || offsetof(MuPlugin, game_ended) == 128, "API 1 plugin table: 128 bytes on x64");
static_assert(sizeof(void*) != 8 || sizeof(MuPlugin) == 144, "API 2 plugin table: 144 bytes on x64");
static_assert(sizeof(void*) != 8 || sizeof(MuGameResult) == 208, "MuGameResult: 208 bytes on x64");

int main(int argc, char** argv) {
  if (argc < 2) { std::printf("usage: mu_plugin_test <folder of the test DLLs>\n"); return 2; }
  namespace fs = std::filesystem;
  const fs::path dlls = fs::u8path(argv[1]);
  const fs::path root = fs::temp_directory_path() / ("mu_plugin_test_" + std::to_string(GetCurrentProcessId()));
  std::error_code ec;
  fs::remove_all(root, ec);
  // SHFFL (API 1), a plugin of its own (API 2), the same API 2 DLL in an Off folder and a half-installed one, and an API 1
  // DLL outside SHFFL's folder (API 1 is SHFFL's only).
  fs::create_directories(root / "SHFFL");
  fs::copy_file(dlls / "mu_plugin_test_v1.dll", root / "SHFFL" / "mu_media.dll");
  fs::create_directories(root / "Ladder");
  fs::copy_file(dlls / "mu_plugin_test_v2.dll", root / "Ladder" / "Ladder.dll");
  fs::create_directories(root / "Other.off");
  fs::copy_file(dlls / "mu_plugin_test_v2.dll", root / "Other.off" / "Other.off.dll");
  fs::create_directories(root / ".install-Ladder-1-2");
  fs::copy_file(dlls / "mu_plugin_test_v2.dll", root / ".install-Ladder-1-2" / ".install-Ladder-1-2.dll");
  fs::create_directories(root / "Old");
  fs::copy_file(dlls / "mu_plugin_test_v1.dll", root / "Old" / "Old.dll");

  mu_plugin::set_online(mu_plugin::Online{&fake_mode, &fake_connect, &fake_cancel});
  mu_plugin::set_plugins_dir_for_test(root.wstring().c_str());

  const MuPlugin* media = mu_plugin::media();
  check(media != nullptr, "SHFFL (API 1) loads");
  check(media && media->game_ended == nullptr && media->replay_saved == nullptr, "an API 1 table's API 2 callbacks stay null");
  HMODULE v1 = GetModuleHandleW((root / "SHFFL" / "mu_media.dll").wstring().c_str());
  HMODULE v2 = GetModuleHandleW((root / "Ladder" / "Ladder.dll").wstring().c_str());
  int* c1 = counts(v1);
  int* c2 = counts(v2);
  check(c1 && c1[0] == 1, "SHFFL's init ran once");
  check(c1 && c1[7] == 1 && c1[8] == (int)offsetof(MuPluginHost, scene), "SHFFL sees the API 1 host table (api 1, its size)");
  check(c2 && c2[0] == 1, "an API 2 plugin in its own folder loads");
  check(c2 && c2[7] == MU_PLUGIN_API && c2[8] == (int)sizeof(MuPluginHost), "it sees the API 2 host table");
  check(c2 && c2[6] == MU_DIRECT_SUGGESTED && g_direct == "TEST#123", "direct_connect reaches the online layer");
  check(!GetModuleHandleW((root / "Other.off" / "Other.off.dll").wstring().c_str()), "a folder that is off does not load");
  check(!GetModuleHandleW((root / ".install-Ladder-1-2" / ".install-Ladder-1-2.dll").wstring().c_str()), "a half-installed folder does not load");
  check(!GetModuleHandleW((root / "Old" / "Old.dll").wstring().c_str()), "an API 1 DLL outside SHFFL's folder is not loaded");

  mu_plugin::tick();
  mu_plugin::tick();
  check(c1 && c1[1] == 2, "SHFFL ticks");
  check(c2 && c2[1] == 2, "the API 2 plugin ticks");
  check(c2 && c2[9] == 0x08, "scene() answers the game's scene");

  MuGameResult r{};
  r.size = sizeof r; r.winner = 1; r.online_mode = 2;
  mu_plugin::game_ended(r);
  mu_plugin::replay_saved("C:/replays/Game_20261211T120000.slp");
  check(c2 && c2[2] == 1 && c2[5] == 1, "game_ended reaches the API 2 plugin with the result");
  check(c2 && c2[3] == 1, "replay_saved reaches the API 2 plugin");

  const MuPluginHost* h = c2 ? *(const MuPluginHost**)(void*)GetProcAddress(v2, "mu_test_host") : nullptr;
  check(h && h->online_mode() == 2, "online_mode() answers the online layer");
  check(h && h->draw_rect && h->draw_text && h->text_width, "the drawing services are there");
  if (h) h->draw_text(0, 0, 0xFFFFFFFFu, 0, "outside a frame: nothing");   // no context: must not crash
  check(h && h->text_width(0, "x") == 0.0f, "text_width outside a frame is 0");
  if (h) h->withhold_buttons(0x0100u | 0x8000u);   // A, and a bit that is no GameCube button
  check(mu_plugin::withheld_buttons() == 0x0100u, "withhold_buttons keeps GameCube buttons only");
  if (h) h->withhold_buttons(0);
  check(mu_plugin::withheld_buttons() == 0, "withhold_buttons(0) gives them back");
  if (h) h->direct_cancel();
  check(g_direct.empty(), "direct_cancel reaches the online layer");

  std::printf("%s (%d failed)\n", g_fail ? "FAILED" : "passed", g_fail);
  // The modules stay loaded to the exit (as in the game); their folder goes with the next run.
  return g_fail ? 1 : 0;
}
