/* WindClone — DOOM gameplay telemetry for the end-to-end test.
 *
 * The desktop calls wc_doom_report() once per rendered frame (from
 * doom_wc.c): when the player health, armor, ammo or weapon set changes, or
 * when the game enters an intermission or comes back to the title screen,
 * one line goes to the serial log (the engine printf already prefixes
 * "doom: "). The harness reads those
 * lines instead of sampling pixels to prove that weapons and ammo are real,
 * that monsters hurt the player, and that the level-end screen and the
 * return to the menu work. Nothing in the engine rules changes here.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include "doomstat.h"
#include "doomdef.h"
#include "d_player.h"
#include "g_game.h"
#include "m_fixed.h"
#include "p_mobj.h"

/* Debug hook for the level-transition test (F9 in doom_wc.c): it calls the
 * engine's own G_ExitLevel(), exactly what the E1M2 exit switch does, so the
 * test proves the real intermission -> G_WorldDone -> next map path. */
void wc_doom_debug_exit(void)
{
    if (gamestate != GS_LEVEL) return;
    printf("debug exit episode=%d map=%d\n", gameepisode, gamemap);
    G_ExitLevel();
}

void wc_doom_report(void)
{
    static int inited;
    static int last_health, last_armor, last_mask, last_ready;
    static int last_b, last_s, last_r, last_c;
    static int last_cheats = -1, last_cards = -1;
    static int last_state = -1;
    int st = (int)gamestate;

    if (st != last_state) {
        if (st == GS_INTERMISSION) {
            printf("intermission episode=%d map=%d next=%d\n",
                   gameepisode, gamemap, gameepisode == 1 && gamemap == 8 ? 0 : gamemap + 1);
        } else if (st == GS_LEVEL && (last_state == GS_INTERMISSION || last_state == GS_DEMOSCREEN)) {
            printf("level start episode=%d map=%d\n", gameepisode, gamemap);
        } else if (st == GS_DEMOSCREEN &&
                   (last_state == GS_LEVEL || last_state == GS_INTERMISSION)) {
            printf("back to menu\n");
        }
        last_state = st;
        if (st == GS_LEVEL)
            inited = 0;                  /* new level: re-read the player */
    }

    if (st != GS_LEVEL || !playeringame[0])
        return;

    {
        player_t *p = &players[0];
        int mask = 0, i;
        for (i = 0; i < NUMWEAPONS; i++)
            if (p->weaponowned[i])
                mask |= 1 << i;
        /* one position line per rendered frame: the harness steers the
         * player with real arrow keys from these coordinates */
        int rx = (int)(p->mo->x >> FRACBITS), ry = (int)(p->mo->y >> FRACBITS);
        int rang = (int)(((uint64_t)p->mo->angle * 360u) >> 32) % 360;
        printf("pos %d %d %d\n", rx, ry, rang);
        /* keys (cards[6]: blue, yellow, red cards then skulls) and cheat
         * flags: the harness proves the physical walk picks up the three
         * E1M2 keys and that IDDQD/IDKFA reached the engine */
        int cards = 0;
        for (i = 0; i < NUMCARDS; i++)
            if (p->cards[i])
                cards |= 1 << i;
        if (cards != last_cards) {
            printf("keys 0x%x -> 0x%x\n", last_cards < 0 ? 0 : last_cards, cards);
            last_cards = cards;
        }
        if ((int)p->cheats != last_cheats) {
            if (last_cheats >= 0)
                printf("cheats 0x%x -> 0x%x\n", last_cheats, (int)p->cheats);
            last_cheats = (int)p->cheats;
        }
        int b = p->ammo[0], s = p->ammo[1], c = p->ammo[2], r = p->ammo[3];
        if (!inited) {
            inited = 1;
            last_health = p->health;
            last_armor = p->armorpoints;
            last_mask = mask;
            last_ready = (int)p->readyweapon;
            last_b = b; last_s = s; last_r = r; last_c = c;
            printf("player health=%d armor=%d weapons=0x%x ready=%d\n",
                   p->health, p->armorpoints, mask, (int)p->readyweapon);
            printf("ammo bullets=%d shells=%d rockets=%d cells=%d\n",
                   b, s, r, c);
            return;
        }
        if (p->health != last_health) {
            if (p->health < last_health)
                printf("hurt %d -> %d\n", last_health, p->health);
            else
                printf("health %d -> %d\n", last_health, p->health);
            last_health = p->health;
        }
        if (p->armorpoints != last_armor) {
            printf("armor %d -> %d\n", last_armor, p->armorpoints);
            last_armor = p->armorpoints;
        }
        if (mask != last_mask) {
            printf("weapons 0x%x -> 0x%x\n", last_mask, mask);
            last_mask = mask;
        }
        if ((int)p->readyweapon != last_ready) {
            printf("weapon ready %d -> %d\n", last_ready, (int)p->readyweapon);
            last_ready = (int)p->readyweapon;
        }
        if (b != last_b || s != last_s || r != last_r || c != last_c) {
            printf("ammo bullets=%d shells=%d rockets=%d cells=%d\n",
                   b, s, r, c);
            last_b = b; last_s = s; last_r = r; last_c = c;
        }
    }
}
