/* Ironman's screens: three layers, back to front. The panels and stock icons are quads drawn from a text object's
 * render callback (SIS has set the camera and the vertex format), the portraits are the character select's own
 * model, and the words are SIS text on top. All in a 640 x 480 space, y down. */
#include <mu_native.h>
#include <stdarg.h>
#include <stdio.h>
#include <printf.h>
int snprintf(char* out, size_t size, const char* fmt, ...);   /* the C runtime, as the shims take it */
#include <string.h>
#include <dolphin/gx.h>
#include <dolphin/os.h>
#include <melee/gm/gm_1601.h>
#include <melee/lb/lbarchive.h>
#include <sysdolphin/baselib/cobj.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/gobj.h>
#include <sysdolphin/baselib/gobjgxlink.h>
#include <sysdolphin/baselib/gobjobject.h>
#include <sysdolphin/baselib/gobjplink.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/sislib.h>
#include <sysdolphin/baselib/wobj.h>
#include "iron_ui.h"

enum { FONT = 4, ICON = 24 };
enum { GOLD = 0xF6CD36, WHITE = 0xEBEEF9, GREY = 0x8E96B4, DIM = 0x565D78, GREEN = 0x6FE08A, RED = 0xF0605A };
static const unsigned side_color[2] = { 0xE0443E, 0x4C7DF0 };   /* the game's P1 and P2 */

typedef struct Words { HSD_Text* text; int count; } Words;
static struct {
    IronView* view;
    HSD_Text* back;
    Words left, center, right;
    HSD_GObj* camera;
    HSD_GObj* portraits[2];
    HSD_Archive* archive;
} ui;

/* ---- quads ---- */

static float layer_z;
static void quad(float x, float y, float w, float h)
{
    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    GXPosition3f32(x, -y, layer_z); GXTexCoord2f32(0, 0);
    GXPosition3f32(x + w, -y, layer_z); GXTexCoord2f32(1, 0);
    GXPosition3f32(x + w, -(y + h), layer_z); GXTexCoord2f32(1, 1);
    GXPosition3f32(x, -(y + h), layer_z); GXTexCoord2f32(0, 1);
    GXEnd();
}
static void fill(float x, float y, float w, float h, unsigned rgb, int alpha)
{
    GXColor c = { (u8) (rgb >> 16), (u8) (rgb >> 8), (u8) rgb, (u8) alpha };
    GXSetTevColor(GX_TEVREG0, c);
    GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_C0);
    GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_A0);
    GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
    GXSetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
    quad(x, y, w, h);
}
static void frame_box(float x, float y, float w, float h, unsigned rgb, int alpha, float line)
{
    fill(x, y, w, line, rgb, alpha);
    fill(x, y + h - line, w, line, rgb, alpha);
    fill(x, y + line, line, h - 2 * line, rgb, alpha);
    fill(x + w - line, y + line, line, h - 2 * line, rgb, alpha);
}
static void panel(float x, float y, float w, float h, unsigned edge)
{
    fill(x, y, w, h, 0x10162C, 235);
    frame_box(x, y, w, h, edge, 255, 2);
}

/* The game's 24 x 24 stock icons, read from the disc by the host. */
static unsigned char icons[IRON_ROSTER][ICON * ICON * 4] __attribute__((aligned(32)));
static signed char icon_state[IRON_ROSTER];
static void load_icons(void)
{
    int c;
    for (c = 0; c < IRON_ROSTER; c++) {
        const u8 ask[3] = { 0x65, (u8) c, 0 };
        unsigned int got = 0;
        if (icon_state[c]) continue;
        icon_state[c] = mu_slippi_cmd(0xEF /* CMD_YOUGAME_MENU */, ask, 3, icons[c], sizeof icons[c], &got) == 0 &&
                        got == sizeof icons[c] ? 1 : -1;
        if (icon_state[c] < 0) OSReport("[ironman] no stock icon for character %d\n", c);
    }
}
static void icon(int c, float x, float y, float side, int bright)
{
    const GXColor tint = { (u8) bright, (u8) bright, (u8) bright, 255 };
    GXTexObj tex;
    if (icon_state[c] != 1) return;
    GXInitTexObj(&tex, icons[c], ICON, ICON, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjLOD(&tex, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GXLoadTexObj(&tex, GX_TEXMAP0);
    GXSetTevColor(GX_TEVREG0, tint);
    GXSetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_C0, GX_CC_ZERO);
    GXSetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_A0, GX_CA_ZERO);
    GXSetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
    GXSetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_FALSE, GX_TEVPREV);
    quad(x, y, side, side);
}

/* ---- words ---- */

static void words_create(Words* w, int alignment, unsigned capacity)
{
    SisBuffer* buffer;
    w->text = HSD_SisLib_803A6754(FONT, 1);
    buffer = w->text->alloc_data;   /* the whole screen's room at once: growing it line by line breaks up the pool */
    HSD_SisLib_Free(buffer->data);
    buffer->data = buffer->end = HSD_SisLib_Alloc(capacity);
    buffer->size = capacity;
    buffer->count = 0;
    *buffer->data = 0;
    w->text->sis_buffer = buffer->data;
    w->text->default_kerning = 1;
    w->text->default_alignment = alignment;
    w->count = 0;
}
static void words_clear(Words* w)
{
    HSD_SisLib_803A7664(w->text);
    w->count = 0;
}
/* y is the line's top; size 1 is the game's 32-unit letter box. */
static void say(Words* w, float x, float y, float size, unsigned rgb, const char* fmt, ...)
{
    static const struct { char c; unsigned char low; } symbols[] = {
        { '!', 0x49 }, { '?', 0x48 }, { '/', 0x5E }, { '(', 0x69 }, { ')', 0x6A }, { '&', 0x95 }, { '+', 0x7B },
        { '<', 0x83 }, { '>', 0x84 }, { '%', 0x93 }, { '=', 0x81 },
    };
    GXColor color = { (u8) (rgb >> 16), (u8) (rgb >> 8), (u8) rgb, 255 };
    char ascii[64], out[128];
    unsigned i, k, n = 0;
    va_list args;
    va_start(args, fmt);
    vsnprintf(ascii, sizeof ascii, fmt, args);
    va_end(args);
    for (i = 0; ascii[i]; i++) {   /* symbols the game's text takes only as Shift-JIS */
        for (k = 0; k < sizeof symbols / sizeof *symbols && symbols[k].c != ascii[i]; k++) {}
        if (k < sizeof symbols / sizeof *symbols) { out[n++] = (char) 0x81; out[n++] = (char) symbols[k].low; }
        else out[n++] = ascii[i];
    }
    out[n] = 0;
    /* the game scales a line about its bottom, 32 units down */
    HSD_SisLib_803A6B98(w->text, x, y - 32.0f * (1.0f - size), "%s", out);
    HSD_SisLib_803A7548(w->text, w->count, size, size);
    HSD_SisLib_803A74F0(w->text, w->count, &color);
    w->count++;
}

/* ---- portraits: the character select's picture (MnSlChr.usd), as Rogue Mode's screens show it ---- */

typedef struct NativeModel {
    DISC_PTR(HSD_Joint) joint;
    DISC_PTR(HSD_AnimJoint) animation;
    DISC_PTR(HSD_MatAnimJoint) material;
    DISC_PTR(HSD_ShapeAnimJoint) shape;
} DISC_STRUCT NativeModel;
typedef struct CssAssets {
    DISC_PTR(void) camera;
    DISC_PTR(void) light0;
    DISC_PTR(void) light1;
    DISC_PTR(void) fog;
    NativeModel models[9];
} DISC_STRUCT CssAssets;

static HSD_WObjDesc eye = { NULL, { 0, 0, 100 }, NULL };
static HSD_WObjDesc target = { NULL, { 0, 0, 0 }, NULL };
static HSD_CameraDescFrustum camera_desc = {
    NULL, 0, PROJ_ORTHO, { 0,640,0,480 }, { 0,640,0,480 },
    DISC_STATIC(&eye), DISC_STATIC(&target), 0, { 0 }, 1, 1000, 0,-480,0,640
};
__attribute__((constructor)) static void iron_ui_disc_fixups(void)
{
    DISC_SET(camera_desc.eyepos, &eye);
    DISC_SET(camera_desc.interest, &target);
}

static int portrait_branch(HSD_Joint* joint, HSD_MatAnimJoint* mat, unsigned* index, HSD_Joint** found,
                           HSD_MatAnimJoint** animation)
{
    if (!joint) return 0;
    if ((*index)++ == 45) { *found = joint; *animation = mat; return 1; }
    if (portrait_branch(DP(joint->child), mat ? DP(mat->child) : NULL, index, found, animation)) return 1;
    return portrait_branch(DP(joint->next), mat ? DP(mat->next) : NULL, index, found, animation);
}
static void portraits_create(void)
{
    static HSD_Joint descriptor;
    static HSD_DObjDesc mesh;
    static HSD_MatAnimJoint material;
    static HSD_MatAnim mat;
    HSD_Joint* branch = NULL;
    HSD_MatAnimJoint* animation = NULL;
    CssAssets* assets;
    unsigned index = 0;
    int p;
    ui.archive = lbArchive_LoadArchive("MnSlChr.usd");
    assets = HSD_ArchiveGetPublicAddress(ui.archive, "MnSelectChrDataTable");
    if (assets) portrait_branch(DP(assets->models[6].joint), DP(assets->models[6].material), &index, &branch, &animation);
    if (!branch || !animation || !DP(animation->matanim) || !DP(branch->u.dobjdesc)) {
        OSReport("[ironman] no character portraits on this disc\n");
        return;
    }
    descriptor = *branch;
    mesh = *DP(branch->u.dobjdesc);
    DISC_SET(mesh.next, NULL);
    DISC_SET(descriptor.child, NULL);
    DISC_SET(descriptor.next, NULL);
    DISC_SET(descriptor.u.dobjdesc, &mesh);
    descriptor.position.x = descriptor.position.y = descriptor.position.z = 0;
    material = *animation;
    DISC_SET(material.child, NULL);
    DISC_SET(material.next, NULL);
    mat = *DP(animation->matanim);
    DISC_SET(mat.next, NULL);
    DISC_SET(material.matanim, &mat);
    for (p = 0; p < 2; p++) {
        HSD_JObj* joint = HSD_JObjLoadJoint(&descriptor);
        ui.portraits[p] = GObj_Create(4, 5, 129);
        HSD_GObjObject_80390A70(ui.portraits[p], HSD_GObj_JObjKind, joint);
        GObj_SetupGXLink(ui.portraits[p], HSD_GObj_JObjCallback, 1, 129);
        HSD_JObjAddAnimAll(joint, NULL, &material, NULL);
        HSD_JObjSetScaleX(joint, 4.6f);
        HSD_JObjSetScaleY(joint, 4.6f);
        HSD_JObjSetTranslateX(joint, p ? 532.0f : 32.0f);
        HSD_JObjSetTranslateY(joint, -56.0f);
    }
}
static int fighter(const IronView* v, int p)
{
    const int at = v->run.at[p] < v->rules.characters ? v->run.at[p] : v->rules.characters - 1;
    return v->run.order[p][at];
}
static void portraits_update(const IronView* v)
{
    int p;
    for (p = 0; p < 2; p++) {
        const int c = fighter(v, p), look = c == 19 ? 18 : c > 19 ? c - 1 : c;   /* Zelda and Sheik share a picture */
        HSD_JObj* joint;
        if (!ui.portraits[p]) continue;
        joint = GET_JOBJ(ui.portraits[p]);
        if (v->page != IRON_PAGE_LISTS) { HSD_JObjSetFlagsAll(joint, JOBJ_HIDDEN); continue; }
        HSD_JObjClearFlagsAll(joint, JOBJ_HIDDEN);
        HSD_JObjReqAnimAll(joint, (float) (look + 30 * v->color[p]));
        HSD_JObjAnimAll(joint);
    }
}

/* ---- the ruleset ---- */

enum { ROW_TOP = 70, ROW_PITCH = 31 };
static const char* const row_names[IRON_ROWS] = {
    "Characters", "Stocks", "Time limit", "After each match", "Player 1", "Player 2", "Stages", "Items",
    "Tiebreaker stage", "Reset to defaults", "Start"
};
static const char* row_help(const IronView* v)
{
    switch (v->row) {
    case IRON_ROW_CHARACTERS: return v->rules.characters == IRON_ROSTER ? "Everyone. Zelda and Sheik count separately."
                                                                        : "Each player gets a random list this long.";
    case IRON_ROW_STOCKS: return "Stocks each in a normal match.";
    case IRON_ROW_TIME: return "When time runs out, the most stocks left wins.";
    case IRON_ROW_STAYS: return v->rules.winner_stays
        ? "The loser moves on. Out of fighters means you lose." : "The winner moves on. First to win with everyone wins.";
    case IRON_ROW_PLAYER1: case IRON_ROW_PLAYER2: return "A person with a controller, or a CPU of level 1 to 9.";
    case IRON_ROW_STAGES: return "A: choose which stages can come up.";
    case IRON_ROW_ITEMS: return "A: choose which items appear, and how often.";
    case IRON_ROW_TIEBREAK: return "A: choose the stage for ties. One stock each.";
    case IRON_ROW_RESET: return "A: put every rule back to the standard Ironman.";
    default: return "A or START: show both lists.";
    }
}
static int bits(unsigned int m) { return __builtin_popcount(m); }
static void row_value(const IronView* v, int row, char* out, unsigned size)
{
    static const char* const often[] = { "none", "very low", "low", "medium", "high", "very high" };
    const IronRules* r = &v->rules;
    *out = 0;
    switch (row) {
    case IRON_ROW_CHARACTERS: snprintf(out, size, "%d", r->characters); break;
    case IRON_ROW_STOCKS: snprintf(out, size, "%d", r->stocks); break;
    case IRON_ROW_TIME:
        if (r->minutes) snprintf(out, size, "%d:00", r->minutes); else snprintf(out, size, "None");
        break;
    case IRON_ROW_STAYS: snprintf(out, size, r->winner_stays ? "Winner stays" : "Loser stays"); break;
    case IRON_ROW_PLAYER1: case IRON_ROW_PLAYER2: {
        const int level = r->cpu_level[row - IRON_ROW_PLAYER1];
        if (level) snprintf(out, size, "CPU level %d", level); else snprintf(out, size, "Human");
        break;
    }
    case IRON_ROW_STAGES: snprintf(out, size, "%d of %d", bits(r->stages), IRON_STAGES); break;
    case IRON_ROW_ITEMS: snprintf(out, size, "%d of %d, %s", bits(r->items), IRON_ITEMS, often[r->item_freq + 1]); break;
    case IRON_ROW_TIEBREAK:
        snprintf(out, size, "%s", r->tiebreak_stage < 0 ? "Random" : iron_stages[r->tiebreak_stage].name);
        break;
    default: break;
    }
}
static void rules_words(const IronView* v)
{
    int i;
    char value[40];
    say(&ui.left, 44, 26, 0.95f, GOLD, "Ironman");
    say(&ui.right, 596, 34, 0.6f, GREY, "Ruleset");
    for (i = 0; i < IRON_ROWS; i++) {
        const float y = ROW_TOP + 4 + i * ROW_PITCH;
        const int on = i == v->row;
        const int turns = i < IRON_ROW_STAGES;
        say(&ui.left, 62, y, 0.62f, on ? 0x10162C : i >= IRON_ROW_RESET ? GOLD : WHITE, "%s", row_names[i]);
        row_value(v, i, value, sizeof value);
        if (*value) say(&ui.center, 450, y, 0.62f, on ? 0x10162C : WHITE, on && turns ? "<  %s  >" : "%s", value);
    }
    if (v->need_controller) say(&ui.center, 320, 422, 0.55f, RED, "Connect another controller, or make a player a CPU.");
    else say(&ui.center, 320, 422, 0.55f, WHITE, "%s", row_help(v));
}
static void rules_panels(const IronView* v)
{
    panel(40, ROW_TOP - 6, 560, IRON_ROWS * ROW_PITCH + 8, 0x39456E);
    fill(44, ROW_TOP - 1 + v->row * ROW_PITCH, 552, ROW_PITCH - 1, GOLD, 255);
    panel(40, 418, 560, 26, 0x39456E);
}

/* ---- the lists ---- */

enum { LIST_TOP = 172, LIST_PITCH = 19, LIST_ROWS = 13 };
static float list_x(int p) { return p ? 328.0f : 24.0f; }
static void list_cell(int p, int i, float* x, float* y)
{
    *x = list_x(p) + 6 + (i / LIST_ROWS) * 143;
    *y = LIST_TOP + 5 + (i % LIST_ROWS) * LIST_PITCH;
}
static void lists_words(const IronView* v)
{
    const int over = v->run.winner >= 0, n = v->rules.characters;
    int p, i;
    say(&ui.left, 28, 20, 0.7f, GOLD, "Ironman");
    if (!over) say(&ui.right, 612, 24, 0.5f, GREY, v->rules.winner_stays ? "Winner stays" : "Loser stays");
    if (over) say(&ui.center, 320, 18, 0.75f, side_color[v->run.winner], "Player %d wins the Ironman!", v->run.winner + 1);
    else if (v->run.tiebreak) say(&ui.center, 320, 22, 0.5f, RED, "Tiebreaker: %s",
        v->rules.tiebreak_stage < 0 ? "random stage" : iron_stages[v->rules.tiebreak_stage].name);
    else say(&ui.center, 320, 20, 0.62f, WHITE, "Match %d", v->run.matches + 1);

    if (over) say(&ui.center, 320, 84, 0.8f, WHITE, "%d - %d", v->run.wins[0], v->run.wins[1]);
    else {
        say(&ui.center, 320, 74, 0.95f, GOLD, "VS");
        say(&ui.center, 320, 110, 0.5f, GREY, "%d - %d", v->run.wins[0], v->run.wins[1]);
        if (v->last_winner >= 0) say(&ui.center, 320, 134, 0.42f, side_color[v->last_winner], "P%d won", v->last_winner + 1);
        else if (v->last_winner == -1) say(&ui.center, 320, 134, 0.42f, RED, "Tie: 1 stock");
    }
    for (p = 0; p < 2; p++) {
        Words* w = p ? &ui.right : &ui.left;
        const float x = p ? 518 : 122;
        const int c = fighter(v, p), cpu = v->rules.cpu_level[p];
        if (cpu) say(w, x, 60, 0.44f, side_color[p], "Player %d (CPU %d)", p + 1, cpu);
        else say(w, x, 60, 0.44f, side_color[p], "Player %d", p + 1);
        say(w, x, 82, 0.58f, WHITE, "%s", iron_fighters[c]);
        say(w, x, 112, 0.44f, GREY, v->rules.winner_stays ? "%d of %d lost" : "%d of %d won", v->run.at[p], n);
        for (i = 0; i < n; i++) {
            float cx, cy;
            list_cell(p, i, &cx, &cy);
            say(&ui.left, cx + 24, cy + 2, 0.44f, i < v->run.at[p] ? DIM : i == v->run.at[p] ? 0x10162C : WHITE,
                "%s", iron_fighters[v->run.order[p][i]]);
        }
        if (!over && !v->quitting)
            say(&ui.center, list_x(p) + 144, 433, 0.5f, v->ready[p] ? 0x10162C : WHITE, v->ready[p] ? "Ready!" :
                cpu ? "A: start" : "A: ready    X/Y: costume");
    }
    if (over) say(&ui.center, 320, 433, 0.5f, WHITE, "A: new Ironman     B: VS. Mode");
    else if (v->quitting) say(&ui.center, 320, 433, 0.5f, RED, "End this Ironman?   A: yes   B: no");
}
static void lists_panels(const IronView* v)
{
    const int over = v->run.winner >= 0;
    int p, i;
    for (p = 0; p < 2; p++) {
        const float x = list_x(p);
        panel(p ? 366 : 24, 50, 250, 112, side_color[p]);
        fill(p ? 526 : 26, 52, 88, 108, side_color[p], 90);
        panel(x, LIST_TOP, 288, LIST_ROWS * LIST_PITCH + 8, side_color[p]);
        for (i = 0; i < v->rules.characters; i++) {
            float cx, cy;
            const int done = i < v->run.at[p], now = i == v->run.at[p];
            list_cell(p, i, &cx, &cy);
            if (now) fill(cx - 2, cy, 139, LIST_PITCH, GOLD, 255);
            icon(v->run.order[p][i], cx + 1, cy + 1, 17, done ? 90 : 255);
            if (done) fill(cx + 22, cy + 9, 108, 1.5f, side_color[p], 255);
        }
        if (!over && !v->quitting) {
            panel(x, 429, 288, 24, v->ready[p] ? GREEN : 0x39456E);
            if (v->ready[p]) fill(x + 2, 431, 284, 20, GREEN, 255);
        }
    }
    if (over || v->quitting) panel(24, 429, 592, 24, v->quitting ? RED : GOLD);
}

/* ---- the scene ---- */

static void draw_back(void* object)
{
    const IronView* v = ui.view;
    int i;
    (void) object;
    if (v == NULL || ui.back == NULL) return;
    layer_z = ui.back->pos_z;
    for (i = 0; i < 24; i++)   /* night blue to deep red */
        fill(-120, i * 20, 880, 20, (unsigned) (10 + i) << 16 | (unsigned) (12 - i / 4) << 8 | (unsigned) (38 - i), 255);
    for (i = 0; i < 9; i++) {   /* a slow drift of bars, so the screen isn't still */
        const float at = (float) ((v->frame / 2 + i * 110) % 990) - 160;
        fill(at, 0, 26, 480, 0xFFFFFF, 7);
    }
    if (v->page == IRON_PAGE_RULES) rules_panels(v);
    else lists_panels(v);
}

static void redraw(const IronView* v)
{
    words_clear(&ui.left);
    words_clear(&ui.center);
    words_clear(&ui.right);
    if (v->page == IRON_PAGE_RULES) rules_words(v);
    else lists_words(v);
}

void IronUi_Create(IronView* view)
{
    memset(&ui, 0, sizeof ui);
    ui.view = view;
    load_icons();
    HSD_SisLib_803A62A0(FONT, "SdMenu.usd", "SIS_MenuData");
    HSD_SisLib_803A611C(FONT, NULL, 7, 8, 128, 5, 128, 0);   /* canvas 0: the panels */
    HSD_SisLib_803A611C(FONT, NULL, 7, 8, 128, 6, 128, 2);   /* canvas 1: the words, over the portraits' camera */
    ui.back = HSD_SisLib_803A6754(FONT, 0);
    ui.back->render_callback = draw_back;
    words_create(&ui.left, 0, 6144);
    words_create(&ui.center, 1, 3072);
    words_create(&ui.right, 2, 1536);
    ui.camera = GObj_Create(2, 3, 128);
    HSD_GObjObject_80390A70(ui.camera, HSD_GObj_CameraKind, HSD_CObjLoadDesc((HSD_CObjDesc*) &camera_desc));
    GObj_SetupGXLinkMax(ui.camera, HSD_GObj_803910D8, 1);
    ui.camera->gxlink_prios = 1ULL << 1;
    if (view->page == IRON_PAGE_LISTS) portraits_create();
    view->dirty = 1;
    IronUi_Update(view);
}

void IronUi_Update(IronView* view)
{
    if (!view->dirty) return;
    view->dirty = 0;
    portraits_update(view);
    redraw(view);
}

void IronUi_Destroy(void)
{
    int p;
    for (p = 0; p < 2; p++) if (ui.portraits[p]) HSD_GObjFree(ui.portraits[p]);
    if (ui.archive) lbArchive_80016EFC(ui.archive);
    HSD_SisLib_803A5CC4(ui.left.text);
    HSD_SisLib_803A5CC4(ui.center.text);
    HSD_SisLib_803A5CC4(ui.right.text);
    HSD_SisLib_803A5CC4(ui.back);
    HSD_SisLib_803A5F50(FONT);
    HSD_GObjFree(ui.camera);
    memset(&ui, 0, sizeof ui);
}
