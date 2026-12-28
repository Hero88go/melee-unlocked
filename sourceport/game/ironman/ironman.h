/* Ironman: a local VS mode (GM_IRONMAN, scene GS_IRONMAN), started from its own row in the VS Mode menu. */
#ifndef IRONMAN_H
#define IRONMAN_H
#include <melee/gm/types.h>
#include <sysdolphin/baselib/forward.h>

void IronMode_Load(void);
void IronMode_Enter(void* data);
void IronMode_Exit(void* data);
void IronMode_Frame(void);
extern GameModeState IronMode_States[];

/* The game's own switch screens, opened from the ruleset (mn/mnitemsw.c, mn/mnstagesw.c). They work on the ruleset
 * then, never on the player's saved switches. An item or stage is its bit of the game's masks. */
enum { IRON_SWITCH_NONE, IRON_SWITCH_ITEMS, IRON_SWITCH_STAGES };
int Iron_OpenSwitches(void);
int Iron_GetItem(int bit);
void Iron_PutItem(int bit, int on);
int* Iron_ItemFreq(void);
int Iron_GetStage(int bit);
void Iron_PutStage(int bit, int on);
int Iron_PickingStage(void);   /* stage select is choosing the tiebreaker (mn/mnstagesel.c) */
int Iron_Playing(void);

/* The VS Mode menu's row (iron_menu.c) */
void iron_menu_vs_label(struct HSD_JObj* label, int menu_kind, int selection);
void iron_menu_vs_describe(struct HSD_Text* text, int menu_kind, int selection);
#endif
