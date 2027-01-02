/* Ironman: the ruleset and the state of a run. No game headers, so tests/ironman_core.c builds it alone. */
#ifndef IRON_CORE_H
#define IRON_CORE_H

enum { IRON_ROSTER = 26, IRON_STAGES = 29, IRON_ITEMS = 31 };
enum { IRON_TEMPLE = 0x0E };   /* St_Kind_Shrine */
enum { IRON_MAX_STOCKS = 20, IRON_MAX_MINUTES = 20 };

typedef struct IronRules {
    int characters;         /* 1..26, each player's list */
    int stocks;             /* 1..IRON_MAX_STOCKS */
    int minutes;            /* 0 = no time limit */
    int winner_stays;       /* 0: the winner of a match moves on; 1: the loser does */
    int item_freq;          /* the game's own: -1 none, 0 very low .. 4 very high */
    int cpu_level[2];       /* each player: 0 = a person, 1..9 = a CPU of that level */
    int tiebreak_stage;     /* an iron_stages index; -1 = a random one of the chosen stages */
    unsigned int stages;    /* bit i = iron_stages[i] */
    unsigned int items;     /* bit i = iron_items[i] */
} IronRules;

typedef struct IronRun {
    unsigned char order[2][IRON_ROSTER];   /* CharacterKind, in playing order */
    int at[2];                             /* the place in the list; == characters when it is finished */
    int wins[2];
    int winner;                            /* -1 while the run goes on */
    int tiebreak;                          /* the next match settles a tie: one stock, tiebreak stage */
    int matches;                           /* matches with a winner */
    int last_stage;                        /* iron_stages index, -1 at first */
} IronRun;

typedef struct IronName { unsigned char kind; const char* name; } IronName;
extern const IronName iron_stages[IRON_STAGES];
extern const IronName iron_items[IRON_ITEMS];
extern const char* const iron_fighters[IRON_ROSTER];

typedef int (*IronRandom)(int below);

void Iron_DefaultRules(IronRules* rules);
void Iron_Start(IronRun* run, const IronRules* rules, IronRandom random);
/* The next match's stage (an iron_stages index). Avoids the last one when there is a choice. */
int Iron_PickStage(IronRun* run, const IronRules* rules, IronRandom random);
/* The game's item mask: every kind stays on except the switched-off ones. */
unsigned long long Iron_ItemMask(const IronRules* rules);
/* A finished match (time ran out or someone is out of stocks). Returns the match's winner, or -1 for a tie. */
int Iron_Finish(IronRun* run, const IronRules* rules, int stocks0, int stocks1);

#endif
