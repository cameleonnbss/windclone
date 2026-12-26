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

    if (fails) { printf("wincraft survival: %d failure(s)\n", fails); return 1; }
    printf("wincraft survival: OK\n");
    return 0;
}
