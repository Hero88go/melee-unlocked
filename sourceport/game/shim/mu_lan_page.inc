/* The LAN page's own look, included by mu_lobby_page.inc (it shares that file's and mu_slippi_menu.c's state): the
 * online menu's third page on the menu's own rows, its own description box and its own glass card. The rows are the
 * rooms on this network (four at a time, the list moves with the cursor) and "Create a room". The picked room's mode
 * and players lie on the glass card at the card's own slant: the text is the game's, drawn through a matrix made from
 * the card's corners. Create a room keeps the card's own picture. */
#include <sysdolphin/baselib/sislib_font.h>   /* the letters' margins */
static struct { unsigned char raw[24 + 32 + 32 + 1 + CARD_SEATS * 17]; unsigned int size; } lan_card;
static HSD_Text* lan_text;
static int lan_card_row = -1, lan_card_age, lan_seats;
static float lan_card_step;

/* The glass card's corners on the picture, as the plane they lie on (its flat size 311 x 428): across, up and depth. */
static const float lan_plane[3][3] = {
    { 0.00121594957f, 0.0f, 0.423135464f },
    { -6.95570795e-06f, -0.00174800969f, 0.394444444f },
    { -0.000341462027f, 0.0f, 1.0f },
};
/* `slant`: how far a letter's top leans right, for each unit up. */
static void lan_card_matrix(Mtx out, float slant)
{
    HSD_CObj* cobj = HSD_CObjGetCurrent();
    Mtx view;
    float tall, wide, depth;
    int i;
    HSD_CObjGetViewingMtx(cobj, view);
    tall = tanf(HSD_CObjGetFov(cobj) * 0.5f * 3.14159265f / 180.0f);
    /* Slippi widescreen loads each camera 320/219 wider (cobj.c): the card keeps its place, so its text does too. */
    wide = tall * HSD_CObjGetAspect(cobj) * (mu_widescreen() ? 219.0f / 320.0f : 1.0f);
    depth = -(view[2][2] * 17.0f + view[2][3]);   /* as far as the menu's other text */
    if (depth < 1.0f) depth = 1.0f;
    for (i = 0; i < 3; ++i) {
        const float k = depth * (i == 0 ? wide : i == 1 ? tall : -1.0f);
        out[i][0] = lan_plane[i][0] * k;
        out[i][1] = -lan_plane[i][1] * k + slant * out[i][0];   /* the text's down is the model's -y */
        out[i][2] = 0.0f;
        out[i][3] = lan_plane[i][2] * k;
    }
}

#define LAN_SLANT 0.22f
/* The text's render callback, after its own matrix is loaded: the icons and the line under the mode upright on the
 * card, then the letters' matrix, slanted as the card's own words are. */
static void lan_card_draw(void* object)
{
    HSD_GObj* gobj = object;
    HSD_Text* text = gobj != NULL ? gobj->user_data : NULL;
    static const GXColor rule = { 200, 218, 226, 115 };
    Mtx m;
    int i;
    if (text == NULL || !lobby_lan) return;
    lan_card_matrix(m, 0.0f);
    GXLoadPosMtxImm(m, GX_PNMTX0);
    r1_fill(20.0f, 108.0f, 262.0f, 1.5f, rule, 0.0f);
    for (i = 0; i < lan_seats; ++i) card_quad(lan_card.raw[89 + i * 17], 20.0f, 126.0f + i * lan_card_step, 28.0f, 0.0f);
    lan_card_matrix(m, LAN_SLANT);
    GXLoadPosMtxImm(m, GX_PNMTX0);
}


static float lan_width(const char* words)
{
    u8 code[512];
    float w = 0.0f;
    int i = 0, n;
    if (strlen(words) > 40) return 640.0f;
    n = HSD_SisLib_803A67EC(code, (u8*) words);
    while (i < n) {
        const unsigned op = code[i];
        if (op == 0x20) w += 34.0f - (float) (HSD_SisLib_8040CB00[code[i + 1]].left + HSD_SisLib_8040CB00[code[i + 1]].right);
        else if (op >= 0x20) w += 32.0f;
        else if (op == 0x1A) w += 16.0f;
        i += op >= 0x20 ? 2 : op == 5 ? 3 : op == 12 ? 4 : (op >= 6 && op <= 10) || op == 14 ? 5 : 1;   /* 803A6478's command sizes */
    }
    return w;
}
/* A line on the card: `y` its capitals' middle, `px` the letters' cell, narrowed to `room` when it is longer. */
static void lan_put(float x, float y, float px, float across, float room, const char* words, GXColor* ink)
{
    const float size = px / 32.0f;
    float sx = size * across, w;
    int id;
    if (!words[0]) return;
    w = lan_width(words) * sx;
    if (w > room) sx *= room / w;
    id = HSD_SisLib_803A6B98(lan_text, x + LAN_SLANT * y, y - px * 0.5f, "%s", words);
    HSD_SisLib_803A7548(lan_text, id, sx, size);
    HSD_SisLib_803A74F0(lan_text, id, ink);
}

static void lan_card_free(void)
{
    if (lan_text != NULL) HSD_SisLib_803A5CC4(lan_text);
    lan_text = NULL;
    lan_card_row = -1;
    lan_card.size = 0;
}

static void lan_card_frame(int row, int idle)
{
    static unsigned char now[24 + 32 + 32 + 1 + CARD_SEATS * 17 + 1 + CARD_PARTY * 17];
    static GXColor ice = { 200, 218, 226, 255 }, dim = { 128, 152, 164, 255 };
    const int option = mu_slippi_menu_option(row);
    char words[33];
    u8 ask[2] = { 0x64, (u8) row };
    unsigned int got = 0;
    int i, n;
    if (!idle || option < MU_SLP_OPT_LOBBY0 || option >= MU_SLP_OPT_LOBBY0 + lobby_n) { lan_card_free(); return; }
    if (row == lan_card_row && ++lan_card_age % 30 != 0) return;
    if (mu_slippi_cmd(CMD_YOUGAME_MENU, ask, 2, now, sizeof now, &got) != 0 || got < 90) return;
    n = now[88] > CARD_SEATS ? CARD_SEATS : now[88];
    if (got < 89u + (unsigned) n * 17u) return;
    got = 89u + (unsigned) n * 17u;
    if (lan_text != NULL && row == lan_card_row && got == lan_card.size && memcmp(now, lan_card.raw, got) == 0) return;
    lan_card_free();
    memcpy(lan_card.raw, now, got);
    lan_card.size = got;
    lan_card_row = row;
    lan_card_age = 0;
    lan_seats = n;
    lan_card_step = n > 5 ? 168.0f / (float) (n - 1) : 42.0f;   /* seven lines still end above the last one */
    lan_text = HSD_SisLib_803A6754(0, mn_804D6BB4);
    if (lan_text == NULL) return;
    lan_text->pos_x = lan_text->pos_y = lan_text->pos_z = 0.0f;
    lan_text->font_size.x = lan_text->font_size.y = 1.0f;
    lan_text->default_kerning = 1;
    lan_text->default_alignment = 0;
    lan_text->render_callback = lan_card_draw;
    memcpy(words, now + 24, 32); words[32] = 0;
    lan_put(20.0f, 86.0f, 38.0f, 0.95f, 262.0f, words, &ice);
    for (i = 0; i < n; ++i) {
        const unsigned char* seat = now + 89 + i * 17;
        const float y = 140.0f + i * lan_card_step;
        const int open = seat[0] == 0xFF, icon = seat[0] < 26;
        memcpy(words, seat + 1, 16); words[16] = 0;
        card_ask_icon(seat[0]);
        lan_put(icon ? 58.0f : 24.0f, y, open ? 31.0f : 33.0f, 0.92f, icon ? 204.0f : 238.0f, words, open ? &dim : &ice);
    }
    memcpy(words, now + 56, 32); words[32] = 0;
    lan_put(20.0f, 342.0f, 26.0f, 0.92f, 262.0f, words, &dim);
}

/* The menu's rows as they are, at one size: the pose the menu gives four rows (five when all are used), so a room that
 * comes or goes does not change the others' size. */
static void lan_rows_frame(MainMenuData* data)
{
    static MainMenuData* posed;
    static int posed_count;
    const int count = mu_slippi_menu_count();
    int i;
    if (data == posed && count == posed_count) return;
    posed = data;
    posed_count = count;
    for (i = 0; i < count && i < 8; ++i) {
        HSD_JObj* slot = data->tree[4 + mn_80229A04(MENU_KIND_8, i)];
        if (slot == NULL) continue;
        HSD_JObjReqAnim(slot, count > 4 ? 5.0f : 4.0f);
        HSD_JObjAnim(slot);
    }
}

static void lan_page_again(int row)
{
    mu_mnmain_install_online_menu();
    mn_80229894(MENU_KIND_8, (u16) row, 1);
    slp.force_clear = 1;
}

/* The rooms again, twice a second. A list as long as before keeps its rows and takes the new words; a longer or shorter
 * one is shown again with the cursor on the row it was on. */
static int lan_list_frame(int row)
{
    const int before = lobby_n;
    const int on_create = row >= (lobby_n > 0 ? lobby_n : 0);
    static char line[48];
    int changed;
    if (++lobby_frames % (lobby_frames < 90 ? 10 : 30) != 0 || mn_804D6BC8.cooldown != 0) return 0;
    changed = lobby_fetch();
    if (lan_first > 0 && lan_first + LOBBY_ROWS > lan_total) {   /* rooms closed: no empty places at the end */
        lan_first = lan_total > LOBBY_ROWS ? lan_total - LOBBY_ROWS : 0;
        lan_ask(0x10 + lan_first);
        changed |= lobby_fetch();
    }
    if (lobby_n != before) {
        const int last = mu_slippi_menu_count() - 1;
        /* The first answers come a moment after the page opens: the cursor waits on the first room then, not on Create. */
        if (before <= 0 && lobby_frames <= 90) lan_page_again(0);
        else lan_page_again(on_create || row > last ? last : row);
        return 1;
    }
    if (changed) lan_relabel = 1;
    if (row < lobby_n && row < LOBBY_ROWS && strcmp(line, lobby_line[row]) != 0) {   /* the picked room's line: who joined, a match */
        strcpy(line, lobby_line[row]);
        pages_refresh = 1;
    }
    return 0;
}

/* After the row's words: where Z goes, or that the list goes on above or below. */
static const char* lan_hint(void)
{
    const int row = mn_804A04F0.hovered_selection;
    if (row == LOBBY_ROWS - 1 && lobby_n == LOBBY_ROWS && lan_first + LOBBY_ROWS < lan_total) return "  Down: More";
    if (row == 0 && lan_first > 0) return "  Up: More";
    return pages() ? "  Z: YouGame" : "  Z: Slippi";
}

/* Each frame of the menu while the page shows. */
static void lan_page_frame(MainMenuData* data, int row, int idle)
{
    lobby_data = data;
    lan_rows_frame(data);
    if (lan_relabel && idle) {
        int i;
        for (i = 0; i < mu_slippi_menu_count(); ++i) mu_online_pages_relabel(pages_row_label(data, i), i);
        lan_relabel = 0;
        lan_card_row = -1;   /* and the card's */
        pages_refresh = 1;
    }
    lan_card_frame(row, idle);
}

/* A new menu scene: the last one's texts and rows went with it, and the page is not open yet. */
static void lan_page_forget(void)
{
    lan_text = NULL;
    lan_card_row = -1;
    if (!lobby_lan) return;
    lobby_page = 0;
    lobby_lan = 0;
    lobby_n = 0;
    lobby_data = NULL;
    lobby_desc_text = NULL;
    lobby_desc_row = -1;
    lobby_folds = 0;
    lobby_flat_reset();
    memset(lobby_name, 0, sizeof lobby_name);
}
