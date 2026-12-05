/* The select screens in a console session (docs/redesigned-ui/live-3d.md 5.10, reviews/live3d-LA.md X1,
 * reviews/live3d-LB0.md M1): with any session condition true (a console session, a join pending or
 * locked, a join boot, a rollback resimulation, and the test switches that stand in for them), the
 * production mu_rui_css_active() and mu_rui_sss_active() return 0 whatever the seat's flags say, and
 * mu_rui_sync_css_bounds() leaves the select's hit boxes as the vanilla table. The functions are the
 * shipping ones, extracted from shim/mu_redesigned_ui.c; only the game's services are stubbed here.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "mu_redesigned_ui.h"

typedef struct CSSIcon {
    float bound_l, bound_r, bound_u, bound_d;
} CSSIcon;
typedef struct MuRuiSavedBounds {
    float bound_l, bound_r, bound_u, bound_d;
} MuRuiSavedBounds;
static struct {
    uint8_t css_is_mex, css_fallback, sss_is_mex;
    int css_bounds_saved, css_bounds_applied, bounds_log, test_session;
    unsigned int test_session_at;
    MuRuiSavedBounds css_vanilla_bounds[MU_RUI_CSS_SLOTS];
} g_rui = { .bounds_log = 0, .test_session = -1 };

/* The seat's flags and the session conditions. */
static uint32_t fixture_flags;
static int fixture_console, fixture_join_locked, fixture_join_boot, fixture_resim;
static const char* fixture_env_session;
static const char* fixture_env_session_at;
static unsigned int fixture_select_frames;

static uint32_t rui_flags_raw(void) { return fixture_flags; }
static int mu_console_active(void) { return fixture_console; }
static int mu_css_join_locked(void) { return fixture_join_locked; }
static int mu_css_origin_host(int operation) { return operation == 32 ? fixture_join_boot : 0; }
static int mu_online_resim_active(void) { return fixture_resim; }
static int mu_lobby_css(void) { return 0; }
static int mu_ranked_rank_animating(void) { return 0; }
static unsigned int mu_live3d_select_frames(void) { return fixture_select_frames; }
static const char* mu_test_getenv(const char* name)
{
    if (strcmp(name, "MELEE_TEST_RUI_SESSION") == 0) return fixture_env_session;
    if (strcmp(name, "MELEE_TEST_LIVE3D_SESSION_AT") == 0) return fixture_env_session_at;
    return NULL;
}
static void OSReport(const char* fmt, ...) { (void) fmt; }

#include "rui_test_session_body.h"
#include "mu_rui_session_vanilla_body.h"
#include "mu_rui_css_active_body.h"
#include "mu_rui_sss_active_body.h"
#include "rui_bounds_log_body.h"
#include "mu_rui_sync_css_bounds_body.h"

/* v8 blocks: the shipping compose functions for the Rules and Name Entry screens and the results tab's
 * L / R edges (read-only: they only fill the snapshot). */
#define HSD_PAD_R (1 << 5)
#define HSD_PAD_L (1 << 6)
#include "rui_clampi_body.h"
#include "rui_decode_sjis_name_body.h"
#include "rui_rules_compose_body.h"
#include "rui_name_compose_body.h"
#include "rui_count_lr_edges_body.h"

static void test_v8_blocks(void)
{
    MuRuiRules r;
    MuRuiNameEntry n;
    /* mode, time, handicap, damage, stage, stock */
    const int work[6] = { 1, 8, 0, 10, 0, 4 };
    const int timed[6] = { 0, 8, 0, 10, 0, 4 };
    /* Shift-JIS full-width "M", "A", hiragana "a", then the end of the name. */
    static const char slots[] = { (char) 0x82, (char) 0x6C, 0, (char) 0x82, (char) 0x60, 0,
                                  (char) 0x82, (char) 0xA0, 0, 0, 0, 0 };
    uint32_t prev[4] = { 0, 0, 0, 0 }, now[4] = { 0, 0, 0, 0 };
    uint8_t lp = 0, rp = 0;

    assert(MU_RUI_SNAPSHOT_VERSION == 9u);
    assert((MU_RUI_FLAG_ALL & (MU_RUI_FLAG_RULES | MU_RUI_FLAG_NAME_ENTRY)) ==
           (MU_RUI_FLAG_RULES | MU_RUI_FLAG_NAME_ENTRY));

    /* Rules: the limit row on a Stock match edits the stock count, not the time. */
    memset(&r, 0, sizeof r);
    rui_rules_compose(&r, work, MU_RUI_RULES_ROW_LIMIT, 7, 0, 1);
    assert(r.valid == 1 && r.mode == 1 && r.stock_count == 7 && r.time_limit == 8);
    assert(r.cursor_row == MU_RUI_RULES_ROW_LIMIT && r.handicap_auto_ok == 1 && r.row_hidden_mask == 0);
    /* ...and the time on a Time match. */
    memset(&r, 0, sizeof r);
    rui_rules_compose(&r, timed, MU_RUI_RULES_ROW_LIMIT, 3, 0, 0);
    assert(r.mode == 0 && r.time_limit == 3 && r.stock_count == 4 && r.handicap_auto_ok == 0);
    /* The damage row, clamped to x0.5..x2.0; Tournament hides the stage row. */
    memset(&r, 0, sizeof r);
    rui_rules_compose(&r, work, MU_RUI_RULES_ROW_DAMAGE, 40, 1, 1);
    assert(r.damage_ratio == 20 && r.is_tournament == 1 && r.row_hidden_mask == (1u << MU_RUI_RULES_ROW_STAGE));
    /* The Item Switch row leaves every value as the screen holds it. */
    memset(&r, 0, sizeof r);
    rui_rules_compose(&r, work, MU_RUI_RULES_ROW_ITEMS, 0, 0, 1);
    assert(r.cursor_row == MU_RUI_RULES_ROW_ITEMS && r.stock_count == 4 && r.time_limit == 8 && r.damage_ratio == 10);
    printf("v8 rules block: values, hovered row's newest value, hidden rows: PASS\n");

    /* Name entry: full-width letters fold to ASCII, kana shows as '*', the cursor and key grid. */
    memset(&n, 0, sizeof n);
    rui_name_compose(&n, slots, 4, 3, 2, 45);
    assert(n.valid == 1 && n.text_len == 3 && strcmp(n.text, "MA*") == 0 && n.glyph_kana_mask == 0x04);
    assert(n.cursor_pos == 3 && n.max_len == 4 && n.mode == 2);
    assert(n.selection == 45 && n.key_row == 0 && n.key_col == 0 && mu_rui_name_key_char(n.key_row, n.key_col) == 'A');
    memset(&n, 0, sizeof n);
    rui_name_compose(&n, slots, 4, 9, 2, 4);   /* key 4: the right column's bottom row, '.' */
    assert(n.key_row == 4 && n.key_col == 9 && mu_rui_name_key_char(4, 9) == '.' && n.cursor_pos == 3);
    memset(&n, 0, sizeof n);
    rui_name_compose(&n, slots, 4, 0, 2, MU_RUI_NAME_SEL_OK);
    assert(n.key_row == 0xFF && n.key_col == 0xFF && n.selection == MU_RUI_NAME_SEL_OK);
    memset(&n, 0, sizeof n);
    rui_name_compose(&n, "", 8, 0, 0, 0);
    assert(n.text_len == 0 && n.text[0] == '\0' && n.max_len == 8);
    printf("v8 name entry block: text, cursor, key grid: PASS\n");

    /* Results tab: a press edge counts on the results screen only, a held button once. */
    now[1] = HSD_PAD_L;
    rui_count_lr_edges(prev, now, 0, &lp, &rp);
    assert(lp == 0 && rp == 0);   /* held into the screen */
    rui_count_lr_edges(prev, now, 1, &lp, &rp);
    assert(lp == 0);              /* still held: no edge */
    now[1] = 0;
    rui_count_lr_edges(prev, now, 1, &lp, &rp);
    now[1] = HSD_PAD_L;
    now[2] = HSD_PAD_R;
    rui_count_lr_edges(prev, now, 1, &lp, &rp);
    assert(lp == 1 && rp == 1);
    printf("v8 results tab input: L / R press edges: PASS\n");
}

static CSSIcon icons[MU_RUI_CSS_SLOTS];
static CSSIcon vanilla[MU_RUI_CSS_SLOTS];

static void reset_icons(void)
{
    int i;
    for (i = 0; i < MU_RUI_CSS_SLOTS; i++) {
        vanilla[i].bound_l = -30.0f + (float) (i % 9) * 6.0f;
        vanilla[i].bound_r = vanilla[i].bound_l + 6.0f;
        vanilla[i].bound_u = 20.0f - (float) (i / 9) * 7.0f;
        vanilla[i].bound_d = vanilla[i].bound_u - 7.0f;
    }
    memcpy(icons, vanilla, sizeof icons);
    memset(&g_rui, 0, sizeof g_rui);
    g_rui.test_session = -1;
}

static int icons_vanilla(void) { return memcmp(icons, vanilla, sizeof icons) == 0; }

static void clear_conditions(void)
{
    fixture_console = fixture_join_locked = fixture_join_boot = fixture_resim = 0;
    fixture_env_session = fixture_env_session_at = NULL;
    fixture_select_frames = 0;
    g_rui.test_session = -1;   /* the switches are read again */
}

int main(void)
{
    static const char* names[] = { "a console session", "a join pending or locked", "a join boot",
                                   "a rollback resimulation", "MELEE_TEST_RUI_SESSION=1",
                                   "MELEE_TEST_LIVE3D_SESSION_AT=N from frame N" };
    int condition;
    setvbuf(stdout, NULL, _IONBF, 0);
    fixture_flags = MU_RUI_FLAG_ALL | MU_RUI_FLAG_LIVE3D;

    /* No session: the seat's setting decides, and CSSIcon hit boxes stay vanilla (Decision 1: 2x13 mutation retired). */
    reset_icons();
    clear_conditions();
    assert(mu_rui_css_active() == 1 && mu_rui_sss_active() == 1);
    mu_rui_sync_css_bounds(icons, MU_RUI_CSS_SLOTS, 0);
    assert(g_rui.css_bounds_saved && !g_rui.css_bounds_applied && icons_vanilla());
    /* The frame switch before its frame is no session yet. */
    fixture_env_session_at = "180";
    fixture_select_frames = 179;
    assert(mu_rui_css_active() == 1 && mu_rui_sss_active() == 1);
    printf("no session: the seat's setting decides, vanilla hit boxes preserved: PASS\n");

    for (condition = 0; condition < 6; condition++) {
        /* Each condition in turn, both from the select's first frame and after sync was already called. */
        int synced_first;
        for (synced_first = 0; synced_first < 2; synced_first++) {
            reset_icons();
            clear_conditions();
            if (synced_first) {
                mu_rui_sync_css_bounds(icons, MU_RUI_CSS_SLOTS, 0);
                assert(icons_vanilla() && !g_rui.css_bounds_applied);
            }
            switch (condition) {
            case 0: fixture_console = 1; break;
            case 1: fixture_join_locked = 1; break;
            case 2: fixture_join_boot = 1; break;
            case 3: fixture_resim = 1; break;
            case 4: fixture_env_session = "1"; break;
            case 5: fixture_env_session_at = "180"; fixture_select_frames = 180; break;
            }
            g_rui.test_session = -1;   /* the process starts with the switch set: read it afresh */
            assert(mu_rui_session_vanilla() == 1);
            assert(mu_rui_css_active() == 0);
            assert(mu_rui_sss_active() == 0);
            mu_rui_sync_css_bounds(icons, MU_RUI_CSS_SLOTS, 0);
            assert(icons_vanilla());
            assert(!g_rui.css_bounds_applied);
            /* Every frame after: still vanilla. */
            mu_rui_sync_css_bounds(icons, MU_RUI_CSS_SLOTS, 0);
            assert(icons_vanilla() && mu_rui_css_active() == 0 && mu_rui_sss_active() == 0);
        }
        printf("%s: both screens vanilla, vanilla hit boxes: PASS\n", names[condition]);
    }

    /* MELEE_TEST_RUI_SESSION=0 is no session. */
    reset_icons();
    clear_conditions();
    fixture_env_session = "0";
    assert(mu_rui_session_vanilla() == 0 && mu_rui_css_active() == 1);
    printf("MELEE_TEST_RUI_SESSION=0 is no session: PASS\n");

    test_v8_blocks();
    return 0;
}
