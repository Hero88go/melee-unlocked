/* Live 3D fighter in the Redesigned character select's door (docs/redesigned-ui/live-3d.md).
 *
 * The game draws a plain model of the door's fighter (no Fighter object) into a rectangle of its own
 * frame buffer and copies it out; private FIFO token 0xF9 tags the copy so the host resolves it into
 * a door-sized texture instead of an EFB copy texture, and the overlay draws that texture in the door.
 * The rectangle is cleared back to the select's erase colour by the copy itself, so the picture the game
 * presents is unchanged.
 *
 * Display only (live-3d.md section 5): no Fighter, Player, stage, camera, item, effect, sound,
 * random-number or lbDvd call. Files are read straight from the disc into heap 0 (the scene heap,
 * rebuilt at every scene change) and parsed in place; the model, its animation objects, one camera
 * and three lights come from the HSD object pools, which the scene change rebuilds too. Off in any
 * console session, Friends room, Slippi online select or replay. Any failure leaves the door on the
 * portrait (state 3) and never asserts.
 *
 * Phase L-A: door 1 (slot 0), locked, Fox and Falco, the offline VS select.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mu_native.h"

#include <string.h>

#include <dolphin/gx.h>
#include <dolphin/os.h>
#include <dolphin/os/OSAlloc.h>
#include <melee/ft/dobjlist.h>
#include <melee/ft/forward.h>
#include <melee/ft/ftdata.h>
#include <melee/ft/ftparts.h>
#include <melee/ft/types.h>
#include <melee/gm/forward.h>
#include <melee/gm/gm_1A3F.h>
#include <melee/lb/lbanim.h>
#include <melee/vi/vi.h>
#include <sysdolphin/baselib/archive.h>
#include <sysdolphin/baselib/cobj.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/gobj.h>
#include <sysdolphin/baselib/initialize.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/lobj.h>
#include <sysdolphin/baselib/random.h>
#include "mu_gxpipe.h"

typedef u8 uint8_t;
typedef s8 int8_t;
typedef u16 uint16_t;
typedef s16 int16_t;
typedef u32 uint32_t;
typedef s32 int32_t;
#define MU_RUI_NO_STDINT 1
#include "mu_redesigned_ui.h"

const char* mu_test_getenv(const char* name);
void* mu_os_heap_descriptor(int heap, unsigned int* size);
int mu_lobby_css(void);
int mu_slippi_css_online(void);
int mu_online_active(void);
int mu_online_resim_active(void);
int mu_replay_on(void);
unsigned int mu_rui_flags(void);
int mu_rui_css_active(void);   /* shim/mu_redesigned_ui.c: 0 in a console session, a join or a resimulation */
/* shim/mu_live3d_abi.c: the disc, read straight into the caller's buffer (no DVD queue, no event). */
int mu_live3d_abi_file(const char* path, unsigned int* start, unsigned int* length);
int mu_live3d_abi_read(unsigned int start, unsigned int length, void* dst);
/* The host's clock, for the budget line (shim/mu_live3d_abi.c). */
unsigned long long mu_live3d_abi_ticks_us(void);

/* The game's own tables (ft/ftdata.c), read only. */
struct MuL3NamePair {
    char* a;
    char* b;
};
extern struct MuL3NamePair ftData_803C1F40[FT_KIND_TABLE_MAX];
extern Fighter_CostumeStrings* ftData_803C2360[FT_KIND_TABLE_MAX];

/* ---- heap 0 ---- */

/* OSAlloc.c's own records (release layout, no ENABLE_HEAPDESC), read only. */
typedef struct MuL3Cell {
    struct MuL3Cell* prev;
    struct MuL3Cell* next;
    long size;
} MuL3Cell;
typedef struct MuL3HeapDesc {
    long size;
    MuL3Cell* free;
    MuL3Cell* allocated;
} MuL3HeapDesc;

/* Heap 0 (the scene heap): bytes free (payload, as OSCheckHeap counts them) and the largest cell. */
int mu_live3d_heap0(unsigned int* free_bytes, unsigned int* largest, unsigned int* total)
{
    unsigned int size = 0;
    const MuL3HeapDesc* hd = (const MuL3HeapDesc*) mu_os_heap_descriptor(HSD_GetHeap(), &size);
    const MuL3Cell* cell;
    unsigned int f = 0, big = 0;
    if (hd == NULL || size != sizeof(MuL3HeapDesc) || hd->size < 0) {
        return 0;
    }
    for (cell = hd->free; cell != NULL; cell = cell->next) {
        const unsigned int payload = cell->size > 32 ? (unsigned int) cell->size - 32u : 0u;
        f += payload;
        if (payload > big) big = payload;
    }
    if (free_bytes) *free_bytes = f;
    if (largest) *largest = big;
    if (total) *total = (unsigned int) hd->size;
    return 1;
}

/* Tests (MELEE_TEST_LIVE3D_LOG=3): a 64-bit FNV-1a hash of every allocated cell of heap 0 (its place,
 * size and bytes), for the session rule's test (live-3d.md 5.10). Reads only. */
static unsigned long long l3_heap0_hash(void)
{
    unsigned int size = 0;
    const MuL3HeapDesc* hd = (const MuL3HeapDesc*) mu_os_heap_descriptor(HSD_GetHeap(), &size);
    const MuL3Cell* cell;
    unsigned long long h = 1469598103934665603ull;
    if (hd == NULL || size != sizeof(MuL3HeapDesc) || hd->size < 0) return 0;
    for (cell = hd->allocated; cell != NULL; cell = cell->next) {
        const unsigned char* p = (const unsigned char*) cell;
        long i, n = cell->size;
        unsigned long long where = (unsigned long long) (uintptr_t) cell;
        for (i = 0; i < 8; i++) { h ^= (unsigned char) (where >> (8 * i)); h *= 1099511628211ull; }
        for (i = 32; i < n; i++) { h ^= p[i]; h *= 1099511628211ull; }
    }
    return h;
}

/* ---- the module ---- */

#define L3_SLOTS 4
#define L3_MAX_BLOCKS 4
#define L3_MAX_DOBJS 124
#define L3_MAX_JOINTS 140
#define L3_MODULE_CAP (6u << 20)   /* live-3d.md 3.5: the module's share of heap 0 */
#define L3_HEAP_FLOOR (1u << 20)   /* and heap 0 never below this */
/* The copied rectangle of the frame buffer, native pixels. Inside the select's own picture (its erase
 * colour) at every shape the port draws: True widescreen keeps the game's full-screen cameras to the
 * 73:60 middle of a wider frame buffer (x 101 to 539 of 640 at 16:9, 153 to 487 at 21:9), and the
 * copy's clear puts back exactly that colour. A small viewport like this one is never widened. */
#define L3_X0 160
#define L3_Y0 40
#define L3_W 320
#define L3_H 400

enum { L3_FAIL_NONE, L3_FAIL_ALLOC, L3_FAIL_LATE, L3_FAIL_MISMATCH, L3_FAIL_PARSE };

/* The allow-list (live-3d.md 3.6): external kind, internal kind, model group defaults (the groups the
 * fighter's own OnDeath sets: Fox and Falco show the holstered blaster), framing. */
typedef struct L3Fighter {
    u8 ckind;
    u8 internal;
    s8 group0;
    float look_y, distance;   /* world units: the camera looks at (0, look_y, 0) from z = distance */
} L3Fighter;
static const L3Fighter l3_fighters[] = {
    { CKind_Fox, Ft_Kind_Fox, 0, 6.9f, 53.0f },
    { CKind_Falco, Ft_Kind_Falco, 0, 7.2f, 55.0f },
};

typedef struct L3Slot {
    u8 state;      /* MU_RUI_LIVE_* */
    u8 kind;       /* external kind on show (0xFF none) */
    u8 costume;
    u8 anim;       /* 1 playing */
    u32 seq;       /* rises on every change */
    const L3Fighter* fighter;
    void* blocks[L3_MAX_BLOCKS];
    u32 block_size[L3_MAX_BLOCKS];
    int nblocks;
    HSD_Archive arc_ft, arc_costume, arc_vi, arc_anim;
    HSD_JObj* root;
    FigaTree* tree;
    float frame, end_frame;
    DObjList dobjs;
    HSD_DObj* dobj_data[L3_MAX_DOBJS];
    DObjList no_dobjs;
    FtPartsVis vis;
    u32 load_us;   /* the last load's time on the simulation thread */
    u8 drawn;      /* this seq's model has been drawn and copied out at least once */
    u8 pose_new;   /* the pose changed since the last draw (a playing model is drawn only then) */
    u8 phase;      /* a playing model's pose moves on every second select frame (L-B0, decision 18) */
} L3Slot;

static struct {
    int env_read;
    int inproc_optin;      /* frozen/opt-in: 1 only with MELEE_RUI_INPROC_LIVE3D=1 or a live3d test env */
    int log_on;
    int fail;
    int framing_set;
    float framing[3];      /* MELEE_TEST_LIVE3D_FRAME=look_y,distance,yaw_degrees (tests: tuning) */
    int heaphash_on;       /* MELEE_TEST_LIVE3D_HEAPHASH=1 (-1: not read yet) */
    int draw_repeat;       /* MELEE_TEST_LIVE3D_DRAW_REPEAT=n: draw each model n times (cost of n fighters) */
    int on;                /* allowed this visit (flags and session, decided at entry) */
    int stopped;           /* a session started mid-visit: nothing more is loaded, freed or drawn */
    unsigned int frames;
    unsigned int sss_frames;   /* stage-select frames since the select's entry (tests: the heap line) */
    u32 module_bytes;
    u32 frame_us;          /* this frame's module time (budget line) */
    u32 draw_us;           /* the camera callback's time this frame: the draws and their decode (budget) */
    u32 draws;             /* models drawn this frame (budget) */
    HSD_CObj* cobj;
    HSD_LObj* lights;      /* ambient -> key -> rim */
    L3Slot slot[L3_SLOTS];
    __attribute__((aligned(32))) u8 copy_key[2][32];   /* EFB copy destinations: keys only, never written */
} l3 = { .heaphash_on = -1, .draw_repeat = 1 };

MU_EXCLUSIONS(live3d, { &l3, sizeof(l3) })

static void l3_log(const char* fmt, ...)
{
    char line[256];
    __builtin_va_list args;
    int vsnprintf(char* buffer, __SIZE_TYPE__ size, const char* format, __builtin_va_list a);
    if (!l3.log_on) return;
    __builtin_va_start(args, fmt);
    vsnprintf(line, sizeof line, fmt, args);
    __builtin_va_end(args);
    OSReport("live3d: %s\n", line);
}

static void l3_read_env(void)
{
    const char* v;
    if (l3.env_read) return;
    l3.env_read = 1;
    v = mu_test_getenv("MELEE_TEST_LIVE3D_LOG");
    /* 2: the heap line every frame; 3: with heap 0's hash */
    l3.log_on = v == NULL ? 0 : v[0] == '3' ? 3 : v[0] == '2' ? 2 : v[0] == '1';
    v = mu_test_getenv("MELEE_TEST_RUI_LIVE3D_FAIL");
    l3.fail = L3_FAIL_NONE;
    if (v != NULL) {
        if (strcmp(v, "alloc") == 0) l3.fail = L3_FAIL_ALLOC;
        else if (strcmp(v, "late") == 0) l3.fail = L3_FAIL_LATE;
        else if (strcmp(v, "mismatch") == 0) l3.fail = L3_FAIL_MISMATCH;
        else if (strcmp(v, "parse") == 0) l3.fail = L3_FAIL_PARSE;
    }
    v = mu_test_getenv("MELEE_TEST_LIVE3D_FRAME");
    if (v != NULL) {
        int n = 0;
        while (n < 3 && *v) {
            float sign = 1.0f, value = 0.0f, scale = 0.0f;
            if (*v == '-') { sign = -1.0f; ++v; }
            for (; (*v >= '0' && *v <= '9') || *v == '.'; ++v) {
                if (*v == '.') { scale = 1.0f; continue; }
                value = value * 10.0f + (float) (*v - '0');
                if (scale > 0.0f) scale *= 10.0f;
            }
            l3.framing[n++] = sign * (scale > 0.0f ? value / scale : value);
            if (*v != ',') break;
            ++v;
        }
        l3.framing_set = n == 3;
    }
    v = mu_test_getenv("MELEE_TEST_LIVE3D_DRAW_REPEAT");
    l3.draw_repeat = v != NULL && v[0] >= '1' && v[0] <= '4' ? v[0] - '0' : 1;
    /* In-process live3d is frozen/opt-in only (Phase C: host-side animated 3D fighters carry
     * 0.000 ms sim cost). Keep all existing live3d_probe.py test switches working intact. */
    v = mu_test_getenv("MELEE_RUI_INPROC_LIVE3D");
    l3.inproc_optin = (v != NULL && v[0] == '1') ||
                      mu_test_getenv("MELEE_TEST_LIVE3D_LOG") != NULL ||
                      mu_test_getenv("MELEE_TEST_RUI_LIVE3D_FAIL") != NULL ||
                      mu_test_getenv("MELEE_TEST_LIVE3D_FRAME") != NULL ||
                      mu_test_getenv("MELEE_TEST_LIVE3D_DRAW_REPEAT") != NULL ||
                      mu_test_getenv("MELEE_TEST_LIVE3D_HEAPHASH") != NULL ||
                      mu_test_getenv("MELEE_TEST_LIVE3D_SESSION_AT") != NULL ||
                      mu_test_getenv("MELEE_TEST_RUI_LIVE3D_MATTE") != NULL;
}

/* The select's frames this visit: the test switch MELEE_TEST_LIVE3D_SESSION_AT=N, which lives with the
 * session rule (shim/mu_redesigned_ui.c mu_rui_session_vanilla), counts from here. */
unsigned int mu_live3d_select_frames(void)
{
    return l3.frames;
}

/* The session rules (live-3d.md 5.8): offline VS select only. Console sessions (menus in lockstep,
 * a join pending or locked), Friends rooms, the Slippi online select, resimulation and replays: never.
 * The console session, the join and the resimulation are mu_rui_session_vanilla's, which
 * mu_rui_css_active applies (l3_flags_ok): asked once (review P11). */
static int l3_session_ok(void)
{
    return gm_GetCurrentGameMode() == GM_VS && !mu_lobby_css() && !mu_slippi_css_online() && !mu_online_active() &&
           !mu_online_resim_active() && !mu_replay_on();
}

static int l3_flags_ok(void)
{
    const unsigned int f = mu_rui_flags();
    return l3.inproc_optin && (f & MU_RUI_FLAG_LIVE3D) != 0 && mu_rui_css_active();
}

static void l3_log(const char* fmt, ...);

/* The one guard both entry points use (live-3d.md 5.10): the visit's decision at entry, the session
 * rules and the flags now. Once it fails the module stops for the rest of the visit: nothing more is
 * loaded, freed or drawn. */
static int l3_may_run(const char* where)
{
    int i;
    if (!l3.on || l3.stopped) return 0;
    if (l3_session_ok() && l3_flags_ok()) return 1;
    l3.stopped = 1;
    for (i = 0; i < L3_SLOTS; i++) l3.slot[i].state = MU_RUI_LIVE_NONE;
    l3_log("stopped in %s (session, setting, or the host gave the view up) at select frame %u", where, l3.frames);
    return 0;
}

/* ---- heap 0 blocks ---- */

static void* l3_alloc(L3Slot* s, u32 size)
{
    unsigned int f = 0, big = 0;
    void* p;
    size = (size + 31u) & ~31u;
    if (s->nblocks >= L3_MAX_BLOCKS || l3.fail == L3_FAIL_ALLOC) return NULL;
    if (l3.module_bytes + size > L3_MODULE_CAP) return NULL;
    if (!mu_live3d_heap0(&f, &big, NULL) || f < size + L3_HEAP_FLOOR || big < size + 64u) return NULL;
    p = OSAllocFromHeap(HSD_GetHeap(), size);
    if (p == NULL) return NULL;
    s->blocks[s->nblocks] = p;
    s->block_size[s->nblocks] = size;
    s->nblocks++;
    l3.module_bytes += size;
    return p;
}

static void l3_free_blocks(L3Slot* s)
{
    while (s->nblocks > 0) {
        s->nblocks--;
        OSFreeToHeap(HSD_GetHeap(), s->blocks[s->nblocks]);
        l3.module_bytes -= s->block_size[s->nblocks];
        s->blocks[s->nblocks] = NULL;
    }
}

/* ---- the parse check (a malformed mod is a refusal, never a stop) ---- */

static u32 l3_be32(const u8* p)
{
    return (u32) p[0] << 24 | (u32) p[1] << 16 | (u32) p[2] << 8 | p[3];
}

static int l3_archive_ok(const u8* src, u32 length)
{
    u32 file_size, data_size, nb_reloc, nb_public, nb_extern, end, i, sym_start;
    if (length < 0x20) return 0;
    file_size = l3_be32(src + 0x00);
    data_size = l3_be32(src + 0x04);
    nb_reloc = l3_be32(src + 0x08);
    nb_public = l3_be32(src + 0x0C);
    nb_extern = l3_be32(src + 0x10);
    if (file_size != length || data_size > length || nb_reloc > length / 4 || nb_public > length / 8 ||
        nb_extern > length / 8) {
        return 0;
    }
    end = 0x20 + data_size;
    if (end > length || nb_reloc * 4u > length - end) return 0;
    end += nb_reloc * 4u;
    if (nb_public * 8u > length - end) return 0;
    end += nb_public * 8u;
    if (nb_extern * 8u > length - end) return 0;
    end += nb_extern * 8u;
    sym_start = end;
    /* Every relocation patches a word inside the data and points inside it. */
    for (i = 0; i < nb_reloc; i++) {
        const u32 at = l3_be32(src + 0x20 + data_size + i * 4u);
        if (at > data_size - 4u || data_size < 4u || l3_be32(src + 0x20 + at) > data_size) return 0;
    }
    /* Every public symbol lies in the data, its name in the string table. */
    for (i = 0; i < nb_public; i++) {
        const u8* rec = src + 0x20 + data_size + nb_reloc * 4u + i * 8u;
        if (l3_be32(rec) > data_size || l3_be32(rec + 4) >= length - sym_start) return 0;
    }
    return 1;
}

/* A refusal: logged with MELEE_TEST_LIVE3D_LOG=1, otherwise silent (live-3d.md 7: a fallback is
 * never an error). */
static void* l3_refused(const char* what, const char* why)
{
    l3_log("refused %s: %s", what != NULL ? what : "?", why);
    return NULL;
}

static int l3_no(const char* what, const char* why)
{
    l3_refused(what, why);
    return 0;
}

static void* l3_load_file(L3Slot* s, const char* path, HSD_Archive* arc)
{
    unsigned int start = 0, length = 0;
    u8* data;
    int i = 0;
    const char* sym;
    if (path == NULL || !mu_live3d_abi_file(path, &start, &length) || length < 0x20) return l3_refused(path, "not on the disc");
    data = (u8*) l3_alloc(s, length);
    if (data == NULL) return l3_refused(path, "no room in heap 0 (cap or floor)");
    if (!mu_live3d_abi_read(start, length, data)) return l3_refused(path, "disc read");
    if (l3.fail == L3_FAIL_PARSE || !l3_archive_ok(data, length)) return l3_refused(path, "parse check");
    if (HSD_ArchiveParse(arc, data, length) == -1) return l3_refused(path, "archive parse");
    /* As lbArchive_InitializeDAT: resolve the file's own external references. */
    while ((sym = HSD_ArchiveGetExtern(arc, i++)) != NULL) {
        HSD_ArchiveLocateExtern(arc, sym, NULL);
    }
    return data;
}

/* ---- the model ---- */

static int l3_contains(const char* text, const char* word)
{
    const unsigned int n = (unsigned int) strlen(word);
    for (; *text != '\0'; text++) {
        if (strncmp(text, word, n) == 0) return 1;
    }
    return 0;
}

static void l3_free_slot(L3Slot* s)
{
    if (s->root != NULL) {
        HSD_JObjRemoveAll(s->root);
        s->root = NULL;
    }
    l3_free_blocks(s);
    s->tree = NULL;
    s->fighter = NULL;
    s->dobjs.count = 0;
}

/* The next joint in the tree order the fighter code uses (ftParts_SetupParts): children first unless
 * the joint is an instance, then siblings, then back up. */
static HSD_JObj* l3_next_joint(HSD_JObj* j)
{
    if (!(HSD_JObjGetFlags(j) & JOBJ_INSTANCE) && HSD_JObjGetChild(j) != NULL) {
        return HSD_JObjGetChild(j);
    }
    while (j != NULL) {
        if (HSD_JObjGetNext(j) != NULL) return HSD_JObjGetNext(j);
        j = HSD_JObjGetParent(j);
    }
    return NULL;
}

/* The idle animation of the intro scenes (PlXxDViWaitAJ.dat): the demo motion entry of the fighter's
 * own data named for it, an embedded archive at its offset in the file's motion block. */
static FigaTree* l3_load_anim(L3Slot* s, ftData* fd, int internal, int ckind)
{
    Fighter_DemoStrings* demo = ftData_803C2468[internal];
    Fighter_WaitAnimData* table;
    const u8* block;
    int i, count = ftData_UnkIntPairs[internal].count;
    if (demo == NULL || demo->vi_wait_filename == NULL || DISC_NULL(fd->x14) || count <= 0 || count > 32) {
        return (FigaTree*) l3_refused("idle motion", "no demo motions");
    }
    if (l3_load_file(s, viGetCharAnimByIndex(ckind), &s->arc_vi) == NULL) return NULL;
    block = (const u8*) HSD_ArchiveGetPublicAddress(&s->arc_vi, demo->vi_wait_filename);
    if (block == NULL) return (FigaTree*) l3_refused(demo->vi_wait_filename, "no motion block");
    table = DP(fd->x14);
    /* The intro scenes' wait (ftDemo_CreateFighter: demo kind 8 is motion 13, named ..._Wait1_): the
     * file's block holds that one motion. */
    for (i = 0; i < count; i++) {
        const char* name = DP(table[i].x0);
        const u32 off = (u32) table[i].x4, size = (u32) table[i].x8;
        u8* copy;
        if (i != 13 && !(i == count - 1 && count != 14)) continue;
        if (name == NULL || size < 0x20 || size > 0x10000 || !l3_contains(name, "_Wait1_")) continue;
        if (s->arc_vi.header.data_size < off + size ||
            block + off + size > (const u8*) s->arc_vi.data + s->arc_vi.header.data_size) {
            break;
        }
        copy = (u8*) l3_alloc(s, size);
        if (copy == NULL) break;
        memcpy(copy, block + off, size);
        if (!l3_archive_ok(copy, size) || HSD_ArchiveParse(&s->arc_anim, copy, size) == -1) break;
        l3_log("anim %s (%u bytes)", name, size);
        return (FigaTree*) HSD_ArchiveGetPublicAddress(&s->arc_anim, name);
    }
    return (FigaTree*) l3_refused("idle motion", "not found");
}

static void l3_apply_anim(L3Slot* s)
{
    const s8* node = DP(s->tree->nodes);
    FigaTrack* track = DP(s->tree->tracks);
    HSD_JObj* j = s->root;
    int n = 0;
    while (*node != -1 && j != NULL && n < L3_MAX_JOINTS) {
        lbAnim_8001E6D8(j, s->tree, track, *node);
        track += *node;
        ++node;
        j = l3_next_joint(j);
        ++n;
    }
    s->end_frame = s->tree->frames;
    s->frame = 0.0f;
    HSD_JObjReqAnimAll(s->root, 0.0f);
    HSD_JObjAnimAll(s->root);
}

/* The high-detail mesh set as a match draws it (ftParts_800749CC, then the draw's own choice of
 * table 0): every switchable mesh hidden, then table 0's groups shown at the fighter's defaults. */
static void l3_apply_parts(L3Slot* s, ftData* fd)
{
    struct ftData_x8* x8 = DP(fd->x8);
    FtPartsVisLookup* lookup;
    HSD_JObj* j;
    int i, k, n = 0;
    for (j = s->root; j != NULL && n < L3_MAX_DOBJS; j = l3_next_joint(j)) {
        HSD_DObj* d;
        for (d = HSD_JObjGetDObj(j); d != NULL && n < L3_MAX_DOBJS; d = d->next) {
            s->dobj_data[n++] = d;
        }
    }
    s->dobjs.count = (u32) n;
    s->dobjs.data = s->dobj_data;
    s->no_dobjs.count = 0;
    s->no_dobjs.data = s->dobj_data;
    ftParts_8007487C(&x8->x0, &s->vis, s->costume, &s->dobjs, &s->no_dobjs);
    lookup = s->vis.xC[0];
    if (lookup == NULL) return;
    for (i = 0; i < (int) s->vis.model_num; i++) {
        const int want = i == 0 ? s->fighter->group0 : -1;
        for (k = 0; k < lookup[i].x0; k++) {
            TempS* t = &DP(lookup[i].x4)[k];
            const u8* idx = DP(t->x4);
            int m;
            for (m = 0; m < t->x0; m++) {
                if (idx[m] >= s->dobjs.count || s->dobj_data[idx[m]] == NULL) continue;
                if (k == want) HSD_DObjClearFlags(s->dobj_data[idx[m]], 1);
                else HSD_DObjSetFlags(s->dobj_data[idx[m]], 1);
            }
        }
    }
}

/* Builds the slot's model. Every step is checked before it allocates; a failure frees what was
 * taken and leaves state 3. */
static int l3_build(L3Slot* s, const L3Fighter* f, int costume)
{
    ftData* fd;
    Fighter_CostumeStrings* cs;
    HSD_Joint* joint;
    struct ftData_x8* x8;
    const int internal = f->internal;
    if (costume < 0 || costume >= (int) CostumeListsForeachCharacter[internal].numCostumes) return 0;
    cs = ftData_803C2360[internal] != NULL ? &ftData_803C2360[internal][costume] : NULL;
    if (cs == NULL || cs->dat_filename == NULL || cs->joint_name == NULL) return 0;
    s->fighter = f;
    s->costume = (u8) costume;
    if (l3_load_file(s, ftData_803C1F40[internal].a, &s->arc_ft) == NULL) return 0;
    fd = (ftData*) HSD_ArchiveGetPublicAddress(&s->arc_ft, ftData_803C1F40[internal].b);
    if (fd == NULL || DISC_NULL(fd->x8)) return l3_no(ftData_803C1F40[internal].b, "no fighter data");
    x8 = DP(fd->x8);
    if (x8->x0.model_num > 11 || DISC_NULL(x8->x0.vis_table)) return l3_no("parts table", "out of range");
    if (l3_load_file(s, cs->dat_filename, &s->arc_costume) == NULL) return 0;
    joint = (HSD_Joint*) HSD_ArchiveGetPublicAddress(&s->arc_costume, cs->joint_name);
    if (joint == NULL) return l3_no(cs->joint_name, "no model");
    s->tree = l3_load_anim(s, fd, internal, f->ckind);
    if (s->tree == NULL || DISC_NULL(s->tree->nodes) || DISC_NULL(s->tree->tracks)) return 0;
    s->root = HSD_JObjLoadJoint(joint);
    if (s->root == NULL) return l3_no(cs->joint_name, "model build");
    l3_apply_parts(s, fd);
    l3_apply_anim(s);
    {
        const float yaw = (l3.framing_set ? l3.framing[2] : -25.0f) * 0.017453292f;
        Vec3 zero = { 0.0f, 0.0f, 0.0f };
        HSD_JObjSetTranslate(s->root, &zero);
        HSD_JObjSetRotationY(s->root, yaw);
    }
    return 1;
}

static const L3Fighter* l3_allowed(int ckind)
{
    unsigned int i;
    for (i = 0; i < sizeof l3_fighters / sizeof l3_fighters[0]; i++) {
        if (l3_fighters[i].ckind == ckind) return &l3_fighters[i];
    }
    return NULL;
}

/* ---- camera and lights (one each per visit, made on first use) ---- */

static int l3_make_scene(void)
{
    HSD_RectS16 vp = { L3_X0, L3_X0 + L3_W, L3_Y0, L3_Y0 + L3_H };
    Scissor sc = { L3_X0, L3_X0 + L3_W, L3_Y0, L3_Y0 + L3_H };
    Vec3 up = { 0.0f, 1.0f, 0.0f };
    HSD_LObj *ambient, *key, *rim;
    GXColor amb_c = { 89, 91, 102, 255 };     /* 35% of paper */
    GXColor key_c = { 244, 246, 255, 255 };   /* paper */
    GXColor rim_c = { 255, 71, 87, 255 };     /* P1's bright red (theme.h port_rgb) */
    Vec3 key_p = { -60.0f, 70.0f, 80.0f };    /* from the name's side and above */
    Vec3 rim_p = { 70.0f, 40.0f, -80.0f };    /* from behind on the far side */
    if (l3.cobj != NULL) return 1;
    l3.cobj = HSD_CObjAlloc();
    if (l3.cobj == NULL) return 0;
    HSD_CObjSetProjectionType(l3.cobj, PROJ_PERSPECTIVE);
    HSD_CObjSetPerspective(l3.cobj, 20.0f, (float) L3_W / (float) L3_H);
    HSD_CObjSetNear(l3.cobj, 4.0f);
    HSD_CObjSetFar(l3.cobj, 400.0f);
    HSD_CObjSetViewport(l3.cobj, &vp);
    HSD_CObjSetScissor(l3.cobj, &sc);
    HSD_CObjSetUpVector(l3.cobj, &up);
    ambient = HSD_LObjAlloc();
    key = HSD_LObjAlloc();
    rim = HSD_LObjAlloc();
    if (ambient == NULL || key == NULL || rim == NULL) return 0;
    HSD_LObjSetFlags(ambient, LOBJ_AMBIENT);
    HSD_LObjSetColor(ambient, amb_c);
    HSD_LObjSetFlags(key, LOBJ_INFINITE | LOBJ_DIFFUSE);
    HSD_LObjSetColor(key, key_c);
    HSD_LObjSetPosition(key, &key_p);
    HSD_LObjSetFlags(rim, LOBJ_INFINITE | LOBJ_DIFFUSE);
    HSD_LObjSetColor(rim, rim_c);
    HSD_LObjSetPosition(rim, &rim_p);
    HSD_LObjSetNext(ambient, key);
    HSD_LObjSetNext(key, rim);
    l3.lights = ambient;
    return 1;
}

static void l3_frame_camera(const L3Slot* s)
{
    const float look_y = l3.framing_set ? l3.framing[0] : s->fighter->look_y;
    const float dist = l3.framing_set ? l3.framing[1] : s->fighter->distance;
    Vec3 eye = { 0.0f, look_y, dist };
    Vec3 at = { 0.0f, look_y, 0.0f };
    HSD_CObjSetEyePosition(l3.cobj, &eye);
    HSD_CObjSetInterest(l3.cobj, &at);
}

/* ---- entry points (mncharsel.c) ---- */

void mu_live3d_css_enter(void)
{
    int i;
    l3_read_env();
    /* Heap 0 and the object pools were rebuilt by the scene change: nothing from the last visit is
     * ours any more. */
    l3.cobj = NULL;
    l3.lights = NULL;
    l3.module_bytes = 0;
    l3.frames = 0;
    l3.sss_frames = 0;
    l3.stopped = 0;
    for (i = 0; i < L3_SLOTS; i++) {
        L3Slot* s = &l3.slot[i];
        const u32 seq = s->seq;
        memset(s, 0, sizeof *s);
        s->kind = 0xFF;
        s->seq = seq;
    }
    l3.on = l3_flags_ok() && l3_session_ok();
    {
        unsigned int f = 0;
        mu_live3d_heap0(&f, NULL, NULL);
        l3_log("enter on=%d flags=%08X heap0_free=%u", l3.on, mu_rui_flags(), f);
    }
}

/* live-3d.md 5.2: the module never draws a random number. Should anything it calls ever do so, the
 * seed is put back as it was and the log says so. */
static void l3_seed_check(u32 before, const char* where)
{
    if (*HSD_RandSeedPtr != before) {
        OSReport("live3d: the random seed changed in %s; restored\n", where);
        *HSD_RandSeedPtr = before;
    }
}

static void l3_css_frame(int running, const int locked[4], const int kinds[4], const int costumes[4]);

void mu_live3d_css_frame(int running, const int locked[4], const int kinds[4], const int costumes[4])
{
    const u32 seed = *HSD_RandSeedPtr;
    l3_css_frame(running, locked, kinds, costumes);
    l3_seed_check(seed, "the select's frame");
}

static void l3_css_frame(int running, const int locked[4], const int kinds[4], const int costumes[4])
{
    const unsigned long long t0 = mu_live3d_abi_ticks_us();
    L3Slot* s = &l3.slot[0];
    unsigned int motion_still;
    ++l3.frames;
    if (l3.log_on && (l3.log_on >= 2 || (l3.frames % 60) == 0)) {
        unsigned int f = 0, big = 0, total = 0;
        mu_live3d_heap0(&f, &big, &total);
        OSReport("live3d: heap0 frame=%u free=%u largest=%u size=%u module=%u locked=%d%d%d%d kinds=%d,%d,%d,%d "
                 "costumes=%d,%d,%d,%d state=%u draws=%u hash=%016llX\n",
                 l3.frames, f, big, total, l3.module_bytes, locked[0], locked[1], locked[2], locked[3], kinds[0],
                 kinds[1], kinds[2], kinds[3], costumes[0], costumes[1], costumes[2], costumes[3],
                 (unsigned) s->state, l3.draws, l3.log_on == 3 ? l3_heap0_hash() : 0ull);
    }
    /* A session or a setting change mid-visit: stop where we are. Heap 0 is the scene's; the next
     * scene change takes it back. Nothing is freed here, so no seat ever sees a free the other did not. */
    if (!l3_may_run("the select's frame")) {
        l3.frame_us = 0;
        l3.draws = 0;      /* the camera callback no longer runs: nothing is drawn */
        l3.draw_us = 0;
        return;
    }
    if (!running) {   /* the select is leaving */
        s->state = MU_RUI_LIVE_NONE;
        l3.frame_us = 0;
        return;
    }
    {
        const L3Fighter* want = locked[0] ? l3_allowed(kinds[0]) : NULL;
        const int want_kind = want != NULL ? kinds[0] : 0xFF;
        const int want_costume = want != NULL ? costumes[0] : 0;
        if (want_kind != s->kind || (want != NULL && want_costume != s->costume)) {
            /* A change: the old model goes at once (the door shows the portrait this frame). */
            if (s->kind != 0xFF || s->root != NULL || s->nblocks > 0) {
                unsigned int f = 0;
                l3_free_slot(s);
                mu_live3d_heap0(&f, NULL, NULL);
                l3_log("freed kind=%u heap0_free=%u module=%u", s->kind, f, l3.module_bytes);
            }
            s->kind = (u8) want_kind;
            s->costume = (u8) want_costume;
            s->seq++;
            s->state = MU_RUI_LIVE_NONE;
            s->anim = 0;
            s->drawn = 0;
            s->pose_new = 1;
            s->phase = 0;
            if (want != NULL) {
                const unsigned long long l0 = mu_live3d_abi_ticks_us();
                if (l3_make_scene() && l3_build(s, want, want_costume)) {
                    s->state = MU_RUI_LIVE_READY;
                } else {
                    l3_free_slot(s);
                    s->state = MU_RUI_LIVE_FAILED;
                }
                s->load_us = (u32) (mu_live3d_abi_ticks_us() - l0);
                {
                    unsigned int f = 0;
                    mu_live3d_heap0(&f, NULL, NULL);
                    l3_log("load kind=%d costume=%d state=%u module=%u us=%u heap0_free=%u anim_frames=%.0f",
                           want_kind, want_costume, (unsigned) s->state, l3.module_bytes, s->load_us, f,
                           s->tree != NULL ? (double) s->end_frame : -1.0);
                }
            }
        }
    }
    /* The idle animation: ambient (DIRECTION 4.5), so Reduced and Off hold the first frame. A playing
     * model's pose moves two animation frames on every second select frame, at the animation's own
     * speed, and the model is drawn only on those frames (decision 18: half the draws, and the idle pose
     * moves slowly). A loop always starts again on frame 0, so every loop shows the same poses: an
     * animation of L frames repeats every L + (L & 1) select frames. */
    motion_still = (mu_rui_flags() & MU_RUI_FLAG_LIVE3D_STILL) != 0;
    if (s->state == MU_RUI_LIVE_READY && s->root != NULL) {
        if (!motion_still) {
            s->phase ^= 1;
            if (s->phase == 0) {
                int step;
                for (step = 0; step < 2; step++) {
                    s->frame += 1.0f;
                    if (s->end_frame > 0.0f && s->frame >= s->end_frame) {
                        s->frame = 0.0f;
                        HSD_JObjReqAnimAll(s->root, 0.0f);
                        HSD_JObjAnimAll(s->root);
                        break;   /* the loop starts on frame 0 */
                    }
                    HSD_JObjAnimAll(s->root);
                }
                s->pose_new = 1;
            }
            s->anim = 1;
        } else {
            s->anim = 0;
        }
    }
    l3.frame_us = (u32) (mu_live3d_abi_ticks_us() - t0);
}

/* One clear of the rectangle (token 0xF9 with bit 0 of the flags set: the host only clears) so the model
 * draws on the erase colour at the far plane, the model, then the tagged copy, which clears again. */
static void l3_copy(int slot, int clear_only, int kind, int costume, u32 seq)
{
    GXColor erase = { 10, 15, 24, 255 };
    GXSetCopyClear(erase, 0x00FFFFFF);
    GXSetTexCopySrc(L3_X0, L3_Y0, L3_W, L3_H);
    GXSetTexCopyDst(L3_W, L3_H, GX_TF_RGBA8, GX_FALSE);
    GXW_u8(0xF9);
    GXW_u8((u8) slot);
    GXW_u8((u8) (clear_only ? 1 : 0));
    GXW_u8((u8) kind);
    GXW_u8((u8) costume);
    GXW_u8((u8) seq);
    GXCopyTex(l3.copy_key[clear_only ? 1 : 0], GX_TRUE);
}

/* The camera callback, after the select's camera erased the screen. A playing model is drawn when its
 * pose has moved (every second frame); a still one (Motion Reduced or Off) once, when it becomes ready;
 * either again when the host asks (its texture was recreated or lost: MU_RUI_FLAG_LIVE3D_REDRAW0 <<
 * slot) (live-3d.md 3.1 C, review ruling 4.4, decision 18). The time is taken with the FIFO drained on both sides, so it includes the host's
 * decode of the model's commands (the budget line's l3draw). */
void mu_live3d_css_render(void)
{
    L3Slot* s = &l3.slot[0];
    unsigned long long t0;
    u32 seed;
    int pass, rep;
    l3.draws = 0;
    l3.draw_us = 0;
    if (!l3_may_run("the select's camera") || s->state != MU_RUI_LIVE_READY || s->root == NULL || l3.cobj == NULL ||
        l3.fail == L3_FAIL_LATE) {
        return;
    }
    if (s->drawn && !s->pose_new && !(mu_rui_flags() & (MU_RUI_FLAG_LIVE3D_REDRAW0 << 0))) {
        return;   /* the host holds this pose's picture */
    }
    mu_wg_flush();
    t0 = mu_live3d_abi_ticks_us();
    seed = *HSD_RandSeedPtr;
    l3_frame_camera(s);
    l3_copy(0, 1, s->kind, s->costume, s->seq);
    if (HSD_CObjSetCurrent(l3.cobj)) {
        HSD_LObj_803668EC(l3.lights);
        HSD_LObjSetupInit(l3.cobj);
        for (rep = 0; rep < l3.draw_repeat; rep++) {
            for (pass = 0; pass < 3; pass++) {
                HSD_JObjDispAll(s->root, NULL, HSD_GObj_80390EB8(pass), 0);
            }
        }
        HSD_CObjEndCurrent();
        s->drawn = 1;   /* only a model actually drawn counts as drawn (review P9) */
        s->pose_new = 0;
        l3.draws = (u32) l3.draw_repeat;
    }
    l3_copy(0, 0, l3.fail == L3_FAIL_MISMATCH ? (s->kind ^ 1) : s->kind, s->costume, s->seq);
    l3_seed_check(seed, "the select's camera");
    mu_wg_flush();
    l3.draw_us = (u32) (mu_live3d_abi_ticks_us() - t0);
}

/* Tests (MELEE_TEST_LIVE3D_LOG=2 or 3): heap 0's line on every stage-select frame too (from
 * mu_rui_note_sss), so the seat pair compares heap 0 through the stage select (review M1). Reads only. */
void mu_live3d_sss_frame(void)
{
    unsigned int f = 0, big = 0, total = 0;
    l3_read_env();
    if (l3.log_on < 2) return;
    ++l3.sss_frames;
    mu_live3d_heap0(&f, &big, &total);
    OSReport("live3d: sss heap0 frame=%u free=%u largest=%u size=%u hash=%016llX\n", l3.sss_frames, f, big, total,
             l3.log_on == 3 ? l3_heap0_hash() : 0ull);
}

/* The snapshot's live fields (MuRuiCssLive, version 5), from mu_rui_publish_frame. */
void mu_live3d_publish(MuRuiCssLive live[4], uint32_t* sim_us, uint32_t* draw_us)
{
    int i;
    for (i = 0; i < 4; i++) {
        const L3Slot* s = &l3.slot[i];
        live[i].live_state = (uint8_t) (l3.on && !l3.stopped ? s->state : MU_RUI_LIVE_NONE);
        live[i].live_kind = s->kind;
        live[i].live_costume = s->costume;
        live[i].live_anim = s->anim;
        live[i].live_seq = s->seq;
    }
    if (sim_us) *sim_us = l3.frame_us;
    if (draw_us) *draw_us = l3.draw_us;
}

/* ---- tests: the persistent heaps on match frame 0 (live-3d.md phase L-A criterion 5) ----
 *
 * MELEE_TEST_LIVE3D_HEAPHASH=1: on every drawn frame of a match whose frame counter is 0, the log
 * gets a 64-bit FNV-1a hash of heaps 3 (Stay), 4 (AllM) and 5 (AllA, in ARAM) and the random seed.
 * The live fighter must leave all of them as it found them. Reads only. */
int mu_lbheap_range(int kind, uintptr_t* start, u32* size, s32* type);   /* lb/lbheap.c */
void* mu_live3d_abi_aram(unsigned int offset, unsigned int length);       /* shim/mu_live3d_abi.c */

static unsigned long long l3_fnv(const u8* p, u32 n, unsigned long long h)
{
    u32 i;
    for (i = 0; i < n; i++) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

void mu_live3d_match_probe(int match_frame)
{
    unsigned long long h[3];
    int k;
    if (l3.heaphash_on < 0) {
        const char* v = mu_test_getenv("MELEE_TEST_LIVE3D_HEAPHASH");
        l3.heaphash_on = v != NULL && v[0] == '1';
    }
    if (!l3.heaphash_on || match_frame != 0) return;
    for (k = 0; k < 3; k++) {
        uintptr_t start = 0;
        u32 size = 0;
        s32 type = 0;
        const u8* p = NULL;
        h[k] = 1469598103934665603ull;
        if (!mu_lbheap_range(3 + k, &start, &size, &type)) continue;
        p = type == 4 ? (const u8*) mu_live3d_abi_aram((unsigned int) start, size) : (const u8*) start;
        if (p != NULL) h[k] = l3_fnv(p, size, h[k]);
    }
    OSReport("live3d: heaphash match_frame=0 h3=%016llX h4=%016llX h5=%016llX seed=%08X\n", h[0], h[1], h[2],
             (unsigned) *HSD_RandSeedPtr);
}
