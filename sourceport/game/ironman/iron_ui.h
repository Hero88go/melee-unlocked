#ifndef IRON_UI_H
#define IRON_UI_H
#include "iron_core.h"

enum { IRON_PAGE_RULES, IRON_PAGE_LISTS };
enum {
    IRON_ROW_CHARACTERS, IRON_ROW_STOCKS, IRON_ROW_TIME, IRON_ROW_STAYS, IRON_ROW_PLAYER1, IRON_ROW_PLAYER2,
    IRON_ROW_STAGES, IRON_ROW_ITEMS, IRON_ROW_TIEBREAK, IRON_ROW_RESET, IRON_ROW_START, IRON_ROWS
};

typedef struct IronView {
    IronRules rules;
    IronRun run;
    int page, row;
    int port[2], color[2], ready[2];   /* port 0..3 */
    int last_winner;                   /* of the last match: 0/1, -1 a tie, -2 none */
    int quitting, need_controller, go, frame;
    int dirty;                         /* the words changed */
} IronView;

void IronUi_Create(IronView* view);
void IronUi_Update(IronView* view);
void IronUi_Destroy(void);
#endif
