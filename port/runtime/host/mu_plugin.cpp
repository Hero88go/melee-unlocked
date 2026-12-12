// Plugins (mu_plugin.h): the loader and the game's side of the table.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "mu_plugin.h"
#include "test_env.h"
#include "audio.h"
#ifdef MELEE_NO_SLIPPI
#include "netplay_state.h"   // the same jukebox names, from the neutral netplay state
#else
#include "../hle/jukebox.h"
#endif

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#endif

#ifndef MELEE_PORT_VERSION
#define MELEE_PORT_VERSION "dev"
#endif

namespace host {
void log(const char* fmt, ...);
void* window_native();
uint32_t retrace_count();
void current_scene(uint32_t* major, uint32_t* minor, uint32_t* match_frame);
}

namespace mu_plugin {
namespace {
std::atomic<uint32_t (*)(int)> g_pad_source{nullptr};
std::atomic<uint32_t> g_action[MU_PAD_ACTIONS]{0x0001u, 0x0002u, 0u, 0u, 0u};   // D-pad Left, D-pad Right, the rest none
uint32_t h_pad_buttons(int port) { const auto f = g_pad_source.load(); return f && port >= 0 && port < 4 ? f(port) : 0u; }
void h_set_pad_action(int action, uint32_t buttons) {
  if (action < 0 || action >= MU_PAD_ACTIONS) return;
  buttons &= 0x1F7Fu;   // the GameCube buttons only
  if (!buttons && action <= MU_PAD_NEXT) buttons = action == MU_PAD_PREVIOUS ? 0x0001u : 0x0002u;
  g_action[action].store(buttons);
}
}  // namespace
void set_pad_source(uint32_t (*buttons)(int port)) { g_pad_source.store(buttons); }
uint32_t pad_action(int action) { return action >= 0 && action < MU_PAD_ACTIONS ? g_action[action].load() : 0u; }

namespace {

struct Link { LinkUp up = nullptr; LinkSend send = nullptr; LinkName name = nullptr; };
Link g_links[4];   // 1 Direct / Friends, 2 an arena room, 3 the party (Friends lobby / Doubles home)
Widgets g_widgets;
Online g_online;
MuPluginHost g_host{};   // the table as API 2 has it; an API 1 plugin is told api 1 and the API 1 size
MuPlugin g_plugin{};     // the media plugin (SHFFL)
const MuPlugin* g_loaded = nullptr;
namespace fs = std::filesystem;
// A folder as both API tables give it: wchar_t for API 1's game_dir/plugin_dir, UTF-8 for API 2's.
struct Dir {
  std::wstring wide;
  std::string utf8;
  void set(const fs::path& p) {
    wide = p.wstring();
#if defined(__cpp_char8_t)
    const auto u = p.u8string();
    utf8.assign(u.begin(), u.end());
#else
    utf8 = p.u8string();
#endif
  }
};
// The other plugins (API 2: Mods/Plugins/<name>/<name>.<dll|so|dylib>), in folder order. Each keeps its folder for
// plugin_dir.
struct Loaded { MuPlugin plugin{}; Dir dir; };
std::vector<Loaded> g_others;
std::once_flag g_once;
Dir g_game_dir, g_plugin_dir;
fs::path g_plugins_root;
thread_local const Dir* t_plugin_dir = nullptr;   // the folder of the plugin being called now
std::atomic<uint32_t> g_withheld{0};

// ---- the table ----
void h_log(const char* text) { host::log("%s", text ? text : ""); }
const char* h_getenv(const char* name) { return host::test_env::getenv(name); }
const wchar_t* h_game_dir() { return g_game_dir.wide.c_str(); }
const wchar_t* h_plugin_dir() { return (t_plugin_dir ? t_plugin_dir : &g_plugin_dir)->wide.c_str(); }
const char* h_game_dir_utf8() { return g_game_dir.utf8.c_str(); }
const char* h_plugin_dir_utf8() { return (t_plugin_dir ? t_plugin_dir : &g_plugin_dir)->utf8.c_str(); }
void* h_window() { return host::window_native(); }
uint32_t h_retrace() { return host::retrace_count(); }
uint64_t h_now() {
  return (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
int h_hidden() {
#ifdef _WIN32
  HWND w = (HWND)host::window_native();
  return !w || !IsWindowVisible(w) ? 1 : 0;
#else
  return 0;
#endif
}
void* h_context() { return g_widgets.context ? g_widgets.context() : ImGui::GetCurrentContext(); }
void h_allocators(void** a, void** f, void** u) {
  ImGuiMemAllocFunc af = nullptr; ImGuiMemFreeFunc ff = nullptr; void* ud = nullptr;
  ImGui::GetAllocatorFunctions(&af, &ff, &ud);
  if (a) *a = (void*)af;
  if (f) *f = (void*)ff;
  if (u) *u = ud;
}
int h_game_volume() { return host::audio_volume(); }
void h_set_game_volume(int v) { host::audio_set_volume(v); }
int h_music_volume() { return slippi::jukebox::user_volume(); }
void h_set_music_volume(int v) { slippi::jukebox::set_user_volume(v); }
void h_duck(float g) {
#ifndef MELEE_NO_SLIPPI
  slippi::jukebox::set_music_duck(g);
#else
  (void)g;
#endif
}
int h_link_up(int kind, uint8_t* self) {
  if (kind < 1 || kind > 3 || !g_links[kind].up) return 0;
  uint8_t s = 0xFE;
  const int up = g_links[kind].up(&s);
  if (self) *self = s;
  return up;
}
void h_link_send(int kind, const uint8_t* data, size_t size) {
  if (kind >= 1 && kind <= 3 && g_links[kind].send && data && size && size <= 190) g_links[kind].send(data, size);
}
int h_link_name(int kind, uint8_t id, char* out, size_t cap) {
  if (out && cap) out[0] = 0;
  if (kind < 1 || kind > 3 || !g_links[kind].name || !out || !cap) return 0;
  return g_links[kind].name(id, out, cap);
}
int h_button(const char* label) { return g_widgets.button ? g_widgets.button(label) : (int)ImGui::Button(label); }
int h_slider(const char* label, int* v, int lo, int hi, const char* fmt) {
  return g_widgets.slider ? g_widgets.slider(label, v, lo, hi, fmt) : (int)ImGui::SliderInt(label, v, lo, hi, fmt);
}
int h_toggle(const char* label, int* v) {
  if (g_widgets.toggle) return g_widgets.toggle(label, v);
  bool b = *v != 0;
  const bool c = ImGui::Checkbox(label, &b);
  *v = b ? 1 : 0;
  return c;
}

// ---- plugin API 2 ----
void h_scene(uint32_t* major, uint32_t* minor) {
  uint32_t ma = 0, mi = 0, frame = 0;
  host::current_scene(&ma, &mi, &frame);
  if (major) *major = ma;
  if (minor) *minor = mi;
}
int h_online_mode() { return g_online.mode ? g_online.mode() : -1; }
int h_direct_connect(const char* code) { return g_online.connect && code ? g_online.connect(code) : MU_DIRECT_REFUSED; }
void h_direct_cancel() { if (g_online.cancel) g_online.cancel(); }
void h_withhold(uint32_t buttons) { g_withheld.store(buttons & 0x1F7Fu, std::memory_order_relaxed); }
ImU32 to_imgui(uint32_t rgba) { return IM_COL32(rgba >> 24, (rgba >> 16) & 0xFF, (rgba >> 8) & 0xFF, rgba & 0xFF); }
// The foreground list of the overlay's frame; null outside it (no context, or no frame begun).
ImDrawList* overlay_list() {
  ImGuiContext* c = ImGui::GetCurrentContext();
  return c && ImGui::GetFrameCount() > 0 ? ImGui::GetForegroundDrawList() : nullptr;
}
void h_draw_rect(float x0, float y0, float x1, float y1, uint32_t rgba, float rounding) {
  if (ImDrawList* l = overlay_list()) l->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), to_imgui(rgba), rounding);
}
void h_draw_text(float x, float y, uint32_t rgba, float size, const char* text) {
  ImDrawList* l = overlay_list();
  if (!l || !text) return;
  l->AddText(nullptr, size > 0 ? size : ImGui::GetFontSize(), ImVec2(x, y), to_imgui(rgba), text);
}
float h_text_width(float size, const char* text) {
  if (!text || !ImGui::GetCurrentContext()) return 0.0f;
  const float s = ImGui::GetFontSize();
  return s > 0 ? ImGui::CalcTextSize(text).x * ((size > 0 ? size : s) / s) : 0.0f;
}

// ---- the Online menu's rows (online_row_add): kept here, read by the menu (slippi_online.cpp, CMD_YOUGAME_MENU 0x90) ----
struct Row { std::string owner, label, hint; bool enabled = true; };   // owner: the adding plugin's folder (UTF-8)
std::mutex g_rows_mx;
std::vector<Row> g_rows;
uint32_t g_rows_serial = 0;
// ASCII the menu can letter, at most `max` letters; anything else is '?'.
std::string row_text(const char* s, size_t max) {
  std::string t;
  for (; s && *s && t.size() < max; ++s) t.push_back(*s >= 0x20 && *s < 0x7F ? *s : '?');
  return t;
}
int h_online_row_add(const char* label, const char* hint, int enabled) {
  const std::string l = row_text(label, MU_ONLINE_ROW_LABEL_MAX);
  if (!t_plugin_dir || l.empty()) return -1;   // only from the plugin's own init or tick
  std::lock_guard<std::mutex> lk(g_rows_mx);
  if (g_rows.size() >= MU_ONLINE_ROWS_MAX) {
    host::log("plugin: online menu row \"%s\" not added: the menu has %d plugin rows already", l.c_str(), (int)MU_ONLINE_ROWS_MAX);
    return -1;
  }
  g_rows.push_back(Row{t_plugin_dir->utf8, l, row_text(hint, MU_ONLINE_ROW_HINT_MAX), enabled != 0});
  ++g_rows_serial;
  host::log("plugin: online menu row %d \"%s\" added", (int)g_rows.size() - 1, l.c_str());
  return (int)g_rows.size() - 1;
}
void h_online_row_set(int row, const char* label, const char* hint, int enabled) {
  std::lock_guard<std::mutex> lk(g_rows_mx);
  if (row < 0 || row >= (int)g_rows.size()) return;
  Row& r = g_rows[row];
  const Row before = r;
  if (label) { const std::string l = row_text(label, MU_ONLINE_ROW_LABEL_MAX); if (!l.empty()) r.label = l; }
  if (hint) r.hint = row_text(hint, MU_ONLINE_ROW_HINT_MAX);
  if (enabled >= 0) r.enabled = enabled != 0;
  if (r.label != before.label || r.hint != before.hint || r.enabled != before.enabled) ++g_rows_serial;
}

void fill_host();
void load_media();

// The table as a plugin built for `api` knows it: an API 1 plugin sees exactly the API 1 table.
const MuPluginHost* host_for(uint32_t api) {
  static MuPluginHost v1;
  if (api >= 2) return &g_host;
  v1 = g_host;
  v1.api = 1;
  v1.size = (uint32_t)offsetof(MuPluginHost, game_dir_utf8);
  return &v1;
}

// ---- the platform's shared libraries: LoadLibraryExW on Windows, dlopen elsewhere ----
#ifdef _WIN32
using Module = HMODULE;
constexpr const char* kLibSuffix = ".dll";
Module open_module(const fs::path& file) {
  // Its own folder first for its dependencies.
  return LoadLibraryExW(file.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
}
void* module_symbol(Module m, const char* name) { return (void*)GetProcAddress(m, name); }
void close_module(Module m) { FreeLibrary(m); }
std::string open_error() { return "error " + std::to_string((unsigned long)GetLastError()); }
fs::path exe_dir() {
  std::wstring exe(32768, L'\0');
  exe.resize(GetModuleFileNameW(nullptr, exe.data(), (DWORD)exe.size()));
  return fs::path(exe).parent_path();
}
#else
using Module = void*;
#if defined(__APPLE__)
constexpr const char* kLibSuffix = ".dylib";
#else
constexpr const char* kLibSuffix = ".so";
#endif
// RTLD_LOCAL: a plugin's symbols stay its own (two plugins may both define mu_plugin_init).
Module open_module(const fs::path& file) { return dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL); }
void* module_symbol(Module m, const char* name) { return dlsym(m, name); }
void close_module(Module m) { dlclose(m); }
std::string open_error() { const char* e = dlerror(); return e ? e : "unknown error"; }
fs::path exe_dir() {
  std::error_code ec;
#if defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string exe(size, '\0');
  if (_NSGetExecutablePath(exe.data(), &size) == 0) return fs::weakly_canonical(fs::path(exe.c_str()), ec).parent_path();
  return fs::current_path(ec);
#else
  const fs::path exe = fs::read_symlink("/proc/self/exe", ec);
  return ec ? fs::current_path(ec) : exe.parent_path();
#endif
}
#endif

bool is_file(const fs::path& p) { std::error_code ec; return fs::is_regular_file(p, ec); }

// The plugin API a library was built for, or 0 when it is not a plugin this game takes.
uint32_t api_of(Module m) {
  const uint32_t* api = (const uint32_t*)module_symbol(m, MU_PLUGIN_API_NAME);
  return api && *api >= MU_PLUGIN_API_MIN && *api <= MU_PLUGIN_API ? *api : 0;
}

// An API 2 plugin from another folder: only the callbacks it sets are used. name: the folder's, [A-Za-z0-9_-].
void load_other(const fs::path& folder, const std::string& name) {
  const fs::path file = folder / (name + kLibSuffix);
  if (!is_file(file)) return;
  Module m = open_module(file);
  if (!m) { host::log("plugin: %s did not load (%s)", name.c_str(), open_error().c_str()); return; }
  const uint32_t api = api_of(m);
  const auto init = (MuPluginInitFn)module_symbol(m, MU_PLUGIN_INIT_NAME);
  if (api < 2 || !init) {   // API 1 is the media plugin's folder only
    host::log("plugin: %s is for another plugin version (%u, this game takes 2 here): not loaded", name.c_str(), api);
    close_module(m);
    return;
  }
  Loaded l;
  l.dir.set(folder);
  t_plugin_dir = &l.dir;
  MuPlugin p{};
  const int ok = init(host_for(api), &p);
  t_plugin_dir = nullptr;
  if (!ok || p.api < 2 || p.api > MU_PLUGIN_API || p.size < offsetof(MuPlugin, game_ended)) {
    host::log("plugin: %s refused to start", name.c_str());
    close_module(m);
    return;
  }
  // A smaller table (an older API 2 header) ends earlier: what it did not fill stays null.
  std::memcpy(&l.plugin, &p, std::min<size_t>(p.size, sizeof p));
  if (p.size < sizeof p) std::memset((char*)&l.plugin + p.size, 0, sizeof p - p.size);
  host::log("plugin: %s loaded (plugin API %u)", p.name ? p.name : name.c_str(), api);
  g_others.push_back(std::move(l));
}

// A plugin folder's name: the catalog's rule, [A-Za-z0-9_-]{1,64}. Off (<name>.off) and the catalog's half-installed
// folders (.install-*) have a dot in their name, which a plugin folder never has.
bool plugin_folder_name(const std::string& n) {
  if (n.empty() || n.size() > 64) return false;
  for (const char c : n)
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
  return true;
}

void load() {
  const fs::path game = exe_dir();
  g_game_dir.set(game);
  if (g_plugins_root.empty()) g_plugins_root = game / "Mods" / "Plugins";
  fill_host();
  load_media();
  // Every other folder: Mods/Plugins/<name>/<name>.<dll|so|dylib>.
  std::vector<std::string> names;
  std::error_code ec;
  for (fs::directory_iterator it(g_plugins_root, ec), end; !ec && it != end; it.increment(ec)) {
    std::error_code dec;
    if (!it->is_directory(dec)) continue;
    Dir d;
    d.set(it->path().filename());
    if (d.utf8 != "SHFFL" && plugin_folder_name(d.utf8)) names.push_back(d.utf8);
  }
  std::sort(names.begin(), names.end());
  for (const auto& n : names) load_other(g_plugins_root / n, n);
  if (g_loaded || !g_others.empty())
    // Their threads stop before the game's own statics go (the modules themselves stay loaded to the end).
    std::atexit([] {
      if (g_loaded) g_loaded->shutdown();
      for (auto& l : g_others) if (l.plugin.shutdown) l.plugin.shutdown();
    });
}

void fill_host() {
  g_host.api = MU_PLUGIN_API;
  g_host.size = sizeof g_host;
  g_host.game_version = MELEE_PORT_VERSION;
  g_host.imgui_version = IMGUI_VERSION;
  g_host.log = h_log;
  g_host.test_getenv = h_getenv;
  g_host.game_dir = h_game_dir;
  g_host.plugin_dir = h_plugin_dir;
  g_host.game_window = h_window;
  g_host.retrace_count = h_retrace;
  g_host.now_ms = h_now;
  g_host.hidden_run = h_hidden;
  g_host.imgui_context = h_context;
  g_host.imgui_allocators = h_allocators;
  g_host.game_volume = h_game_volume;
  g_host.set_game_volume = h_set_game_volume;
  g_host.music_volume = h_music_volume;
  g_host.set_music_volume = h_set_music_volume;
  g_host.set_music_duck = h_duck;
  g_host.link_up = h_link_up;
  g_host.link_send = h_link_send;
  g_host.link_name = h_link_name;
  g_host.ui_button = h_button;
  g_host.ui_slider = h_slider;
  g_host.ui_toggle = h_toggle;
  g_host.pad_buttons = h_pad_buttons;
  g_host.set_pad_action = h_set_pad_action;
  g_host.game_dir_utf8 = h_game_dir_utf8;
  g_host.plugin_dir_utf8 = h_plugin_dir_utf8;
  g_host.scene = h_scene;
  g_host.online_mode = h_online_mode;
  g_host.direct_connect = h_direct_connect;
  g_host.direct_cancel = h_direct_cancel;
  g_host.withhold_buttons = h_withhold;
  g_host.draw_rect = h_draw_rect;
  g_host.draw_text = h_draw_text;
  g_host.text_width = h_text_width;
  g_host.online_row_add = h_online_row_add;
  g_host.online_row_set = h_online_row_set;
}

// The media plugin: Mods/Plugins/SHFFL/mu_media.<dll|so|dylib>, every callback required (API 1 or 2).
void load_media() {
  const fs::path folder = g_plugins_root / "SHFFL";
  g_plugin_dir.set(folder);
  const fs::path file = folder / (std::string("mu_media") + kLibSuffix);
  if (!is_file(file)) return;   // no plugin: the game as it ships
  Module m = open_module(file);
  if (!m) { host::log("plugin: SHFFL did not load (%s)", open_error().c_str()); return; }
  const uint32_t api = api_of(m);
  const auto init = (MuPluginInitFn)module_symbol(m, MU_PLUGIN_INIT_NAME);
  if (!api || !init) {
    const uint32_t* raw = (const uint32_t*)module_symbol(m, MU_PLUGIN_API_NAME);
    host::log("plugin: SHFFL is for another plugin version (%u, this game takes %u to %u): not loaded", raw ? *raw : 0u,
              (unsigned)MU_PLUGIN_API_MIN, (unsigned)MU_PLUGIN_API);
    close_module(m);
    return;
  }
  // An API 1 plugin fills the API 1 table (it ends at shutdown); the rest stays null.
  const size_t need = offsetof(MuPlugin, game_ended);
  MuPlugin p{};
  t_plugin_dir = &g_plugin_dir;
  const int ok = init(host_for(api), &p);
  t_plugin_dir = nullptr;
  if (!ok || p.api != api || p.size < need || !p.tick || !p.panel_open || !p.panel_toggle ||
      !p.panel_back || !p.panel_open_at || !p.draw_overlay || !p.draw_mini || !p.take_settings_changed || !p.settings_section ||
      !p.media_key || !p.room_message || !p.shutdown) {
    host::log("plugin: SHFFL refused to start");
    close_module(m);
    return;
  }
  const size_t filled = api < 2 ? need : std::min<size_t>(p.size, sizeof p);
  std::memset((char*)&p + filled, 0, sizeof p - filled);
  g_plugin = p;
  g_loaded = &g_plugin;
  host::log("plugin: %s loaded (plugin API %u)", p.name ? p.name : "SHFFL", api);
}

void ensure_loaded() { std::call_once(g_once, load); }

}  // namespace

const MuPlugin* media() {
  ensure_loaded();
  return g_loaded;
}

void set_link(int kind, LinkUp up, LinkSend send, LinkName name) {
  if (kind >= 1 && kind <= 3) g_links[kind] = Link{up, send, name};
}
void set_widgets(const Widgets& w) { g_widgets = w; }
void set_online(const Online& o) { g_online = o; }
void set_plugins_dir_for_test(const char* dir) {
#if defined(__cpp_char8_t)
  g_plugins_root = dir ? fs::path(std::u8string(dir, dir + std::strlen(dir))) : fs::path();
#else
  g_plugins_root = dir ? fs::u8path(dir) : fs::path();
#endif
}

void room_message(int kind, uint8_t from, const uint8_t* data, size_t size) {
  if (const MuPlugin* p = media()) p->room_message(kind, from, data, size);
}

void tick() {
  if (const MuPlugin* p = media()) p->tick();
  for (auto& l : g_others) if (l.plugin.tick) { t_plugin_dir = &l.dir; l.plugin.tick(); }
  t_plugin_dir = nullptr;
}

void draw_overlays(float x0, float y0, float x1, float y1, uint32_t accent, void* heading_font) {
  ensure_loaded();
  for (auto& l : g_others) if (l.plugin.draw_overlay) l.plugin.draw_overlay(x0, y0, x1, y1, accent, heading_font);
}

void game_ended(const MuGameResult& result) {
  ensure_loaded();
  if (g_loaded && g_loaded->game_ended) g_loaded->game_ended(&result);
  for (auto& l : g_others) if (l.plugin.game_ended) l.plugin.game_ended(&result);
}

void replay_saved(const char* path) {
  ensure_loaded();
  if (!path) return;
  if (g_loaded && g_loaded->replay_saved) g_loaded->replay_saved(path);
  for (auto& l : g_others) if (l.plugin.replay_saved) l.plugin.replay_saved(path);
}

uint32_t withheld_buttons() { return g_withheld.load(std::memory_order_relaxed); }

uint32_t online_rows(std::vector<OnlineRow>* out) {
  ensure_loaded();
  std::lock_guard<std::mutex> lk(g_rows_mx);
  if (out) {
    out->clear();
    for (const Row& r : g_rows) out->push_back(OnlineRow{r.label, r.hint, r.enabled});
  }
  return g_rows_serial;
}

int online_row_chosen(int row) {
  ensure_loaded();
  std::string owner, label;
  {
    std::lock_guard<std::mutex> lk(g_rows_mx);
    if (row < 0 || row >= (int)g_rows.size()) return 0;
    owner = g_rows[row].owner;
    label = g_rows[row].label;
  }
  host::log("plugin: online menu row %d \"%s\" chosen", row, label.c_str());
  if (g_loaded && owner == g_plugin_dir.utf8) {
    if (g_loaded->online_row_chosen) { t_plugin_dir = &g_plugin_dir; g_loaded->online_row_chosen(row); t_plugin_dir = nullptr; }
    return 1;
  }
  for (auto& l : g_others)
    if (l.dir.utf8 == owner) {
      if (l.plugin.online_row_chosen) { t_plugin_dir = &l.dir; l.plugin.online_row_chosen(row); t_plugin_dir = nullptr; }
      return 1;
    }
  return 0;
}

}  // namespace mu_plugin
