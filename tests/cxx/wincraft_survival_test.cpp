// Host unit test for the WinCraft survival rules (health, hunger, natural
// regeneration, starvation, fall damage). Same header as the kernel game.
// SPDX-License-Identifier: MIT
extern "C" int printf(const char *fmt, ...);
#include "../../src/kernel/include/wincraft_survival.h"

static int fails = 0;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); fails++; } } while (0)

int main()
{
    /* Fall damage: free up to 4 blocks, 1 per block beyond. */
    CHECK(wc_surv_fall_damage(0) == 0);
    CHECK(wc_surv_fall_damage(4) == 0);
    CHECK(wc_surv_fall_damage(5) == 1);
    CHECK(wc_surv_fall_damage(10) == 6);
    CHECK(wc_surv_fall_damage(24) == 20);

    /* Hurt clamps at 0; death is health == 0. */
    CHECK(wc_surv_hurt(20, 3) == 17);
    CHECK(wc_surv_hurt(3, 8) == 0);
    CHECK(wc_surv_hurt(1, 1) == 0);

    /* Eating caps hunger at 20. */
    CHECK(wc_surv_eat(18, 5) == 20);
    CHECK(wc_surv_eat(10, 5) == 15);

    /* Hunger drops one point every 2500 ticks. */
    int health = 20, hunger = 20, ht = 0, rt = 0, regen = 0;
    for (int i = 0; i < 2499; i++) wc_surv_step(&health, &hunger, &ht, &rt, &regen);
    CHECK(hunger == 20);
    wc_surv_step(&health, &hunger, &ht, &rt, &regen);
    CHECK(hunger == 19);
    for (int i = 0; i < 2500 * 4; i++) wc_surv_step(&health, &hunger, &ht, &rt, &regen);
    CHECK(hunger == 15);

    /* Walking costs hunger faster, sprinting fastest (lot 0.1.810). */
    health = 20; hunger = 20; ht = 0; rt = 0;
    for (int i = 0; i < 833; i++) wc_surv_step_ex(&health, &hunger, &ht, &rt, &regen, 1);
    CHECK(hunger == 20);
    wc_surv_step_ex(&health, &hunger, &ht, &rt, &regen, 1);
    CHECK(hunger == 19);
    ht = 0; hunger = 20;
    for (int i = 0; i < 499; i++) wc_surv_step_ex(&health, &hunger, &ht, &rt, &regen, 2);
    CHECK(hunger == 20);
    wc_surv_step_ex(&health, &hunger, &ht, &rt, &regen, 2);
    CHECK(hunger == 19);

    /* Well fed (hunger >= 16): a hurt player regenerates 1 point per 400 ticks. */
    health = 10; hunger = 20; ht = 0; rt = 0;
    for (int i = 0; i < 399; i++) { CHECK(wc_surv_step(&health, &hunger, &ht, &rt, &regen) == 0); CHECK(regen == 0); }
    CHECK(health == 10);
    wc_surv_step(&health, &hunger, &ht, &rt, &regen);
    CHECK(health == 11);
    CHECK(regen == 1);
    for (int i = 0; i < 400 * 9; i++) wc_surv_step(&health, &hunger, &ht, &rt, &regen);
    CHECK(health == 20);
    /* Full health: no regeneration message. */

    /* Hungry (1..15): neither regeneration nor starvation. */
    health = 10; hunger = 8; ht = 0; rt = 0;
    for (int i = 0; i < 400 * 5; i++) { CHECK(wc_surv_step(&health, &hunger, &ht, &rt, &regen) == 0); CHECK(regen == 0); }
    CHECK(health == 10);

    /* Starving (hunger 0): loses 1 health every 400 ticks and dies at 0. */
    health = 3; hunger = 0; ht = 0; rt = 0;
    int starve = 0;
    for (int i = 0; i < 399; i++) { starve += wc_surv_step(&health, &hunger, &ht, &rt, &regen); }
    CHECK(starve == 0 && health == 3);
    starve += wc_surv_step(&health, &hunger, &ht, &rt, &regen);
    CHECK(starve == 1 && health == 2);
    for (int i = 0; i < 400 * 5; i++) starve += wc_surv_step(&health, &hunger, &ht, &rt, &regen);
    CHECK(health == 0);
    CHECK(starve == 3);            /* exactly 3 points lost, never below 0 */
    CHECK(hunger == 0);

    /* Eating a bread (+5) brings a starving player back above 0 but not to regen. */
    hunger = wc_surv_eat(0, 5);
    CHECK(hunger == 5);
    health = 1; ht = 0; rt = 0;
    for (int i = 0; i < 400 * 2; i++) CHECK(wc_surv_step(&health, &hunger, &ht, &rt, &regen) == 0);
    CHECK(health == 1);

    /* Air meter: 10 bubbles, one bubble lost per 100 ticks under water,
     * then 2 damage every 100 ticks; surfacing refills at once. */
    int air = WC_SURV_AIR_MAX, at = 0, dmg = 0;
    for (int i = 0; i < WC_SURV_AIR_TICKS - 1; i++) dmg += wc_surv_air_step(&air, &at, 1);
    CHECK(air == 10 && dmg == 0);
    dmg += wc_surv_air_step(&air, &at, 1);
    CHECK(air == 9 && dmg == 0);
    for (int i = 0; i < WC_SURV_AIR_TICKS * 9; i++) dmg += wc_surv_air_step(&air, &at, 1);
    CHECK(air == 0 && dmg == 0);      /* 10 bubbles gone, no damage yet */
    for (int i = 0; i < WC_SURV_AIR_TICKS - 1; i++) dmg += wc_surv_air_step(&air, &at, 1);
    CHECK(dmg == 0);
    dmg += wc_surv_air_step(&air, &at, 1);
    CHECK(dmg == WC_SURV_DROWN_DMG);  /* first drowning hit after 10 s */
    /* 20 health at 2 per second: 10 hits to die */
    health = 20; dmg = 0;
    for (int i = 0; i < WC_SURV_AIR_TICKS * 10; i++) { int d = wc_surv_air_step(&air, &at, 1); health = wc_surv_hurt(health, d); }
    CHECK(health == 0);
    CHECK(wc_surv_air_step(&air, &at, 0) == 0 && air == WC_SURV_AIR_MAX && at == 0);

    /* Fire: lava ignites for 80*5 ticks, one damage per second, water puts
     * it out; a burning player out of the lava keeps burning then stops. */
    int burn = 0, bt = 0;
    CHECK(wc_surv_burn_step(&burn, &bt, 0, 0) == 0 && burn == 0);
    int fire = 0;
    for (int i = 0; i < WC_SURV_BURN_HURT_TICKS - 1; i++) fire += wc_surv_burn_step(&burn, &bt, 0, 1);
    CHECK(fire == 0 && burn == WC_SURV_BURN_TICKS - 1 && bt == WC_SURV_BURN_HURT_TICKS - 1);
    fire += wc_surv_burn_step(&burn, &bt, 0, 1);
    CHECK(fire == 1);                 /* 1 s in lava: one point */
    for (int i = 0; i < WC_SURV_BURN_HURT_TICKS * 2; i++) fire += wc_surv_burn_step(&burn, &bt, 0, 0);
    CHECK(fire == 3);                 /* 3 s: three points */
    CHECK(wc_surv_burn_step(&burn, &bt, 1, 0) == 0 && burn == 0 && bt == 0);  /* water */
    burn = 50; bt = 0;
    CHECK(wc_surv_burn_step(&burn, &bt, 0, 0) == 0 && burn == 49);
    burn = 0; bt = WC_SURV_BURN_HURT_TICKS - 1;
    CHECK(wc_surv_burn_step(&burn, &bt, 0, 0) == 0 && bt == 0);  /* no burn, no hit */

    if (fails) { printf("wincraft survival: %d failure(s)\n", fails); return 1; }
    printf("wincraft survival: OK\n");
    return 0;
}
