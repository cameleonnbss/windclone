/* WinCraft survival rules: health, hunger, natural regeneration, starvation,
 * fall damage, air (drowning) and burning. Shared by the kernel game
 * (src/kernel/ui/games/wincraft.c) and the host unit test
 * (tests/cxx/wincraft_survival_test.cpp). SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_WINCRAFT_SURVIVAL_H
#define WINDCLONE_WINCRAFT_SURVIVAL_H

#define WC_SURV_MAX          20   /* health and hunger both 0..20 (half-hearts / drumsticks) */
#define WC_SURV_HUNGER_TICKS 2500 /* one hunger point lost every 2500 ticks (25 s) */
#define WC_SURV_REGEN_TICKS  400  /* one health point gained/lost every 400 ticks (4 s) */
#define WC_SURV_REGEN_MIN    16   /* hunger needed to regenerate */
#define WC_SURV_FALL_FREE    4    /* blocks of drop without damage */

/* Air meter: 10 bubbles, one bubble lost per second under water (20 ticks at
 * 20 Hz, 100 Hz here = 100 ticks); then one drowning damage every 100 ticks. */
#define WC_SURV_AIR_MAX          10
#define WC_SURV_AIR_TICKS        100   /* 1 s per bubble / per drowning hit */
#define WC_SURV_DROWN_DMG        2

/* Burning: touching lava or fire sets 400 ticks (4 s at the 100 Hz tick)
 * of fire; one point of damage per second while burning, water puts it out. */
#define WC_SURV_BURN_TICKS       400
#define WC_SURV_BURN_HURT_TICKS  100   /* 100 ticks at 100 Hz = 1 s */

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
/* Same clock, with the effort of the player this tick: effort 0 = resting,
 * 1 = walking, 2 = sprinting (Minecraft exhaustion: moving costs hunger
 * faster, sprinting fastest). */
static inline int wc_surv_step_ex(int *health, int *hunger, int *hunger_timer,
                                  int *regen_timer, int *regen, int effort)
{
    int hurt = 0;
    *regen = 0;
    if (effort < 0) effort = 0;
    *hunger_timer += 1 + effort * 2;
    if (*hunger_timer >= WC_SURV_HUNGER_TICKS) {
        *hunger_timer -= WC_SURV_HUNGER_TICKS;
        if (*hunger_timer >= WC_SURV_HUNGER_TICKS) *hunger_timer = WC_SURV_HUNGER_TICKS - 1;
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

/* Resting tick: the plain clock, one hunger point every 2500 ticks. */
static inline int wc_surv_step(int *health, int *hunger, int *hunger_timer,
                               int *regen_timer, int *regen)
{
    return wc_surv_step_ex(health, hunger, hunger_timer, regen_timer, regen, 0);
}

/* One game tick of the air meter. `submerged` is 1 while the eyes are under
 * water. Returns the drowning damage of this tick (0 or WC_SURV_DROWN_DMG);
 * *air holds the remaining bubbles 0..WC_SURV_AIR_MAX, *air_timer the tick
 * counter of the current second. */
static inline int wc_surv_air_step(int *air, int *air_timer, int submerged)
{
    if (!submerged) {
        *air = WC_SURV_AIR_MAX;
        *air_timer = 0;
        return 0;
    }
    if (++*air_timer < WC_SURV_AIR_TICKS) return 0;
    *air_timer = 0;
    if (*air > 0) { (*air)--; return 0; }
    return WC_SURV_DROWN_DMG;
}

/* One game tick of burning. `lava` re-ignites the player (80 ticks), `wet`
 * puts the fire out immediately. Returns the fire damage of this tick (0/1);
 * *burn is the remaining fire ticks, *burn_timer the damage clock. */
static inline int wc_surv_burn_step(int *burn, int *burn_timer, int wet, int lava)
{
    if (wet && !lava) {
        *burn = 0;
        *burn_timer = 0;
        return 0;
    }
    if (lava) *burn = WC_SURV_BURN_TICKS;
    if (*burn > 0) {
        (*burn)--;
        if (++*burn_timer >= WC_SURV_BURN_HURT_TICKS) {
            *burn_timer = 0;
            return 1;
        }
    } else {
        *burn_timer = 0;
    }
    return 0;
}

#endif
