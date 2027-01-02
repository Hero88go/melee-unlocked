/* Custom stages in replays.
 *
 * A Slippi replay records only the stage id, so a match played on a custom stage (the Custom stage tile offline,
 * or an agreed online match, sb_play.c / sb_online.c) was played back on the plain host stage: the launcher's
 * Watch and Export video showed Battlefield or Final Destination without the stage's shapes, and the fighters
 * soon left the recorded positions.
 *
 * Recording (shim/mu_record_start.inc, emit_game_start) stamps which stage it was into the Game Info block's
 * callback slots, which are never real addresses in a replay of this game (record_rules zeroes them) and which
 * Slippi Dolphin's RestoreGameInfo zeroes on playback, beside the movement assists' word at 0x5C:
 *
 *   0x40  'S' 'B'         tag (a console address there starts with 0x80, so a Dolphin replay never matches)
 *   0x42  3               version (1: recorded with 1.1.17 to 1.1.24, before stages kept their own scale, start points
 *                         and limits: played on the stage code of then, ../stagebuilder_v1, sb_play_legacy; 2:
 *                         GHCANX's build 1.1.10.1)
 *   0x43  stage id        the host stage: 31 Battlefield, 32 Final Destination, 28 Dream Land, 8 Yoshi's Story,
 *                         2 Fountain of Dreams (sb_editor.c's hosts)
 *   0x44  8 bytes         the stage's key, big-endian: as online play agrees on it (sb_online.c, sb_on_file_key)
 *   0x4C  16 bytes        the stage's name (the editor's Name row, else its file name), NUL padded: the launcher
 *                         shows it; both players of an online match record the same one when the stage is named
 *
 * Right after Game Start the recording also carries the stage itself (port/runtime/hle/sb_replay_stage.h), so whoever
 * watches the file or a live copy of it needs no stage file.
 *
 * Playback (shim/mu_replay.c, the scene's preload and the match start) reads the stamp and looks for a copy of the
 * stage with that key among the player's exports, imports and downloads, as an online answerer does, then takes the
 * replay's own. With one, the replay is played on it (sb_play_begin and the base stage, as a pick on stage select);
 * without one (a replay from before the stage was carried), on the plain host stage as before, and melee_port.log says
 * which stage is missing.
 *
 * State: the stage being played (noted beside each sb_play_begin), and the last replay's stage. */
#include <mu_native.h>
#include <dolphin/os.h>
#include <string.h>
#if defined(_WIN32) && !defined(_SSIZE_T_DEFINED)
#define _SSIZE_T_DEFINED
#endif
#include "../stagebuilder/sb_editor.h"

int snprintf(char* buffer, __SIZE_TYPE__ size, const char* format, ...); /* the host's (as sb_base.c) */
uint64_t sb_online_file_key(const char* path);                          /* sb_online.c */
int sb_online_find_copy(uint64_t key, char* out, __SIZE_TYPE__ cap);    /* sb_online.c */
int sb_online_replay_stage(uint64_t key, char* out, __SIZE_TYPE__ cap); /* sb_online.c: the replay's own copy */
void sb_online_key_version(int v);                                      /* sb_online.c */
void sb_play_legacy(int on);                                            /* stagebuilder/mu_gr_stagebuilder.c */
void sb_online_record_stage(const char* path);                          /* sb_online.c */
int sb_base_ready(int stage);                                           /* sb_base.c */
/* On the heap, as sb_play.c: the game's image must stay inside the console's address window. */
void* sb_r_malloc(__SIZE_TYPE__ n) __asm__("malloc");
void sb_r_free(void* p) __asm__("free");

#define SB_RP_AT 0x40u
#define SB_RP_VERSION 3u
#define SB_RP_NAME 16u
#define SB_RP_SIZE (12u + SB_RP_NAME)

static char s_noted[160];  /* the .sbstage sb_play_begin was last given */
static uint64_t s_loaded;  /* playback: the key of the replay's stage being played, 0 none */

/* sb_play.c, sb_online.c: the custom stage about to be played, given to sb_play_begin right after. */
void sb_replay_note(const char* path)
{
    snprintf(s_noted, sizeof(s_noted), "%s", path != NULL ? path : "");
}

/* The stage's name into out (SB_RP_NAME, printable ASCII): the one it was given on the editor's Name row, else the
 * file name of path without its folder and its .sbstage ending. */
static void sb_rp_name(unsigned char* out, const char* path)
{
    char named[sizeof(((SbEdDoc*) 0)->name)] = "";
    SbEditor* probe = (SbEditor*) sb_r_malloc(sizeof(SbEditor));
    if (probe != NULL) {
        char err[48];
        sb_editor_init(probe, "");
        if (sb_editor_import_sbstage(probe, path, err, sizeof(err)) == 0 && sb_editor_export_named(probe)) {
            memcpy(named, probe->doc.name, sizeof(named) - 1);
            named[sizeof(named) - 1] = '\0';
        }
        sb_r_free(probe);
    }
    const char* name = path;
    for (const char* p = path; *p; p++) {
        if (*p == '/' || *p == '\\') {
            name = p + 1;
        }
    }
    if (named[0] != '\0') {
        name = named;
    }
    size_t n = strlen(name);
    if (n > 8 && (strcmp(name + n - 8, ".sbstage") == 0 || strcmp(name + n - 8, ".SBSTAGE") == 0)) {
        n -= 8;
    }
    memset(out, 0, SB_RP_NAME);
    for (size_t i = 0; i < n && i < SB_RP_NAME; i++) {
        const unsigned char c = (unsigned char) name[i];
        out[i] = c >= 0x20 && c < 0x7F ? c : '_';
    }
}

/* shim/mu_record_start.inc: info is the recorded Game Info block (0x138 bytes, console layout), stage `stage`. */
void sb_replay_stamp(unsigned char* info, int stage)
{
    /* A Stage Builder session edits its stage as it plays: no file to name, so it is not stamped. */
    if (info == NULL || !sb_play_active() || sb_session_active() || s_noted[0] == '\0' ||
        sb_editor_host_of_stage(stage) < 0)
    {
        return;
    }
    const uint64_t key = sb_online_file_key(s_noted);
    if (key == 0) {
        OSReport("sb_replay: %s cannot be read: the replay names no custom stage\n", s_noted);
        return;
    }
    unsigned char* t = info + SB_RP_AT;
    t[0] = 'S';
    t[1] = 'B';
    t[2] = SB_RP_VERSION;
    t[3] = (unsigned char) stage;
    for (int i = 0; i < 8; i++) {
        t[4 + i] = (unsigned char) (key >> (56 - 8 * i));
    }
    sb_rp_name(t + 12, s_noted);
}

/* shim/mu_record_start.inc: Game Start went out with info in it. The stage it names follows. */
void sb_replay_stamped(const unsigned char* info)
{
    if (info[SB_RP_AT] == 'S' && info[SB_RP_AT + 1] == 'B' && s_noted[0] != '\0') {
        sb_online_record_stage(s_noted);
    }
}

/* The stamp in info: its key (0 when the replay names no custom stage), host and name (SB_RP_NAME + 1). */
static uint64_t sb_rp_read(const unsigned char* info, int* host, char* name)
{
    const unsigned char* t = info + SB_RP_AT;
    if (t[0] != 'S' || t[1] != 'B' || t[2] < 1 || t[2] > SB_RP_VERSION || sb_editor_host_of_stage(t[3]) < 0) {
        return 0;
    }
    uint64_t key = 0;
    for (int i = 0; i < 8; i++) {
        key = key << 8 | t[4 + i];
    }
    *host = t[3];
    memcpy(name, t + 12, SB_RP_NAME);
    name[SB_RP_NAME] = '\0';
    return key;
}

/* shim/mu_replay.c, playback only: the replay's Game Info block, before the match's files load (and again as the
 * match starts). Plays the replay on its custom stage when this player has it. */
void sb_replay_load(const unsigned char* info)
{
    int host = 0;
    char name[SB_RP_NAME + 1];
    const uint64_t key = info != NULL ? sb_rp_read(info, &host, name) : 0;
    if (key == 0) {
        if (s_loaded != 0) {
            s_loaded = 0; /* a replay before this one was on a custom stage */
            sb_play_end();
        }
        return;
    }
    if (key == s_loaded && sb_play_active()) {
        return; /* found already (the preload, then the match start) */
    }
    s_loaded = 0;
    sb_play_end();
    char path[96];
    const int first = info[SB_RP_AT + 2] == 1;
    sb_online_key_version(info[SB_RP_AT + 2]);
    const int found = sb_online_find_copy(key, path, sizeof(path)) || sb_online_replay_stage(key, path, sizeof(path));
    sb_online_key_version(0);
    if (!found) {
        OSReport("sb_replay: played on custom stage \"%s\" (key %08X%08X), which is not in the replay or in "
                 "Mods/StageBuilder (exports, imports, downloads): plain stage %d\n",
                 name, (unsigned) (key >> 32), (unsigned) key, host);
        return;
    }
    sb_base_prepare(host);
    if (!sb_base_ready(host)) {
        OSReport("sb_replay: no base stage for stage %d (Mods/StageBuilder/base/status.txt): plain stage\n", host);
        return;
    }
    s_loaded = key;
    sb_replay_note(path);
    sb_play_begin(path);
    sb_play_legacy(first);
    OSReport("sb_replay: custom stage %s on stage %d\n", path, host);
}
