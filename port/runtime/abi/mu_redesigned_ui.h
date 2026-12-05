/* Shared plain-C ABI for the optional Redesigned UI refresh (inspired by Dave Abarra's
 * "Melee Redesigned" concept). Display only: the game publishes read-only snapshots of its live
 * menu, select-screen, match HUD, and pause state, and skips only the matching vanilla GX draws
 * when the player opts in. No game logic, physics, input timing, RNG, or online sync changes.
 *
 * Shared verbatim by the MSVC/Clang host and the GCC native game library.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MU_REDESIGNED_UI_H
#define MU_REDESIGNED_UI_H

#if !defined(MU_RUI_NO_STDINT)
#include <stdint.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Snapshot schema version. The host functions arrived in MuHostApi version 42 (after upstream's 35-41). */
#define MU_RUI_SNAPSHOT_VERSION 9u

/* MuRedesignedUiSnapshot.title_pad_mask: the port bits below are real (v9). */
#define MU_RUI_TITLE_PADS_VALID 0x80u

/* Live feature flags returned by MuHostApi.redesigned_ui_flags(). Zero when off or in Clean Replays. */
#define MU_RUI_FLAG_ENABLED      0x00000001u /* master switch */
#define MU_RUI_FLAG_HUD          0x00000002u /* in-game match HUD, timer, and announcements */
#define MU_RUI_FLAG_PAUSE        0x00000004u /* minimalist pause overlay */
#define MU_RUI_FLAG_TITLE        0x00000008u /* title screen typography over live background */
#define MU_RUI_FLAG_MENUS        0x00000010u /* main menu and supported list submenus */
#define MU_RUI_FLAG_CSS          0x00000020u /* character select screen (vanilla 9/9/7+Random rects) */
#define MU_RUI_FLAG_SSS          0x00000040u /* stage select screen (Main Stage legal strip + schematic) */
/* Live 3D fighter in the select's doors (docs/redesigned-ui/live-3d.md). Set only with the select on,
 * on a renderer that resolves the tagged copy, outside Clean Replays and the test switch
 * MELEE_TEST_RUI_NO_LIVE3D; the game adds its own session rules (never in a console session, a
 * Friends room, the Slippi online select or a replay). Not part of MU_RUI_FLAG_ALL. */
#define MU_RUI_FLAG_LIVE3D       0x00000080u
#define MU_RUI_FLAG_LIVE3D_STILL 0x00000100u /* Motion Reduced or Off: hold the idle pose's first frame */
/* Bit (MU_RUI_FLAG_LIVE3D_REDRAW0 << slot): the host has no current picture of that door's still model
 * (its texture was recreated or lost, or the last copy never landed), so the game draws it once more.
 * A still model is otherwise drawn once (live-3d.md 3.1 C). Display only, like every flag. */
#define MU_RUI_FLAG_LIVE3D_REDRAW0    0x00000200u
#define MU_RUI_FLAG_LIVE3D_REDRAW_ALL 0x00001E00u
/* v7 screen flags (Phase A & B Main Stage surfaces). */
#define MU_RUI_FLAG_RESULTS      0x00002000u /* post-match results screen (6.12) */
#define MU_RUI_FLAG_RANKED_SETUP 0x00004000u /* ranked set stage strikes/picks screen (6.8) */
#define MU_RUI_FLAG_RANK_REVEAL  0x00008000u /* ranked post-set rating/rank reveal (6.8) */
#define MU_RUI_FLAG_VS_SPLASH    0x00010000u /* online VS splash screen (6.8) */
#define MU_RUI_FLAG_LOADING      0x00020000u /* seamless stage loading band (6.1) */
/* v8 screen flags. The game has no draw hook on these two screens: the overlay covers the vanilla
 * screen with an opaque Main Stage view (vanilla_suppressed stays 0). */
#define MU_RUI_FLAG_RULES        0x00040000u /* VS rules screen (MENU_KIND_RULES) */
#define MU_RUI_FLAG_NAME_ENTRY   0x00080000u /* name entry keyboard (MENU_KIND_NAME_ENTRY) */
#define MU_RUI_FLAG_ALL          (MU_RUI_FLAG_ENABLED | MU_RUI_FLAG_HUD | MU_RUI_FLAG_PAUSE |     \
                                  MU_RUI_FLAG_TITLE | MU_RUI_FLAG_MENUS | MU_RUI_FLAG_CSS |       \
                                  MU_RUI_FLAG_SSS | MU_RUI_FLAG_RESULTS |                         \
                                  MU_RUI_FLAG_RANKED_SETUP | MU_RUI_FLAG_RANK_REVEAL |            \
                                  MU_RUI_FLAG_VS_SPLASH | MU_RUI_FLAG_LOADING |                   \
                                  MU_RUI_FLAG_RULES | MU_RUI_FLAG_NAME_ENTRY)

/* MuRuiCssLive.live_state */
#define MU_RUI_LIVE_NONE    0u
#define MU_RUI_LIVE_LOADING 1u
#define MU_RUI_LIVE_READY   2u
#define MU_RUI_LIVE_FAILED  3u /* the door keeps the portrait */

/* User HUD preference bits published in MuRedesignedUiSnapshot.hud_pref_flags. */
#define MU_RUI_HUD_PREF_HIDE_PERCENTS    0x00000001u
#define MU_RUI_HUD_PREF_HIDE_EMBLEMS     0x00000002u
#define MU_RUI_HUD_PREF_NO_GO_TEXT       0x00000004u
#define MU_RUI_HUD_PREF_HUD_FADE         0x00000008u
#define MU_RUI_HUD_PREF_NANA_PERCENT     0x00000010u
#define MU_RUI_HUD_PREF_PAL_STOCK_ICONS  0x00000020u
#define MU_RUI_HUD_PREF_PLAYER_NICKNAMES 0x00000040u

/* Active high-level screen identified by the game. */
enum MuRuiScreen {
    MU_RUI_SCREEN_NONE         = 0,
    MU_RUI_SCREEN_TITLE        = 1,
    MU_RUI_SCREEN_MAIN_MENU    = 2,
    MU_RUI_SCREEN_CSS          = 3,
    MU_RUI_SCREEN_SSS          = 4,
    MU_RUI_SCREEN_MATCH        = 5,
    MU_RUI_SCREEN_RESULTS      = 6,
    MU_RUI_SCREEN_RANKED_SETUP = 7,
    MU_RUI_SCREEN_RANK_REVEAL  = 8,
    MU_RUI_SCREEN_VS_SPLASH    = 9,
    MU_RUI_SCREEN_LOADING      = 10,
    MU_RUI_SCREEN_RULES        = 11,
    MU_RUI_SCREEN_NAME_ENTRY   = 12
};

/* Ranked set / setup step action kind (MuRuiRankedSet.action). */
enum MuRuiRankedAction {
    MU_RUI_RANKED_ACT_NONE       = 0,
    MU_RUI_RANKED_ACT_STRIKE     = 1, /* strike strikes_left stage(s) */
    MU_RUI_RANKED_ACT_PICK_STAGE = 2, /* pick counterpick stage */
    MU_RUI_RANKED_ACT_PICK_CHAR  = 3, /* counterpick character */
    MU_RUI_RANKED_ACT_PICK_COLOR = 4, /* resolve costume collision */
    MU_RUI_RANKED_ACT_WAIT       = 5, /* handshake / loading / waiting */
    MU_RUI_RANKED_ACT_DISCONNECT = 6  /* opponent disconnected */
};

/* CSS header rect indices in MuRedesignedUiSnapshot.css_header_rect[3][4]. */
enum MuRuiCssHeaderRectIdx {
    MU_RUI_CSS_HDR_RECT_MODE  = 0, /* SINGLES / TEAMS mode tab */
    MU_RUI_CSS_HDR_RECT_RULES = 1, /* Rules bar */
    MU_RUI_CSS_HDR_RECT_BACK  = 2  /* Back button */
};

/* Match banner ids (matching Melee's ifStatus_803F9628 element indices + 1). */
enum MuRuiBanner {
    MU_RUI_BANNER_NONE         = 0,
    MU_RUI_BANNER_TIME         = 1, /* element 0 */
    MU_RUI_BANNER_SUDDEN_DEATH = 2, /* element 1 */
    MU_RUI_BANNER_READY        = 3, /* element 3 */
    MU_RUI_BANNER_GO           = 4, /* element 4 */
    MU_RUI_BANNER_GAME         = 5, /* element 5 */
    MU_RUI_BANNER_COMPLETE     = 6, /* element 6 */
    MU_RUI_BANNER_FAILURE      = 7  /* element 7 */
};

/* High-level CSS mode kind so host layouts adapt cleanly across VS, 1P, Training, and Online. */
enum MuRuiCssModeKind {
    MU_RUI_CSS_MODE_VS          = 0,
    MU_RUI_CSS_MODE_1P_CLASSIC  = 1,
    MU_RUI_CSS_MODE_1P_ADVENTURE= 2,
    MU_RUI_CSS_MODE_1P_ALLSTAR  = 3,
    MU_RUI_CSS_MODE_TRAINING    = 4,
    MU_RUI_CSS_MODE_TARGET_TEST = 5,
    MU_RUI_CSS_MODE_HOMERUN     = 6,
    MU_RUI_CSS_MODE_MULTIMAN    = 7,
    MU_RUI_CSS_MODE_ONLINE      = 8,
    MU_RUI_CSS_MODE_EVENT       = 9,
    MU_RUI_CSS_MODE_TOURNAMENT  = 10
};

/* CSS top-header hover / click target ids. */
enum MuRuiCssHeaderHit {
    MU_RUI_CSS_HDR_NONE  = 0,
    MU_RUI_CSS_HDR_BACK  = 1,
    MU_RUI_CSS_HDR_TEAMS = 2, /* SINGLES / DOUBLES mode tab */
    MU_RUI_CSS_HDR_RULES = 3  /* Rules bar (or 1P stocks/difficulty zone) */
};

/* Off-screen fighter edge indicator direction for Match HUD. */
enum MuRuiOffscreenEdge {
    MU_RUI_EDGE_NONE   = 0,
    MU_RUI_EDGE_LEFT   = 1,
    MU_RUI_EDGE_RIGHT  = 2,
    MU_RUI_EDGE_TOP    = 3,
    MU_RUI_EDGE_BOTTOM = 4
};

/* ============================================================================================
 * UNIVERSAL SWISS GRID & CSS / SSS COORDINATE CONTRACT
 *
 * Single source of truth shared by Melee's hit-testing (mncharsel.c / mnstagesel.c /
 * mu_redesigned_ui.c) and the host's Redesigned renderer (menus.inl). All normalized coords
 * (nx, ny) are in [0..1] inside the centered 16:9 Swiss safe frame so hitboxes and visuals
 * match 1:1 to the subpixel on every aspect ratio.
 * ============================================================================================ */

#define MU_RUI_RAIL_LEFT   (0.1235f)
#define MU_RUI_RAIL_RIGHT  (0.8765f)
#define MU_RUI_RAIL_WIDTH  (0.7530f)
#define MU_RUI_TOP_RAIL_Y  (0.1100f)
#define MU_RUI_BOT_RAIL_Y  (0.8910f)
#define MU_RUI_FOOTER_Y    (0.9160f)

/* Canonical 2-row x 13-column Melee Redesigned CSS order (indices into Melee's 26-entry CSSIcon
 * table: 0..24 characters, 25 = Random).
 *
 * Vanilla CSSIcon indices in mncharsel.c (icons_retail[0..25]):
 *   Row 0 (0..8):  Dr.Mario(0), Mario(1), Luigi(2), Bowser(3), Peach(4), Yoshi(5), DK(6), C.Falcon(7), Ganon(8)
 *   Row 1 (9..17): Falco(9), Fox(10), Ness(11), IceClimbers(12), Kirby(13), Samus(14), Zelda(15), Link(16), YLink(17)
 *   Row 2 (18..25): Pichu(18), Pikachu(19), Jigglypuff(20), Mewtwo(21), G&W(22), Marth(23), Roy(24), Random(25)
 *
 * Dave's 2x13 Redesigned roster layout:
 *   Top row (13):    Dr.Mario(0), Mario(1), Luigi(2), Bowser(3), Peach(4), Yoshi(5), DK(6),
 *                    C.Falcon(7), Pikachu(19), Pichu(18), Jigglypuff(20), Mewtwo(21), G&W(22)
 *   Bottom row (13): Falco(9), Fox(10), Ness(11), IceClimbers(12), Kirby(13), Samus(14),
 *                    Link(16), Zelda(15), YLink(17), Ganon(8), Marth(23), Roy(24), Random(25)
 */
#define MU_RUI_CSS_COLS  13
#define MU_RUI_CSS_ROWS  2
#define MU_RUI_CSS_SLOTS 26

static inline uint8_t mu_rui_css_slot_to_icon(int slot)
{
    static const uint8_t map[MU_RUI_CSS_SLOTS] = {
        /* Top row (0..12) */
        0, 1, 2, 3, 4, 5, 6, 7, 19, 18, 20, 21, 22,
        /* Bottom row (13..25) */
        9, 10, 11, 12, 13, 14, 16, 15, 17, 8, 23, 24, 25
    };
    return (slot >= 0 && slot < MU_RUI_CSS_SLOTS) ? map[slot] : 25;
}

static inline int mu_rui_css_icon_to_slot(int icon_idx)
{
    int s;
    for (s = 0; s < MU_RUI_CSS_SLOTS; ++s) {
        if (mu_rui_css_slot_to_icon(s) == icon_idx) return s;
    }
    return -1;
}

/* Melee CSS hand cursor clamps to X in [-35.0, +26.0], Y in [-22.0, +25.0] (mncharsel.c:3218-3237).
 * The visual pointer tip / held puck sits at (hand_x + 2.7, hand_y - 2.0), which spans
 * X in [-32.3, +28.7] (width 61.0) and Y in [-24.0, +23.0] (height 47.0).
 * Mapping tip/puck world coordinates linearly onto [0..1] x [0..1] of the 16:9 safe frame keeps
 * placed pucks, held pucks, reticles, header tabs, door controls, and 2x13 tiles aligned 1:1. */
#define MU_RUI_CSS_HAND_TO_TIP_X  (2.7f)
#define MU_RUI_CSS_HAND_TO_TIP_Y  (-2.0f)
#define MU_RUI_CSS_WORLD_X_MIN    (-32.3f)
#define MU_RUI_CSS_WORLD_X_MAX    (28.7f)
#define MU_RUI_CSS_WORLD_Y_MAX    (23.0f)
#define MU_RUI_CSS_WORLD_Y_MIN    (-24.0f)

/* Normalized 16:9 safe-frame bounds for Redesigned CSS regions (matching design_spec.md 4.3). */
#define MU_RUI_CSS_HDR_NY0        (0.040f)
#define MU_RUI_CSS_HDR_NY1        (0.115f)
#define MU_RUI_CSS_HDR_TEAMS_NX0  (0.215f)
#define MU_RUI_CSS_HDR_TEAMS_NX1  (0.440f)
#define MU_RUI_CSS_HDR_RULES_NX0  (0.540f)
#define MU_RUI_CSS_HDR_RULES_NX1  (0.815f)
#define MU_RUI_CSS_HDR_BACK_NX0   (0.820f)
#define MU_RUI_CSS_HDR_BACK_NX1   (0.910f)

#define MU_RUI_CSS_NAMEPLATE_NY0  (0.608f)
#define MU_RUI_CSS_NAMEPLATE_NY1  (0.652f)
#define MU_RUI_CSS_ROSTER_NY_TOP  (0.665f)

#define MU_RUI_CSS_GRID_NX0       (0.165f)
#define MU_RUI_CSS_GRID_NX1       (0.835f)
#define MU_RUI_CSS_GRID_NY0       (0.686f)
#define MU_RUI_CSS_GRID_NY1       (0.853f)

/* Exact Melee CSS world-space bounds for the 2x13 roster strip (derived from GRID_NX/NY above):
 *   LEFT   = -32.3 + 0.165 * 61.0 = -22.235
 *   RIGHT  = -32.3 + 0.835 * 61.0 = +18.635
 *   TOP    =  23.0 - 0.686 * 47.0 =  -9.242
 *   BOTTOM =  23.0 - 0.853 * 47.0 = -17.091
 *   ROSTER_WORLD_TOP = 23.0 - 0.665 * 47.0 = -8.255 (1.0 world-unit cushion above row 0). */
#define MU_RUI_CSS_GRID_LEFT         (-22.235f)
#define MU_RUI_CSS_GRID_RIGHT        (18.635f)
#define MU_RUI_CSS_GRID_TOP          (-9.242f)
#define MU_RUI_CSS_GRID_BOTTOM       (-17.091f)
#define MU_RUI_CSS_ROSTER_WORLD_TOP  (-8.255f)
#define MU_RUI_CSS_NAMEPLATE_WORLD_TOP (-5.576f)
#define MU_RUI_CSS_NAMEPLATE_WORLD_BOT (-7.644f)

static inline float mu_rui_css_world_to_nx(float wx)
{
    return (wx - MU_RUI_CSS_WORLD_X_MIN) / (MU_RUI_CSS_WORLD_X_MAX - MU_RUI_CSS_WORLD_X_MIN);
}

static inline float mu_rui_css_world_to_ny(float wy)
{
    return (MU_RUI_CSS_WORLD_Y_MAX - wy) / (MU_RUI_CSS_WORLD_Y_MAX - MU_RUI_CSS_WORLD_Y_MIN);
}

static inline float mu_rui_css_nx_to_world(float nx)
{
    return MU_RUI_CSS_WORLD_X_MIN + nx * (MU_RUI_CSS_WORLD_X_MAX - MU_RUI_CSS_WORLD_X_MIN);
}

static inline float mu_rui_css_ny_to_world(float ny)
{
    return MU_RUI_CSS_WORLD_Y_MAX - ny * (MU_RUI_CSS_WORLD_Y_MAX - MU_RUI_CSS_WORLD_Y_MIN);
}

/* True when a CSS tip/puck world Y lies in the lower-third Redesigned roster zone
 * (replaces vanilla mncharsel.c's hardcoded `Y >= 0.2f` check when mu_rui_css_active() is true). */
static inline int mu_rui_css_in_roster_zone(float tip_wy)
{
    return tip_wy <= MU_RUI_CSS_ROSTER_WORLD_TOP ? 1 : 0;
}

/* Normalized [nx0, ny0, nx1, ny1] hit cell for 2x13 CSS slot 0..25. */
static inline void mu_rui_css_slot_rect_norm(int slot, float* nx0, float* ny0, float* nx1, float* ny1)
{
    const int row = (slot >= 0 && slot < MU_RUI_CSS_SLOTS) ? (slot / MU_RUI_CSS_COLS) : 0;
    const int col = (slot >= 0 && slot < MU_RUI_CSS_SLOTS) ? (slot % MU_RUI_CSS_COLS) : 0;
    const float cell_w = (MU_RUI_CSS_GRID_NX1 - MU_RUI_CSS_GRID_NX0) / (float) MU_RUI_CSS_COLS;
    const float cell_h = (MU_RUI_CSS_GRID_NY1 - MU_RUI_CSS_GRID_NY0) / (float) MU_RUI_CSS_ROWS;
    if (nx0) *nx0 = MU_RUI_CSS_GRID_NX0 + (float) col * cell_w;
    if (nx1) *nx1 = MU_RUI_CSS_GRID_NX0 + (float) (col + 1) * cell_w;
    if (ny0) *ny0 = MU_RUI_CSS_GRID_NY0 + (float) row * cell_h;
    if (ny1) *ny1 = MU_RUI_CSS_GRID_NY0 + (float) (row + 1) * cell_h;
}

/* Normalized horizontal span [nx0, nx1] for CSS door/nameplate `door` under 1-, 2-, or 4-door layout. */
static inline void mu_rui_css_door_nx(int door, int door_count, float* nx0, float* nx1)
{
    float x0 = MU_RUI_RAIL_LEFT;
    float x1 = MU_RUI_RAIL_RIGHT;
    if (door_count <= 1) {
        x0 = MU_RUI_RAIL_LEFT;
        x1 = 0.465f;
    } else if (door_count == 2) {
        if (door <= 0) {
            x0 = MU_RUI_RAIL_LEFT;
            x1 = 0.465f;
        } else {
            x0 = 0.535f;
            x1 = MU_RUI_RAIL_RIGHT;
        }
    } else {
        const float gap = 0.016f;
        const float w = (MU_RUI_RAIL_WIDTH - 3.0f * gap) * 0.25f;
        const int idx = (door < 0) ? 0 : (door > 3 ? 3 : door);
        x0 = MU_RUI_RAIL_LEFT + (float) idx * (w + gap);
        x1 = x0 + w;
    }
    if (nx0) *nx0 = x0;
    if (nx1) *nx1 = x1;
}

/* Splits a CSS door's nameplate [nx0, nx1] into 3 interactive sub-regions:
 *   [nx0 .. toggle_x1]     : HMN / CPU / OPEN port toggle
 *   [toggle_x1 .. tag_x1]  : Nametag dropdown (HMN offline) or CPU Lv / Handicap slider (CPU)
 *   [tag_x1 .. nx1]        : Team color cycle (Teams mode, right over the triple-bar stripes) */
static inline void mu_rui_css_door_subzones(int door, int door_count,
                                            float* out_nx0, float* out_toggle_x1,
                                            float* out_tag_x1, float* out_nx1)
{
    float x0 = 0.0f, x1 = 0.0f, w = 0.0f;
    mu_rui_css_door_nx(door, door_count, &x0, &x1);
    w = x1 - x0;
    if (out_nx0) *out_nx0 = x0;
    if (out_toggle_x1) *out_toggle_x1 = x0 + w * 0.28f;
    if (out_tag_x1) *out_tag_x1 = x0 + w * 0.80f;
    if (out_nx1) *out_nx1 = x1;
}

/* Hit-tests CSS top header controls in tip world coordinates; returns enum MuRuiCssHeaderHit. */
static inline int mu_rui_css_hit_header(float tip_wx, float tip_wy)
{
    const float nx = mu_rui_css_world_to_nx(tip_wx);
    const float ny = mu_rui_css_world_to_ny(tip_wy);
    if (ny < 0.0f || ny > MU_RUI_CSS_HDR_NY1) return MU_RUI_CSS_HDR_NONE;
    if (nx >= MU_RUI_CSS_HDR_BACK_NX0) return MU_RUI_CSS_HDR_BACK;
    if (nx >= MU_RUI_CSS_HDR_RULES_NX0 && nx <= MU_RUI_CSS_HDR_RULES_NX1) return MU_RUI_CSS_HDR_RULES;
    if (nx >= MU_RUI_CSS_HDR_TEAMS_NX0 && nx <= MU_RUI_CSS_HDR_TEAMS_NX1) return MU_RUI_CSS_HDR_TEAMS;
    return MU_RUI_CSS_HDR_NONE;
}

/* ---- Stage Select Screen (SSS) Canonical Order & Normalized Bounds ---- */

/* Canonical SSS primary competitive strip order (indices into mnStageSel_803F06D0[0..29]):
 *   29: Random
 *   25: Final Destination (stkind 0x20)
 *   24: Battlefield (stkind 0x1F)
 *   6:  Yoshi's Story (stkind 0x08)
 *   26: Dream Land 64 (stkind 0x1C)
 *   8:  Fountain of Dreams (stkind 0x02)
 *   18: Pokemon Stadium (stkind 0x03) — Counterpick
 */
#define MU_RUI_SSS_PRIMARY_COUNT 7
static inline uint8_t mu_rui_sss_primary_icon(int slot)
{
    static const uint8_t map[MU_RUI_SSS_PRIMARY_COUNT] = { 29, 25, 24, 6, 26, 8, 18 };
    return (slot >= 0 && slot < MU_RUI_SSS_PRIMARY_COUNT) ? map[slot] : 29;
}

/* Remaining 23 Melee stages shown on the compact secondary strip below. */
#define MU_RUI_SSS_EXTRA_COUNT 23
static inline uint8_t mu_rui_sss_extra_icon(int slot)
{
    static const uint8_t map[MU_RUI_SSS_EXTRA_COUNT] = {
        0, 1, 2, 3, 4, 5, 7, 9, 10, 11, 12, 13, 14, 15, 16, 17, 19, 20, 21, 22, 23, 27, 28
    };
    return (slot >= 0 && slot < MU_RUI_SSS_EXTRA_COUNT) ? map[slot] : 0;
}

/* Melee SSS cursor world clamps (mnstagesel.c:1074-1086): X in [-27, +27], Y in [-19, +19]. */
#define MU_RUI_SSS_WORLD_X_MIN (-27.0f)
#define MU_RUI_SSS_WORLD_X_MAX (27.0f)
#define MU_RUI_SSS_WORLD_Y_MAX (19.0f)
#define MU_RUI_SSS_WORLD_Y_MIN (-19.0f)

/* Main Stage SSS layout bounds in normalized 16:9 safe frame (DIRECTION.md 6.7):
 * primary nx 0.0573..0.9427 (x 110..1810u), ny 0.5537..0.7259 (y 598..784u),
 * inner gap 0.00625 (12u), group gap 0.0146 (28u); secondary ny 0.7741..0.9056 (y 836..978u). */
#define MU_RUI_SSS_PRI_NX0       (0.0573f)
#define MU_RUI_SSS_PRI_NX1       (0.9427f)
#define MU_RUI_SSS_PRI_NY0       (0.5537f)
#define MU_RUI_SSS_PRI_NY1       (0.7259f)
#define MU_RUI_SSS_PRI_GAP_INNER (0.00625f)
#define MU_RUI_SSS_PRI_GAP_GROUP (0.0146f)
#define MU_RUI_SSS_SEC_NX0       (0.0573f)
#define MU_RUI_SSS_SEC_NX1       (0.9427f)
#define MU_RUI_SSS_SEC_NY0       (0.7741f)
#define MU_RUI_SSS_SEC_NY1       (0.9056f)

static inline float mu_rui_sss_world_to_nx(float wx)
{
    return (wx - MU_RUI_SSS_WORLD_X_MIN) / (MU_RUI_SSS_WORLD_X_MAX - MU_RUI_SSS_WORLD_X_MIN);
}

static inline float mu_rui_sss_world_to_ny(float wy)
{
    return (MU_RUI_SSS_WORLD_Y_MAX - wy) / (MU_RUI_SSS_WORLD_Y_MAX - MU_RUI_SSS_WORLD_Y_MIN);
}

/* Normalized [nx0, ny0, nx1, ny1] rectangle for primary SSS slot 0..6 (RANDOM | 5 NEUTRAL | CP). */
static inline void mu_rui_sss_primary_rect_norm(int slot, float* nx0, float* ny0, float* nx1, float* ny1)
{
    const float span = MU_RUI_SSS_PRI_NX1 - MU_RUI_SSS_PRI_NX0;
    const float g_inner = MU_RUI_SSS_PRI_GAP_INNER;
    const float g_group = MU_RUI_SSS_PRI_GAP_GROUP;
    const float cw = (span - 4.0f * g_inner - 2.0f * g_group) / (float) MU_RUI_SSS_PRIMARY_COUNT;
    float x0 = MU_RUI_SSS_PRI_NX0;
    if (slot <= 0) {
        x0 = MU_RUI_SSS_PRI_NX0;
    } else if (slot <= 5) {
        x0 = MU_RUI_SSS_PRI_NX0 + cw + g_group + (float) (slot - 1) * (cw + g_inner);
    } else {
        x0 = MU_RUI_SSS_PRI_NX1 - cw;
    }
    if (nx0) *nx0 = x0;
    if (nx1) *nx1 = x0 + cw;
    if (ny0) *ny0 = MU_RUI_SSS_PRI_NY0;
    if (ny1) *ny1 = MU_RUI_SSS_PRI_NY1;
}

/* Normalized [nx0, ny0, nx1, ny1] rectangle for secondary SSS extra stage idx 0..22 (12 + 11 centered). */
static inline void mu_rui_sss_extra_rect_norm(int idx, float* nx0, float* ny0, float* nx1, float* ny1)
{
    const float span = MU_RUI_SSS_SEC_NX1 - MU_RUI_SSS_SEC_NX0;
    const float gx = 0.00521f; /* 10u / 1920u */
    const float gy = 0.00926f; /* 10u / 1080u */
    const float tw = (span - 11.0f * gx) / 12.0f;
    const float rh = (MU_RUI_SSS_SEC_NY1 - MU_RUI_SSS_SEC_NY0 - gy) * 0.5f;
    const int row = (idx >= 12) ? 1 : 0;
    const int col = row ? (idx - 12) : idx;
    const float row_start = row ? (MU_RUI_SSS_SEC_NX0 + (tw + gx) * 0.5f) : MU_RUI_SSS_SEC_NX0;
    const float x0 = row_start + (float) col * (tw + gx);
    const float y0 = MU_RUI_SSS_SEC_NY0 + (float) row * (rh + gy);
    if (nx0) *nx0 = x0;
    if (nx1) *nx1 = x0 + tw;
    if (ny0) *ny0 = y0;
    if (ny1) *ny1 = y0 + rh;
}

/* ============================================================================================
 * SNAPSHOT STRUCTURES
 * ============================================================================================ */

typedef struct MuRuiCssPort {
    uint8_t kind;         /* 0=HMN, 1=CPU, 3=Closed */
    uint8_t sel_icon;     /* 0..25 icon index (25=Random), 0xFF=none */
    uint8_t char_kind;    /* external CharacterKind (0..25), 0xFF=none */
    uint8_t costume;      /* 0..5 */
    uint8_t team;         /* 0=Red, 1=Blue, 2=Green */
    uint8_t cpu_level;    /* 1..9 */
    uint8_t locked;       /* 1 if coin placed / character confirmed */
    uint8_t holding_puck; /* 1 if cursor currently holds coin */
    float hand_x;         /* Melee CSS world X (-35..+26) */
    float hand_y;         /* Melee CSS world Y (-22..+25) */
    float puck_x;         /* coin world X */
    float puck_y;         /* coin world Y */
    char nametag[24];     /* ASCII nametag or online tag */
    /* v2 extended CSS port state */
    uint8_t costume_count;       /* exact costume count (4, 5, or 6) from gm_GetNumCostumesForCKind */
    uint8_t cpu_slider_open;     /* 1 while dragging CPU level slider */
    uint8_t handicap_active;     /* 1 while handicap slider is visible / held */
    uint8_t handicap_level;      /* 1..9 when handicap is enabled */
    uint8_t tag_dropdown_open;   /* 1 while CSS nametag picker list is open */
    uint8_t tag_dropdown_sel;    /* highlighted index inside tag_dropdown_entries */
    uint8_t tag_dropdown_count;  /* valid rows populated in tag_dropdown_entries (0..8) */
    uint8_t tag_dropdown_scroll; /* scroll offset into saved nametag list */
    char tag_dropdown_entries[8][12];
    /* v7 vanilla CSS port metadata */
    uint8_t hover_icon;          /* 0..25 icon index under cursor/puck, 0xFF=none */
    uint8_t is_local;            /* 1 if controlled locally (always 1 offline; local seat online) */
    uint8_t connected;           /* 1 if controller plugged in or online peer connected */
    uint8_t pad_v7;
} MuRuiCssPort;

typedef struct MuRuiHudPlayer {
    uint8_t present;
    uint8_t is_cpu;
    uint8_t char_kind;    /* external CharacterKind 0..25, 0xFF=unknown */
    uint8_t costume;      /* 0..5 */
    int8_t team;          /* -1 not teams, 0=Red, 1=Blue, 2=Green */
    uint8_t stocks;       /* remaining stocks (0..99) */
    uint8_t alive;        /* 1 if active fighter exists */
    uint8_t hitstun;      /* 1 if in hitlag or damage state (drives subtle hit-shake) */
    int16_t damage;       /* displayed integer percent */
    int16_t nana_damage;  /* -1 if no Nana in play */
    float damage_exact;   /* exact float percent */
    float tag_x;          /* 640x480 screen X (NaN if none) */
    float tag_y;          /* 640x480 screen Y (NaN if none) */
    uint8_t tag_visible;  /* 1 if over-fighter P1/P2 marker is visible */
    /* v2 extended HUD player state */
    uint8_t is_ko_respawning; /* 1 while dead / on respawn halo so % hides cleanly on KO */
    uint8_t offscreen_edge;   /* enum MuRuiOffscreenEdge (0=onscreen, 1=L, 2=R, 3=T, 4=B) */
    uint8_t cpu_level;        /* v3: 1..9 for a CPU, 0 for a human */
    float offscreen_x;        /* 640x480 or normalized edge anchor when offscreen_edge != 0 */
    float offscreen_y;
    char name[28];            /* ASCII nametag or online nickname */
} MuRuiHudPlayer;

/* v4 per-player additions, published in a separate array so MuRuiHudPlayer keeps its v3 layout. */
typedef struct MuRuiHudPlayerExt {
    float lens_x;             /* 640x480 centre of the game's off-screen lens picture (NaN when none) */
    float lens_y;
    float lens_r;             /* lens picture radius in 640x480 units (0 when none) */
    int16_t hp;               /* stamina: remaining HP (-1 when not stamina) */
    int16_t hp_max;           /* stamina: starting HP (0 when not stamina) */
    uint8_t set_games_won;    /* games this port has won in the current set */
    uint8_t lens_edge;        /* enum MuRuiOffscreenEdge the lens sits on (0 when none) */
    uint8_t is_local;         /* v7: 1 if local human seat (always 1 offline for humans) */
    int8_t last_hit_by;       /* v7: 0..3 port of last attacker, -1 if none */
    int16_t score;            /* v7: live non-stock score (Time KOs-falls, Coin count, or Bonus) */
    uint8_t pad_ext_v7[2];
} MuRuiHudPlayerExt;

/* The off-screen lens keep-out (DIRECTION.md 6.10, round 3; review round 3, H26). Two constants in
 * the 1080-unit grid, the same in every layout and aspect because the HUD band is: the ring's outer
 * edge never goes below y 800 (the HUD band), and never above y 110 while the lens centre is within
 * 190u of the frame's centre line (the timer). The game's shim clamps the lens centre to these lines
 * before the lens is drawn (display only), and the overlay's ring is drawn on that same centre.
 * The ring (hud.inl) is 3u void, 6u port colour, 3u void, starting 3u inside the picture's rim, so
 * its outer edge is the picture's radius plus 9u. One 640x480 unit down is 1080 / 480 = 2.25u. */
#define MU_RUI_LENS_RADIUS_480      27.0f    /* the lens picture's radius in 640x480 units */
#define MU_RUI_LENS_RING_OUT_U      9.0f     /* ring outer edge beyond the picture's rim, u */
#define MU_RUI_LENS_FLOOR_U         800.0f   /* ring outer edge never below this */
#define MU_RUI_LENS_CEIL_U          110.0f   /* ...nor above this near the centre line */
#define MU_RUI_LENS_CEIL_HALF_W_U   190.0f   /* "near": lens centre within this of the centre line */

/* The lens centre's y (640x480) kept clear of the HUD band and the timer; `dx_u` is the centre's
 * distance from the frame's centre line in u. */
static inline float mu_rui_lens_keep_out_y(float y480, float dx_u)
{
    const float u_per_480 = 1080.0f / 480.0f;
    const float outer_u = MU_RUI_LENS_RADIUS_480 * u_per_480 + MU_RUI_LENS_RING_OUT_U;
    const float lowest = (MU_RUI_LENS_FLOOR_U - outer_u) / u_per_480;
    const float highest = (MU_RUI_LENS_CEIL_U + outer_u) / u_per_480;
    if (y480 > lowest) y480 = lowest;
    if ((dx_u < 0.0f ? -dx_u : dx_u) <= MU_RUI_LENS_CEIL_HALF_W_U && y480 < highest) y480 = highest;
    return y480;
}

/* What a door's live fighter shows (docs/redesigned-ui/live-3d.md 3.3). */
typedef struct MuRuiCssLive {
    uint8_t live_state;    /* MU_RUI_LIVE_* */
    uint8_t live_kind;     /* external kind the slot shows, 0xFF none */
    uint8_t live_costume;
    uint8_t live_anim;     /* 0 holding the first frame, 1 playing */
    uint32_t live_seq;     /* rises on every change */
} MuRuiCssLive;

/* v7 per-door cursor-world hit rectangles ([0]=left, [1]=right, [2]=top/u, [3]=bottom/d). */
typedef struct MuRuiCssDoorRects {
    float door[4];      /* full door bounding box */
    float toggle[4];    /* HMN / CPU / N/A kind toggle zone */
    float team[4];      /* team color button zone */
    float tag[4];       /* nametag dropdown trigger zone */
    float slider[4];    /* CPU level / handicap slider track zone */
} MuRuiCssDoorRects;

/* v7 post-match results per-player entry (DIRECTION.md 6.12). */
typedef struct MuRuiResultsPlayer {
    uint8_t present;        /* 1 if slot participated */
    uint8_t port;           /* 0..3 */
    uint8_t placing;        /* 0=1st, 1=2nd, 2=3rd, 3=4th (team placing when is_teams) */
    uint8_t char_kind;      /* external CharacterKind 0..25, 0xFF=none */
    uint8_t costume;        /* 0..5 */
    int8_t team;            /* -1 if not teams, else 0=Red, 1=Blue, 2=Green */
    uint8_t is_cpu;         /* 1 if CPU */
    uint8_t stocks_left;    /* remaining stocks at match end */
    int16_t kos;            /* KOs scored */
    int16_t falls;          /* non-SD falls suffered (matches vanilla Results row 2) */
    int16_t self_destructs; /* self-destructs */
    int16_t score;          /* final match score (Time/Coin/Bonus/Stock) */
    uint32_t damage_dealt;  /* total damage dealt */
    uint32_t damage_taken;  /* total damage taken */
    char name[28];          /* ASCII nametag or online nickname */
} MuRuiResultsPlayer;

/* v7 post-match results screen snapshot block (populated on MU_RUI_SCREEN_RESULTS). */
typedef struct MuRuiResults {
    uint8_t valid;                  /* 1 when populated */
    uint8_t count;                  /* number of participating players (0..4) */
    uint8_t stage_kind;             /* external stage kind */
    uint8_t match_mode;             /* 0=Time, 1=Stock, 2=Coin, 3=Stamina, 4=Bonus */
    uint8_t is_teams;               /* 1 if teams match */
    uint8_t no_contest;             /* 1 if match was canceled / no contest */
    uint8_t is_online;              /* 1 if online match */
    uint8_t is_ranked;              /* 1 if ranked match with valid rating delta */
    int8_t winner_port;             /* 0..3 winning port, -1 if teams/tie/no_contest */
    int8_t winner_team;             /* 0..2 winning team, -1 if FFA/tie/no_contest */
    uint8_t pad_res[2];
    uint32_t duration_centiseconds; /* match duration in centiseconds */
    float rating_before;            /* ranked rating before set (NaN if not ranked) */
    float rating_after;             /* ranked rating after set (NaN if not ranked) */
    MuRuiResultsPlayer players[4];  /* indexed by port 0..3 */
} MuRuiResults;

/* v7 player identity block for Ranked Set, Rank Reveal, and VS Splash (DIRECTION.md 6.8). */
typedef struct MuRuiRankedPlayer {
    uint8_t present;
    uint8_t port;           /* 0..3 */
    uint8_t char_kind;      /* external CharacterKind 0..25, 0xFF=none */
    uint8_t costume;        /* 0..5 */
    int8_t team;            /* -1 if singles, else 0=Red, 1=Blue, 2=Green */
    uint8_t rank_tier;      /* 0=none, 1=Bronze..5=Diamond, 6=Grandmaster */
    uint8_t rank_div;       /* 1..4 division (0 for none/GM) */
    uint8_t rank_id;        /* Slippi 0..19 rank index (0=PENDING..19=GRANDMASTER) */
    float rating;           /* rating (NaN if unplaced/unknown) */
    char name[28];          /* display name / tag */
    char code[16];          /* connect code e.g. "ROOK#88" */
    char rank_label[24];    /* e.g. "GOLD 2", "GRANDMASTER", "PENDING" */
} MuRuiRankedPlayer;

/* v7 ranked set, rank reveal, and VS splash block (DIRECTION.md 6.8). */
typedef struct MuRuiRankedSet {
    uint8_t valid;                  /* 1 when populated */
    uint8_t game_num;               /* 1-based current game in set (0 if not in a set) */
    uint8_t best_of;                /* e.g. 3 for Bo3 (0 if not in a set) */
    uint8_t local_port;             /* local player's index (0..3) */
    uint8_t whose_turn;             /* 0 or 1 active player in setup, 0xFF if none */
    uint8_t action;                 /* enum MuRuiRankedAction */
    uint8_t strikes_left;           /* remaining strikes required in current step */
    uint8_t stage_count;            /* 5 (game 1 starters) or 6 (game 2+ counterpicks) */
    uint8_t stage_cursor;           /* highlighted index in stage_kinds[0..stage_count-1], 0xFF=none */
    uint8_t stage_kinds[6];         /* external stage IDs in policy UI order */
    uint8_t struck_mask[2];         /* bit k = player p struck stage_kinds[k] */
    uint8_t struck_all_mask;        /* bit k = stage_kinds[k] is struck (by either player) */
    uint8_t draft_mask;             /* bit k = local player's tentative unsubmitted strike */
    uint8_t dsr_mask;               /* bit k = stage_kinds[k] blocked by DSR */
    uint8_t picked_stage_kind;      /* finalized stage ID (0xFF until chosen; also VS splash stage) */
    uint8_t frozen_stadium;         /* 1 if Frozen Pokemon Stadium is active */
    uint8_t is_teams;               /* 1 for 2v2 Doubles VS Splash */
    uint8_t player_count;           /* 2 for 1v1 Ranked/Splash, up to 4 for Doubles Splash */
    uint8_t score[2];               /* set games won by seat 0 and seat 1 */
    int16_t seconds_left;           /* setup step countdown seconds remaining, -1 when none */
    /* Rank reveal fields (MU_RUI_SCREEN_RANK_REVEAL or post-set Online CSS) */
    uint8_t reveal_active;          /* 1 while rank reveal animation is active */
    uint8_t reveal_status;          /* 0=none, 1=recording, 2=recorded, 3=unrated, 4=error */
    uint8_t reveal_old_rank_id;     /* Slippi 0..19 before */
    uint8_t reveal_new_rank_id;     /* Slippi 0..19 after */
    uint8_t reveal_old_tier;        /* 0..6 tier before */
    uint8_t reveal_new_tier;        /* 0..6 tier after */
    uint8_t reveal_placed;          /* 1 if placed */
    uint8_t reveal_matches;         /* placement matches completed */
    uint16_t reveal_frame;          /* current animation frame */
    uint16_t reveal_duration;       /* total animation frames */
    float reveal_old_rating;        /* rating before (NaN if unrated) */
    float reveal_new_rating;        /* rating after (NaN if unrated) */
    char reveal_old_label[24];      /* e.g. "GOLD 1" */
    char reveal_new_label[24];      /* e.g. "GOLD 2" */
    char reveal_note[48];           /* e.g. "PROMOTED TO", "RANKED RESULT", or unrated reason */
    MuRuiRankedPlayer players[4];   /* players[0..1] for Ranked Set, [0..3] for Doubles Splash */
} MuRuiRankedSet;

/* v8 Rules screen block (mnmainrule.c; MU_RUI_SCREEN_RULES). Read from the screen's working copy
 * and GameRules / GamePrefs; never written. Row order is the vanilla screen's. */
#define MU_RUI_RULES_ROWS 7
enum MuRuiRulesRow {
    MU_RUI_RULES_ROW_MODE     = 0, /* Time / Stock / Coin / Bonus */
    MU_RUI_RULES_ROW_LIMIT    = 1, /* time limit, or stock count in Stock */
    MU_RUI_RULES_ROW_HANDICAP = 2,
    MU_RUI_RULES_ROW_DAMAGE   = 3,
    MU_RUI_RULES_ROW_STAGE    = 4, /* hidden in Tournament */
    MU_RUI_RULES_ROW_ITEMS    = 5, /* opens Item Switch */
    MU_RUI_RULES_ROW_EXTRA    = 6  /* opens Additional Rules */
};
typedef struct MuRuiRules {
    uint8_t valid;            /* 1 when populated */
    uint8_t mode;             /* 0=Time, 1=Stock, 2=Coin, 3=Bonus */
    uint8_t stock_count;      /* 1..99 */
    uint8_t time_limit;       /* minutes 0..99 (0 = no limit) */
    uint8_t handicap;         /* 0=Off, 1=Auto, 2=On */
    uint8_t damage_ratio;     /* tenths: 5..20 (x0.5..x2.0) */
    uint8_t stage_sel;        /* 0=On (pick), 1=Random, 2=Ordered, 3=Turns, 4=Loser */
    uint8_t cursor_row;       /* enum MuRuiRulesRow */
    uint8_t row_hidden_mask;  /* bit i: row i is not offered (Tournament hides the stage row) */
    uint8_t handicap_auto_ok; /* 0 when Auto is skipped (entered from the CSS) */
    uint8_t item_freq;        /* 0xFF=Off, 0..4 = Very Low..Very High */
    uint8_t items_on_count;   /* items switched on in the Item Switch (0..64) */
    uint8_t friendly_fire;    /* Additional Rules values, read-only */
    uint8_t pause;
    uint8_t score_display;
    int8_t sd_penalty;
    uint8_t stock_time_limit; /* minutes, 0 = none */
    uint8_t anim_state;       /* screen's own state: 0 idle, 1/3 entering, 2/4 leaving */
    uint8_t is_tournament;
    uint8_t pad_rules;
} MuRuiRules;

/* v8 Name Entry block (mnnamenew.c; MU_RUI_SCREEN_NAME_ENTRY). */
#define MU_RUI_NAME_KEYS     50   /* 10 columns x 5 rows */
#define MU_RUI_NAME_SEL_BACK  0x32
#define MU_RUI_NAME_SEL_HIRA  0x33
#define MU_RUI_NAME_SEL_KATA  0x34
#define MU_RUI_NAME_SEL_ABC   0x35
#define MU_RUI_NAME_SEL_ERASE 0x36
#define MU_RUI_NAME_SEL_RANDOM 0x37
#define MU_RUI_NAME_SEL_OK    0x38 /* 0x38 and 0x39 both confirm */
typedef struct MuRuiNameEntry {
    uint8_t valid;            /* 1 when populated */
    uint8_t mode;             /* 0=Hiragana, 1=Katakana, 2=English */
    uint8_t cursor_pos;       /* 0..max_len-1: the slot the next glyph goes to */
    uint8_t max_len;          /* 4 (vanilla) or 8 (Slippi connect code) */
    uint8_t selection;        /* 0..49 a key, else MU_RUI_NAME_SEL_* */
    uint8_t key_row;          /* 0..4 (top first) when selection < 50, else 0xFF */
    uint8_t key_col;          /* 0..9 (left first) when selection < 50, else 0xFF */
    uint8_t text_len;         /* glyphs entered (0..max_len) */
    uint8_t variant_open;     /* 1 while the kana variant picker is up */
    uint8_t variant_sel;      /* highlighted variant */
    uint8_t code_mode;        /* 1 in Slippi connect-code entry */
    uint8_t hash_key;         /* 1 when key 2 of the English map is '#' (Slippi) */
    uint8_t port;             /* controlling port 0..3, 4 = any */
    uint8_t saved_count;      /* names saved on the memory card (0..120) */
    uint8_t saved_shown;      /* rows filled in saved_names (0..8) */
    uint8_t pad_name;
    uint8_t glyph_kana_mask;  /* bit i: text slot i holds a kana glyph (shown as '*' in text) */
    uint8_t pad_name2[3];
    char text[12];            /* ASCII (full-width folded), '*' for a kana glyph */
    char saved_names[8][12];  /* first saved names in slot order, ASCII */
} MuRuiNameEntry;

/* English keyboard of the vanilla name entry, rows top first, columns left first (key index
 * = (9 - col) * 5 + row). ' ' is a blank key. Slippi turns key 2 (row 2, col 9) into '#'. */
static inline char mu_rui_name_key_char(int row, int col)
{
    static const char rows[5][11] = { "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ    ", "0123456789", "-+=!?@%&$." };
    return (row >= 0 && row < 5 && col >= 0 && col < 10) ? rows[row][col] : ' ';
}

typedef struct MuRedesignedUiSnapshot {
    uint32_t valid;
    uint32_t snapshot_version; /* MU_RUI_SNAPSHOT_VERSION (9) */
    uint32_t frame_counter;
    uint32_t active_flags;     /* MU_RUI_FLAG_* currently active on this frame */
    uint8_t screen;            /* enum MuRuiScreen */
    uint8_t scene_major;
    uint8_t scene_minor;
    uint8_t is_online;
    uint8_t online_mode;       /* Slippi mode: 0 Ranked, 1 Unranked, 2 Direct, 3 Teams, 4 Party */
    uint8_t is_training;
    uint8_t is_replay;
    uint8_t vanilla_suppressed;/* 1 when the game skipped drawing vanilla UI for this screen */

    /* Title screen */
    uint8_t title_ready;
    uint8_t title_intro_active;
    /* v9 (the start screens' port chips, title-round3 audit section 5): bits 0-3 = port n has a device
     * bound and present; MU_RUI_TITLE_PADS_VALID = the game published them (0: draw no chips). */
    uint8_t title_pad_mask;
    /* v9: the port that pressed START on the title (-1: none yet). Kept while the main menu is up. */
    int8_t title_start_port;

    /* Main menu & submenus */
    uint8_t menu_kind;         /* Melee MenuKind */
    uint8_t menu_prev;
    uint8_t menu_selection;    /* currently highlighted row */
    uint8_t menu_item_count;
    uint8_t menu_entering;
    uint8_t menu_supported;    /* 1 if Redesigned UI draws this MenuKind cleanly */
    uint8_t menu_online_page;  /* 0=YouGame/Primary, 1=Slippi */
    uint8_t menu_online_sub;   /* packed online slider / page-flip hints */
    uint32_t menu_item_mask;   /* bit i set if row i is unlocked / visible */
    char menu_online_tag[48];  /* live player tag / rating for bottom-right footer slot */
    /* v2 dynamic menu & online page state */
    uint8_t menu_row_count;          /* real live row count (overrides static menu_def when > 0) */
    uint8_t menu_row_disabled_mask;  /* bit i set if row i is visible but disabled */
    uint8_t menu_row_coming_soon_mask; /* bit i set if row i displays an inline Coming Soon badge */
    uint8_t menu_online_connected;   /* 1 when signed in / online connected (drives emerald pulse dot) */
    uint8_t menu_row_has_slider[8];  /* 1 if row i has Left/Right cycling values */
    char menu_row_labels[8][32];     /* dynamic row titles (e.g. live YouGame/Slippi rows) */
    char menu_row_descs[8][96];      /* dynamic row descriptions */
    char menu_row_slider_text[8][36];/* live slider label (e.g. "YouGame | Both | Slippi") */
    char menu_breadcrumb[64];        /* path to this menu's parent (e.g. "MAIN MENU / 1-P MODE") */
    char menu_notice[128];           /* live online/sign-in notice (e.g. pages_notice) */

    /* Character Select Screen (CSS) */
    uint8_t css_active;
    uint8_t css_ready_to_fight;
    uint8_t css_is_teams;
    uint8_t css_match_type;
    uint8_t css_mode;          /* 0=Time, 1=Stock, 2=Coin, 3=Bonus */
    uint8_t css_stocks;
    uint8_t css_time_minutes;
    uint8_t css_door_count;    /* 1=1P/Online, 2=Training/1v1, 4=VS 4P */
    uint8_t css_is_mex;        /* 1 -> fall back to vanilla CSS */
    uint8_t css_ready_timer;
    /* v2 extended CSS state */
    uint8_t css_mode_kind;         /* enum MuRuiCssModeKind */
    uint8_t css_hover_header;      /* enum MuRuiCssHeaderHit */
    uint8_t css_1p_difficulty;     /* 0..4 (Very Easy..Very Hard) */
    uint8_t css_1p_stocks;         /* 1..5 */
    uint8_t css_is_online;         /* 1 on Slippi / YouGame online CSS */
    uint8_t css_online_searching;  /* 1 while actively searching for opponent */
    uint8_t css_online_can_warmup; /* 1 when Hold L+R Warm-Up is available */
    uint8_t css_pad_v2[3];
    uint32_t css_unlocked_mask;    /* bit i = CSSIcon i unlocked */
    char css_online_mode[32];      /* e.g. "RANKED", "UNRANKED", "DIRECT", "TEAMS" */
    char css_online_status[96];    /* live matchmaking status / error text */
    char css_online_opp_tag[32];   /* matched opponent tag or connect code */
    char css_online_local_tag[32]; /* local player tag / connect code */
    char css_online_rank[32];      /* live Ranked tier / ELO string */
    char css_online_chat[64];      /* latest quick-chat line */
    MuRuiCssPort css_ports[4];

    /* Stage Select Screen (SSS) */
    uint8_t sss_active;
    uint8_t sss_is_mex;        /* 1 -> fall back to vanilla SSS */
    uint8_t sss_confirmed;
    uint8_t sss_loading;
    uint8_t sss_hovered_index; /* 0..28 stage, 29=Random, 30=None */
    uint8_t sss_hovered_stkind;
    uint8_t sss_frozen_stadium;
    /* v2 extended SSS state */
    uint8_t sss_strike_enabled;        /* 1 when X stage striking is enabled */
    uint8_t sss_frozen_toggle_enabled; /* 1 when Y Frozen Stadium toggle is enabled */
    uint8_t sss_is_online;             /* 1 in online SSS */
    uint8_t sss_hover_valid;           /* 1 when cursor currently rests on a stage card */
    uint8_t sss_pad_v2;
    uint32_t sss_unlocked_mask;/* bit i = stage icon i unlocked */
    uint32_t sss_struck_mask;  /* bit i = stage icon i struck/banned */
    float sss_cursor_x;        /* Melee SSS world X (-27..+27) */
    float sss_cursor_y;        /* Melee SSS world Y (-19..+19) */

    /* Match HUD & Pause */
    uint8_t match_active;
    uint8_t match_paused;
    int8_t match_pauser;       /* 0..3 or -1 */
    uint8_t match_pause_flags; /* Melee pause flag bits (1=LRAS, 2=Z, 4=Stick/Camera) */
    uint8_t match_pause_cursor;/* 0=Continue, 1=Restart, 2=Camera, 3=Quit */
    uint8_t match_banner;      /* enum MuRuiBanner */
    uint8_t match_banner_frame;
    uint8_t match_is_teams;
    uint8_t match_is_stock;
    uint8_t match_is_stamina;
    uint8_t stage_kind;
    uint8_t timer_enabled;
    uint8_t timer_hidden;
    uint8_t timer_counts_up;
    uint8_t timer_shows_hours;
    /* v2 extended Match HUD & Pause state */
    uint8_t match_pause_hud_hidden;  /* 1 while holding Z in VS pause to hide HUD cleanly */
    uint8_t match_pause_z_is_retry;  /* 1 in 1P/Event/Target/HRC where Z retries */
    uint8_t match_is_training_pause; /* 1 when DbPauseFlag(2) Training Pause Menu is open */
    uint8_t match_is_training;       /* 1 inside GS_TRAINING */
    uint8_t match_pad_v2;
    uint32_t hud_pref_flags;         /* MU_RUI_HUD_PREF_* bitmask */
    float hud_stock_scale;           /* user stock HUD scale multiplier (1.0f if 0) */
    float hud_damage_scale;          /* user damage HUD scale multiplier (1.0f if 0) */
    int32_t timer_seconds;
    int32_t timer_centiseconds;
    MuRuiHudPlayer hud_players[4];

    /* v3 "Main Stage" match additions (docs/redesigned-ui/DIRECTION.md section 7) */
    uint32_t match_frame;      /* frames since the match started (VsSceneState.frame_count): pause readout */
    int8_t match_winner_port;  /* 0..3 while the GAME banner is up and one port is left standing, else -1 */
    int8_t match_winner_team;  /* 0..2 in teams while the GAME banner is up and one team is left, else -1 */
    uint8_t match_pad_v3[2];

    /* v4 (review round 1): appended only, so a v3 reader still finds every earlier field. */
    MuRuiHudPlayerExt hud_ext[4];
    uint8_t set_best_of;          /* 0 when the match is not part of a set (ranked best of 3: 3) */
    uint8_t match_pause_has_cursor; /* 0: Melee's pause has no cursor (6.11); reserved */
    uint8_t training_row_count;   /* rows of the vanilla Training pause menu while it is open (0..8) */
    uint8_t training_cursor;      /* highlighted row, 0..training_row_count-1 */
    uint8_t training_row_is_action; /* bit i: row i is an action (Reset, Exit) with no value */
    uint8_t training_open_frame;  /* open/close animation frame of the vanilla menu (0..30) */
    uint8_t match_pad_v4[2];
    char training_labels[8][16];  /* upper case (UTF-8), e.g. "SPEED" */
    char training_values[8][20];  /* upper case (UTF-8), e.g. "1/2"; empty for an action row */

    /* v5 (live-3d round 1): the live fighter in each select door, appended so earlier offsets hold. */
    MuRuiCssLive css_live[4];
    uint32_t live3d_sim_us;       /* the module's time on the simulation thread this frame (budget line) */

    /* v6 (live-3d L-B step 0): the camera callback's time on the simulation thread this frame, the
     * model's draws and the host's decode of their commands (budget line l3draw; 0 when nothing drew). */
    uint32_t live3d_draw_us;

    /* v7 (Main Stage Phases A & B): vanilla CSS hit rects, SSS picker/timer, pause camera stick,
     * post-match results, and ranked set / rank reveal / VS splash blocks. */
    uint8_t css_rects_valid;           /* 1 when css_icon_rect/css_door_rect/css_door_zones/css_header_rect are live */
    uint8_t css_items_enabled;         /* 1 if items are enabled in VS rules */
    uint8_t match_pause_camera_active; /* P21: 1 while pauser holds main stick or C-stick past deadzone in pause */
    int8_t sss_picker_port;            /* 0..3 whose stage pick it is, -1 if any/unknown */
    int16_t sss_pick_seconds_left;     /* remaining pick timer in seconds, -1 when none */
    uint8_t pad_v7[2];
    char css_build_tag[24];            /* short ruleset/build tag e.g. "UCF 0.84" or "" */
    float css_icon_rect[26][4];        /* [l, r, u, d] cursor-world hit rects for vanilla icons 0..24 + 25=Random */
    float css_door_rect[4][4];         /* [l, r, u, d] cursor-world rects for doors 0..3 */
    MuRuiCssDoorRects css_door_zones[4]; /* per-door subzone rects (door, toggle, team, tag, slider) */
    float css_header_rect[3][4];       /* [l, r, u, d] for MU_RUI_CSS_HDR_RECT_{MODE,RULES,BACK} */
    MuRuiResults results;              /* populated on MU_RUI_SCREEN_RESULTS */
    MuRuiRankedSet ranked_set;         /* populated on RANKED_SETUP, RANK_REVEAL, VS_SPLASH */

    /* v8 (Wave 2C): Rules and Name Entry screens, and the results tab input. Appended only. */
    MuRuiRules rules;                  /* populated on MU_RUI_SCREEN_RULES */
    MuRuiNameEntry name_entry;         /* populated on MU_RUI_SCREEN_NAME_ENTRY */
    uint8_t results_l_presses;         /* free-running count of L press edges (any port) on the results screen */
    uint8_t results_r_presses;         /* same for R; the host toggles its SUMMARY | ADVANCED tab on a change */
    /* The longest B hold of a hand on the character select, in frames (the game leaves the screen
     * after 30): the BACK blade fills with it. A spare byte, so 0 from older games: no fill. */
    uint8_t css_back_hold;
    uint8_t pad_v8[1];

    /* CSS player-type list (sourceport/game/include/mu_vs_cpu_picker.inc): A on a door's HMN/CPU
     * toggle opens it; the stick moves css_type_menu_choice, A picks, B closes. Appended only. */
    int8_t css_type_menu_door;         /* door the open list is for, -1 when closed */
    int8_t css_type_menu_owner;        /* port whose hand drives the open list */
    uint8_t css_type_menu_choice;      /* highlighted row */
    uint8_t css_type_menu_count;       /* rows in css_type_menu_rows (0..8) */
    char css_type_menu_rows[8][16];    /* "Human", "CPU", "20XX CPU", pros..., "Closed" */
    char css_type_name[4][16];         /* per door: the pro a CPU door plays as, "" for none */
} MuRedesignedUiSnapshot;

#ifdef __cplusplus
}
#endif
#endif
