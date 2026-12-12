// Plugins (MU_PLUGIN_API 2): a DLL in Mods/Plugins/<name>/ beside the game, loaded at the first use when present.
// The game gives it a small table of its own services (MuPluginHost) and calls it back through MuPlugin: once a
// frame, while drawing the overlay, in the Esc menu, in Settings > Audio, for a hotkey and for its messages from the
// room. Without a plugin folder nothing here does anything and the game is exactly as it ships.
//
// SHFFL (Mods/Plugins/SHFFL/mu_media.dll) is the media plugin: the Esc menu's row, the panel, Settings > Audio, the
// media keys and the room messages are its. Its Together messages travel as NP_MSG_MU_MEDIA (0xEB) on a Direct /
// Friends connection and as the arena room's kind 19, and the game announces MU_BUILD_CAPS4_MEDIA (0x10) only while
// it is loaded.
//
// From API 2 any other folder may hold a plugin too: Mods/Plugins/<name>/<name>.dll on Windows, <name>.so on Linux,
// <name>.dylib on macOS (a folder named <name>.off is off). Those get tick, draw_overlay and the API 2 callbacks; the
// game reads only the callbacks they set (null: none). A plugin built for API 1 loads as before and sees the API 1
// table (api 1, its size). SHFFL's file is mu_media with the same platform suffix.
//
// Plain C types only across the boundary: the plugin may be built by another compiler version. Dear ImGui is shared
// (the same version, the game's context and allocator), so the plugin draws with ImGui directly.
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stddef.h>
#include <stdint.h>

#define MU_PLUGIN_API 2
#define MU_PLUGIN_API_MIN 1         // the oldest plugin API this game still loads
#define MU_MEDIA_KEY_PAD 0x10000u   // media_key: the press came from a controller, not a key
enum { MU_PAD_PREVIOUS = 0, MU_PAD_NEXT = 1, MU_PAD_PLAY_PAUSE = 2, MU_PAD_VOLUME_UP = 3, MU_PAD_VOLUME_DOWN = 4, MU_PAD_ACTIONS = 5 };

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MuPluginHost {
  uint32_t api;            // MU_PLUGIN_API
  uint32_t size;           // sizeof(MuPluginHost)
  const char* game_version;
  const char* imgui_version;   // IMGUI_VERSION the game was built with
  // ---- services ----
  void (*log)(const char* text);                           // one line into the game's log
  const char* (*test_getenv)(const char* name);            // test settings (never under a YouGame session)
  const wchar_t* (*game_dir)(void);                        // the folder of the game's exe
  const wchar_t* (*plugin_dir)(void);                      // this plugin's folder
  void* (*game_window)(void);                              // the game window (HWND), or null
  uint32_t (*retrace_count)(void);
  uint64_t (*now_ms)(void);                                // a steady clock
  int (*hidden_run)(void);                                 // 1: a hidden test run (--hidden): nothing may show or sound
  // ---- Dear ImGui (shared) ----
  void* (*imgui_context)(void);                            // the overlay's ImGuiContext* now (it is rebuilt at times)
  void (*imgui_allocators)(void** alloc_fn, void** free_fn, void** user_data);
  // ---- audio ----
  int (*game_volume)(void);                                // Settings > Audio > Volume, 0..100
  void (*set_game_volume)(int percent);
  int (*music_volume)(void);                               // Settings > Audio > Music (the jukebox), 0..100
  void (*set_music_volume)(int percent);
  void (*set_music_duck)(float gain);                      // the game's music is scaled by this (1 = as set)
  // ---- the room (Together): kind 1 Direct / Friends, 2 an arena room, 3 the party (Friends lobby / Doubles home;
  // games from 1.0.61, older games answer 0 for it) ----
  int (*link_up)(int kind, uint8_t* self);                 // 1 while that connection carries plugin messages; self: my id there
  void (*link_send)(int kind, const uint8_t* data, size_t size);   // to everyone there (at most 190 bytes)
  int (*link_name)(int kind, uint8_t id, char* out, size_t cap);   // a peer's name, 0 when unknown
  // ---- Settings widgets, in the game's own look (only inside settings_section) ----
  int (*ui_button)(const char* label);
  int (*ui_slider)(const char* label, int* value, int lo, int hi, const char* format);
  int (*ui_toggle)(const char* label, int* value);
  // ---- the controller (games from 1.0.47: check size before using these) ----
  uint32_t (*pad_buttons)(int port);                       // GameCube buttons held on port 0..3 now (PAD bits), 0 for none
  // The buttons for a media action in a match: one button or a combo (PAD bits, all held, the last one pressed now).
  // Actions: MU_PAD_PREVIOUS, MU_PAD_NEXT (default D-pad Left, D-pad Right; 0 brings the default back),
  // MU_PAD_PLAY_PAUSE, MU_PAD_VOLUME_UP, MU_PAD_VOLUME_DOWN (none by default; 0 is none). The press reaches
  // media_key as VK_MEDIA_PREV_TRACK, VK_MEDIA_NEXT_TRACK, VK_MEDIA_PLAY_PAUSE, VK_VOLUME_UP, VK_VOLUME_DOWN | MU_MEDIA_KEY_PAD.
  void (*set_pad_action)(int action, uint32_t buttons);
  // ---- plugin API 2 (check api >= 2 before using these) ----
  // The game's folder and this plugin's folder, UTF-8, on every platform. API 2 plugins use these: game_dir and
  // plugin_dir above are wchar_t (UTF-16 on Windows, UTF-32 elsewhere) and stay only for API 1.
  const char* (*game_dir_utf8)(void);
  const char* (*plugin_dir_utf8)(void);
  // The game's scene now: Melee's major and minor scene ids (a match: major 0x02 or 0x08 with minor 0x02).
  void (*scene)(uint32_t* major, uint32_t* minor);
  // The online session: -1 none, else Slippi's mode (1 Unranked, 2 Direct, 3 Teams; 0 Ranked under YouGame).
  int (*online_mode)(void);
  // Slippi Direct with this connect code (game thread). In Training or an event match it searches at once, as the
  // practice menu's Direct does (the player keeps playing until the opponent is found): MU_DIRECT_SEARCHING. Elsewhere
  // the code becomes the first suggestion under Online > Direct and the next Direct search takes it, as a Discord
  // Join does: MU_DIRECT_SUGGESTED. MU_DIRECT_REFUSED: not a connect code, or no Slippi in this build.
  int (*direct_connect)(const char* code);
  // Stops what direct_connect started (the search from practice, the suggestion); an online match is not touched.
  void (*direct_cancel)(void);
  // GameCube buttons (PAD bits) the game does not see from any port until this is called again with 0. The plugin
  // still reads them with pad_buttons. For a plugin's own prompt on a menu.
  void (*withhold_buttons)(uint32_t buttons);
  // Drawing without Dear ImGui of its own (a plugin in another language): only inside draw_overlay, in the overlay's
  // pixels. rgba: 0xRRGGBBAA. size: the text's height in pixels (0: the overlay's font size). text_width: its width.
  void (*draw_rect)(float x0, float y0, float x1, float y1, uint32_t rgba, float rounding);
  void (*draw_text)(float x, float y, uint32_t rgba, float size, const char* text);
  float (*text_width)(float size, const char* text);
  // ---- rows in Melee's own Online menu (API 2 games from 1.0.75: check size > offsetof(online_row_set) first) ----
  // A row on the Online menu's Slippi page, after Slippi's own rows (the Source Port's menu). The game draws it as
  // its own rows: the label lettered on the row's plate in the game's font, the hint in the menu's description box;
  // a row that is not enabled is drawn locked and the cursor passes it. Choosing a row (A or Start) calls the
  // plugin's online_row_chosen with its id; the menu stays where it is. label: ASCII, at most MU_ONLINE_ROW_LABEL_MAX
  // letters; hint: ASCII, at most MU_ONLINE_ROW_HINT_MAX (36 fit the box at full size), null for none. Other letters
  // show as '?'. Call from mu_plugin_init or tick. Returns the row's id (0..), -1 when MU_ONLINE_ROWS_MAX rows (all
  // plugins together) are taken or the label is empty.
  int (*online_row_add)(const char* label, const char* hint, int enabled);
  // Changes a row this plugin added (any thread): label or hint null keeps it, enabled below 0 keeps it. The menu
  // shows the change within a quarter of a second.
  void (*online_row_set)(int row, const char* label, const char* hint, int enabled);
} MuPluginHost;

enum { MU_DIRECT_REFUSED = 0, MU_DIRECT_SEARCHING = 1, MU_DIRECT_SUGGESTED = 2 };
enum { MU_ONLINE_ROWS_MAX = 4, MU_ONLINE_ROW_LABEL_MAX = 24, MU_ONLINE_ROW_HINT_MAX = 60 };

// A finished online game (game_ended): Slippi's game report, as the game files it.
typedef struct MuGameResult {
  uint32_t size;               // sizeof(MuGameResult)
  int online_mode;             // as online_mode()
  uint32_t frames;
  uint32_t game_index;         // the set's game number (Slippi), 0 when none
  int winner;                  // the winning port 0..3; -1 none (a No Contest, a tie)
  int end_method;              // Slippi's game end method (1 TIME!, 2 GAME!, 7 No Contest)
  int lras;                    // the port that quit out (L+R+A+Start), -1 none
  int stage;                   // the external stage id
  int local_port;              // this player's port 0..3
  const char* match_id;        // the matchmaking result's id (UTF-8), "" for none
  // Per port: in the game, character and costume, stocks left, damage done, and Slippi's uid and connect code as
  // matchmaking gave them (UTF-8, "" when not known). The strings live until game_ended returns.
  struct { int present; int character; int color; int stocks; float damage; const char* uid; const char* code; } players[4];
} MuGameResult;

typedef struct MuPlugin {
  uint32_t api;            // MU_PLUGIN_API
  uint32_t size;           // sizeof(MuPlugin)
  const char* name;        // shown in the log
  const char* menu_label;  // the Esc menu's row ("SHFFL"), null for none
  const char* menu_hint;   // its key in the Esc menu's hint ("F3  SHFFL"), null for none
  // Game thread, once a frame (outside resimulation and replays).
  void (*tick)(void);
  // The panel: open, toggled (F3 / Start + D-pad Right + Z), Esc or B (back), opened on a page from a menu.
  int (*panel_open)(void);
  void (*panel_toggle)(void);
  void (*panel_back)(void);
  void (*panel_open_at)(int page);
  // Drawing, inside the overlay's frame (the shared ImGui context current). The game picture is x0,y0..x1,y1.
  // overlay: the panel or its closed cards; mini: the mini player beside Settings. accent and heading: Settings'.
  void (*draw_overlay)(float x0, float y0, float x1, float y1, uint32_t accent, void* heading_font);
  void (*draw_mini)(float x0, float y0, float x1, float y1);
  int (*take_settings_changed)(void);                      // a game setting (Volume) changed in the panel
  void (*settings_section)(void);                          // Settings > Audio, under Volume
  void (*media_key)(unsigned vk);                          // a media key pressed in the game window
  // vk | MU_MEDIA_KEY_PAD: D-pad Left / Right in a match (Windows never saw it, so the plugin acts for every player)
  // A message from the room (any thread). kind as above, from: the sender's id there.
  void (*room_message)(int kind, uint8_t from, const uint8_t* data, size_t size);
  void (*shutdown)(void);
  // ---- plugin API 2 (null: none; an API 1 plugin's table ends above) ----
  // An online game ended (game thread), as Slippi reports it. Its replay may still be being written: replay_saved.
  void (*game_ended)(const MuGameResult* result);
  // A game's .slp is on disk and closed (any thread): its path, UTF-8.
  void (*replay_saved)(const char* path);
  // A row this plugin added with online_row_add was chosen on the Online menu (game thread). Games before 1.0.75
  // read a smaller table and never call it.
  void (*online_row_chosen)(int row);
} MuPlugin;

// Exported by the plugin DLL (shared object): both with C names, visible from outside the library.
#if defined(_WIN32)
#define MU_PLUGIN_EXPORT __declspec(dllexport)
#else
#define MU_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif
typedef int (*MuPluginInitFn)(const MuPluginHost* host, MuPlugin* out);   // 1: loaded
#define MU_PLUGIN_INIT_NAME "mu_plugin_init"
#define MU_PLUGIN_API_NAME "mu_plugin_api"                  // an exported uint32_t: MU_PLUGIN_API

#ifdef __cplusplus
}
#include <string>
#include <vector>

namespace mu_plugin {
// The loaded plugin (SHFFL), or null. The first call looks for Mods/Plugins/SHFFL/mu_media.dll.
const MuPlugin* media();
inline bool media_loaded() { return media() != nullptr; }
// The game side of the room links and widgets: set by the files that own them.
using LinkUp = int (*)(uint8_t* self);
using LinkSend = void (*)(const uint8_t* data, size_t size);
using LinkName = int (*)(uint8_t id, char* out, size_t cap);
void set_link(int kind, LinkUp up, LinkSend send, LinkName name);
struct Widgets {
  int (*button)(const char* label) = nullptr;
  int (*slider)(const char* label, int* value, int lo, int hi, const char* format) = nullptr;
  int (*toggle)(const char* label, int* value) = nullptr;
  void* (*context)() = nullptr;
};
void set_widgets(const Widgets& w);
// The online layer for plugin API 2 (set by slippi_online.cpp; unset: -1, MU_DIRECT_REFUSED, nothing).
struct Online {
  int (*mode)() = nullptr;
  int (*connect)(const char* code) = nullptr;
  void (*cancel)() = nullptr;
};
void set_online(const Online& o);
// The controller for the plugin: the buttons each port holds (set by the window), and the track buttons it picked.
void set_pad_source(uint32_t (*buttons)(int port));
uint32_t pad_action(int action);   // MU_PAD_*: its PAD bits, 0 for none
// A message for the plugin from the room (any thread): nothing without a plugin.
void room_message(int kind, uint8_t from, const uint8_t* data, size_t size);
// Once a frame from the game thread: every plugin's tick (nothing without a plugin).
void tick();
// The plugins other than the media plugin, drawing over the game picture (the overlay's frame, settings closed).
void draw_overlays(float x0, float y0, float x1, float y1, uint32_t accent, void* heading_font);
// An online game's report (game thread) and its replay on disk (any thread), for the plugins that take them.
void game_ended(const MuGameResult& result);
void replay_saved(const char* path);
// The buttons the plugins withhold from the game now (withhold_buttons), 0 for none.
uint32_t withheld_buttons();
// The plugins' Online menu rows (online_row_add), in the order they were added; returns a number that changes
// whenever a row does. Nothing without a plugin.
struct OnlineRow { std::string label, hint; bool enabled = true; };
uint32_t online_rows(std::vector<OnlineRow>* out);
// Row `row` was chosen on the Online menu (game thread): its plugin's online_row_chosen. 0: no such row.
int online_row_chosen(int row);
// Tests: load the plugins under this folder (UTF-8) instead of <game dir>/Mods/Plugins (before the first use).
void set_plugins_dir_for_test(const char* dir);
}  // namespace mu_plugin
#endif
