/* The Ironman ruleset and run (ironman/iron_core.c), without the game. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../ironman/iron_core.h"

static int roll(int below) { assert(below > 0); return rand() % below; }

static void check_lists(const IronRun* run)
{
    int p, i;
    for (p = 0; p < 2; p++) {
        unsigned int seen = 0;
        for (i = 0; i < IRON_ROSTER; i++) { assert(run->order[p][i] < IRON_ROSTER); seen |= 1u << run->order[p][i]; }
        assert(seen == (1u << IRON_ROSTER) - 1);   /* everyone once: Zelda and Sheik both there */
    }
}

int main(void)
{
    IronRules r, d;
    IronRun run;
    int i, n, stay, round;
    unsigned long long mask;
    Iron_DefaultRules(&d);
    assert(d.characters == 26 && d.stocks == 2 && d.minutes == 2 && !d.winner_stays);
    assert(iron_stages[d.tiebreak_stage].kind == IRON_TEMPLE);
    assert(d.stages == (1u << 29) - 1);
    mask = Iron_ItemMask(&d);
    for (i = 0; i < 64; i++) {
        const int off = i == 0x08 || i == 0x09 || i == 0x0A || i == 0x12;   /* heart, tomato, star, food */
        assert(((mask >> i) & 1) == (unsigned) !off);
    }
    { unsigned long long s = 0, t = 0;
      for (i = 0; i < IRON_STAGES; i++) { assert(!((s >> iron_stages[i].kind) & 1)); s |= 1ULL << iron_stages[i].kind; }
      for (i = 0; i < IRON_ITEMS; i++) { assert(!((t >> iron_items[i].kind) & 1)); t |= 1ULL << iron_items[i].kind; } }

    for (round = 0; round < 20000; round++) {
        int moved[2] = { 0, 0 }, stage, last = -1, guard = 0;
        r = d;
        r.characters = n = 1 + rand() % 26;
        r.winner_stays = stay = rand() & 1;
        r.tiebreak_stage = rand() % 30 - 1;
        r.stages = ((unsigned) rand() << 15 ^ (unsigned) rand()) & ((1u << 29) - 1);
        if (!r.stages) r.stages = 1u << (rand() % 29);
        Iron_Start(&run, &r, roll);
        check_lists(&run);
        while (run.winner < 0) {
            const int a = rand() % 3, b = rand() % 3, tie = run.tiebreak;
            int w;
            assert(++guard < 2000);
            stage = Iron_PickStage(&run, &r, roll);
            assert(stage >= 0 && stage < 29);
            if (tie && r.tiebreak_stage >= 0) assert(stage == r.tiebreak_stage);
            else {
                assert((r.stages >> stage) & 1);
                if (r.stages & (r.stages - 1)) assert(stage != last);
                last = stage;
            }
            w = Iron_Finish(&run, &r, a, b);
            if (a == b) { assert(w == -1 && run.tiebreak); }
            else {
                assert(w == (b > a) && !run.tiebreak);
                moved[stay ? !w : w]++;
            }
            assert(run.at[0] == moved[0] && run.at[1] == moved[1]);
        }
        /* first list finished decides it, and the other one is not finished */
        i = stay ? !run.winner : run.winner;
        assert(run.at[i] == n && run.at[!i] < n && run.wins[run.winner] == n);
        assert(run.matches == run.wins[0] + run.wins[1]);
        assert(Iron_Finish(&run, &r, 1, 0) == -1 && run.at[i] == n);
    }
    puts("ironman core: ok");
    return 0;
}
