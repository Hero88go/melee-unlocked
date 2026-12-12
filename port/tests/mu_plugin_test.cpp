// The plugin loader (host/mu_plugin.cpp): an API 1 media plugin (SHFFL as it ships) still loads and sees the API 1
// table; an API 2 plugin in its own folder loads beside it with only the callbacks it sets; a folder that is off, a
// half-installed one and a DLL for an unknown API do not load. argv[1]: the folder holding the two test libraries
// (mu_plugin_test_v1 / _v2 with the platform's prefix and suffix: .dll on Windows, lib*.so on Linux, lib*.dylib on macOS).
// SPDX-License-Identifier: GPL-2.0-or-later
#include "mu_plugin.h"

#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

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
namespace fs = std::filesystem;
#ifdef _WIN32
constexpr const char* kPrefix = "";
constexpr const char* kSuffix = ".dll";
using Module = HMODULE;
// The module already loaded from this file, or null (never loads it).
Module loaded(const fs::path& p) { return GetModuleHandleW(p.wstring().c_str()); }
void* symbol(Module m, const char* name) { return (void*)GetProcAddress(m, name); }
unsigned long process_id() { return GetCurrentProcessId(); }
#else
constexpr const char* kPrefix = "lib";
#if defined(__APPLE__)
constexpr const char* kSuffix = ".dylib";
#else
constexpr const char* kSuffix = ".so";
#endif
using Module = void*;
Module loaded(const fs::path& p) { return dlopen(p.c_str(), RTLD_NOW | RTLD_NOLOAD); }
void* symbol(Module m, const char* name) { return dlsym(m, name); }
unsigned long process_id() { return (unsigned long)getpid(); }
#endif
int* counts(Module m) { return m ? (int*)symbol(m, "mu_test_counts") : nullptr; }
std::string g_direct;
int fake_mode() { return 2; }
int fake_connect(const char* code) { g_direct = code; return MU_DIRECT_SUGGESTED; }
void fake_cancel() { g_direct.clear(); }
}  // namespace

// The table layouts a plugin in another language mirrors (x64): API 1 ends where API 2 begins.
static_assert(sizeof(void*) != 8 || offsetof(MuPluginHost, game_dir_utf8) == 208, "API 1 host table: 208 bytes on x64");
static_assert(sizeof(void*) != 8 || offsetof(MuPluginHost, scene) == 224, "API 2: the UTF-8 folders, then scene");
static_assert(sizeof(void*) != 8 || offsetof(MuPluginHost, online_row_add) == 288, "API 2 before the menu rows: 288 bytes on x64");
static_assert(sizeof(void*) != 8 || sizeof(MuPluginHost) == 304, "API 2 host table with the menu rows: 304 bytes on x64");
static_assert(sizeof(void*) != 8 || offsetof(MuPlugin, game_ended) == 128, "API 1 plugin table: 128 bytes on x64");
static_assert(sizeof(void*) != 8 || offsetof(MuPlugin, online_row_chosen) == 144, "API 2 plugin table before the menu rows: 144 bytes");
static_assert(sizeof(void*) != 8 || sizeof(MuPlugin) == 152, "API 2 plugin table with the menu rows: 152 bytes on x64");
static_assert(sizeof(void*) != 8 || sizeof(MuGameResult) == 208, "MuGameResult: 208 bytes on x64");

int main(int argc, char** argv) {
  if (argc < 2) { std::printf("usage: mu_plugin_test <folder of the test DLLs>\n"); return 2; }
  const fs::path dlls = fs::u8path(argv[1]);
  const fs::path root = fs::temp_directory_path() / ("mu_plugin_test_" + std::to_string(process_id()));
  const std::string v1_lib = std::string(kPrefix) + "mu_plugin_test_v1" + kSuffix;
  const std::string v2_lib = std::string(kPrefix) + "mu_plugin_test_v2" + kSuffix;
  const std::string v2old_lib = std::string(kPrefix) + "mu_plugin_test_v2old" + kSuffix;
  const auto in = [&](const char* folder, const char* stem) { return root / folder / (std::string(stem) + kSuffix); };
  std::error_code ec;
  fs::remove_all(root, ec);
  // SHFFL (API 1), a plugin of its own (API 2), the same API 2 DLL in an Off folder and a half-installed one, and an API 1
  // DLL outside SHFFL's folder (API 1 is SHFFL's only).
  fs::create_directories(root / "SHFFL");
  fs::copy_file(dlls / v1_lib, in("SHFFL", "mu_media"));
  fs::create_directories(root / "Ladder");
  fs::copy_file(dlls / v2_lib, in("Ladder", "Ladder"));
  fs::create_directories(root / "Other.off");
  fs::copy_file(dlls / v2_lib, in("Other.off", "Other.off"));
  fs::create_directories(root / ".install-Ladder-1-2");
  fs::copy_file(dlls / v2_lib, in(".install-Ladder-1-2", ".install-Ladder-1-2"));
  fs::create_directories(root / "Old");
  fs::copy_file(dlls / v1_lib, in("Old", "Old"));
  // An API 2 plugin built before the Online menu rows (a smaller plugin table).
  fs::create_directories(root / "Older");
  fs::copy_file(dlls / v2old_lib, in("Older", "Older"));

  mu_plugin::set_online(mu_plugin::Online{&fake_mode, &fake_connect, &fake_cancel});
  mu_plugin::set_plugins_dir_for_test(root.u8string().c_str());

  const MuPlugin* media = mu_plugin::media();
  check(media != nullptr, "SHFFL (API 1) loads");
  check(media && media->game_ended == nullptr && media->replay_saved == nullptr, "an API 1 table's API 2 callbacks stay null");
  Module v1 = loaded(in("SHFFL", "mu_media"));
  Module v2 = loaded(in("Ladder", "Ladder"));
  int* c1 = counts(v1);
  int* c2 = counts(v2);
  check(c1 && c1[0] == 1, "SHFFL's init ran once");
  check(c1 && c1[7] == 1 && c1[8] == (int)offsetof(MuPluginHost, game_dir_utf8), "SHFFL sees the API 1 host table (api 1, its size)");
  check(c2 && c2[0] == 1, "an API 2 plugin in its own folder loads");
  check(c2 && c2[7] == MU_PLUGIN_API && c2[8] == (int)sizeof(MuPluginHost), "it sees the API 2 host table");
  check(c2 && c2[6] == MU_DIRECT_SUGGESTED && g_direct == "TEST#123", "direct_connect reaches the online layer");
  check(c2 && c2[10] == 1, "plugin_dir_utf8 is the plugin's own folder, game_dir_utf8 is set");
  check(!loaded(in("Other.off", "Other.off")), "a folder that is off does not load");
  check(!loaded(in(".install-Ladder-1-2", ".install-Ladder-1-2")), "a half-installed folder does not load");
  check(!loaded(in("Old", "Old")), "an API 1 library outside SHFFL's folder is not loaded");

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

  const MuPluginHost* h = c2 ? *(const MuPluginHost**)symbol(v2, "mu_test_host") : nullptr;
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

  // The Online menu's rows (online_row_add): what the menu reads (CMD_YOUGAME_MENU 0x90) and the choice going back.
  Module v2old = loaded(in("Older", "Older"));
  int* c3 = counts(v2old);
  check(c3 && c3[0] == 1, "an API 2 plugin built before the menu rows still loads");
  check(c2 && c2[11] == 0 && c2[12] == 1, "online_row_add at init gives rows 0 and 1");
  check(c2 && c2[15] == 2 && c2[16] == 3 && c2[17] == -1, "the menu takes 4 plugin rows, the 5th is refused");
  std::vector<mu_plugin::OnlineRow> rows;
  const uint32_t serial = mu_plugin::online_rows(&rows);
  check(rows.size() == 4 && rows[0].label == "Test Ladder" && rows[0].hint == "Find a ladder match." && rows[0].enabled &&
        rows[1].label == "Test Brackets" && rows[1].hint.empty() && !rows[1].enabled, "the rows as the plugin added them");
  check(rows.size() == 4 && rows[2].label == "Extra ??", "a label's letters the menu cannot draw show as '?'");
  check(h && h->online_row_add("From main", nullptr, 1) == -1, "online_row_add outside the plugin's init or tick is refused");
  check(mu_plugin::online_row_chosen(0) == 1 && c2 && c2[13] == 1 && c2[14] == 0, "choosing a row reaches its plugin");
  rows.clear();
  check(mu_plugin::online_rows(&rows) != serial && rows.size() == 4 && rows[0].hint == "Queued" && rows[0].label == "Test Ladder",
        "online_row_set from the callback changes the hint, keeps the label, and the serial moves");
  if (h) h->online_row_set(1, nullptr, nullptr, 1);
  rows.clear();
  mu_plugin::online_rows(&rows);
  check(rows.size() == 4 && rows[1].enabled && rows[1].label == "Test Brackets", "online_row_set enables a row");
  check(mu_plugin::online_row_chosen(7) == 0 && mu_plugin::online_row_chosen(-1) == 0 && c2 && c2[13] == 1,
        "a row that does not exist is no one's");

  std::printf("%s (%d failed)\n", g_fail ? "FAILED" : "passed", g_fail);
  // The modules stay loaded to the exit (as in the game); their folder goes with the next run.
  return g_fail ? 1 : 0;
}
