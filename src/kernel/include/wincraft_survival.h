/* WinCraft survival rules: health, hunger, natural regeneration, starvation
 * and fall damage. Shared by the kernel game (src/kernel/wincraft.c) and the
 * host unit test (tests/cxx/wincraft_survival_test.cpp). SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_WINCRAFT_SURVIVAL_H
#define WINDCLONE_WINCRAFT_SURVIVAL_H

#define WC_SURV_MAX          20   /* health and hunger both 0..20 (half-hearts / drumsticks) */
#define WC_SURV_HUNGER_TICKS 2500 /* one hunger point lost every 2500 ticks (25 s) */
#define WC_SURV_REGEN_TICKS  400  /* one health point gained/lost every 400 ticks (4 s) */
#define WC_SURV_REGEN_MIN    16   /* hunger needed to regenerate */
#define WC_SURV_FALL_FREE    4    /* blocks of drop without damage */

/* Damage of a fall of drop_blocks whole blocks: 1 per block beyond 4. */
static inline int wc_surv_fall_damage(int drop_blocks)
{
    return drop_blocks > WC_SURV_FALL_FREE ? drop_blocks - WC_SURV_FALL_FREE : 0;
}

/* Health after taking dmg: never below 0 (0 means dead). */
static inline int wc_surv_hurt(int health, int dmg)
{
    health -= dmg;
    return health < 0 ? 0 : health;
}

/* Hunger after eating food: capped at WC_SURV_MAX. */
static inline int wc_surv_eat(int hunger, int food)
{
    hunger += food;
    return hunger > WC_SURV_MAX ? WC_SURV_MAX : hunger;
}

/* One game tick of the survival clocks. Returns the starvation damage taken
 * this tick (1 when a starving player loses a point, else 0); *regen is set
 * to 1 when a point of health was regenerated this tick. */
static inline int wc_surv_step(int *health, int *hunger, int *hunger_timer,
                               int *regen_timer, int *regen)
{
    int hurt = 0;
    *regen = 0;
    if (++*hunger_timer >= WC_SURV_HUNGER_TICKS) {
        *hunger_timer = 0;
        if (*hunger > 0) (*hunger)--;
    }
    if (*hunger >= WC_SURV_REGEN_MIN && *health < WC_SURV_MAX) {
        if (++*regen_timer >= WC_SURV_REGEN_TICKS) {
            *regen_timer = 0;
            (*health)++;
            *regen = 1;
        }
    } else if (*hunger <= 0) {
        /* Starving: lose a point of health on the same 400-tick clock. */
        if (++*regen_timer >= WC_SURV_REGEN_TICKS) {
            *regen_timer = 0;
            if (*health > 0) {
                hurt = 1;
                *health = wc_surv_hurt(*health, 1);
            }
        }
    } else {
        *regen_timer = 0;
    }
    return hurt;
}

#endif
