/* Display-only shim for the optional Redesigned UI refresh (mu_redesigned_ui.h).
 *
 * Publishes read-only snapshots of live Melee menus, select screens, match HUD, and pause state
 * once per drawn frame (never during rollback resimulation), and answers lightweight draw-skip
 * predicates so vanilla 2D UI draws are omitted only when the player has enabled the matching
 * Redesigned UI layer. All game logic, physics, input timing, RNG, and online sync stay identical.
 *
 * All mutable state here is UI-only and explicitly excluded from rollback snapshots via
 * MU_EXCLUSIONS(redesigned_ui, ...).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mu_native.h"

#include <mu_ranked.h>
#include <mu_ranked_setup_model.h>
#include "mu_ranked_widgets.h"

#include <melee/gm/gm_1601.h>
#include <melee/gm/gm_1884.h>
#include <melee/gm/gm_unsplit.h>
#include <melee/gm/gmresult.h>
#include <melee/gm/gmscene.h>
#include <melee/gm/gmvs.h>
#include <melee/gm/types.h>
#include <melee/if/ifall.h>
#include <melee/if/ifmagnify.h>
#include <melee/if/ifstatus.h>
#include <melee/if/iftime.h>
#include <melee/if/types.h>
#include <melee/gm/gmmain_lib.h>
#include <melee/mn/mnmain.h>
#include <melee/mn/mnmainrule.h>
#include <melee/mn/mnname.h>
#include <melee/mn/types.h>
#include <melee/pl/player.h>
#include <melee/ft/types.h>
#include <melee/ft/forward.h>
#include <sysdolphin/baselib/controller.h>
#include <sysdolphin/baselib/gobj.h>
#include <sysdolphin/baselib/gobjplink.h>
#include <sysdolphin/baselib/jobj.h>
#if MU_SQUAD
#include <mu_squad.h>
#endif

typedef u8 uint8_t;
typedef s8 int8_t;
typedef u16 uint16_t;
typedef s16 int16_t;
typedef u32 uint32_t;
typedef s32 int32_t;
#define MU_RUI_NO_STDINT 1
#include "mu_redesigned_ui.h"

unsigned int mu_rui_flags_abi(void);
void mu_rui_snapshot_abi(const void* snapshot);
void mu_live3d_publish(MuRuiCssLive live[4], uint32_t* sim_us, uint32_t* draw_us);   /* shim/mu_live3d.c */
void mu_live3d_match_probe(int match_frame);                      /* shim/mu_live3d.c */
unsigned int mu_hud_scales_abi(void);

/* The snapshot crosses from this GCC-built DLL to the MSVC-built host as raw bytes. Pin its layout here
 * with the numbers MSVC gives for the same header (port/tests/redesigned_ui_test.cpp checks the append
 * order on that side), so a layout drift on either compiler fails the build instead of the screen. */
#define RUI_OFS(f) __builtin_offsetof(MuRedesignedUiSnapshot, f)
_Static_assert(sizeof(MuRedesignedUiSnapshot) == 5228, "snapshot size matches the host's");
_Static_assert(sizeof(MuRuiCssPort) == 156 && sizeof(MuRuiHudPlayer) == 64 && sizeof(MuRuiHudPlayerExt) == 24,
               "CSS and HUD blocks match the host's");
_Static_assert(sizeof(MuRuiCssLive) == 8 && sizeof(MuRuiCssDoorRects) == 80, "v5/v7 blocks match the host's");
_Static_assert(sizeof(MuRuiResults) == 232 && sizeof(MuRuiRankedSet) == 464, "v7 blocks match the host's");
_Static_assert(sizeof(MuRuiRules) == 20 && sizeof(MuRuiNameEntry) == 128, "v8 blocks match the host's");
_Static_assert(RUI_OFS(css_ports) == 1916 && RUI_OFS(hud_players) == 2608, "v1 offsets match the host's");
_Static_assert(RUI_OFS(match_frame) == 2864 && RUI_OFS(match_winner_port) == 2868, "v3 offsets match the host's");
_Static_assert(RUI_OFS(hud_ext) == 2872, "v4 hud_ext offset matches the host's");
_Static_assert(RUI_OFS(css_live) == 3264 && RUI_OFS(live3d_sim_us) == 3296 && RUI_OFS(live3d_draw_us) == 3300,
               "v5/v6 offsets match the host's");
_Static_assert(RUI_OFS(css_rects_valid) == 3304 && RUI_OFS(results) == 4184 && RUI_OFS(ranked_set) == 4416,
               "v7 offsets match the host's");
_Static_assert(RUI_OFS(rules) == 4880 && RUI_OFS(name_entry) == 4900 && RUI_OFS(results_l_presses) == 5028,
               "v8 offsets match the host's");
_Static_assert(RUI_OFS(css_type_menu_door) == 5032 && RUI_OFS(css_type_menu_rows) == 5036 &&
               RUI_OFS(css_type_name) == 5164, "player-type list offsets match the host's");
_Static_assert(RUI_OFS(title_intro_active) == 25 && RUI_OFS(title_pad_mask) == 26 && RUI_OFS(title_start_port) == 27 &&
                   RUI_OFS(menu_kind) == 28 && MU_RUI_SNAPSHOT_VERSION == 9u,
               "v9 title fields take the two reserved bytes and match the host's");
#undef RUI_OFS

extern struct GameSceneInfo* gm_804D6720;
extern MenuFlow mn_804A04F0;
extern Element_803F9628 ifStatus_803F9628[8];

int mu_nametag_position(int slot, float* x, float* y);
int mu_fighter_screen_position(int slot, float* x, float* y);
const char* mu_pro_tag_text(int slot);

/* Display-only scratch state, excluded from rollback snapshots. */
typedef struct MuRuiSavedBounds {
    float bound_l, bound_r, bound_u, bound_d;
} MuRuiSavedBounds;

typedef struct MuRuiState {
    uint32_t frame_counter;
    /* Title */
    uint32_t title_frame;
    uint8_t title_ready;
    uint8_t title_intro_active;
    int8_t title_start_port;   /* the port that pressed START on this title visit (-1: none) */
    /* Main menu */
    uint32_t menu_frame;
    uint8_t menu_kind;
    uint8_t menu_prev;
    uint8_t menu_selection;
    uint8_t menu_item_count;
    uint8_t menu_entering;
    uint8_t menu_online_page;
    uint8_t menu_online_sub;
    uint32_t menu_item_mask;
    /* CSS */
    uint32_t css_frame;
    uint8_t css_ready_to_fight;
    uint8_t css_is_teams;
    uint8_t css_match_type;
    uint8_t css_mode;
    uint8_t css_stocks;
    uint8_t css_time_minutes;
    uint8_t css_door_count;
    uint8_t css_is_mex;
    uint8_t css_fallback;
    uint8_t css_is_online;
    uint8_t css_online_mode;
    uint8_t css_ready_timer;
    uint8_t css_mode_kind;
    uint8_t css_hover_header;
    uint8_t css_1p_difficulty;
    uint8_t css_1p_stocks;
    uint32_t css_unlocked_mask;
    MuRuiCssPort css_ports[4];
    uint8_t css_rects_valid;
    uint8_t css_items_enabled;
    char css_build_tag[24];
    float css_icon_rect[26][4];
    float css_door_rect[4][4];
    MuRuiCssDoorRects css_door_zones[4];
    float css_header_rect[3][4];
    int css_type_menu_door1;   /* the player-type list's door + 1; 0 while closed (so a zeroed state is closed) */
    int css_type_menu_owner;
    int css_type_menu_choice;
    int css_type_menu_count;
    char css_type_menu_rows[8][16];
    char css_type_name[4][16];
    int css_bounds_saved;
    int css_bounds_applied;
    int bounds_log;   /* MELEE_TEST_RUI_BOUNDS_LOG=1 (tests; -1 not read yet) */
    int test_session;   /* MELEE_TEST_RUI_SESSION=1: a session from the process's first frame (-1 not read yet) */
    unsigned int test_session_at;   /* MELEE_TEST_LIVE3D_SESSION_AT=N: a session from select frame N (0 off) */
    int ignore_session;   /* MELEE_TEST_RUI_IGNORE_SESSION=1 (tests; -1 not read yet) */
    MuRuiSavedBounds css_vanilla_bounds[MU_RUI_CSS_SLOTS];
    /* SSS & Loading continuity */
    uint32_t sss_frame;
    uint8_t sss_is_mex;
    uint8_t sss_confirmed;
    uint8_t sss_loading;
    uint8_t sss_loading_sticky;
    uint8_t sss_hovered_index;
    uint8_t sss_hovered_stkind;
    uint8_t sss_frozen_stadium;
    uint8_t sss_strike_enabled;
    uint8_t sss_frozen_toggle_enabled;
    uint8_t sss_is_online;
    uint8_t sss_hover_valid;
    int8_t sss_picker_port;
    int16_t sss_pick_seconds_left;
    uint32_t sss_unlocked_mask;
    uint32_t sss_struck_mask;
    float sss_cursor_x;
    float sss_cursor_y;
    /* Match banner, pause & post-match continuity */
    uint8_t banner_kind;
    uint8_t banner_frames;
    uint8_t timer_hidden_live;  /* the timer's hidden state on the last unpaused frame */
    uint8_t pause_active;
    int8_t pause_slot;
    uint8_t pause_flags;
    uint8_t pause_cursor;
    uint8_t last_stage_kind;
    uint8_t last_match_mode;
    char last_hud_names[4][28];
    /* Results */
    uint32_t results_frame;
    /* Ranked set setup, rank reveal & VS splash */
    uint8_t ranked_setup_active;
    MuRuiRankedSet ranked_setup_snap;
    uint8_t rank_reveal_active;
    uint8_t rank_reveal_status;
    uint8_t rank_reveal_old_rank_id;
    uint8_t rank_reveal_new_rank_id;
    uint8_t rank_reveal_old_tier;
    uint8_t rank_reveal_new_tier;
    uint8_t rank_reveal_placed;
    uint8_t rank_reveal_matches;
    uint16_t rank_reveal_frame;
    uint16_t rank_reveal_duration;
    float rank_reveal_old_rating;
    float rank_reveal_new_rating;
    char rank_reveal_old_label[24];
    char rank_reveal_new_label[24];
    char rank_reveal_note[48];
    uint8_t vs_splash_active;
    MuRuiRankedSet vs_splash_snap;
    /* v8: L / R press edges on the results screen (the host's SUMMARY | ADVANCED tab) */
    uint32_t results_pad_prev[4];
    uint8_t results_l_presses;
    uint8_t results_r_presses;
} MuRuiState;

static MuRuiState g_rui = { .bounds_log = -1, .test_session = -1, .ignore_session = -1, .sss_picker_port = -1, .sss_pick_seconds_left = -1 };

MU_EXCLUSIONS(redesigned_ui, { &g_rui, sizeof(g_rui) })

static void rui_copy_ascii(char* out, unsigned int cap, const char* src)
{
    unsigned int n = 0;
    if (out == NULL || cap == 0) return;
    if (src == NULL) {
        out[0] = '\0';
        return;
    }
    while (src[n] != '\0' && n + 1 < cap) {
        out[n] = src[n];
        n++;
    }
    out[n] = '\0';
}

static uint32_t rui_flags_raw(void)
{
    return (uint32_t) mu_rui_flags_abi();
}

unsigned int mu_rui_flags(void)
{
    return (unsigned int) rui_flags_raw();
}

static int rui_is_supported_menu(int kind)
{
    switch (kind) {
    case MENU_KIND_MAIN:
    case MENU_KIND_1P:
    case MENU_KIND_VS:
    case MENU_KIND_TOY:
    case MENU_KIND_SETTINGS:
    case MENU_KIND_DATA:
    case MENU_KIND_REG:
    case MENU_KIND_8:
    case MENU_KIND_STADIUM:
    case MENU_KIND_SPECIAL:
        return 1;
    default:
        return 0;
    }
}

/* The path to this menu's parent (DIRECTION 6.3): never the menu's own name, which the eyebrow says,
 * and never the online service, which the tab says. */
static const char* rui_menu_breadcrumb(int kind)
{
    switch (kind) {
    case MENU_KIND_MAIN:     return "";
    case MENU_KIND_1P:
    case MENU_KIND_VS:
    case MENU_KIND_TOY:
    case MENU_KIND_SETTINGS:
    case MENU_KIND_DATA:     return "MAIN MENU";
    case MENU_KIND_REG:
    case MENU_KIND_STADIUM:
    case MENU_KIND_8:        return "MAIN MENU / 1-P MODE";
    case MENU_KIND_SPECIAL:  return "MAIN MENU / VS. MODE";
    default:                 return "";
    }
}

int mu_rui_hud_active(void)
{
    uint32_t f = rui_flags_raw();
    return !mu_triples_active() &&
           (f & (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_HUD)) == (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_HUD);
}

int mu_rui_pause_active(void)
{
    uint32_t f = rui_flags_raw();
    return !mu_triples_active() &&
           (f & (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_PAUSE)) == (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_PAUSE);
}

/* The Redesigned pause draws the vanilla Training menu's rows itself (gm_1884.c hides its own
 * menu while this holds). TM-CE replaces that menu with its own, so it is left alone then. */
int mu_rui_training_menu_owned(void)
{
    return mu_rui_pause_active() && !mu_tmce_active();
}

int mu_rui_title_active(void)
{
    uint32_t f = rui_flags_raw();
    return (f & (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_TITLE)) == (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_TITLE);
}

int mu_rui_menus_active(void)
{
    uint32_t f = rui_flags_raw();
    if ((f & (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_MENUS)) != (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_MENUS)) {
        return 0;
    }
    return !mu_slippi_rui_native_lobbies() && rui_is_supported_menu((int) mn_804A04F0.cur_menu);
}

/* Lockstep menus (docs/redesigned-ui/DIRECTION.md decision 14; reviews/live3d-LA.md X1): the select
 * screens' cursor thresholds, roster test and hit boxes follow mu_rui_css_active() and
 * mu_rui_sss_active(), which is simulation, while the flags are each seat's own display setting. So in
 * a console session, with a join pending or locked (a join boot included), and during a rollback
 * resimulation, both seats run the vanilla screens, whole: both functions return 0.
 *
 * Tests (live-3d.md 7, test switches): MELEE_TEST_RUI_SESSION=1 makes this true from the first frame of
 * the process, as a real session is on before the select's scene is entered (review M1: the seat
 * pair); MELEE_TEST_LIVE3D_SESSION_AT=N from the select's frame N, for a session that begins mid-visit
 * (shim/mu_live3d.c counts the frames and only reads this). */
int mu_console_active(void);
int mu_css_origin_host(int operation);
int mu_css_back_hold_frames(void);   /* shim/mu_squad_css.c, inside mncharsel.c */
const char* mu_test_getenv(const char* name);
unsigned int mu_live3d_select_frames(void);   /* shim/mu_live3d.c */
void mu_live3d_sss_frame(void);

static int rui_test_session(void)
{
    if (g_rui.test_session < 0) {
        const char* v = mu_test_getenv("MELEE_TEST_RUI_SESSION");
        g_rui.test_session = v != NULL && v[0] == '1';
        v = mu_test_getenv("MELEE_TEST_LIVE3D_SESSION_AT");
        g_rui.test_session_at = 0;
        for (; v != NULL && *v >= '0' && *v <= '9'; ++v) g_rui.test_session_at = g_rui.test_session_at * 10u + (unsigned) (*v - '0');
    }
    return g_rui.test_session || (g_rui.test_session_at != 0 && mu_live3d_select_frames() >= g_rui.test_session_at);
}

int mu_rui_session_vanilla(void)
{
    /* MELEE_TEST_RUI_IGNORE_SESSION=1 (tests only): this seat keeps its own select in a session, the
     * fault this rule fixes, so tools/console_pair.py can show that it catches it. */
    if (g_rui.ignore_session < 0) {
        const char* v = mu_test_getenv("MELEE_TEST_RUI_IGNORE_SESSION");
        g_rui.ignore_session = v != NULL && v[0] == '1';
    }
    if (g_rui.ignore_session) {
        return 0;
    }
    return mu_console_active() || mu_css_join_locked() || mu_css_origin_host(32) || mu_online_resim_active() ||
           rui_test_session();
}

/* The title ignores input for its first 20 frames (gmtitle.c). With the Redesigned UI title that is
 * 2 (title audit 6.4: motion never blocks input). The game reads pads edge-triggered (trigger bits),
 * so a START held from the movie skip cannot leak through. The flags are each seat's own display
 * setting while the lock is simulation, so a console session, a pending or locked join and a rollback
 * resimulation keep the vanilla 20 on every seat. */
int mu_rui_title_input_lock(int vanilla)
{
    if (!mu_rui_title_active() || mu_rui_session_vanilla()) {
        return vanilla;
    }
    return vanilla < 2 ? vanilla : 2;
}

int mu_rui_css_active(void)
{
    uint32_t f = rui_flags_raw();
    if ((f & (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_CSS)) != (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_CSS)) {
        return 0;
    }
    if (mu_rui_session_vanilla()) {
        return 0;
    }
    if (g_rui.css_is_mex || g_rui.css_fallback) {
        return 0;
    }
    /* Specialized custom-GX overlays (Friends Arena Panel FIFO 0xF8, Squad Strike 4-slot picker,
     * and Ranked post-set reveal when the host has not enabled MU_RUI_FLAG_RANK_REVEAL) stay vanilla. */
    if (mu_lobby_css() || (mu_ranked_rank_animating() && !(f & MU_RUI_FLAG_RANK_REVEAL))) {
        return 0;
    }
#if MU_SQUAD
    if (gmSquad_OnlineChosen() || gmSquad_LobbyChosen() || gmSquad_Any()) {
        return 0;
    }
#endif
    return 1;
}

int mu_rui_sss_active(void)
{
    uint32_t f = rui_flags_raw();
    if ((f & (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_SSS)) != (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_SSS)) {
        return 0;
    }
    if (g_rui.sss_is_mex || mu_rui_session_vanilla()) {
        return 0;
    }
    return 1;
}

int mu_rui_results_active(void)
{
    uint32_t f = rui_flags_raw();
    if ((f & (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_RESULTS)) != (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_RESULTS)) {
        return 0;
    }
    return !mu_online_resim_active();
}

int mu_rui_ranked_setup_active(void)
{
    uint32_t f = rui_flags_raw();
    if ((f & (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_RANKED_SETUP)) !=
        (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_RANKED_SETUP)) {
        return 0;
    }
    return !mu_online_resim_active();
}

int mu_rui_rank_reveal_active(void)
{
    uint32_t f = rui_flags_raw();
    if ((f & (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_RANK_REVEAL)) !=
        (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_RANK_REVEAL)) {
        return 0;
    }
    return !mu_online_resim_active();
}

int mu_rui_vs_splash_active(void)
{
    uint32_t f = rui_flags_raw();
    if ((f & (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_VS_SPLASH)) !=
        (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_VS_SPLASH)) {
        return 0;
    }
    return !mu_online_resim_active();
}

void mu_rui_note_title(int ready, int intro_active)
{
    if (g_rui.title_frame == 0) {
        g_rui.title_start_port = -1;   /* a new title visit */
    }
    g_rui.title_frame = g_rui.frame_counter + 1;
    g_rui.title_ready = (uint8_t) (ready ? 1 : 0);
    g_rui.title_intro_active = (uint8_t) (intro_active ? 1 : 0);
}

void mu_rui_note_menu(int menu_kind, int prev_menu, int selection, int item_count, int entering,
                      unsigned int item_mask, int online_page, int online_sub)
{
    g_rui.menu_frame = g_rui.frame_counter + 1;
    g_rui.menu_kind = (uint8_t) menu_kind;
    g_rui.menu_prev = (uint8_t) prev_menu;
    g_rui.menu_selection = (uint8_t) selection;
    g_rui.menu_item_count = (uint8_t) item_count;
    g_rui.menu_entering = (uint8_t) (entering ? 1 : 0);
    g_rui.menu_item_mask = (uint32_t) item_mask;
    g_rui.menu_online_page = (uint8_t) online_page;
    g_rui.menu_online_sub = (uint8_t) online_sub;
}

void mu_rui_note_css_header(int ready_to_fight, int ready_timer, int is_teams, int match_type,
                            int mode, int stocks, int time_minutes, int door_count,
                            int is_mex, int css_fallback, int is_online, int online_mode,
                            int mode_kind, int hover_header, int p1_difficulty, int p1_stocks,
                            unsigned int unlocked_mask)
{
    g_rui.css_frame = g_rui.frame_counter + 1;
    g_rui.css_ready_to_fight = (uint8_t) (ready_to_fight ? 1 : 0);
    g_rui.css_ready_timer = (uint8_t) (ready_timer > 255 ? 255 : (ready_timer < 0 ? 0 : ready_timer));
    g_rui.css_is_teams = (uint8_t) (is_teams ? 1 : 0);
    g_rui.css_match_type = (uint8_t) match_type;
    g_rui.css_mode = (uint8_t) mode;
    g_rui.css_stocks = (uint8_t) stocks;
    g_rui.css_time_minutes = (uint8_t) time_minutes;
    g_rui.css_door_count = (uint8_t) door_count;
    g_rui.css_is_mex = (uint8_t) (is_mex ? 1 : 0);
    g_rui.css_fallback = (uint8_t) (css_fallback ? 1 : 0);
    g_rui.css_is_online = (uint8_t) (is_online ? 1 : 0);
    g_rui.css_online_mode = (uint8_t) online_mode;
    g_rui.css_mode_kind = (uint8_t) mode_kind;
    g_rui.css_hover_header = (uint8_t) hover_header;
    g_rui.css_1p_difficulty = (uint8_t) p1_difficulty;
    g_rui.css_1p_stocks = (uint8_t) p1_stocks;
    g_rui.css_unlocked_mask = (uint32_t) unlocked_mask;
}

static void rui_decode_sjis_name(char* out, unsigned int cap, const char* src)
{
    unsigned int n = 0;
    const unsigned char* s = (const unsigned char*) src;
    if (out == NULL || cap == 0) return;
    out[0] = '\0';
    if (s == NULL) return;
    while (*s && n + 1 < cap) {
        unsigned c = *s++;
        if (c == 0x82 && *s >= 0x4F && *s <= 0x58) {
            c = '0' + (*s++ - 0x4F);
        } else if (c == 0x82 && *s >= 0x60 && *s <= 0x79) {
            c = 'A' + (*s++ - 0x60);
        } else if (c == 0x82 && *s >= 0x81 && *s <= 0x9A) {
            c = 'a' + (*s++ - 0x81);
        } else if (c == 0x81) {
            unsigned ascii = 0;
            switch (*s) {
            case 0x40: ascii = ' '; break;
            case 0x43: ascii = ','; break;
            case 0x44: ascii = '.'; break;
            case 0x46: ascii = ':'; break;
            case 0x47: ascii = ';'; break;
            case 0x48: ascii = '?'; break;
            case 0x49: ascii = '!'; break;
            case 0x51: ascii = '_'; break;
            case 0x5B: ascii = '-'; break;
            case 0x5E: ascii = '/'; break;
            case 0x60: ascii = '~'; break;
            case 0x62: ascii = '|'; break;
            case 0x66: ascii = '\''; break;
            case 0x68: ascii = '"'; break;
            case 0x69: ascii = '('; break;
            case 0x6A: ascii = ')'; break;
            case 0x6D: ascii = '['; break;
            case 0x6E: ascii = ']'; break;
            case 0x6F: ascii = '{'; break;
            case 0x70: ascii = '}'; break;
            case 0x7B: ascii = '+'; break;
            case 0x7C: ascii = '-'; break;
            case 0x7D: ascii = '-'; break;
            case 0x81: ascii = '='; break;
            case 0x83: ascii = '<'; break;
            case 0x84: ascii = '>'; break;
            case 0x90: ascii = '$'; break;
            case 0x93: ascii = '%'; break;
            case 0x94: ascii = '#'; break;
            case 0x95: ascii = '&'; break;
            case 0x96: ascii = '*'; break;
            case 0x97: ascii = '@'; break;
            default: break;
            }
            if (ascii) {
                c = ascii;
                ++s;
            } else {
                if (*s) ++s;
                continue;
            }
        } else if ((c >= 0x81 && c <= 0x9F) || (c >= 0xE0 && c <= 0xEF)) {
            if (*s) ++s;
            continue;
        }
        if (c >= 0x20 && c < 0x7F) {
            out[n++] = (char) c;
        }
    }
    out[n] = '\0';
}

void mu_rui_note_css_port(int port, int kind, int sel_icon, int char_kind, int costume,
                          int costume_count, int team, int cpu_level, int cpu_slider_open,
                          int handicap_active, int handicap_level, int locked, int holding_puck,
                          float hand_x, float hand_y, float puck_x, float puck_y,
                          const char* nametag)
{
    MuRuiCssPort* p;
    if (port < 0 || port >= 4) return;
    p = &g_rui.css_ports[port];
    p->kind = (uint8_t) kind;
    p->sel_icon = (uint8_t) (sel_icon < 0 ? 0xFF : sel_icon);
    p->char_kind = (uint8_t) (char_kind < 0 ? 0xFF : char_kind);
    p->costume = (uint8_t) costume;
    p->costume_count = (uint8_t) (costume_count > 0 ? costume_count : 0);
    p->team = (uint8_t) team;
    p->cpu_level = (uint8_t) cpu_level;
    p->cpu_slider_open = (uint8_t) (cpu_slider_open ? 1 : 0);
    p->handicap_active = (uint8_t) (handicap_active ? 1 : 0);
    p->handicap_level = (uint8_t) handicap_level;
    p->locked = (uint8_t) (locked ? 1 : 0);
    p->holding_puck = (uint8_t) (holding_puck ? 1 : 0);
    p->hand_x = hand_x;
    p->hand_y = hand_y;
    p->puck_x = puck_x;
    p->puck_y = puck_y;
    rui_decode_sjis_name(p->nametag, sizeof(p->nametag), nametag);
}

/* The VS player-type list (include/mu_vs_cpu_picker.inc). door < 0 closes it. */
void mu_rui_note_css_type_menu(int door, int owner, int choice, int count, const char* const* rows)
{
    int i;
    if (door < 0 || door >= 4) {
        g_rui.css_type_menu_door1 = 0;
        return;
    }
    if (count < 0) count = 0;
    if (count > 8) count = 8;
    g_rui.css_type_menu_door1 = door + 1;
    g_rui.css_type_menu_owner = owner;
    g_rui.css_type_menu_choice = choice < 0 ? 0 : (choice >= count ? (count > 0 ? count - 1 : 0) : choice);
    g_rui.css_type_menu_count = count;
    for (i = 0; i < 8; ++i)
        rui_copy_ascii(g_rui.css_type_menu_rows[i], 16, (rows != NULL && i < count) ? rows[i] : NULL);
}

/* The pro a CPU door plays as (a name from the player-type list), NULL or "" for none. */
void mu_rui_note_css_type_name(int door, const char* name)
{
    if (door < 0 || door >= 4) return;
    rui_copy_ascii(g_rui.css_type_name[door], 16, name);
}

void mu_rui_note_css_tag_dropdown(int port, int open, int sel, int count, int scroll,
                                  const char* const entries[8])
{
    MuRuiCssPort* p;
    int i;
    if (port < 0 || port >= 4) return;
    p = &g_rui.css_ports[port];
    p->tag_dropdown_open = (uint8_t) (open ? 1 : 0);
    p->tag_dropdown_sel = (uint8_t) (sel < 0 ? 0 : (sel > 7 ? 7 : sel));
    p->tag_dropdown_count = (uint8_t) (count < 0 ? 0 : (count > 8 ? 8 : count));
    p->tag_dropdown_scroll = (uint8_t) (scroll < 0 ? 0 : (scroll > 255 ? 255 : scroll));
    for (i = 0; i < 8; ++i) {
        if (open && i < p->tag_dropdown_count && entries != NULL && entries[i] != NULL) {
            rui_decode_sjis_name(p->tag_dropdown_entries[i], sizeof(p->tag_dropdown_entries[i]), entries[i]);
        } else {
            p->tag_dropdown_entries[i][0] = '\0';
        }
    }
}

/* ---- CSS Coordinate Helpers (shared 1:1 with port/runtime/abi/mu_redesigned_ui.h) ---- */

int mu_rui_css_in_roster(float hand_y)
{
    return mu_rui_css_in_roster_zone(hand_y + MU_RUI_CSS_HAND_TO_TIP_Y);
}

int mu_rui_css_header_hit(float hand_x, float hand_y)
{
    return mu_rui_css_hit_header(hand_x + MU_RUI_CSS_HAND_TO_TIP_X,
                                 hand_y + MU_RUI_CSS_HAND_TO_TIP_Y);
}

int mu_rui_css_header_rules_half(float hand_x, float hand_y)
{
    const float tip_wx = hand_x + MU_RUI_CSS_HAND_TO_TIP_X;
    const float tip_wy = hand_y + MU_RUI_CSS_HAND_TO_TIP_Y;
    const float nx = mu_rui_css_world_to_nx(tip_wx);
    const float mid = 0.5f * (MU_RUI_CSS_HDR_RULES_NX0 + MU_RUI_CSS_HDR_RULES_NX1);
    if (mu_rui_css_hit_header(tip_wx, tip_wy) != MU_RUI_CSS_HDR_RULES) return 0;
    return nx < mid ? 1 : 2;
}

int mu_rui_css_door_hit(float hand_x, float hand_y, int door, int door_count)
{
    const float nx = mu_rui_css_world_to_nx(hand_x + MU_RUI_CSS_HAND_TO_TIP_X);
    const float ny = mu_rui_css_world_to_ny(hand_y + MU_RUI_CSS_HAND_TO_TIP_Y);
    float x0 = 0.0f, tog_x1 = 0.0f, tag_x1 = 0.0f, x1 = 0.0f;
    if (ny < MU_RUI_CSS_NAMEPLATE_NY0 || ny > MU_RUI_CSS_NAMEPLATE_NY1) return 0;
    mu_rui_css_door_subzones(door, door_count, &x0, &tog_x1, &tag_x1, &x1);
    if (nx < x0 || nx > x1) return 0;
    if (nx < tog_x1) return 1;
    if (nx < tag_x1) return 2;
    return 3;
}

int mu_rui_css_slider_level(float hand_x, int door, int door_count)
{
    float x0 = 0.0f, tog_x1 = 0.0f, tag_x1 = 0.0f, x1 = 0.0f;
    float nx = mu_rui_css_world_to_nx(hand_x + MU_RUI_CSS_HAND_TO_TIP_X);
    float span, t;
    int lvl;
    mu_rui_css_door_subzones(door, door_count, &x0, &tog_x1, &tag_x1, &x1);
    span = tag_x1 - tog_x1;
    if (span <= 0.0001f) return 1;
    t = (nx - tog_x1) / span;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    lvl = 1 + (int) (t * 8.0f + 0.5f);
    if (lvl < 1) lvl = 1;
    if (lvl > 9) lvl = 9;
    return lvl;
}

float mu_rui_css_slider_clamp_x(float hand_x, int door, int door_count)
{
    float x0 = 0.0f, tog_x1 = 0.0f, tag_x1 = 0.0f, x1 = 0.0f;
    float min_hx, max_hx;
    mu_rui_css_door_subzones(door, door_count, &x0, &tog_x1, &tag_x1, &x1);
    min_hx = mu_rui_css_nx_to_world(tog_x1) - MU_RUI_CSS_HAND_TO_TIP_X;
    max_hx = mu_rui_css_nx_to_world(tag_x1) - MU_RUI_CSS_HAND_TO_TIP_X;
    if (hand_x < min_hx) return min_hx;
    if (hand_x > max_hx) return max_hx;
    return hand_x;
}

float mu_rui_css_door_center_hand_x(int door, int door_count)
{
    float x0 = 0.0f, x1 = 0.0f;
    mu_rui_css_door_nx(door, door_count, &x0, &x1);
    return mu_rui_css_nx_to_world(0.5f * (x0 + x1)) - MU_RUI_CSS_HAND_TO_TIP_X;
}

float mu_rui_css_nameplate_hand_y(void)
{
    const float mid_ny = 0.5f * (MU_RUI_CSS_NAMEPLATE_NY0 + MU_RUI_CSS_NAMEPLATE_NY1);
    return mu_rui_css_ny_to_world(mid_ny) - MU_RUI_CSS_HAND_TO_TIP_Y;
}

/* Tests (MELEE_TEST_RUI_BOUNDS_LOG=1): one line whenever the select's hit boxes change, with a hash of
 * all 26, so a run can show they are the vanilla table while a session is active (review X1). */
static void rui_bounds_log(const char* what, const CSSIcon* icons)
{
    unsigned int h = 2166136261u;
    int i;
    if (g_rui.bounds_log < 0) {
        const char* v = mu_test_getenv("MELEE_TEST_RUI_BOUNDS_LOG");
        g_rui.bounds_log = v != NULL && v[0] == '1';
    }
    if (!g_rui.bounds_log) return;
    for (i = 0; i < MU_RUI_CSS_SLOTS; ++i) {
        const float v[4] = { icons[i].bound_l, icons[i].bound_r, icons[i].bound_u, icons[i].bound_d };
        const unsigned char* b = (const unsigned char*) v;
        unsigned int k;
        for (k = 0; k < sizeof v; ++k) h = (h ^ b[k]) * 16777619u;
    }
    OSReport("rui: css bounds %s hash=%08X\n", what, h);
}

/* Read-only vanilla CSS bounds recorder (Phase A / Decision 1): the draft 2x13 grid is retired.
 * Melee's CSSIcon hit boxes are NEVER mutated, so Redesigned CSS is 100% lockstep-safe. */
void mu_rui_sync_css_bounds(void* icons_void, int count, int is_mex)
{
    const CSSIcon* icons = (const CSSIcon*) icons_void;
    int i;
    (void) is_mex;

    if (icons == NULL || count < MU_RUI_CSS_SLOTS) return;

    if (!g_rui.css_bounds_saved) {
        for (i = 0; i < MU_RUI_CSS_SLOTS; ++i) {
            g_rui.css_vanilla_bounds[i].bound_l = icons[i].bound_l;
            g_rui.css_vanilla_bounds[i].bound_r = icons[i].bound_r;
            g_rui.css_vanilla_bounds[i].bound_u = icons[i].bound_u;
            g_rui.css_vanilla_bounds[i].bound_d = icons[i].bound_d;
        }
        g_rui.css_bounds_saved = 1;
        rui_bounds_log("vanilla-saved", icons);
    }
    g_rui.css_bounds_applied = 0;
}

void mu_rui_note_css_rules(int items_enabled, const char* build_tag)
{
    g_rui.css_items_enabled = (uint8_t) (items_enabled ? 1 : 0);
    rui_copy_ascii(g_rui.css_build_tag, sizeof(g_rui.css_build_tag), build_tag);
}

void mu_rui_note_css_port_meta(int port, int hover_icon, int is_local, int connected)
{
    MuRuiCssPort* p;
    if (port < 0 || port >= 4) return;
    p = &g_rui.css_ports[port];
    p->hover_icon = (uint8_t) (hover_icon >= 0 && hover_icon < MU_RUI_CSS_SLOTS ? hover_icon : 0xFF);
    p->is_local = (uint8_t) (is_local ? 1 : 0);
    p->connected = (uint8_t) (connected ? 1 : 0);
}

void mu_rui_note_css_rects(const float icon_rects[26][4], const float door_rects[4][4],
                           const float toggle_rects[4][4], const float team_rects[4][4],
                           const float tag_rects[4][4], const float slider_rects[4][4],
                           const float header_rects[3][4])
{
    int i;
    if (icon_rects != NULL) {
        __builtin_memcpy(g_rui.css_icon_rect, icon_rects, sizeof(g_rui.css_icon_rect));
    }
    if (door_rects != NULL) {
        __builtin_memcpy(g_rui.css_door_rect, door_rects, sizeof(g_rui.css_door_rect));
    }
    for (i = 0; i < 4; ++i) {
        if (door_rects != NULL) __builtin_memcpy(g_rui.css_door_zones[i].door, door_rects[i], 4 * sizeof(float));
        if (toggle_rects != NULL) __builtin_memcpy(g_rui.css_door_zones[i].toggle, toggle_rects[i], 4 * sizeof(float));
        if (team_rects != NULL) __builtin_memcpy(g_rui.css_door_zones[i].team, team_rects[i], 4 * sizeof(float));
        if (tag_rects != NULL) __builtin_memcpy(g_rui.css_door_zones[i].tag, tag_rects[i], 4 * sizeof(float));
        if (slider_rects != NULL) __builtin_memcpy(g_rui.css_door_zones[i].slider, slider_rects[i], 4 * sizeof(float));
    }
    if (header_rects != NULL) {
        __builtin_memcpy(g_rui.css_header_rect, header_rects, sizeof(g_rui.css_header_rect));
    }
    g_rui.css_rects_valid = 1;
}

void mu_rui_note_sss(int is_mex, int confirmed, int loading, int hovered_index, int hovered_stkind,
                     int frozen_stadium, int strike_enabled, int frozen_toggle_enabled,
                     int is_online, int hover_valid, unsigned int unlocked_mask,
                     unsigned int struck_mask, float cursor_x, float cursor_y)
{
    g_rui.sss_frame = g_rui.frame_counter + 1;
    g_rui.sss_is_mex = (uint8_t) (is_mex ? 1 : 0);
    g_rui.sss_confirmed = (uint8_t) (confirmed ? 1 : 0);
    g_rui.sss_loading = (uint8_t) (loading ? 1 : 0);
    if (loading) g_rui.sss_loading_sticky = 1;
    g_rui.sss_hovered_index = (uint8_t) hovered_index;
    g_rui.sss_hovered_stkind = (uint8_t) hovered_stkind;
    if (hovered_stkind > 0) g_rui.last_stage_kind = (uint8_t) hovered_stkind;
    g_rui.sss_frozen_stadium = (uint8_t) (frozen_stadium ? 1 : 0);
    g_rui.sss_strike_enabled = (uint8_t) (strike_enabled ? 1 : 0);
    g_rui.sss_frozen_toggle_enabled = (uint8_t) (frozen_toggle_enabled ? 1 : 0);
    g_rui.sss_is_online = (uint8_t) (is_online ? 1 : 0);
    g_rui.sss_hover_valid = (uint8_t) (hover_valid ? 1 : 0);
    g_rui.sss_unlocked_mask = (uint32_t) unlocked_mask;
    g_rui.sss_struck_mask = (uint32_t) struck_mask;
    g_rui.sss_cursor_x = cursor_x;
    g_rui.sss_cursor_y = cursor_y;
    mu_live3d_sss_frame();   /* tests: heap 0's line (MELEE_TEST_LIVE3D_LOG=2 or 3) */
}

void mu_rui_note_sss_meta(int picker_port, int pick_seconds_left)
{
    g_rui.sss_picker_port = (int8_t) (picker_port >= 0 && picker_port < 4 ? picker_port : -1);
    g_rui.sss_pick_seconds_left = (int16_t) (pick_seconds_left >= 0 ? pick_seconds_left : -1);
}

void mu_rui_note_results_scene(void)
{
    g_rui.results_frame = g_rui.frame_counter + 1;
}

static int rui_stage_pool_index(const uint8_t kinds[6], int count, unsigned int stage_id)
{
    int i;
    for (i = 0; i < count; ++i) {
        if ((unsigned int) kinds[i] == stage_id) return i;
    }
    return -1;
}

void mu_rui_note_ranked_setup(const void* model_void, const void* view_void,
                              const char* const names[2], const char* const codes[2],
                              const unsigned char rank_tier[2], const unsigned char rank_div[2],
                              const unsigned char rank_id[2], const float rating[2],
                              const char* const rank_labels[2])
{
    const MuRankedSetupModel* m = (const MuRankedSetupModel*) model_void;
    const MuRankedSetupView* v = (const MuRankedSetupView*) view_void;
    const MuRankedSetupStep* step;
    MuRuiRankedSet* rs = &g_rui.ranked_setup_snap;
    const MuYgU16* pool;
    int i, p;

    if (m == NULL) {
        g_rui.ranked_setup_active = 0;
        return;
    }

    __builtin_memset(rs, 0, sizeof(*rs));
    rs->valid = 1;
    rs->game_num = m->set != NULL ? (uint8_t) m->set->cur_game : 1;
    rs->best_of = m->set != NULL ? (uint8_t) m->set->max_games : 3;
    rs->local_port = (uint8_t) (m->local_player & 1u);
    rs->whose_turn = 0xFF;
    rs->action = MU_RUI_RANKED_ACT_WAIT;
    rs->stage_cursor = 0xFF;
    rs->picked_stage_kind = (m->status == MU_SETUP_COMPLETE && m->result.stage <= 255u)
                                ? (uint8_t) m->result.stage : 0xFF;
    rs->frozen_stadium = (uint8_t) (mu_online_frozen_stadium() ? 1 : 0);
    rs->player_count = 2;
    rs->seconds_left = -1;
    if (m->set != NULL) {
        rs->score[0] = (uint8_t) m->set->score[0];
        rs->score[1] = (uint8_t) m->set->score[1];
    }

    /* Stage pool: 5 starters on Game 1, 6 counterpicks on Game 2+. */
    rs->stage_count = (uint8_t) (rs->game_num <= 1 ? 5 : 6);
    pool = (rs->stage_count == 5) ? m->policy.starters : m->policy.counterpicks;
    for (i = 0; i < (int) rs->stage_count; ++i) {
        rs->stage_kinds[i] = (uint8_t) (pool[i] & 0xFFu);
    }

    /* Combined struck mask from model->removed[]. */
    for (i = 0; i < (int) m->removed_count && i < 5; ++i) {
        int idx = rui_stage_pool_index(rs->stage_kinds, (int) rs->stage_count, m->removed[i]);
        if (idx >= 0) rs->struck_all_mask |= (uint8_t) (1u << idx);
    }

    /* Per-player struck attribution from completed setup steps in view->history[]. */
    if (v != NULL) {
        for (i = 0; i < (int) m->step_count && i < 5; ++i) {
            if (v->history_valid[i] && m->steps[i].type == MU_SETUP_STRIKE) {
                int owner = (int) (m->steps[i].player & 1u);
                int k;
                for (k = 0; k < (int) v->history[i].count && k < 2; ++k) {
                    int idx = rui_stage_pool_index(rs->stage_kinds, (int) rs->stage_count,
                                                   v->history[i].stages[k]);
                    if (idx >= 0) rs->struck_mask[owner] |= (uint8_t) (1u << idx);
                }
            }
        }
        /* Local player's tentative unsubmitted strike draft. */
        if (v->step == m->step) {
            int k;
            for (k = 0; k < (int) v->draft.count && k < 2; ++k) {
                int idx = rui_stage_pool_index(rs->stage_kinds, (int) rs->stage_count, v->draft.stages[k]);
                if (idx >= 0) rs->draft_mask |= (uint8_t) (1u << idx);
            }
            if (v->cursor >= 0 && v->cursor < (int) rs->stage_count) {
                rs->stage_cursor = (uint8_t) v->cursor;
            }
        }
    }

    /* Last-win DSR mask for Game 2+. */
    if (m->set != NULL && m->set->cur_game > 1 && m->policy.dsr) {
        unsigned int loser = (unsigned int) (!m->set->prev_winner);
        if (m->set->score[loser] != 0) {
            int idx = rui_stage_pool_index(rs->stage_kinds, (int) rs->stage_count,
                                           m->set->last_stage_win[loser]);
            if (idx >= 0) rs->dsr_mask |= (uint8_t) (1u << idx);
        }
    }

    /* Active step action, actor, remaining strikes & timer. */
    step = mu_ranked_setup_current(m);
    if (m->status == MU_SETUP_DISCONNECTED) {
        rs->action = MU_RUI_RANKED_ACT_DISCONNECT;
    } else if (step != NULL) {
        int rem_sec = (int) step->seconds - (int) (m->frames / 60u);
        if (rem_sec < 0) rem_sec = 0;
        rs->whose_turn = (uint8_t) (step->player & 1u);
        rs->seconds_left = (int16_t) rem_sec;
        switch (step->type) {
        case MU_SETUP_STRIKE: {
            int drafted = (v != NULL && v->step == m->step && step->player == m->local_player)
                              ? (int) v->draft.count : 0;
            int left = (int) step->count - drafted;
            rs->action = MU_RUI_RANKED_ACT_STRIKE;
            rs->strikes_left = (uint8_t) (left > 0 ? left : 0);
            break;
        }
        case MU_SETUP_STAGE:
            rs->action = MU_RUI_RANKED_ACT_PICK_STAGE;
            break;
        case MU_SETUP_CHARACTER:
            rs->action = MU_RUI_RANKED_ACT_PICK_CHAR;
            break;
        case MU_SETUP_COLOR:
            rs->action = MU_RUI_RANKED_ACT_PICK_COLOR;
            break;
        default:
            rs->action = MU_RUI_RANKED_ACT_WAIT;
            break;
        }
    }

    /* Both players' identity, current fighters/costumes, and ranks. */
    for (p = 0; p < 2; ++p) {
        MuRuiRankedPlayer* rp = &rs->players[p];
        rp->present = 1;
        rp->port = (uint8_t) p;
        rp->char_kind = (uint8_t) m->result.fighters[p].character;
        rp->costume = (uint8_t) m->result.fighters[p].color;
        rp->team = -1;
        rp->rank_tier = rank_tier != NULL ? rank_tier[p] : 0;
        rp->rank_div = rank_div != NULL ? rank_div[p] : 0;
        rp->rank_id = rank_id != NULL ? rank_id[p] : 0;
        rp->rating = rating != NULL ? rating[p] : __builtin_nanf("");
        if (names != NULL && names[p] != NULL) {
            rui_decode_sjis_name(rp->name, sizeof(rp->name), names[p]);
        }
        if (codes != NULL && codes[p] != NULL) {
            rui_decode_sjis_name(rp->code, sizeof(rp->code), codes[p]);
        }
        if (rank_labels != NULL && rank_labels[p] != NULL) {
            rui_copy_ascii(rp->rank_label, sizeof(rp->rank_label), rank_labels[p]);
        }
    }
    g_rui.ranked_setup_active = 1;
}

void mu_rui_clear_ranked_setup(void)
{
    g_rui.ranked_setup_active = 0;
}

void mu_rui_note_rank_reveal(int active, int status, int old_rank_id, int new_rank_id,
                             int old_tier, int new_tier, int placed, int matches,
                             int frame, int duration, float old_rating, float new_rating,
                             const char* old_label, const char* new_label, const char* note)
{
    g_rui.rank_reveal_active = (uint8_t) (active ? 1 : 0);
    g_rui.rank_reveal_status = (uint8_t) status;
    g_rui.rank_reveal_old_rank_id = (uint8_t) old_rank_id;
    g_rui.rank_reveal_new_rank_id = (uint8_t) new_rank_id;
    g_rui.rank_reveal_old_tier = (uint8_t) old_tier;
    g_rui.rank_reveal_new_tier = (uint8_t) new_tier;
    g_rui.rank_reveal_placed = (uint8_t) (placed ? 1 : 0);
    g_rui.rank_reveal_matches = (uint8_t) (matches > 255 ? 255 : (matches < 0 ? 0 : matches));
    g_rui.rank_reveal_frame = (uint16_t) (frame > 65535 ? 65535 : (frame < 0 ? 0 : frame));
    g_rui.rank_reveal_duration = (uint16_t) (duration > 65535 ? 65535 : (duration < 0 ? 0 : duration));
    g_rui.rank_reveal_old_rating = old_rating;
    g_rui.rank_reveal_new_rating = new_rating;
    rui_copy_ascii(g_rui.rank_reveal_old_label, sizeof(g_rui.rank_reveal_old_label), old_label);
    rui_copy_ascii(g_rui.rank_reveal_new_label, sizeof(g_rui.rank_reveal_new_label), new_label);
    rui_copy_ascii(g_rui.rank_reveal_note, sizeof(g_rui.rank_reveal_note), note);
}

void mu_rui_note_vs_splash(int is_teams, int local_port, int stage_kind, int frozen_stadium,
                           int game_num, int best_of, int score0, int score1,
                           const int present[4], const int char_kinds[4], const int costumes[4],
                           const int teams[4], const char* const names[4],
                           const char* const codes[4])
{
    MuRuiRankedSet* rs = &g_rui.vs_splash_snap;
    int i, count = 0;

    __builtin_memset(rs, 0, sizeof(*rs));
    rs->valid = 1;
    rs->is_teams = (uint8_t) (is_teams ? 1 : 0);
    rs->local_port = (uint8_t) (local_port >= 0 && local_port < 4 ? local_port : 0);
    rs->whose_turn = 0xFF;
    rs->stage_cursor = 0xFF;
    rs->picked_stage_kind = (uint8_t) (stage_kind >= 0 && stage_kind <= 255 ? stage_kind : 0xFF);
    rs->frozen_stadium = (uint8_t) (frozen_stadium ? 1 : 0);
    rs->game_num = (uint8_t) (game_num > 0 ? game_num : 0);
    rs->best_of = (uint8_t) (best_of > 0 ? best_of : 0);
    rs->score[0] = (uint8_t) (score0 > 0 ? score0 : 0);
    rs->score[1] = (uint8_t) (score1 > 0 ? score1 : 0);
    rs->seconds_left = -1;
    rs->reveal_old_rating = rs->reveal_new_rating = __builtin_nanf("");

    for (i = 0; i < 4; ++i) {
        MuRuiRankedPlayer* rp = &rs->players[i];
        rp->port = (uint8_t) i;
        rp->char_kind = 0xFF;
        rp->team = -1;
        rp->rating = __builtin_nanf("");
        if (present != NULL && present[i]) {
            rp->present = 1;
            rp->char_kind = (uint8_t) (char_kinds != NULL && char_kinds[i] >= 0 ? char_kinds[i] : 0xFF);
            rp->costume = (uint8_t) (costumes != NULL && costumes[i] >= 0 ? costumes[i] : 0);
            rp->team = (int8_t) (is_teams && teams != NULL ? teams[i] : -1);
            if (names != NULL && names[i] != NULL) {
                rui_decode_sjis_name(rp->name, sizeof(rp->name), names[i]);
            }
            if (codes != NULL && codes[i] != NULL) {
                rui_decode_sjis_name(rp->code, sizeof(rp->code), codes[i]);
            }
            count++;
        }
    }
    rs->player_count = (uint8_t) count;
    g_rui.vs_splash_active = 1;
}

void mu_rui_clear_vs_splash(void)
{
    g_rui.vs_splash_active = 0;
}

/* Maps Melee's SSS cursor coordinates (-27..+27, -19..+19) directly onto the Redesigned SSS
 * lower-third normalized rectangles (1:1 with menus.inl). Returns 1 and writes *out_icon (0..29)
 * on hit; returns 0 on empty space so mnstagesel.c clears sss_hover_valid cleanly. */
int mu_rui_sss_hit_test(float cx, float cy, unsigned int unlocked_mask, int* out_icon)
{
    float nx, ny, x0, y0, x1, y1;
    int slot;

    if (!mu_rui_sss_active() || out_icon == NULL) return 0;

    nx = mu_rui_sss_world_to_nx(cx);
    ny = mu_rui_sss_world_to_ny(cy);

    /* Primary competitive strip: 7 cards (RANDOM | 5 NEUTRAL | COUNTERPICK) */
    if (ny >= MU_RUI_SSS_PRI_NY0 && ny <= MU_RUI_SSS_PRI_NY1) {
        for (slot = 0; slot < MU_RUI_SSS_PRIMARY_COUNT; ++slot) {
            mu_rui_sss_primary_rect_norm(slot, &x0, &y0, &x1, &y1);
            if (nx >= x0 && nx <= x1 && ny >= y0 && ny <= y1) {
                int icon = (int) mu_rui_sss_primary_icon(slot);
                if (icon == 29 || ((unlocked_mask >> icon) & 1u)) {
                    *out_icon = icon;
                    return 1;
                }
                return 0;
            }
        }
    }

    /* Secondary strip: 23 extra stages (12 + 11 centered) */
    if (ny >= MU_RUI_SSS_SEC_NY0 && ny <= MU_RUI_SSS_SEC_NY1) {
        for (slot = 0; slot < MU_RUI_SSS_EXTRA_COUNT; ++slot) {
            mu_rui_sss_extra_rect_norm(slot, &x0, &y0, &x1, &y1);
            if (nx >= x0 && nx <= x1 && ny >= y0 && ny <= y1) {
                int icon = (int) mu_rui_sss_extra_icon(slot);
                if ((unlocked_mask >> icon) & 1u) {
                    *out_icon = icon;
                    return 1;
                }
                return 0;
            }
        }
    }
    return 0;
}

void mu_rui_note_banner(int elem_idx)
{
    uint8_t kind = MU_RUI_BANNER_NONE;
    switch (elem_idx) {
    case 0: kind = MU_RUI_BANNER_TIME; break;
    case 1: kind = MU_RUI_BANNER_SUDDEN_DEATH; break;
    case 3: kind = MU_RUI_BANNER_READY; break;
    case 4: kind = MU_RUI_BANNER_GO; break;
    case 5: kind = MU_RUI_BANNER_GAME; break;
    case 6: kind = MU_RUI_BANNER_COMPLETE; break;
    case 7: kind = MU_RUI_BANNER_FAILURE; break;
    default: kind = MU_RUI_BANNER_NONE; break;
    }
    g_rui.banner_kind = kind;
    g_rui.banner_frames = 0;
}

void mu_rui_note_pause(int slot, int flag)
{
    if (slot >= 0 && slot < 4 && flag != 0) {
        g_rui.pause_active = 1;
        g_rui.pause_slot = (int8_t) slot;
        g_rui.pause_flags = (uint8_t) flag;
        g_rui.pause_cursor = 0;
    } else {
        g_rui.pause_active = 0;
        g_rui.pause_slot = -1;
        g_rui.pause_flags = 0;
    }
}

static int rui_live_fighter(const HSD_GObj* gobj)
{
    const HSD_GObj* cur;
    if (gobj == NULL || HSD_GObjPLinkHead == NULL) return 0;
    for (cur = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_FIGHTER]; cur != NULL; cur = cur->next) {
        if (cur == gobj) return 1;
    }
    return 0;
}

static int rui_combo_stun_action(unsigned int a)
{
    return a == 38 || (a >= 75 && a <= 91) || (a >= 183 && a <= 204) || (a >= 223 && a <= 232) ||
           (a >= 239 && a <= 243) || (a >= 266 && a <= 296);
}

static int rui_nana_damage(int slot)
{
    HSD_GObj* gobj = Player_GetEntityAtIndex(slot, 1);
    Fighter* fp = rui_live_fighter(gobj) ? (Fighter*) gobj->user_data : NULL;
    return fp != NULL && fp->kind == Ft_Kind_Nana && fp->is_sub_fighter && fp->player_idx == slot
               ? (int) fp->dmg.x1830_percent : -1;
}

static int rui_active_banner_elem(void)
{
    int i;
    /* Check live banner GObjs in ifStatus_803F9628[0..7] so the banner disappears automatically
     * the exact frame Melee frees its GObj. */
    static const int order[7] = { 4, 3, 5, 0, 1, 6, 7 };
    for (i = 0; i < 7; ++i) {
        int idx = order[i];
        if (ifStatus_803F9628[idx].x0 != NULL) {
            return idx;
        }
    }
    return -1;
}

static uint8_t rui_map_magnify_edge(int mag_edge)
{
    /* ifmagnify.c: 1=Top, 2=Left, 3=Bottom, 4=Right -> MuRuiOffscreenEdge */
    switch (mag_edge) {
    case 1: return MU_RUI_EDGE_TOP;
    case 2: return MU_RUI_EDGE_LEFT;
    case 3: return MU_RUI_EDGE_BOTTOM;
    case 4: return MU_RUI_EDGE_RIGHT;
    default: return MU_RUI_EDGE_NONE;
    }
}

/* The vanilla Training pause menu (gm_1884.c), published as rows (DIRECTION.md 6.11). The game
 * draws its labels and values as textures, so the words are transcribed from a vanilla capture of
 * every value (review round 2, ruling 1; docs/redesigned-ui/training-wording.md): the game's words in
 * the game's order, in our caps, abbreviations spelled out ("CP" is "CPU"), speeds as the game prints
 * them. Raw row 5 is never reached by the cursor and is left out. Read only. */
/* Indexed by the game's value (UTF-8 multiplication sign); the menu opens on 2, the game's "x 1". */
static const char* const rui_training_speed[6] = { "\xC3\x97" "2", "\xC3\x97" "1.5", "\xC3\x97" "1", "2/3", "1/2", "1/4" };
static const char* const rui_training_cpu[6] = { "STAND", "WALK", "EVADE", "JUMP", "ATTACK", "HUMAN" };
static const char* const rui_training_camera[3] = { "NORMAL", "ZOOM", "FREE" };
/* gmTraining_ItemTable order (gm_1884.c); the cursor cycles 0..29. */
static const char* const rui_training_items[30] = {
    "FOOD", "MAXIM TOMATO", "HEART CONTAINER", "RAY GUN", "FIRE FLOWER", "SUPER SCOPE", "STAR ROD",
    "LIP'S STICK", "BEAM SWORD", "HOME-RUN BAT", "FAN", "HAMMER", "GREEN SHELL", "RED SHELL", "FLIPPER",
    "FREEZIE", "MR. SATURN", "POK\xC3\x89 BALL", "BOB-OMB", "MOTION-SENSOR BOMB", "SUPER MUSHROOM",
    "POISON MUSHROOM", "STARMAN", "PARASOL", "WARP STAR", "METAL BOX", "BUNNY HOOD", "SCREW ATTACK",
    "BARREL CANNON", "CLOAKING DEVICE" };

static int rui_clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void rui_publish_training_menu(MuRedesignedUiSnapshot* snap)
{
    static const int raw_rows[8] = { 0, 1, 2, 3, 4, 6, 7, 8 };
    /* The game's own row names: Speed, Item, No. of CPs, CP:, CP Damage, Camera, Reset, Finish. */
    static const char* const labels[8] = { "SPEED", "ITEM", "NO. OF CPUS", "CPU", "CPU DAMAGE", "CAMERA", "RESET", "FINISH" };
    const CssSubStruct* sub = &gm_80473814;
    int i, cur = 0;
    for (i = 0; i < 8; ++i) {
        const int raw = raw_rows[i];
        const int v = raw < 7 ? sub->menu_values[raw] : 0;
        char* out = snap->training_values[i];
        const unsigned int cap = sizeof snap->training_values[i];
        rui_copy_ascii(snap->training_labels[i], sizeof snap->training_labels[i], labels[i]);
        switch (raw) {
        case 0: rui_copy_ascii(out, cap, rui_training_speed[rui_clampi(v, 0, 5)]); break;
        case 1: rui_copy_ascii(out, cap, rui_training_items[rui_clampi(v, 0, 29)]); break;
        case 2: out[0] = (char) ('1' + rui_clampi(v, 0, 2)); out[1] = '\0'; break;
        case 3: rui_copy_ascii(out, cap, rui_training_cpu[rui_clampi(v, 0, 5)]); break;
        case 4: {
            const int d = rui_clampi(v, 0, 999);
            int n = 0;
            if (d >= 100) out[n++] = (char) ('0' + d / 100);
            if (d >= 10) out[n++] = (char) ('0' + (d / 10) % 10);
            out[n++] = (char) ('0' + d % 10);
            /* The game prints the number alone; damage carries its sign everywhere in this UI
             * (review round 3, ruling 3). The overlay draws it at 0.6 of the value's size. */
            out[n++] = '%';
            out[n] = '\0';
            break;
        }
        case 6: rui_copy_ascii(out, cap, rui_training_camera[rui_clampi(v, 0, 2)]); break;
        default: out[0] = '\0'; snap->training_row_is_action |= (uint8_t) (1u << i); break;
        }
        if (raw == (int) sub->x00) cur = i;
    }
    snap->training_row_count = 8;
    snap->training_cursor = (uint8_t) cur;
    snap->training_open_frame = (uint8_t) rui_clampi(sub->anim_frames[22], 0, 255);
}

/* The off-screen lens: where the game drew its lupe this frame (ifmagnify.c sets the root joint's
 * translation from the edge position, x * 0.09125 and y * the zoom's y scale). The HUD camera shows
 * one unit as 1 / 0.09125 px across and 10 px down on the 640x480 picture. The Slippi 16:9 code
 * (review round 2, ruling 4: the ring missed the lens by about 100u there) changes only the
 * constants the position is built from, not the HUD camera's y scale, and narrows the HUD's x by
 * the same factor as the tags (ifnametag.c: 6.89 / 10). Published after the frame's render, so it
 * is the picture on screen. */
#define RUI_LENS_RADIUS MU_RUI_LENS_RADIUS_480   /* the lens picture's radius in 640x480 units (lupe model) */
#define RUI_LENS_SLIPPI_SX (6.89f / 10.0f)

/* The lens keep-out (DIRECTION.md 6.10, round 3; review round 3, H26), called by ifmagnify.c with
 * the root joint's translation just before the lens is drawn. The whole lens moves (the game's own
 * picture with it), so the overlay's ring, published from this same translation, stays concentric
 * with the picture. Display only: the translation is the picture's position and nothing the game
 * simulates reads it, and it is left alone outside the Redesigned HUD and during a rollback
 * resimulation (which does not draw). The x distance to the centre line is in the overlay's 1080
 * units: 640 HUD units span the 4:3 picture (1440u), the Slippi 16:9 picture after its 6.89 / 10
 * narrowing (1920u), or under True widescreen Melee's 73:60 camera (73 / 60 x 1080u at any shape);
 * Melee's 73:60 and stretched pictures are taken as 4:3. Only the top line uses x, and only there
 * near the timer. */
void mu_rui_clamp_lens(float* tx, float* ty)
{
    float y480, dx_u, k;
    if (tx == NULL || ty == NULL || !mu_rui_hud_active() || mu_online_resim_active()) return;
    if (mu_widescreen()) k = RUI_LENS_SLIPPI_SX * 1920.0f / 640.0f;
    else if (mu_picture_widen() > 1.001f) k = (73.0f / 60.0f) * 1080.0f / 640.0f;
    else k = 1440.0f / 640.0f;
    dx_u = k * (*tx / 0.09125f);
    y480 = mu_rui_lens_keep_out_y(240.0f - *ty / 0.1f, dx_u);
    *ty = (240.0f - y480) * 0.1f;
}

static void rui_publish_lens(MuRuiHudPlayerExt* ext, int slot)
{
    const ifMagnifyPlayer* mp = &ifMagnify_804A1DE0.player[slot];
    HSD_JObj* root;
    float sx;
    ext->lens_x = ext->lens_y = __builtin_nanf("");
    ext->lens_r = 0.0f;
    ext->lens_edge = MU_RUI_EDGE_NONE;
    if (!mp->state.is_offscreen || mp->gobj == NULL || mp->gobj->hsd_obj == NULL) return;
    root = (HSD_JObj*) mp->gobj->hsd_obj;
    sx = mu_widescreen() ? RUI_LENS_SLIPPI_SX : 1.0f;
    ext->lens_x = 320.0f + sx * HSD_JObjGetTranslationX(root) / 0.09125f;
    ext->lens_y = 240.0f - HSD_JObjGetTranslationY(root) / 0.1f;
    ext->lens_r = RUI_LENS_RADIUS;
    ext->lens_edge = rui_map_magnify_edge((int) mp->state.edge);
}

static void rui_copy_css_context(MuRedesignedUiSnapshot* snap)
{
    snap->css_is_teams = g_rui.css_is_teams;
    snap->css_match_type = g_rui.css_match_type;
    snap->css_mode = g_rui.css_mode;
    snap->css_stocks = g_rui.css_stocks;
    snap->css_time_minutes = g_rui.css_time_minutes;
    snap->css_door_count = g_rui.css_door_count;
    snap->css_mode_kind = g_rui.css_mode_kind;
    snap->css_1p_difficulty = g_rui.css_1p_difficulty;
    snap->css_1p_stocks = g_rui.css_1p_stocks;
    snap->css_is_online = g_rui.css_is_online;
    snap->online_mode = g_rui.css_online_mode;
    snap->css_items_enabled = g_rui.css_items_enabled;
    rui_copy_ascii(snap->css_build_tag, sizeof(snap->css_build_tag), g_rui.css_build_tag);
    __builtin_memcpy(snap->css_ports, g_rui.css_ports, sizeof(snap->css_ports));
}

static void rui_fill_rank_reveal(MuRuiRankedSet* rs)
{
    rs->reveal_active = g_rui.rank_reveal_active;
    rs->reveal_status = g_rui.rank_reveal_status;
    rs->reveal_old_rank_id = g_rui.rank_reveal_old_rank_id;
    rs->reveal_new_rank_id = g_rui.rank_reveal_new_rank_id;
    rs->reveal_old_tier = g_rui.rank_reveal_old_tier;
    rs->reveal_new_tier = g_rui.rank_reveal_new_tier;
    rs->reveal_placed = g_rui.rank_reveal_placed;
    rs->reveal_matches = g_rui.rank_reveal_matches;
    rs->reveal_frame = g_rui.rank_reveal_frame;
    rs->reveal_duration = g_rui.rank_reveal_duration;
    rs->reveal_old_rating = g_rui.rank_reveal_old_rating;
    rs->reveal_new_rating = g_rui.rank_reveal_new_rating;
    rui_copy_ascii(rs->reveal_old_label, sizeof(rs->reveal_old_label), g_rui.rank_reveal_old_label);
    rui_copy_ascii(rs->reveal_new_label, sizeof(rs->reveal_new_label), g_rui.rank_reveal_new_label);
    rui_copy_ascii(rs->reveal_note, sizeof(rs->reveal_note), g_rui.rank_reveal_note);
}

static void rui_publish_results(MuRedesignedUiSnapshot* snap)
{
    const MatchEnd* me = fn_80174274();
    MuRuiResults* res = &snap->results;
    int slot, count = 0;
    int first_ports = 0, first_team = -1, teams_tied = 0;

    res->winner_port = -1;
    res->winner_team = -1;
    res->rating_before = __builtin_nanf("");
    res->rating_after = __builtin_nanf("");
    if (me == NULL) return;

    res->valid = 1;
    res->stage_kind = g_rui.last_stage_kind;
    res->match_mode = me->match_kind;
    res->is_teams = (uint8_t) (me->is_teams ? 1 : 0);
    res->no_contest = (uint8_t) ((me->outcome == OUTCOME_NO_CONTEST || me->outcome == OUTCOME_RETRY) ? 1 : 0);
    res->is_online = snap->is_online;
    res->duration_centiseconds = (me->frame_count / 60u) * 100u +
                                 (((me->frame_count % 60u) * 100u + 30u) / 60u);

    for (slot = 0; slot < 4; ++slot) {
        const struct MatchPlayerData* mp = &me->player_standings[slot];
        MuRuiResultsPlayer* rp = &res->players[slot];
        int falls;
        rp->port = (uint8_t) slot;
        rp->char_kind = 0xFF;
        rp->team = -1;
        if (mp->pkind == Gm_PKind_NA) continue;

        rp->present = 1;
        rp->is_cpu = (uint8_t) (mp->pkind == Gm_PKind_Cpu ? 1 : 0);
        rp->char_kind = (uint8_t) (mp->ckind >= 0 ? mp->ckind : 0xFF);
        rp->costume = mp->x3_b0;
        rp->team = (int8_t) (res->is_teams ? (int8_t) mp->team : -1);
        rp->placing = (uint8_t) ((res->is_teams && mp->team < GM_MAX_TEAMS)
                                     ? me->team_standings[mp->team].is_big_loser
                                     : mp->is_big_loser);
        rp->stocks_left = (uint8_t) (mp->stocks > 0 ? mp->stocks : 0);
        rp->kos = (int16_t) rui_clampi((int) mp->x20, 0, 999);
        rp->self_destructs = (int16_t) rui_clampi((int) mp->self_destructs, 0, 999);
        falls = mp->x24 - (int) mp->self_destructs;
        rp->falls = (int16_t) rui_clampi(falls, 0, 999);
        rp->score = (int16_t) rui_clampi(mp->score, -9999, 9999);
        rp->damage_dealt = mp->x40;
        rp->damage_taken = mp->x44;
        rui_copy_ascii(rp->name, sizeof(rp->name), g_rui.last_hud_names[slot]);
        if (rp->name[0] == '\0') {
            char raw_online[32];
            mu_slippi_rui_player_name(slot, raw_online, sizeof(raw_online));
            if (raw_online[0] != '\0') {
                rui_decode_sjis_name(rp->name, sizeof(rp->name), raw_online);
            }
        }
        if (!res->no_contest && rp->placing == 0) {
            /* Two or more in first place is a tie: the header promises -1 then, not the lowest port. */
            if (res->is_teams) {
                if (first_team < 0) first_team = rp->team;
                else if (rp->team != first_team) teams_tied = 1;
            } else if (first_ports++ == 0) {
                res->winner_port = (int8_t) slot;
            }
        }
        count++;
    }
    if (first_ports > 1) res->winner_port = -1;
    if (res->is_teams && !teams_tied) res->winner_team = (int8_t) first_team;
    res->count = (uint8_t) count;
    if (res->is_online && g_rui.css_online_mode == 0 && g_rui.rank_reveal_status == 2) {
        res->is_ranked = 1;
        res->rating_before = g_rui.rank_reveal_old_rating;
        res->rating_after = g_rui.rank_reveal_new_rating;
    }
}

/* ---- v8: Rules and Name Entry (display only: every read below is of the screens' own state, and
 * nothing here writes game memory, so Friends lockstep and online sessions are unaffected). ---- */
extern HSD_GObj* mn_804D6BD0;           /* mnmainrule.c: the Rules screen's gobj (p_link 7) */
extern s32 mn_804D6BD4;                 /* 1 when Auto handicap is offered (entered from the menu) */
extern HSD_GObj* mnNameNew_804D6C08;    /* mnnamenew.c: the keyboard's gobj (p_link 7) */
extern u8 mnNameNew_PortInUse;
extern char mnNameNew_CurrentNameText[];

/* True when `gobj` is still on its p_link list: the screens' globals are not cleared when the gobj is
 * freed, so a stale pointer is never dereferenced. */
static int rui_gobj_live(const HSD_GObj* gobj, int p_link)
{
    const HSD_GObj* cur;
    if (gobj == NULL || HSD_GObjPLinkHead == NULL) return 0;
    for (cur = HSD_GObjPLinkHead[p_link]; cur != NULL; cur = cur->next) {
        if (cur == gobj) return 1;
    }
    return 0;
}

/* The Rules block from the screen's working values `work` = { mode, time limit, handicap, damage ratio,
 * stage selection, stock count }. The hovered row's newest value is the menu's confirmed_selection (the
 * stock count when the limit row is on a Stock match). */
static void rui_rules_compose(MuRuiRules* r, const int work[6], int hovered, int confirmed, int tournament, int auto_ok)
{
    int vals[5];
    int stock_count = work[5];
    vals[0] = work[0];
    vals[1] = work[1];
    vals[2] = work[2];
    vals[3] = work[3];
    vals[4] = work[4];
    if (hovered == MU_RUI_RULES_ROW_LIMIT && work[0] == 1) {
        stock_count = confirmed;
    } else if (hovered >= 0 && hovered <= MU_RUI_RULES_ROW_STAGE) {
        vals[hovered] = confirmed;
    }
    r->valid = 1;
    r->mode = (uint8_t) rui_clampi(vals[0], 0, 3);
    r->time_limit = (uint8_t) rui_clampi(vals[1], 0, 99);
    r->handicap = (uint8_t) rui_clampi(vals[2], 0, 2);
    r->damage_ratio = (uint8_t) rui_clampi(vals[3], 5, 20);
    r->stage_sel = (uint8_t) rui_clampi(vals[4], 0, 4);
    r->stock_count = (uint8_t) rui_clampi(stock_count, 1, 99);
    r->cursor_row = (uint8_t) rui_clampi(hovered, 0, MU_RUI_RULES_ROWS - 1);
    r->is_tournament = (uint8_t) (tournament ? 1 : 0);
    r->row_hidden_mask = (uint8_t) (tournament ? (1u << MU_RUI_RULES_ROW_STAGE) : 0u);
    r->handicap_auto_ok = (uint8_t) (auto_ok ? 1 : 0);
}

/* The Name Entry block's text and cursor. `slots` is the name buffer: one glyph per 3 bytes (a
 * Shift-JIS pair and its terminator), an empty slot ending the name. */
static void rui_name_compose(MuRuiNameEntry* n, const char* slots, int max_len, int cursor_pos, int mode, int selection)
{
    int i, len = 0;
    n->valid = 1;
    n->max_len = (uint8_t) rui_clampi(max_len, 1, 8);
    n->cursor_pos = (uint8_t) rui_clampi(cursor_pos, 0, n->max_len - 1);
    n->mode = (uint8_t) rui_clampi(mode, 0, 2);
    n->selection = (uint8_t) rui_clampi(selection, 0, 0x39);
    if (selection >= 0 && selection < MU_RUI_NAME_KEYS) {
        n->key_row = (uint8_t) (selection % 5);
        n->key_col = (uint8_t) (9 - selection / 5);
    } else {
        n->key_row = n->key_col = 0xFF;
    }
    n->glyph_kana_mask = 0;
    n->text[0] = '\0';
    for (i = 0; slots != NULL && i < (int) n->max_len; ++i) {
        const char* slot = &slots[i * 3];
        char glyph[3], ascii[4];
        if (slot[0] == '\0') break;
        glyph[0] = slot[0];
        glyph[1] = slot[1];
        glyph[2] = '\0';
        rui_decode_sjis_name(ascii, sizeof(ascii), glyph);
        if (ascii[0] != '\0') {
            n->text[len] = ascii[0];
        } else {
            n->text[len] = '*';
            n->glyph_kana_mask |= (uint8_t) (1u << i);
        }
        ++len;
    }
    n->text[len] = '\0';
    n->text_len = (uint8_t) len;
}

/* L and R press edges (digital), counted only while `counting`; `prev` follows the pads every frame
 * so a button held into the screen is not a press. */
static void rui_count_lr_edges(uint32_t prev[4], const uint32_t now[4], int counting, uint8_t* l_presses, uint8_t* r_presses)
{
    int i;
    for (i = 0; i < 4; ++i) {
        const uint32_t rise = now[i] & ~prev[i];
        if (counting) {
            if (rise & HSD_PAD_L) *l_presses = (uint8_t) (*l_presses + 1u);
            if (rise & HSD_PAD_R) *r_presses = (uint8_t) (*r_presses + 1u);
        }
        prev[i] = now[i];
    }
}

static int rui_rules_live(void)
{
    return mn_804A04F0.cur_menu == MENU_KIND_RULES && rui_gobj_live(mn_804D6BD0, 7) &&
           mn_804D6BD0->user_data != NULL;
}

static int rui_name_entry_live(void)
{
    return mn_804A04F0.cur_menu == MENU_KIND_NAME_ENTRY && rui_gobj_live(mnNameNew_804D6C08, 7) &&
           mnNameNew_804D6C08->user_data != NULL;
}

static void rui_publish_rules(MuRedesignedUiSnapshot* snap)
{
    const struct mn_802307F8_t* d = (const struct mn_802307F8_t*) mn_804D6BD0->user_data;
    const struct GamePrefs* prefs = gmMainLib_GetGamePrefs();
    const GameRules* gr = gmMainLib_GetGameRules();
    MuRuiRules* r = &snap->rules;
    int work[6];
    work[0] = d->x2;
    work[1] = d->x3;
    work[2] = d->x4;
    work[3] = d->x5;
    work[4] = d->x6;
    work[5] = d->x9;
    rui_rules_compose(r, work, (int) mn_804A04F0.hovered_selection, (int) mn_804A04F0.confirmed_selection,
                      gm_GetCurrentGameMode() == GM_TOURNAMENT, mn_804D6BD4 != 0);
    r->anim_state = d->xA;
    r->item_freq = 0xFF;
    if (prefs != NULL) {
        u64 mask = prefs->item_mask;
        int count = 0;
        while (mask != 0) {
            mask &= mask - 1;
            ++count;
        }
        r->item_freq = prefs->item_freq;
        r->items_on_count = (uint8_t) count;
    }
    if (gr != NULL) {
        r->friendly_fire = gr->friendly_fire;
        r->pause = gr->pause;
        r->score_display = gr->score_display;
        r->sd_penalty = (int8_t) gr->unk_xc;
        r->stock_time_limit = gr->stock_time_limit;
    }
}

static void rui_publish_name_entry(MuRedesignedUiSnapshot* snap)
{
    const NameNewEntry* d = (const NameNewEntry*) mnNameNew_804D6C08->user_data;
    MuRuiNameEntry* n = &snap->name_entry;
    const int slippi = mu_slippi_menus_enabled() ? 1 : 0;
    const int code_mode = slippi && mu_slippi_state() != NULL && mu_slippi_state()->code_entry != 0;
    const int variant_open = d->variant_gobj != NULL;
    int slot, shown = 0, total = 0;
    rui_name_compose(n, mnNameNew_CurrentNameText, code_mode ? 8 : 4, d->cursor_pos, d->mode,
                     (int) mn_804A04F0.hovered_selection);
    n->variant_open = (uint8_t) (variant_open ? 1 : 0);
    n->variant_sel = (uint8_t) (variant_open ? rui_clampi((int) mn_804A04F0.confirmed_selection, 0, 255) : 0);
    n->port = (uint8_t) rui_clampi((int) mnNameNew_PortInUse, 0, 4);
    n->code_mode = (uint8_t) (code_mode ? 1 : 0);
    n->hash_key = (uint8_t) slippi;
    for (slot = 0; slot < 0x78; ++slot) {
        const char* name;
        if (!IsNameValid(slot)) continue;
        ++total;
        name = GetNameText(slot);
        if (shown < 8 && name != NULL) {
            char raw[9];   /* namedata is 8 bytes and need not end in a terminator */
            __builtin_memcpy(raw, name, 8);
            raw[8] = '\0';
            rui_decode_sjis_name(n->saved_names[shown], sizeof(n->saved_names[shown]), raw);
            ++shown;
        }
    }
    n->saved_count = (uint8_t) total;
    n->saved_shown = (uint8_t) shown;
}

void mu_rui_publish_frame(void)
{
    MuRedesignedUiSnapshot snap;
    uint32_t flags;
    int major, minor, scene_kind, in_match;
    int slot;

    /* Display only: never during a rollback resimulation (the render loop that calls this does not
     * run then either; this keeps it true if that ever changes). */
    if (mu_online_resim_active()) {
        return;
    }
    g_rui.frame_counter++;
    flags = rui_flags_raw();
    if (!(flags & MU_RUI_FLAG_ENABLED)) {
        return;
    }

    __builtin_memset(&snap, 0, sizeof(snap));
    snap.valid = 1;
    snap.snapshot_version = MU_RUI_SNAPSHOT_VERSION;
    snap.frame_counter = g_rui.frame_counter;
    snap.active_flags = flags;
    major = gm_GetCurrentGameMode();
    minor = gm_GetCurrentSceneIndex();
    scene_kind = gm_804D6720 != NULL ? (int) gm_804D6720->scene_kind : -1;
    snap.scene_major = (uint8_t) major;
    snap.scene_minor = (uint8_t) minor;
    snap.is_online = (uint8_t) ((major == GM_HANYU_CSS || mu_online_active()) ? 1 : 0);
    snap.is_training = (uint8_t) ((major == GM_TRAINING || scene_kind == GS_TRAINING) ? 1 : 0);
    snap.is_replay = (uint8_t) (mu_replay_on() ? 1 : 0);
    snap.match_pauser = -1;
    {
        /* The start screens' port chips (v9): a port with a device bound and present. Display only. */
        int p;
        uint8_t mask = (uint8_t) MU_RUI_TITLE_PADS_VALID;
        for (p = 0; p < 4; ++p) {
            if (HSD_PadMasterStatus[p].err == 0) mask |= (uint8_t) (1u << p);
        }
        snap.title_pad_mask = mask;
        snap.title_start_port = (g_rui.title_frame != 0 || major == GM_MENU) ? g_rui.title_start_port : (int8_t) -1;
    }
    snap.match_winner_port = -1;
    snap.match_winner_team = -1;
    snap.sss_picker_port = -1;
    snap.sss_pick_seconds_left = -1;
    snap.results.winner_port = -1;
    snap.results.winner_team = -1;
    snap.results.rating_before = snap.results.rating_after = __builtin_nanf("");
    snap.ranked_set.whose_turn = 0xFF;
    snap.ranked_set.stage_cursor = 0xFF;
    snap.ranked_set.picked_stage_kind = 0xFF;
    snap.ranked_set.seconds_left = -1;
    snap.ranked_set.reveal_old_rating = snap.ranked_set.reveal_new_rating = __builtin_nanf("");
    for (slot = 0; slot < 4; ++slot) {
        snap.hud_ext[slot].lens_x = snap.hud_ext[slot].lens_y = __builtin_nanf("");
        snap.hud_ext[slot].hp = -1;
        snap.hud_ext[slot].last_hit_by = -1;
    }

    /* Reset stale per-screen frames only once the scene genuinely leaves that screen (P2-4: avoids
     * single-frame black drops when OnFrame order varies around scene transitions). */
    if (scene_kind != GS_CSS) g_rui.css_frame = 0;
    if (scene_kind != GS_SSS) g_rui.sss_frame = 0;
    if (scene_kind != GS_RESULTS) g_rui.results_frame = 0;
    if (major != GM_TITLE) g_rui.title_frame = 0;
    if (major != GM_MENU) g_rui.menu_frame = 0;
    if (!mu_slippi_splash_active()) g_rui.vs_splash_active = 0;

    {
        uint32_t pads[4];
        for (slot = 0; slot < 4; ++slot) pads[slot] = HSD_PadMasterStatus[slot].button;
        rui_count_lr_edges(g_rui.results_pad_prev, pads, scene_kind == GS_RESULTS,
                           &g_rui.results_l_presses, &g_rui.results_r_presses);
    }
    snap.results_l_presses = g_rui.results_l_presses;
    snap.results_r_presses = g_rui.results_r_presses;

    in_match = (scene_kind == GS_VS || scene_kind == GS_SUDDEN_DEATH ||
                scene_kind == GS_TRAINING || scene_kind == GS_CAMERA_VS);
    if (in_match || scene_kind == GS_CSS || scene_kind == GS_RESULTS ||
        major == GM_MENU || major == GM_TITLE) {
        g_rui.sss_loading_sticky = 0;
    }

    /* The HUD preferences on every screen, not only in a match: the overlay prewarms the match's
     * glyphs at their real sizes while the select screens are up (DIRECTION.md 3.2, round 3). */
    {
        unsigned int packed_scales = mu_hud_scales_abi();
        unsigned int disp_opts = mu_display_options();
        unsigned int game_opts = mu_game_options();
        unsigned int stock_pct = packed_scales & 0xFFu;
        unsigned int dmg_pct = (packed_scales >> 8) & 0xFFu;
        uint32_t hud_prefs = 0;

        if ((packed_scales >> 16) & 1u) hud_prefs |= MU_RUI_HUD_PREF_HIDE_PERCENTS;
        if (disp_opts & MU_DISPLAY_NO_HUD_EMBLEMS) hud_prefs |= MU_RUI_HUD_PREF_HIDE_EMBLEMS;
        if (disp_opts & MU_DISPLAY_NO_GO_TEXT) hud_prefs |= MU_RUI_HUD_PREF_NO_GO_TEXT;
        if (disp_opts & MU_DISPLAY_HUD_FADE) hud_prefs |= MU_RUI_HUD_PREF_HUD_FADE;
        if (disp_opts & MU_DISPLAY_NANA_PERCENT) hud_prefs |= MU_RUI_HUD_PREF_NANA_PERCENT;
        if (game_opts & MU_OPTION_PAL_STOCK_ICONS) hud_prefs |= MU_RUI_HUD_PREF_PAL_STOCK_ICONS;
        if (disp_opts & MU_DISPLAY_PLAYER_TAGS) hud_prefs |= MU_RUI_HUD_PREF_PLAYER_NICKNAMES;
        snap.hud_pref_flags = hud_prefs;
        snap.hud_stock_scale = stock_pct > 0 ? ((float) stock_pct * 0.01f) : 1.0f;
        snap.hud_damage_scale = dmg_pct > 0 ? ((float) dmg_pct * 0.01f) : 1.0f;
    }

    if (in_match) {
        VsSceneController* vs = gmVs_GetSceneController();
        StartMeleeRules* rules = gm_GetStartMeleeRules();
        int live_banner = rui_active_banner_elem();
        int local_online_port = snap.is_online ? mu_online_rules_local_port() : -1;

        snap.screen = MU_RUI_SCREEN_MATCH;
        snap.match_active = 1;
        snap.match_is_training = (uint8_t) ((scene_kind == GS_TRAINING || major == GM_TRAINING) ? 1 : 0);
        snap.vanilla_suppressed = (uint8_t) (mu_rui_hud_active() ? 1 : 0);
        if (!snap.vanilla_suppressed) snap.active_flags &= ~(uint32_t) MU_RUI_FLAG_HUD;
        if (!mu_rui_pause_active()) snap.active_flags &= ~(uint32_t) MU_RUI_FLAG_PAUSE;

        if (live_banner >= 0) {
            uint8_t want = MU_RUI_BANNER_NONE;
            switch (live_banner) {
            case 0: want = MU_RUI_BANNER_TIME; break;
            case 1: want = MU_RUI_BANNER_SUDDEN_DEATH; break;
            case 3: want = MU_RUI_BANNER_READY; break;
            case 4: want = MU_RUI_BANNER_GO; break;
            case 5: want = MU_RUI_BANNER_GAME; break;
            case 6: want = MU_RUI_BANNER_COMPLETE; break;
            case 7: want = MU_RUI_BANNER_FAILURE; break;
            default: break;
            }
            if (g_rui.banner_kind != want) {
                g_rui.banner_kind = want;
                g_rui.banner_frames = 0;
            } else if (g_rui.banner_frames < 255) {
                g_rui.banner_frames++;
            }
            snap.match_banner = g_rui.banner_kind;
            snap.match_banner_frame = g_rui.banner_frames;
        } else {
            g_rui.banner_kind = MU_RUI_BANNER_NONE;
            g_rui.banner_frames = 0;
        }

        if (rules != NULL) {
            snap.match_is_teams = (uint8_t) ((rules->is_teams && !snap.match_is_training) ? 1 : 0);
            snap.match_is_stock = (uint8_t) (rules->is_stock ? 1 : 0);
            snap.match_is_stamina = (uint8_t) (rules->match_kind == 3 ? 1 : 0);
            snap.stage_kind = (uint8_t) rules->stkind;
            snap.timer_enabled = (uint8_t) (rules->timer_enabled ? 1 : 0);
            snap.timer_counts_up = (uint8_t) (rules->timer_counts_up ? 1 : 0);
            snap.timer_shows_hours = (uint8_t) (rules->timer_shows_hours ? 1 : 0);
            g_rui.last_stage_kind = snap.stage_kind;
            g_rui.last_match_mode = rules->match_kind;
        }
        snap.timer_hidden = (uint8_t) ((ifTime_IsTimerHidden() || ifAll_IsHUDHidden()) ? 1 : 0);
        snap.timer_seconds = gm_8016AEEC();
        snap.timer_centiseconds = gm_8016AF0C();
        snap.match_frame = vs != NULL ? vs->state.frame_count : 0;
        mu_live3d_match_probe((int) snap.match_frame);   /* tests only: MELEE_TEST_LIVE3D_HEAPHASH */

        /* P0-4 & P1-8: Strictly separate Training Pause Menu (DbPauseFlag(2)) from VS/1P/Online
         * Pause (DbPauseFlag(1) or online client pause), and publish exact pause flags & Z/camera state. */
        if (gm_GetDbPauseFlag(2)) {
            snap.match_is_training_pause = 1;
            snap.match_paused = 0;
            snap.match_pauser = -1;
            snap.match_pause_flags = 0;
            if (scene_kind == GS_TRAINING && mu_rui_training_menu_owned()) {
                rui_publish_training_menu(&snap);
            }
        } else if (gm_GetDbPauseFlag(1) || g_rui.pause_active) {
            uint8_t pflags = 0;
            snap.match_paused = 1;
            snap.match_pauser = g_rui.pause_active ? g_rui.pause_slot
                                                   : (vs != NULL ? vs->state.pauser : (int8_t) 0);
            if (g_rui.pause_active) {
                pflags = g_rui.pause_flags;
            } else if (vs != NULL) {
                if (vs->start.x3_5) pflags |= 1u;
                if (vs->start.x3_3) pflags |= 2u;
                if (vs->start.x3_1) pflags |= 4u;
            }
            snap.match_pause_z_is_retry = (uint8_t) ((vs != NULL && vs->start.x3_2) ? 1 : 0);
            /* Vanilla Melee only sets bit 2 (x3_3) for 1P/Event/HRC/Multi-Man Z-Retry; in VS/1P
             * pause (outside VS Camera Mode where Z takes a photo), holding Z hides our Redesigned
             * Pause + Match HUD cleanly, so advertise bit 2 whenever Z-hide is supported. */
            if (!snap.match_pause_z_is_retry && scene_kind != GS_CAMERA_VS &&
                snap.match_pauser >= 0 && snap.match_pauser < 4) {
                pflags |= 2u;
                if ((HSD_PadMasterStatus[(u8) snap.match_pauser].button & HSD_PAD_Z) != 0) {
                    snap.match_pause_hud_hidden = 1;
                }
            }
            /* P21: hide pause blade while pauser holds main stick or C-stick past deadzone. */
            if ((pflags & 4u) != 0 && snap.match_pauser >= 0 && snap.match_pauser < 4) {
                const HSD_PadStatus* pad = &HSD_PadMasterStatus[(u8) snap.match_pauser];
                float sx = pad->nml_stickX < 0.0f ? -pad->nml_stickX : pad->nml_stickX;
                float sy = pad->nml_stickY < 0.0f ? -pad->nml_stickY : pad->nml_stickY;
                float cx = pad->nml_subStickX < 0.0f ? -pad->nml_subStickX : pad->nml_subStickX;
                float cy = pad->nml_subStickY < 0.0f ? -pad->nml_subStickY : pad->nml_subStickY;
                if (sx >= 0.28f || sy >= 0.28f || cx >= 0.28f || cy >= 0.28f) {
                    snap.match_pause_camera_active = 1;
                }
            }
            snap.match_pause_flags = pflags;
            snap.match_pause_cursor = g_rui.pause_cursor;
        } else {
            g_rui.pause_active = 0;
            snap.match_paused = 0;
            snap.match_pauser = -1;
        }
        /* Melee hides its own HUD while paused; the Redesigned pause keeps the frozen HUD on screen,
         * so the timer and the digits must not read as hidden (or as a KO) just because of that. */
        if (snap.match_paused) {
            snap.timer_hidden = g_rui.timer_hidden_live;
        } else {
            g_rui.timer_hidden_live = snap.timer_hidden;
        }

        for (slot = 0; slot < 4; ++slot) {
            MuRuiHudPlayer* hp = &snap.hud_players[slot];
            int slot_type = Player_GetPlayerSlotType(slot);
            int present = (slot_type != Gm_PKind_NA);
            float tx = 0.0f, ty = 0.0f;
            int vis = 0, has_screen = 0;

            hp->present = (uint8_t) (present ? 1 : 0);
            hp->is_cpu = (uint8_t) (slot_type == Gm_PKind_Cpu ? 1 : 0);
            hp->cpu_level = (uint8_t) (hp->is_cpu && present ? Player_GetCpuLevel(slot) : 0);
            hp->char_kind = 0xFF;
            hp->team = -1;
            hp->nana_damage = -1;
            if (!present) {
                g_rui.last_hud_names[slot][0] = '\0';
                continue;
            }

            hp->char_kind = (uint8_t) Player_GetPlayerCharacter(slot);
            hp->costume = (uint8_t) Player_GetCostumeId(slot);
            /* Training has no teams: its rules block can still read as teams, which turned the
             * CPU's plate grey (review round 2, H20). */
            hp->team = (int8_t) ((gm_8016B168() && !snap.match_is_training) ? Player_GetTeam(slot) : -1);
            hp->stocks = (uint8_t) (Player_GetStocks(slot) < 0 ? 0 : Player_GetStocks(slot));
            hp->damage = (int16_t) ifStatus_HudInfo.players[slot].damage_percent;
            hp->nana_damage = (int16_t) rui_nana_damage(slot);

            snap.hud_ext[slot].is_local = (uint8_t) (
                snap.is_online ? (local_online_port >= 0 && slot == local_online_port ? 1 : 0)
                               : (!hp->is_cpu ? 1 : 0));

            /* Live non-stock score (Coin / Time / Bonus) or stocks/HP. */
            if (rules != NULL && rules->match_kind == 2) {
                snap.hud_ext[slot].score = (int16_t) rui_clampi(Player_GetCoins(slot), -9999, 9999);
            } else if (rules != NULL && !snap.match_is_stock && !snap.match_is_stamina) {
                int j, kos = 0, falls = (int) Player_GetFalls(slot);
                int sds = (int) Player_GetSelfDestructs(slot);
                int extra_sd = (rules->sd_penalty < -1) ? sds : 0;
                for (j = 0; j < 4; ++j) {
                    if (j != slot) kos += (int) Player_GetKOsByPlayerIndex(slot, j);
                }
                snap.hud_ext[slot].score = (int16_t) rui_clampi(kos - falls - extra_sd, -9999, 9999);
            } else if (snap.match_is_stamina) {
                snap.hud_ext[slot].score = (int16_t) rui_clampi(Player_GetRemainingHP(slot), 0, 9999);
            } else {
                snap.hud_ext[slot].score = (int16_t) hp->stocks;
            }

            /* Player name: online nickname -> pro AI name -> Melee nametag (all Shift-JIS safe). */
            {
                char raw_online[32];
                mu_slippi_rui_player_name(slot, raw_online, sizeof(raw_online));
                if (raw_online[0] != '\0') {
                    extern int mu_player_badge(int slot);   /* 3: a player on Melee for the Wii (owner 12-13) */
                    extern int mu_player_mobile(int slot);
                    const int mobile = mu_player_mobile(slot);
                    const char* suffix = mobile ? " MOBILE" : mu_player_badge(slot) == 3 ? " Wii" : "";
                    const unsigned long len = (unsigned long) __builtin_strlen(suffix);
                    rui_decode_sjis_name(hp->name, sizeof(hp->name) - len, raw_online);
                    __builtin_memcpy(hp->name + __builtin_strlen(hp->name), suffix, len + 1);
                }
            }
            if (hp->name[0] == '\0') {
                const char* pro = mu_pro_tag_text(slot);
                if (pro != NULL && pro[0] != '\0') {
                    rui_decode_sjis_name(hp->name, sizeof(hp->name), pro);
                } else if (slot_type == Gm_PKind_Human) {
                    u8 tid = Player_GetNametagSlotID(slot);
                    const char* tag = tid < 0x78 ? GetNameText(tid) : NULL;
                    if (tag != NULL) {
                        char raw[9];   /* namedata is 8 bytes and need not end in a terminator */
                        __builtin_memcpy(raw, tag, 8);
                        raw[8] = '\0';
                        rui_decode_sjis_name(hp->name, sizeof(hp->name), raw);
                    }
                }
            }
            rui_copy_ascii(g_rui.last_hud_names[slot], sizeof(g_rui.last_hud_names[slot]), hp->name);

            vis = mu_nametag_position(slot, &tx, &ty);
            if (vis) {
                has_screen = 1;
            } else {
                has_screen = mu_fighter_screen_position(slot, &tx, &ty);
                if (!has_screen) {
                    tx = ty = __builtin_nanf("");
                }
            }
            hp->tag_x = tx;
            hp->tag_y = ty;
            hp->tag_visible = (uint8_t) (vis ? 1 : 0);

            {
                HSD_GObj* gobj = Player_GetEntity(slot);
                Fighter* fp = rui_live_fighter(gobj) ? (Fighter*) gobj->user_data : NULL;
                if (fp != NULL) {
                    hp->alive = 1;
                    hp->damage_exact = fp->dmg.x1830_percent;
                    hp->hitstun = (uint8_t) ((fp->dmg.x195c_hitlag_frames > 0.0f ||
                                              rui_combo_stun_action(fp->motion_id)) ? 1 : 0);
                    hp->is_ko_respawning = (uint8_t) (
                        (fp->x221F_b1 || fp->is_sleeping || fp->motion_id <= 11 ||
                         (ifStatus_HudInfo.players[slot].flags.hide_all_digits && !snap.match_paused &&
                          !snap.match_is_training_pause)) ? 1 : 0);
                    if (fp->dmg.x18c4_source_ply >= 0 && fp->dmg.x18c4_source_ply < 4 &&
                        fp->dmg.x18c4_source_ply != slot) {
                        snap.hud_ext[slot].last_hit_by = (int8_t) fp->dmg.x18c4_source_ply;
                    }
                } else {
                    hp->alive = 0;
                    hp->damage_exact = (float) hp->damage;
                    hp->is_ko_respawning = 1;
                }
            }

            if (snap.match_is_stamina) {
                snap.hud_ext[slot].hp = (int16_t) Player_GetRemainingHP(slot);
                snap.hud_ext[slot].hp_max = (int16_t) Player_GetOtherStamina(slot);
            }
            rui_publish_lens(&snap.hud_ext[slot], slot);

            /* Off-screen magnifier edge indicator from Melee's live ifMagnify state. */
            if (ifMagnify_802FC998(slot)) {
                uint8_t edge = rui_map_magnify_edge((int) ifMagnify_804A1DE0.player[slot].state.edge);
                if (edge != MU_RUI_EDGE_NONE) {
                    float ox = has_screen ? tx : 320.0f;
                    float oy = has_screen ? ty : 240.0f;
                    if (ox < 24.0f) ox = 24.0f;
                    if (ox > 616.0f) ox = 616.0f;
                    if (oy < 24.0f) oy = 24.0f;
                    if (oy > 456.0f) oy = 456.0f;
                    if (edge == MU_RUI_EDGE_LEFT) ox = 24.0f;
                    else if (edge == MU_RUI_EDGE_RIGHT) ox = 616.0f;
                    else if (edge == MU_RUI_EDGE_TOP) oy = 24.0f;
                    else if (edge == MU_RUI_EDGE_BOTTOM) oy = 456.0f;
                    hp->offscreen_edge = edge;
                    hp->offscreen_x = ox;
                    hp->offscreen_y = oy;
                }
            }
        }
        /* Set score: a ranked (or practice) best-of set in the online major. Ports 0 and 1. */
        if (snap.is_online && g_rui.css_online_mode == 0) {
            const MuRankedSet* set = mu_ranked_set();
            if (set != NULL && set->max_games > 1 && set->cur_game >= 1) {
                snap.set_best_of = set->max_games;
                snap.hud_ext[0].set_games_won = set->score[0];
                snap.hud_ext[1].set_games_won = set->score[1];
            }
        }

        /* GAME / TIME banner: winner detection across Stock, Stamina, Time, Coin, and Bonus modes. */
        if (snap.match_banner == MU_RUI_BANNER_GAME || snap.match_banner == MU_RUI_BANNER_TIME) {
            if (snap.match_is_stock || snap.match_is_stamina) {
                int standing = 0, last_port = -1, team_mask = 0, team = -1;
                for (slot = 0; slot < 4; ++slot) {
                    const MuRuiHudPlayer* hp = &snap.hud_players[slot];
                    int alive_ok = snap.match_is_stamina
                                       ? (hp->present && snap.hud_ext[slot].hp > 0)
                                       : (hp->present && hp->stocks > 0);
                    if (!alive_ok) continue;
                    ++standing;
                    last_port = slot;
                    if (hp->team >= 0 && hp->team < 8) {
                        team_mask |= 1 << hp->team;
                        team = hp->team;
                    }
                }
                if (snap.match_is_teams) {
                    if (team_mask != 0 && (team_mask & (team_mask - 1)) == 0) snap.match_winner_team = (int8_t) team;
                } else if (standing == 1) {
                    snap.match_winner_port = (int8_t) last_port;
                }
            } else {
                /* Non-stock (Time / Coin / Bonus): unique strictly-highest score wins (ties -> -1). */
                if (snap.match_is_teams) {
                    int team_present[3] = { 0, 0, 0 };
                    int team_score[3] = { 0, 0, 0 };
                    int t, best = -32768, best_t = -1, tied = 0;
                    for (slot = 0; slot < 4; ++slot) {
                        const MuRuiHudPlayer* hp = &snap.hud_players[slot];
                        if (!hp->present || hp->team < 0 || hp->team >= 3) continue;
                        team_present[hp->team] = 1;
                        team_score[hp->team] += (int) snap.hud_ext[slot].score;
                    }
                    for (t = 0; t < 3; ++t) {
                        if (!team_present[t]) continue;
                        if (best_t < 0 || team_score[t] > best) {
                            best = team_score[t]; best_t = t; tied = 0;
                        } else if (team_score[t] == best) {
                            tied = 1;
                        }
                    }
                    if (best_t >= 0 && !tied) snap.match_winner_team = (int8_t) best_t;
                } else {
                    int best = -32768, best_p = -1, tied = 0;
                    for (slot = 0; slot < 4; ++slot) {
                        int sc;
                        if (!snap.hud_players[slot].present) continue;
                        sc = (int) snap.hud_ext[slot].score;
                        if (best_p < 0 || sc > best) {
                            best = sc; best_p = slot; tied = 0;
                        } else if (sc == best) {
                            tied = 1;
                        }
                    }
                    if (best_p >= 0 && !tied) snap.match_winner_port = (int8_t) best_p;
                }
            }
        }
    } else if (g_rui.vs_splash_active && mu_slippi_splash_active()) {
        snap.screen = MU_RUI_SCREEN_VS_SPLASH;
        snap.is_online = 1;
        snap.ranked_set = g_rui.vs_splash_snap;
        snap.stage_kind = snap.ranked_set.picked_stage_kind != 0xFF ? snap.ranked_set.picked_stage_kind : 0;
        snap.vanilla_suppressed = (uint8_t) (mu_rui_vs_splash_active() ? 1 : 0);
        if (!snap.vanilla_suppressed) snap.active_flags &= ~(uint32_t) MU_RUI_FLAG_VS_SPLASH;
    } else if (g_rui.ranked_setup_active) {
        snap.screen = MU_RUI_SCREEN_RANKED_SETUP;
        snap.is_online = 1;
        snap.ranked_set = g_rui.ranked_setup_snap;
        snap.vanilla_suppressed = (uint8_t) (mu_rui_ranked_setup_active() ? 1 : 0);
        if (!snap.vanilla_suppressed) snap.active_flags &= ~(uint32_t) MU_RUI_FLAG_RANKED_SETUP;
    } else if (g_rui.css_frame != g_rui.frame_counter && rui_rules_live()) {
        /* The Rules screen, from the menu or the select (the select's gobjs are freed meanwhile, so
         * a select that still ran this frame wins). No vanilla draw is skipped: the overlay covers it. */
        snap.screen = MU_RUI_SCREEN_RULES;
        rui_publish_rules(&snap);
        rui_copy_css_context(&snap);
    } else if (g_rui.css_frame != g_rui.frame_counter && rui_name_entry_live()) {
        snap.screen = MU_RUI_SCREEN_NAME_ENTRY;
        rui_publish_name_entry(&snap);
    } else if (scene_kind == GS_RESULTS || g_rui.results_frame == g_rui.frame_counter) {
        snap.screen = MU_RUI_SCREEN_RESULTS;
        rui_publish_results(&snap);
        snap.stage_kind = snap.results.stage_kind;
        snap.vanilla_suppressed = (uint8_t) (mu_rui_results_active() ? 1 : 0);
        if (!snap.vanilla_suppressed) snap.active_flags &= ~(uint32_t) MU_RUI_FLAG_RESULTS;
    } else if ((scene_kind == GS_CSS && g_rui.css_frame != 0) || g_rui.css_frame == g_rui.frame_counter) {
        const int show_rank_reveal = g_rui.rank_reveal_active && mu_rui_rank_reveal_active();
        snap.screen = show_rank_reveal ? MU_RUI_SCREEN_RANK_REVEAL : MU_RUI_SCREEN_CSS;
        snap.css_active = 1;
        snap.css_ready_to_fight = g_rui.css_ready_to_fight;
        snap.css_ready_timer = g_rui.css_ready_timer;
        snap.css_is_mex = g_rui.css_is_mex;
        snap.css_hover_header = g_rui.css_hover_header;
        snap.css_unlocked_mask = g_rui.css_unlocked_mask;
        rui_copy_css_context(&snap);
        snap.is_online = g_rui.css_is_online;
        snap.css_rects_valid = g_rui.css_rects_valid;
        {
            const int hold = mu_css_back_hold_frames();
            snap.css_back_hold = (uint8_t) (hold > 255 ? 255 : hold);
        }
        if (g_rui.css_rects_valid) {
            __builtin_memcpy(snap.css_icon_rect, g_rui.css_icon_rect, sizeof(snap.css_icon_rect));
            __builtin_memcpy(snap.css_door_rect, g_rui.css_door_rect, sizeof(snap.css_door_rect));
            __builtin_memcpy(snap.css_door_zones, g_rui.css_door_zones, sizeof(snap.css_door_zones));
            __builtin_memcpy(snap.css_header_rect, g_rui.css_header_rect, sizeof(snap.css_header_rect));
        }
        snap.css_type_menu_door = (int8_t) (g_rui.css_type_menu_door1 - 1);
        snap.css_type_menu_owner = (int8_t) g_rui.css_type_menu_owner;
        snap.css_type_menu_choice = (uint8_t) g_rui.css_type_menu_choice;
        snap.css_type_menu_count = (uint8_t) g_rui.css_type_menu_count;
        __builtin_memcpy(snap.css_type_menu_rows, g_rui.css_type_menu_rows, sizeof(snap.css_type_menu_rows));
        __builtin_memcpy(snap.css_type_name, g_rui.css_type_name, sizeof(snap.css_type_name));
        mu_live3d_publish(snap.css_live, &snap.live3d_sim_us, &snap.live3d_draw_us);   /* v5, v6: the doors' live fighters */

        if (snap.css_is_online) {
            MuRuiOnlineCssInfo oci;
            char raw_chat[64];
            mu_slippi_rui_css_info(&oci);
            snap.css_online_searching = (uint8_t) (oci.searching ? 1 : 0);
            snap.css_online_can_warmup = (uint8_t) (oci.can_warmup ? 1 : 0);
            rui_copy_ascii(snap.css_online_mode, sizeof(snap.css_online_mode), oci.mode);
            rui_decode_sjis_name(snap.css_online_status, sizeof(snap.css_online_status), oci.status);
            rui_decode_sjis_name(snap.css_online_opp_tag, sizeof(snap.css_online_opp_tag), oci.opp_tag);
            rui_decode_sjis_name(snap.css_online_local_tag, sizeof(snap.css_online_local_tag), oci.local_tag);
            mu_ranked_rank_summary(snap.css_online_rank, sizeof(snap.css_online_rank));
            mu_slippi_chat_latest(raw_chat, sizeof(raw_chat));
            rui_decode_sjis_name(snap.css_online_chat, sizeof(snap.css_online_chat), raw_chat);
        }

        if (g_rui.rank_reveal_active) {
            snap.ranked_set.valid = 1;
            snap.ranked_set.player_count = 1;
            snap.ranked_set.players[0].present = 1;
            snap.ranked_set.players[0].port = 0;
            snap.ranked_set.players[0].char_kind = snap.css_ports[0].char_kind;
            snap.ranked_set.players[0].costume = snap.css_ports[0].costume;
            snap.ranked_set.players[0].team = -1;
            snap.ranked_set.players[0].rating = g_rui.rank_reveal_new_rating;
            snap.ranked_set.players[0].rank_tier = g_rui.rank_reveal_new_tier;
            snap.ranked_set.players[0].rank_id = g_rui.rank_reveal_new_rank_id;
            rui_copy_ascii(snap.ranked_set.players[0].name, sizeof(snap.ranked_set.players[0].name),
                           snap.css_online_local_tag[0] != '\0' ? snap.css_online_local_tag
                                                                : snap.css_ports[0].nametag);
            rui_copy_ascii(snap.ranked_set.players[0].rank_label,
                           sizeof(snap.ranked_set.players[0].rank_label), g_rui.rank_reveal_new_label);
            rui_fill_rank_reveal(&snap.ranked_set);
        }

        snap.vanilla_suppressed = (uint8_t) (mu_rui_css_active() ? 1 : 0);
        /* Whole screens (DIRECTION principle 8): when the game runs the vanilla select (MEX, the lobby,
         * Squad Strike, the ranked animation, a console session), the overlay draws none of its own. */
        if (!snap.vanilla_suppressed) {
            snap.active_flags &= ~(uint32_t) (MU_RUI_FLAG_CSS | MU_RUI_FLAG_LIVE3D | MU_RUI_FLAG_LIVE3D_STILL);
        }
    } else if ((scene_kind == GS_SSS && g_rui.sss_frame != 0) || g_rui.sss_frame == g_rui.frame_counter ||
               g_rui.sss_loading_sticky) {
        const int is_loading = (g_rui.sss_loading != 0 || g_rui.sss_loading_sticky != 0) ? 1 : 0;
        snap.screen = (is_loading && (flags & MU_RUI_FLAG_LOADING) != 0)
                          ? MU_RUI_SCREEN_LOADING : MU_RUI_SCREEN_SSS;
        snap.sss_active = 1;
        snap.sss_is_mex = g_rui.sss_is_mex;
        snap.sss_confirmed = (uint8_t) (is_loading ? 1 : g_rui.sss_confirmed);
        snap.sss_loading = (uint8_t) is_loading;
        snap.sss_hovered_index = g_rui.sss_hovered_index;
        snap.sss_hovered_stkind = g_rui.sss_hovered_stkind;
        snap.stage_kind = g_rui.sss_hovered_stkind;
        snap.sss_frozen_stadium = g_rui.sss_frozen_stadium;
        snap.sss_strike_enabled = g_rui.sss_strike_enabled;
        snap.sss_frozen_toggle_enabled = g_rui.sss_frozen_toggle_enabled;
        snap.sss_is_online = g_rui.sss_is_online;
        snap.sss_hover_valid = g_rui.sss_hover_valid;
        snap.sss_picker_port = g_rui.sss_picker_port;
        snap.sss_pick_seconds_left = g_rui.sss_pick_seconds_left;
        snap.sss_unlocked_mask = g_rui.sss_unlocked_mask;
        snap.sss_struck_mask = g_rui.sss_struck_mask;
        snap.sss_cursor_x = g_rui.sss_cursor_x;
        snap.sss_cursor_y = g_rui.sss_cursor_y;
        /* Carry last CSS player & rule state into SSS / Loading band (css_active stays 0). */
        rui_copy_css_context(&snap);
        snap.is_online = g_rui.sss_is_online;
        snap.vanilla_suppressed = (uint8_t) (mu_rui_sss_active() ? 1 : 0);
        if (!snap.vanilla_suppressed) {
            snap.active_flags &= ~(uint32_t) (MU_RUI_FLAG_SSS | MU_RUI_FLAG_LOADING);
        }
    } else if (major == GM_TITLE || g_rui.title_frame != 0) {
        snap.screen = MU_RUI_SCREEN_TITLE;
        {
            /* The port whose START leaves the title (its chip lights on the press frame). */
            int p;
            for (p = 0; p < 4 && g_rui.title_start_port < 0; ++p) {
                if (HSD_PadMasterStatus[p].trigger & HSD_PAD_START) g_rui.title_start_port = (int8_t) p;
            }
            snap.title_start_port = g_rui.title_start_port;
        }
        snap.title_ready = g_rui.title_frame != 0 ? g_rui.title_ready : 1;
        snap.title_intro_active = g_rui.title_frame != 0 ? g_rui.title_intro_active : 0;
        snap.vanilla_suppressed = (uint8_t) (mu_rui_title_active() ? 1 : 0);
        {
            /* The title band shows the online state (DIRECTION 6.2), from the same source as the menus. */
            MuRuiOnlineMenuInfo omi;
            if (mu_slippi_rui_menu_info(&omi)) {
                rui_decode_sjis_name(snap.menu_online_tag, sizeof(snap.menu_online_tag), omi.online_tag);
                snap.menu_online_connected = (uint8_t) (omi.connected ? 1 : 0);
            }
        }
    } else if (major == GM_MENU || g_rui.menu_frame != 0) {
        MuRuiOnlineMenuInfo omi;
        int has_online;
        snap.screen = MU_RUI_SCREEN_MAIN_MENU;
        snap.menu_kind = (uint8_t) mn_804A04F0.cur_menu;
        snap.menu_prev = (uint8_t) mn_804A04F0.prev_menu;
        snap.menu_selection = (uint8_t) mn_804A04F0.hovered_selection;
        snap.menu_entering = (uint8_t) mn_804A04F0.entering_menu;
        snap.menu_item_count = g_rui.menu_item_count;
        snap.menu_item_mask = g_rui.menu_item_mask;
        snap.menu_online_page = g_rui.menu_online_page;
        snap.menu_online_sub = g_rui.menu_online_sub;
        snap.menu_supported = (uint8_t) rui_is_supported_menu((int) snap.menu_kind);
        rui_copy_ascii(snap.menu_breadcrumb, sizeof(snap.menu_breadcrumb),
                       rui_menu_breadcrumb((int) snap.menu_kind));

        has_online = mu_slippi_rui_menu_info(&omi);
        if (has_online) {
            rui_decode_sjis_name(snap.menu_online_tag, sizeof(snap.menu_online_tag), omi.online_tag);
            snap.menu_online_connected = (uint8_t) (omi.connected ? 1 : 0);
            if (snap.menu_kind == MENU_KIND_8 && omi.row_count > 0) {
                int r;
                snap.menu_row_count = (uint8_t) (omi.row_count > 8 ? 8 : omi.row_count);
                snap.menu_row_disabled_mask = (uint8_t) (omi.disabled_mask & 0xFFu);
                snap.menu_row_coming_soon_mask = (uint8_t) (omi.coming_soon_mask & 0xFFu);
                for (r = 0; r < (int) snap.menu_row_count; ++r) {
                    snap.menu_row_has_slider[r] = omi.has_slider[r];
                    rui_copy_ascii(snap.menu_row_labels[r], sizeof(snap.menu_row_labels[r]), omi.labels[r]);
                    rui_copy_ascii(snap.menu_row_descs[r], sizeof(snap.menu_row_descs[r]), omi.descs[r]);
                    rui_copy_ascii(snap.menu_row_slider_text[r], sizeof(snap.menu_row_slider_text[r]), omi.slider_text[r]);
                }
                rui_copy_ascii(snap.menu_notice, sizeof(snap.menu_notice), omi.notice);
            }
        }

        snap.vanilla_suppressed = (uint8_t) (mu_rui_menus_active() ? 1 : 0);
        if (!snap.vanilla_suppressed) snap.active_flags &= ~(uint32_t) MU_RUI_FLAG_MENUS;
    }

    mu_rui_snapshot_abi(&snap);
}
