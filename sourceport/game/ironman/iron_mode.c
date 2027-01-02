/* Ironman, a local VS mode. The mode's states: 0 the ruleset, 1 the two lists (before every match, and the final
 * result), 2 the match, a plain GS_VS scene whose result comes back to the lists. Nothing here reads or writes the
 * player's saved VS rules. The run's logic is iron_core.c; the drawing is iron_ui.c. */
#include <mu_native.h>
#include <string.h>
#include <melee/ft/types.h>
#include <melee/pl/player.h>
#include <melee/gm/gm_1601.h>
#include <melee/gm/gm_1A36.h>
#include <melee/gm/gm_1A3F.h>
#include <melee/gm/gm_1B03.h>
#include <melee/gm/gmmain_lib.h>
#include <melee/gm/gmscene.h>
#include <melee/gm/gmvs.h>
#include <melee/gm/types.h>
#include <melee/lb/forward.h>
#include <melee/lb/lbaudio_ax.h>
#include <melee/mn/inlines.h>
#include <melee/mn/types.h>
#include <sysdolphin/baselib/controller.h>
#include <sysdolphin/baselib/random.h>
#include <dolphin/os.h>
#include "iron_ui.h"
#include "ironman.h"

enum { STATE_RULES, STATE_LISTS, STATE_MATCH, STATE_TIEBREAK };

static IronView view;          /* the ruleset lives on in here between visits, until the game closes */
static int have_rules;
static StartMeleeData match;
static MatchExitInfo result;
static SSSData stage_select;
static int open_switches;

static int roll(int below) { return HSD_Randi(below); }

static void change_state(int id)
{
    gm_SetNextGameModeStateId(id);
    gm_801A4B60();
}

static void leave(void)
{
    sfxBack();
    gm_ChangeGameModeAfterCurrentScene(GM_MENU);
    gm_801A4B60();
}

static int connected(int port) { return HSD_PadMasterStatus[port].err == 0; }

/* Who plays with which controller. A person against a CPU is whoever started the run; two people are the first two
 * controllers. A CPU takes a free port, the first ones connected, so any controller can still pause the match. */
static int assign_ports(int starter)
{
    const IronRules* rules = &view.rules;
    int ports[4], count = 0, i, p, used = 0;
    if (starter >= 0) ports[count++] = starter;
    if (!rules->cpu_level[0] && !rules->cpu_level[1]) count = 0;
    for (i = 0; i < 4; i++) if (connected(i) && !(count && ports[0] == i)) { ports[count++] = i; if (count == 4) break; }
    if (count < !rules->cpu_level[0] + !rules->cpu_level[1]) return 0;
    for (i = 0; i < 4 && count < 4; i++) {
        for (p = 0; p < count && ports[p] != i; p++) {}
        if (p == count) ports[count++] = i;
    }
    for (p = 0; p < 2; p++) if (!rules->cpu_level[p]) view.port[p] = ports[used++];
    for (p = 0; p < 2; p++) if (rules->cpu_level[p]) view.port[p] = ports[used++];
    return 1;
}

void IronMode_Load(void)
{
    if (!have_rules) {
        Iron_DefaultRules(&view.rules);
        have_rules = 1;
    }
    if (!open_switches) view.row = 0;   /* back from a switch screen: still on its row */
    open_switches = IRON_SWITCH_NONE;
    view.page = IRON_PAGE_RULES;
}

/* ---- the game's own screens for the items, the stages and the tiebreaker ---- */

int Iron_Playing(void) { return gm_GetCurrentGameMode() == GM_IRONMAN; }
int Iron_OpenSwitches(void) { return gm_GetCurrentGameMode() == GM_MENU ? open_switches : IRON_SWITCH_NONE; }
void Iron_CloseSwitches(void) { open_switches = IRON_SWITCH_NONE; }
int Iron_PickingStage(void) { return Iron_Playing() && gm_GetCurrentSceneIndex() == STATE_TIEBREAK; }

/* The Item Switch's bits in the game's order (gm_1601.static.h lbl_803B7844) */
static int item_index(int bit)
{
    static const unsigned char kinds[32] = {
        0x06, 0x0B, 0x07, 0x19, 0x14, 0x12, 0x11, 0x0E, 0x1C, 0x18, 0x08, 0x1A, 0x04, 0x10, 0x17, 0x22,
        0x20, 0x13, 0x09, 0x21, 0x0D, 0x0F, 0x1F, 0x16, 0x15, 0x1E, 0x0A, 0x0C, 0x23, 0x05, 0x1D, 0x1B,
    };
    int i;
    for (i = 0; i < IRON_ITEMS && iron_items[i].kind != kinds[bit & 31]; i++) {}
    return i;   /* IRON_ITEMS: the one bit with no switch */
}
static void put_bit(unsigned int* mask, int i, int on) { if (on) *mask |= 1u << i; else *mask &= ~(1u << i); }
int Iron_GetItem(int bit)
{
    const int i = item_index(bit);
    return i < IRON_ITEMS && ((view.rules.items >> i) & 1);
}
void Iron_PutItem(int bit, int on)
{
    const int i = item_index(bit);
    if (i < IRON_ITEMS) put_bit(&view.rules.items, i, on);
}
int* Iron_ItemFreq(void) { return &view.rules.item_freq; }
int Iron_GetStage(int bit) { return (view.rules.stages >> bit) & 1; }
void Iron_PutStage(int bit, int on) { if (bit < IRON_STAGES) put_bit(&view.rules.stages, bit, on); }

static void open_menu(int which)
{
    open_switches = which;
    sfxForward();
    gm_ChangeGameModeAfterCurrentScene(GM_MENU);
    gm_801A4B60();
}

static void enter_tiebreak(GameModeState* state)
{
    (void) state;
    memset(&stage_select, 0, sizeof stage_select);
    stage_select.no_lras = 1;
    stage_select.force_stage_id = -1;
}
static void exit_tiebreak(GameModeState* state)
{
    (void) state;
    if (stage_select.start_game) {
        const int kind = stage_select.vs.start.rules.stkind;
        int i;
        view.rules.tiebreak_stage = -1;   /* the Random tile */
        for (i = 0; i < IRON_STAGES; i++) if (iron_stages[i].kind == kind) view.rules.tiebreak_stage = i;
    }
    OSReport("[ironman] tiebreaker %s\n", view.rules.tiebreak_stage < 0 ? "random"
                                                                        : iron_stages[view.rules.tiebreak_stage].name);
    gm_SetNextGameModeStateId(STATE_RULES);
}

/* ---- the ruleset ---- */

static int wrap(int value, int by, int low, int high)
{
    value += by;
    return value > high ? low : value < low ? high : value;
}

static void change_rule(int by)
{
    IronRules* r = &view.rules;
    switch (view.row) {
    case IRON_ROW_CHARACTERS: r->characters = wrap(r->characters, by, 1, IRON_ROSTER); break;
    case IRON_ROW_STOCKS: r->stocks = wrap(r->stocks, by, 1, IRON_MAX_STOCKS); break;
    case IRON_ROW_TIME: r->minutes = wrap(r->minutes, by, 0, IRON_MAX_MINUTES); break;
    case IRON_ROW_STAYS: r->winner_stays = !r->winner_stays; break;
    case IRON_ROW_PLAYER1: r->cpu_level[0] = wrap(r->cpu_level[0], by, 0, 9); break;
    case IRON_ROW_PLAYER2: r->cpu_level[1] = wrap(r->cpu_level[1], by, 0, 9); break;
    default: return;
    }
    sfxMove();
}

static void start_run(int starter)
{
    if (!assign_ports(starter)) {
        view.need_controller = 1;
        lbAudioAx_80024030(3);
        return;
    }
    sfxForward();
    /* The game seeds itself from the time since it started, which is much the same every time it is opened: the
     * lists would come out alike. The clock and how long the player took make each run its own. */
    {
        const u64 now = (u64) OSGetTime();
        *HSD_RandSeedPtr = (*HSD_RandSeedPtr ^ (u32) now ^ (u32) (now >> 32)) * 0x9E3779B1u + (u32) view.frame;
    }
    Iron_Start(&view.run, &view.rules, roll);
    view.color[0] = view.color[1] = 0;
    view.last_winner = -2;
    OSReport("[ironman] start characters=%d stocks=%d minutes=%d winner_stays=%d cpu=%d,%d ports=%d,%d\n",
             view.rules.characters, view.rules.stocks, view.rules.minutes, view.rules.winner_stays,
             view.rules.cpu_level[0], view.rules.cpu_level[1], view.port[0] + 1, view.port[1] + 1);
    change_state(STATE_LISTS);
}

static void rules_frame(u32 in, int starter)
{
    view.need_controller = view.need_controller &&
        !(in & (MenuInput_Up | MenuInput_Down | MenuInput_Left | MenuInput_Right));
    if (in & MenuInput_StartButton) { start_run(starter); return; }
    if (in & MenuInput_AButton) {
        switch (view.row) {
        case IRON_ROW_STAGES: open_menu(IRON_SWITCH_STAGES); return;
        case IRON_ROW_ITEMS: open_menu(IRON_SWITCH_ITEMS); return;
        case IRON_ROW_TIEBREAK: sfxForward(); change_state(STATE_TIEBREAK); return;
        case IRON_ROW_RESET: Iron_DefaultRules(&view.rules); sfxForward(); return;
        case IRON_ROW_START: start_run(starter); return;
        default: change_rule(1); return;
        }
    }
    if (in & MenuInput_Back) { leave(); return; }
    if (in & MenuInput_Up) { view.row = wrap(view.row, -1, 0, IRON_ROWS - 1); sfxMove(); }
    else if (in & MenuInput_Down) { view.row = wrap(view.row, 1, 0, IRON_ROWS - 1); sfxMove(); }
    else if (in & MenuInput_Left) change_rule(-1);
    else if (in & MenuInput_Right) change_rule(1);
}

/* ---- the lists ---- */

static int fighter(int p) { return view.run.order[p][view.run.at[p]]; }

/* The same fighter on both sides never wears the same costume. */
static void settle_colors(int changed)
{
    int p;
    for (p = 0; p < 2; p++) if (view.color[p] >= gm_GetNumCostumesForCKind(fighter(p))) view.color[p] = 0;
    if (fighter(0) == fighter(1) && view.color[0] == view.color[1])
        view.color[changed] = (view.color[changed] + 1) % gm_GetNumCostumesForCKind(fighter(changed));
}

static void lists_frame(void)
{
    const int both_cpu = view.rules.cpu_level[0] && view.rules.cpu_level[1];
    u64 all = gm_GetButtonsTriggered(4);
    int p;
    if (view.run.winner >= 0) {
        if (all & (PAD_BUTTON_A | PAD_BUTTON_START)) { sfxForward(); view.page = IRON_PAGE_RULES; change_state(STATE_RULES); }
        else if (all & PAD_BUTTON_B) leave();
        return;
    }
    if (view.quitting) {
        if (all & PAD_BUTTON_A) leave();
        else if (all & (PAD_BUTTON_B | PAD_BUTTON_START)) { view.quitting = 0; view.dirty = 1; sfxBack(); }
        return;
    }
    if (view.ready[0] && view.ready[1]) {   /* a moment to see both sides ready */
        if (++view.go >= 30) change_state(STATE_MATCH);
        return;
    }
    for (p = 0; p < 2; p++) {
        /* a CPU is always ready; with two of them any controller starts the match */
        const u64 in = both_cpu ? (p ? 0 : all) : view.rules.cpu_level[p] ? 0 : gm_GetButtonsTriggered(view.port[p]);
        if (in & (PAD_BUTTON_A | PAD_BUTTON_START)) {
            if (!view.ready[p]) { view.ready[p] = 1; sfxForward(); }
        } else if (in & PAD_BUTTON_B) {
            if (view.ready[p] && !both_cpu) { view.ready[p] = 0; sfxBack(); }
            else { view.quitting = 1; sfxMove(); }
        } else if ((in & (PAD_BUTTON_X | PAD_BUTTON_Y)) && !view.ready[p] && !both_cpu) {
            const int n = gm_GetNumCostumesForCKind(fighter(p));
            const int by = in & PAD_BUTTON_X ? 1 : n - 1;
            view.color[p] = (view.color[p] + by) % n;
            if (fighter(0) == fighter(1) && view.color[0] == view.color[1]) view.color[p] = (view.color[p] + by) % n;
            sfxMove();
        } else continue;
        view.dirty = 1;
    }
}

/* ---- the scene ---- */

void IronMode_Enter(void* data)
{
    (void) data;
    view.frame = view.go = view.quitting = view.need_controller = 0;
    if (view.page == IRON_PAGE_LISTS) {
        const int both_cpu = view.rules.cpu_level[0] && view.rules.cpu_level[1];
        view.ready[0] = view.rules.cpu_level[0] && !both_cpu;
        view.ready[1] = view.rules.cpu_level[1] != 0;
        if (view.run.winner < 0) settle_colors(1);
    }
    lbAudioAx_80023F28(gmMainLib_8015ECB0());
    IronUi_Create(&view);
}

void IronMode_Exit(void* data)
{
    (void) data;
    IronUi_Destroy();
}

void IronMode_Frame(void)
{
    view.frame++;
    if (view.page == IRON_PAGE_LISTS) {
        if (view.frame > 20) lists_frame();
    } else {
        const u32 in = mn_80229624(4);
        int p, starter = -1;
        for (p = 3; p >= 0; p--) if (gm_GetButtonsTriggered(p) & (PAD_BUTTON_A | PAD_BUTTON_START)) starter = p;
        if (in && view.frame > 10) {
            view.dirty = 1;
            rules_frame(in, starter);
        }
    }
    IronUi_Update(&view);
}

static void enter_rules(GameModeState* state) { (void) state; view.page = IRON_PAGE_RULES; }
static void enter_lists(GameModeState* state) { (void) state; view.page = IRON_PAGE_LISTS; }

/* ---- the match ---- */

extern const char* mu_test_getenv(const char* name);
/* Tests only: MELEE_TEST_IRON_KO=<P1 frame>,<P2 frame> drops each player out of the first match on that frame. */
static int ko_at[2], ko_frame;
static void test_ko(void)
{
    int p;
    ko_frame++;
    for (p = 0; p < 2; p++) {
        HSD_GObj* g = ko_frame == ko_at[p] ? Player_GetEntity(p) : NULL;
        if (g != NULL && g->user_data != NULL) ((Fighter*) g->user_data)->cur_pos.y = -5000.0f;
    }
}
static void test_ko_setup(void)
{
    const char* v = mu_test_getenv("MELEE_TEST_IRON_KO");
    int p;
    ko_frame = 0;
    if (v == NULL || view.run.tiebreak || view.run.matches) return;
    for (p = 0; p < 2; p++) {
        for (ko_at[p] = 0; *v >= '0' && *v <= '9'; v++) ko_at[p] = ko_at[p] * 10 + *v - '0';
        if (*v == ',') v++;
    }
    match.rules.on_frame_start = test_ko;
}

static void enter_match(GameModeState* state)
{
    const IronRules* rules = &view.rules;
    const int stage = Iron_PickStage(&view.run, rules, roll);
    u64 audio = 0;
    int p;
    (void) state;
    memset(&result, 0, sizeof result);
    gm_SetupRulesDefaults(&match.rules);
    match.rules.match_kind = MatchKind_Stock;
    match.rules.is_stock = true;
    match.rules.is_vs = true;
    match.rules.timer_enabled = rules->minutes != 0;
    match.rules.time_limit = rules->minutes * 60;
    match.rules.item_freq = rules->item_freq;
    match.rules.x20 = Iron_ItemMask(rules);
    match.rules.stkind = iron_stages[stage].kind;
    for (p = 0; p < GM_MAX_PLAYERS; p++) gm_SetupPlayerDefaults(&match.players[p]);
    for (p = 0; p < 2; p++) {
        PlayerInitData* player = &match.players[p];
        player->ckind = fighter(p);
        player->slot_type = rules->cpu_level[p] ? Gm_PKind_Cpu : Gm_PKind_Human;
        player->cpu_level = rules->cpu_level[p];
        player->slot = view.port[p] + 1;
        player->stocks = view.run.tiebreak ? 1 : rules->stocks;
        player->color = view.color[p];
        player->team = p;
        audio |= lbAudioAx_80026E84(player->ckind);
    }
    test_ko_setup();
    gm_LoadRumbleEnabled(&match);
    lbAudioAx_80026F2C(24);
    lbAudioAx_8002702C(4, audio);
    lbAudioAx_8002702C(8, lbAudioAx_80026EBC(match.rules.stkind));
    lbAudioAx_80027168();
    gm_LoadAnnouncer();
    OSReport("[ironman] match %d tiebreak=%d stage=%s fighters=%s,%s stocks=%d seconds=%d items=%08X%08X freq=%d\n",
             view.run.matches + 1, view.run.tiebreak, iron_stages[stage].name, iron_fighters[fighter(0)],
             iron_fighters[fighter(1)], match.players[0].stocks, (int) match.rules.time_limit,
             (unsigned) (match.rules.x20 >> 32), (unsigned) match.rules.x20, match.rules.item_freq);
}

static void exit_match(GameModeState* state)
{
    const int outcome = result.match_end.outcome;
    int s0 = result.match_end.player_standings[0].stocks, s1 = result.match_end.player_standings[1].stocks;
    const u32 out0 = result.match_end.player_standings[0].x28, out1 = result.match_end.player_standings[1].x28;
    (void) state;
    /* Both out: a tie when it was on the same frame (the tiebreaker match, where VS Mode has its Sudden Death).
     * On different frames, the later one was still standing at GAME! and fell after it ("Play after GAME!"). */
    if (s0 == 0 && s1 == 0 && out0 != out1) {
        s0 = out0 > out1;
        s1 = out1 > out0;
    }
    /* No contest (or any other way out of a match) leaves the lists as they were: the same matchup again. */
    if (outcome == OUTCOME_TIMEOUT || outcome == OUTCOME_ELIMINATION)
        view.last_winner = Iron_Finish(&view.run, &view.rules, s0, s1);
    else
        view.last_winner = -2;
    OSReport("[ironman] result outcome=%d stocks=%d,%d winner=%d at=%d,%d tiebreak=%d ironman=%d\n", outcome, s0, s1,
             view.last_winner, view.run.at[0], view.run.at[1], view.run.tiebreak, view.run.winner);
    gm_SetNextGameModeStateId(STATE_LISTS);
}

GameModeState IronMode_States[] = {
    { STATE_RULES, lbDvdPreload_2, 0, enter_rules, NULL, { GS_IRONMAN, NULL, NULL } },
    { STATE_LISTS, lbDvdPreload_2, 0, enter_lists, NULL, { GS_IRONMAN, NULL, NULL } },
    { STATE_MATCH, lbDvdPreload_2, 0, enter_match, exit_match, { GS_VS, &match, &result } },
    { STATE_TIEBREAK, lbDvdPreload_2, 0, enter_tiebreak, exit_tiebreak, { GS_SSS, &stage_select, &stage_select } },
    { GM_GAMEMODESTATE_TERMINATE },
};
