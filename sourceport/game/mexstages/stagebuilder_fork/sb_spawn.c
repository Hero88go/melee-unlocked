/* Custom stages' own start points.
 *
 * The game places players by tables of the stock stages' points (General Codes' neutral spawns, shim/mu_triples.c's for
 * five and six players), and a custom stage is hosted by one of those stages. On a custom stage its own points are used
 * instead, for any number of players up to six (gm/gmvs.c, fn_8016E2BC): in turn to the left and the right, or two
 * teams of up to three each on a side of its own, facing the middle. */
#include <melee/gm/gm_1601.h>
#include <melee/pl/player.h>
#include "mu_native.h"

int sb_spawn_point(int place, int per_side, Vec3* out); /* stagebuilder/mu_gr_stagebuilder.c */

/* Places the player in slot; 0 when the match is not on a custom stage. */
int sb_spawn_player(int slot, int is_teams)
{
    int size[3] = { 0, 0, 0 }, before[3] = { 0, 0, 0 };
    int s, place = 0, n = 0, teams = 0, largest = 0, per_side = 0;
    Vec3 pos;

    if (!sb_spawn_point(0, 0, &pos)) {
        return 0;
    }
    for (s = 0; s < 6; s++) {
        int team;
        if (Player_GetPlayerSlotType(s) == Gm_PKind_NA) {
            continue;
        }
        if (s < slot) {
            place++;
        }
        n++;
        team = is_teams ? Player_GetTeam(s) : -1;
        if (team >= 0 && team < 3) {
            size[team]++;
            if (s < slot) {
                before[team]++;
            }
        }
    }
    for (s = 0; s < 3; s++) {
        teams += size[s] > 0;
        largest = size[s] > largest ? size[s] : largest;
    }
    if (teams == 2 && largest <= 3) {
        const int team = Player_GetTeam(slot);
        if (team >= 0 && team < 3) {
            per_side = 3;
            place = before[team] + ((team > 0 && size[0] > 0) || (team > 1 && size[1] > 0) ? 3 : 0);
        }
    }
    sb_spawn_point(place, per_side, &pos);
    Player_80032768(slot, &pos);
    Player_LoadPlayerCoords(slot, &pos);
    Player_SetFacingDirection(slot, pos.x > 0.0f ? -1.0F : 1.0F);
    if (n >= 5) {
        Player_SetUnk4C(slot, (u8) (place * 5)); /* the entries staggered, as mu_triples_spawn does */
    }
    return 1;
}
