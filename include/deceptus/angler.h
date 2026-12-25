#ifndef ANGLER_H
#define ANGLER_H
#include "deceptus/types.h"

/* the anglerfish boss: it lurks in a row of pools, leaps over the player, breaches at a player on a
 * ledge and, badly hurt, somersaults out of the water. bubbles warn of every attack; the glowing lure
 * in front of its face is its only weak spot. original counterpart: data/scripts/enemies/angler.lua.
 *
 * this module is the fight itself: its states and their timing, where every attack comes out of the
 * water, the path of the fish's centre, how visible it is, when the lure can be struck, its bites and
 * the bubbles that warn of what comes. what it shows and throws is left to the caller: the sprites,
 * the lure's light and glow, the orbs it spits, the bones' fall, the drop, sounds and screen shakes.
 *
 * times follow DECEPTUS_TICK_HZ; positions are room-local sub-pixels. */
#define ANGLER_POOL_LIMIT 8
/* how visible the fish is: 0 hidden .. ANGLER_FADE_ONE fully seen. */
#define ANGLER_FADE_ONE 4096
/* bubble requests one tick can make: a stream in every pool, or a tell's two streams, plus the
 * bubbles where the fish goes under. */
#define ANGLER_BUBBLE_LIMIT (ANGLER_POOL_LIMIT + 1)

typedef enum AnglerState
{
   ANGLER_DORMANT,
   ANGLER_GONE,
   ANGLER_AMBUSH_TELL,
   ANGLER_AMBUSH,
   ANGLER_LURK,
   ANGLER_TELL,
   ANGLER_LEAP,
   ANGLER_SOMERSAULT,
   ANGLER_HIGH_JUMP,
   ANGLER_BREACH,
   ANGLER_FURIOUS_TELL,
   ANGLER_FURIOUS_SPIT,
   ANGLER_FURIOUS_HOP,
   ANGLER_DYING,
   ANGLER_BONES
} AnglerState;

/* what a tick tells the caller, as bits of Angler.events. the level switches to the fight's own
 * music on FIGHT_STARTED and back to the room's on FIGHT_OVER. a bite hurts the player and kicks
 * them in bite_direction. */
#define ANGLER_EVENT_FIGHT_STARTED 1U
#define ANGLER_EVENT_FIGHT_OVER 2U
#define ANGLER_EVENT_BITE 4U

typedef enum AnglerStrike
{
   ANGLER_STRIKE_CLANK,      /* the body, or the lure while it cannot be struck */
   ANGLER_STRIKE_LURE,       /* a hit that counts */
   ANGLER_STRIKE_PHASE_ENDED /* a hit that counts and ends a phase */
} AnglerStrike;

typedef enum AnglerHitbox
{
   ANGLER_HITBOX_LURE,
   ANGLER_HITBOX_BODY
} AnglerHitbox;

typedef struct AnglerPool
{
   DeceptusFixed left, right;
} AnglerPool;

typedef struct AnglerSettings
{
   /* the placement's left edge and its top edge, which lies on the water surface. */
   DeceptusFixed left, surface_y;
   /* sorted left to right; tools/enemies.py checks them. */
   AnglerPool pools[ANGLER_POOL_LIMIT];
   DeceptusU8 pool_count;
} AnglerSettings;

typedef struct AnglerPlayer
{
   /* the position the original reports to scripts, and the body a bite has to touch. */
   DeceptusFixed x, y;
   DeceptusFixed left, top, right, bottom;
   DeceptusU8 crouching;
} AnglerPlayer;

/* bubbles rising from inside the water: count of them around (x, y), spread apart, for duration_ms.
 * on_ring: one bubble somewhere on the whirl's ring instead, where the whirl carries it round. */
typedef struct AnglerBubbles
{
   DeceptusFixed x, y, spread;
   DeceptusU16 duration_ms;
   DeceptusU8 count, on_ring;
} AnglerBubbles;

/* the warning of a somersault: the water whirls around (x, y), turning the way the fish will turn
 * (+1 counter-clockwise, -1 clockwise), holds its bubbles for hold_ms and lets them go over the last
 * release_ms. */
typedef struct AnglerWhirl
{
   DeceptusFixed x, y, radius;
   DeceptusU16 hold_ms, release_ms;
   DeceptusI8 turn;
} AnglerWhirl;

typedef struct Angler
{
   /* the fish's centre and the arc it follows: from, two controls, to. */
   DeceptusFixed x, y;
   DeceptusFixed arc_x[4], arc_y[4];
   DeceptusFixed ambush_x, high_jump_x;
   DeceptusU16 arc_ms, state_ticks, fade, random_seed;
   /* until the next bubbles, in 1/(1000 * DECEPTUS_TICK_HZ) s: a tick is 1000, a millisecond
    * DECEPTUS_TICK_HZ. */
   DeceptusI16 next_bubbles;
   DeceptusU8 state, attack, furious_attack, phase, phase_hits, attacks_since_chance, somersaults;
   DeceptusU8 from_pool, to_pool;
   DeceptusI8 furious_step;
   DeceptusU8 is_chance, furious_run_due, struck_this_attack, bit_this_attack, visible, under_water;
   DeceptusU8 jaw_open, woken;
   /* this tick's output. */
   DeceptusU8 events, bubble_count, has_whirl;
   DeceptusI8 bite_direction;
   AnglerBubbles bubbles[ANGLER_BUBBLE_LIMIT];
   AnglerWhirl whirl;
} Angler;

/* the fish lies dormant, unseen under the water, until the player enters it or anglerWake. */
void anglerStart(Angler* angler, const AnglerSettings* settings, DeceptusU16 random_seed);
/* the level wakes it, e.g. when the player steps onto a stone. */
void anglerWake(Angler* angler);
/* the level marks it beaten on an earlier visit: a dormant fish stays gone and never wakes. */
void anglerMarkBeaten(Angler* angler);
/* one tick of the fight; afterwards events, bubbles and whirl hold what this tick asks for. */
void anglerTick(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player);
/* the player's sword struck a hitbox. */
AnglerStrike anglerStrike(Angler* angler, AnglerHitbox hitbox);
DeceptusU8 anglerIsLureExposed(const Angler* angler);
/* 0 unhurt .. ANGLER_FADE_ONE at its last hit: how red it is drawn. */
DeceptusU16 anglerInjury(const Angler* angler);

#endif
