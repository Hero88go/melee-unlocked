#include "iron_core.h"

/* Stage-select order (gm_1601.static.h lbl_803B7808), StKind values. */
const IronName iron_stages[IRON_STAGES] = {
    { 0x04, "Peach's Castle" }, { 0x05, "Kongo Jungle" }, { 0x0D, "Great Bay" },
    { 0x06, "Brinstar" }, { 0x08, "Yoshi's Story" }, { 0x02, "Fountain of Dreams" },
    { 0x07, "Corneria" }, { 0x03, "Pokemon Stadium" }, { 0x0A, "Mute City" },
    { 0x09, "Onett" }, { 0x19, "Icicle Mountain" }, { 0x13, "Mushroom Kingdom" },
    { 0x0B, "Rainbow Cruise" }, { 0x0C, "Jungle Japes" }, { 0x0E, "Hyrule Temple" },
    { 0x0F, "Brinstar Depths" }, { 0x10, "Yoshi's Island" }, { 0x11, "Green Greens" },
    { 0x16, "Venom" }, { 0x17, "Poke Floats" }, { 0x18, "Big Blue" },
    { 0x12, "Fourside" }, { 0x14, "Mushroom King. II" }, { 0x1B, "Flat Zone" },
    { 0x1F, "Battlefield" }, { 0x20, "Final Destination" }, { 0x1C, "Dream Land N64" },
    { 0x1D, "Yoshi's Island N64" }, { 0x1E, "Kongo Jungle N64" },
};

/* The Item Switch's items (gm_1601.static.h lbl_803B7844), ItemKind values. */
const IronName iron_items[IRON_ITEMS] = {
    { 0x08, "Heart Container" }, { 0x09, "Maxim Tomato" }, { 0x12, "Food" }, { 0x0A, "Starman" },
    { 0x22, "Poke Ball" }, { 0x04, "Party Ball" }, { 0x05, "Barrel Cannon" }, { 0x06, "Bob-omb" },
    { 0x07, "Mr. Saturn" }, { 0x0B, "Home-Run Bat" }, { 0x0C, "Beam Sword" }, { 0x0D, "Parasol" },
    { 0x0E, "Green Shell" }, { 0x0F, "Red Shell" }, { 0x10, "Ray Gun" }, { 0x11, "Freezie" },
    { 0x13, "Proximity Mine" }, { 0x14, "Flipper" }, { 0x15, "Super Scope" }, { 0x16, "Star Rod" },
    { 0x17, "Lip's Stick" }, { 0x18, "Fan" }, { 0x19, "Fire Flower" }, { 0x1A, "Super Mushroom" },
    { 0x1B, "Poison Mushroom" }, { 0x1C, "Hammer" }, { 0x1D, "Warp Star" }, { 0x1E, "Screw Attack" },
    { 0x1F, "Bunny Hood" }, { 0x20, "Metal Box" }, { 0x21, "Cloaking Device" },
};

/* CharacterKind 0..25. */
const char* const iron_fighters[IRON_ROSTER] = {
    "Capt. Falcon", "Donkey Kong", "Fox", "Mr. G & W", "Kirby", "Bowser", "Link", "Luigi", "Mario",
    "Marth", "Mewtwo", "Ness", "Peach", "Pikachu", "Ice Climbers", "Jigglypuff", "Samus", "Yoshi",
    "Zelda", "Sheik", "Falco", "Young Link", "Dr. Mario", "Roy", "Pichu", "Ganondorf",
};

void Iron_DefaultRules(IronRules* rules)
{
    int i;
    rules->characters = IRON_ROSTER;
    rules->stocks = 2;
    rules->minutes = 2;
    rules->winner_stays = 0;
    rules->item_freq = 2;
    rules->cpu_level[0] = rules->cpu_level[1] = 0;
    rules->tiebreak_stage = -1;
    for (i = 0; i < IRON_STAGES; i++)
        if (iron_stages[i].kind == IRON_TEMPLE) rules->tiebreak_stage = i;
    rules->stages = (1u << IRON_STAGES) - 1;
    /* all but the first four of the table: Heart Container, Maxim Tomato, Food, Starman */
    rules->items = ((1u << IRON_ITEMS) - 1) & ~0xFu;
}

void Iron_Start(IronRun* run, const IronRules* rules, IronRandom random)
{
    int p, i;
    (void) rules;
    for (p = 0; p < 2; p++) {
        for (i = 0; i < IRON_ROSTER; i++) run->order[p][i] = (unsigned char) i;
        for (i = IRON_ROSTER - 1; i > 0; i--) {
            const int j = random(i + 1);
            const unsigned char t = run->order[p][i];
            run->order[p][i] = run->order[p][j];
            run->order[p][j] = t;
        }
        run->at[p] = run->wins[p] = 0;
    }
    run->winner = -1;
    run->tiebreak = 0;
    run->matches = 0;
    run->last_stage = -1;
}

int Iron_PickStage(IronRun* run, const IronRules* rules, IronRandom random)
{
    int i, count = 0, pick;
    unsigned int pool = rules->stages;
    if (run->tiebreak && rules->tiebreak_stage >= 0) return rules->tiebreak_stage;
    if (run->last_stage >= 0 && (pool & ~(1u << run->last_stage))) pool &= ~(1u << run->last_stage);
    for (i = 0; i < IRON_STAGES; i++) count += (pool >> i) & 1;
    if (count == 0) return 0;
    pick = random(count);
    for (i = 0; i < IRON_STAGES; i++)
        if (((pool >> i) & 1) && pick-- == 0) break;
    run->last_stage = i;
    return i;
}

unsigned long long Iron_ItemMask(const IronRules* rules)
{
    unsigned long long mask = ~0ULL;
    int i;
    for (i = 0; i < IRON_ITEMS; i++)
        if (!((rules->items >> i) & 1)) mask &= ~(1ULL << iron_items[i].kind);
    return mask;
}

int Iron_Finish(IronRun* run, const IronRules* rules, int stocks0, int stocks1)
{
    int won, moves;
    if (run->winner >= 0) return -1;
    if (stocks0 == stocks1) {
        run->tiebreak = 1;
        return -1;
    }
    won = stocks0 > stocks1 ? 0 : 1;
    moves = rules->winner_stays ? !won : won;
    run->tiebreak = 0;
    run->matches++;
    run->wins[won]++;
    run->at[moves]++;
    /* Either way the match that finishes a list is won by the Ironman: with Loser Stays the winner has won with
     * everyone; with Winner Stays the loser has nobody left. */
    if (run->at[moves] >= rules->characters) run->winner = won;
    return won;
}
