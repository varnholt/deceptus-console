/* original counterpart: data/scripts/enemies/angler.lua. the names of the source's tuning tables are
 * kept as prefixes, so every constant can be found there. */
#include "deceptus/angler.h"
#include <string.h>
#include "deceptus/tickrate.h"

#define PX(pixels) DECEPTUS_FIXED(pixels)

/* the fight: three hits on the lure end a phase, three phases end the fight. */
#define HITS_PER_PHASE 3
#define PHASE_COUNT 3
#define INJURY_STEPS (HITS_PER_PHASE * PHASE_COUNT)

static const DeceptusU16 phase_leap_ms[PHASE_COUNT] = {1800, 1500, 1300};
static const DeceptusU8 phase_high_every[PHASE_COUNT] = {3, 2, 2};
static const DeceptusU16 phase_high_ms[PHASE_COUNT] = {2400, 2200, 2000};

#define PACE_LURK_UNHURT_MS 2000
#define PACE_LURK_LAST_HIT_MS 400
#define PACE_TELL_UNHURT_MS 1400
#define PACE_TELL_LAST_HIT_MS 700

#define AMBUSH_TELL_MS 3000
#define AMBUSH_BUBBLES_FIRST 2
#define AMBUSH_BUBBLES_LAST 16
#define AMBUSH_MS 1400
#define AMBUSH_DEPTH PX(70)
#define AMBUSH_ABOVE_SURFACE PX(80)
#define AMBUSH_POOL_INSET PX(20)

#define START_DEPTH PX(40)

#define LEAP_DEPTH PX(70)
#define LEAP_EDGE_INSET PX(30)
#define LEAP_APEX_ABOVE_PLAYER PX(36)
#define LEAP_MIN_APEX PX(56)

#define BREACH_EDGE_INSET PX(30)
#define BREACH_MS 1900
#define BREACH_ABOVE_PLAYER PX(100)

#define HIGH_ABOVE_PLAYER PX(110)
#define HIGH_MIN_APEX PX(140)
#define HIGH_EDGE_GAP PX(30)

#define FURIOUS_TELL_MS 1000
#define FURIOUS_BUBBLE_EDGE PX(8)
#define FURIOUS_HOP_MS 1200
#define FURIOUS_MIN_APEX PX(88)
#define FURIOUS_SPIT_MS 2400
#define FURIOUS_SPIT_ABOVE_PLAYER PX(64)

#define SOMERSAULT_FROM_INJURY_STEPS 6 /* from_injury 0.6 of INJURY_STEPS, reached at the sixth hit */
#define SOMERSAULT_CHANCE_256 77       /* math.random() < 0.3: a draw below 76.8 of 256 */
#define SOMERSAULT_MS 2400
#define SOMERSAULT_ABOVE_PLAYER PX(120)

#define SOMERSAULT_TELL_RADIUS PX(30)
#define SOMERSAULT_TELL_INTERVAL_FIRST_MS 200
#define SOMERSAULT_TELL_INTERVAL_LAST_MS 30
#define SOMERSAULT_TELL_RELEASE_MS 500
#define SOMERSAULT_TELL_RING_SPREAD PX(3)

#define DYING_MS 900

#define BITE_REACH_W PX(56)
#define BITE_REACH_H PX(40)
#define BITE_JAW PX(24)
#define BITE_MIN_VISIBILITY (ANGLER_FADE_ONE / 2)
#define MOUTH_X PX(24)
#define MOUTH_Y PX(4)

#define WATER_ENTRY_BUBBLES 8
#define WATER_ENTRY_DEPTH PX(10)
#define WATER_ENTRY_SPREAD PX(10)
#define WATER_ENTRY_MS 400

#define BUBBLES_DEPTH PX(24)
#define BUBBLES_INTERVAL_MS 200
#define BUBBLES_TAKE_OFF 3
#define BUBBLES_HIGH_TAKE_OFF 12
#define BUBBLES_LANDING 2
#define BUBBLES_SPREAD PX(14)
#define BUBBLES_HIGH_SPREAD PX(22)
#define BUBBLES_TELL 6
#define BUBBLES_HIGH_TELL 24
#define BUBBLES_TELL_SPREAD PX(14)

#define JAW_CLOSED_CHANCE_256 64 /* math.random() >= 0.25 opens it */
#define FURIOUS_LEFT_CHANCE_256 128

#define FADE_UNDERWATER PX(26)
#define FADE_ARC_SHARES 6 /* it fades out over the last sixth of every arc */
/* fade per tick for the source's 1.6 per second. */
#define FADE_STEP ((16L * ANGLER_FADE_ONE / 10L + DECEPTUS_TICK_HZ / 2L) / DECEPTUS_TICK_HZ)
#define LURE_VULNERABLE_FADE (ANGLER_FADE_ONE / 2)

/* the share of an arc that has passed, 0 .. ARC_ONE. */
#define ARC_SHIFT 12
#define ARC_ONE (1L << ARC_SHIFT)
/* a tick in the bubble countdown's unit. */
#define TICK_TIME 1000

typedef char AnglerBubbleIntervalFits[(SOMERSAULT_TELL_INTERVAL_FIRST_MS * (long)DECEPTUS_TICK_HZ <= 32767L) ? 1 : -1];
typedef char AnglerSomersaultThreshold
   [((SOMERSAULT_FROM_INJURY_STEPS * 10 >= 6 * INJURY_STEPS) && ((SOMERSAULT_FROM_INJURY_STEPS - 1) * 10 < 6 * INJURY_STEPS)) ? 1 : -1];

/* the same generator as the other enemies: a value 0..255. */
static DeceptusU8 nextRandom(Angler* angler)
{
   angler->random_seed = (DeceptusU16)(angler->random_seed * 17U + 31U);
   return (DeceptusU8)(angler->random_seed >> 8);
}

static DeceptusFixed minFixed(DeceptusFixed a, DeceptusFixed b)
{
   return (a < b) ? a : b;
}

static DeceptusFixed clampFixed(DeceptusFixed value, DeceptusFixed low, DeceptusFixed high)
{
   if (value < low)
   {
      return low;
   }
   return (value > high) ? high : value;
}

static DeceptusFixed absFixed(DeceptusFixed value)
{
   return (value < 0) ? (DeceptusFixed)-value : value;
}

/* whether ticks have reached a duration given in milliseconds times scale. */
static int hasReached(DeceptusU16 ticks, DeceptusU32 scaled_ms, DeceptusU16 scale)
{
   return ((DeceptusU32)ticks * 1000UL * scale) >= (scaled_ms * DECEPTUS_TICK_HZ);
}

static int isArc(DeceptusU8 state)
{
   return (state == ANGLER_AMBUSH) || (state == ANGLER_LEAP) || (state == ANGLER_SOMERSAULT) || (state == ANGLER_HIGH_JUMP) ||
          (state == ANGLER_BREACH) || (state == ANGLER_FURIOUS_SPIT) || (state == ANGLER_FURIOUS_HOP);
}

static int isBeaten(const Angler* angler)
{
   return angler->phase > PHASE_COUNT;
}

static DeceptusU8 phaseIndex(const Angler* angler)
{
   /* the last leap after the final hit still flies at the last phase's pace. */
   return (DeceptusU8)(((angler->phase < PHASE_COUNT) ? angler->phase : PHASE_COUNT) - 1);
}

static DeceptusU8 injurySteps(const Angler* angler)
{
   DeceptusU8 phase;
   phase = (angler->phase < PHASE_COUNT + 1) ? angler->phase : PHASE_COUNT + 1;
   return (DeceptusU8)((phase - 1) * HITS_PER_PHASE + angler->phase_hits);
}

/* a duration that shrinks with every hit, from unhurt to its last hit, in ninths of a millisecond. */
static DeceptusU32 injuryDuration(const Angler* angler, DeceptusU16 unhurt_ms, DeceptusU16 last_hit_ms)
{
   DeceptusU8 steps;
   steps = injurySteps(angler);
   return (DeceptusU32)unhurt_ms * (INJURY_STEPS - steps) + (DeceptusU32)last_hit_ms * steps;
}

static DeceptusU32 lurkDuration(const Angler* angler)
{
   return injuryDuration(angler, PACE_LURK_UNHURT_MS, PACE_LURK_LAST_HIT_MS);
}

static DeceptusU32 tellDuration(const Angler* angler)
{
   return injuryDuration(angler, PACE_TELL_UNHURT_MS, PACE_TELL_LAST_HIT_MS);
}

static int isPlayerRightOf(const AnglerPlayer* player, DeceptusFixed x)
{
   return player->x >= x;
}

/* ---------------------------------------------------------------------------------------------- */
/* pools: indices from 0, the source counts from 1 */

#define NO_POOL 0xFF

/* the outermost pool on the side of a player who stands beyond it, on a ledge. */
static DeceptusU8 ledgePool(const AnglerSettings* settings, const AnglerPlayer* player)
{
   if (player->x < settings->pools[0].left)
   {
      return 0;
   }
   if (player->x > settings->pools[settings->pool_count - 1].right)
   {
      return (DeceptusU8)(settings->pool_count - 1);
   }
   return NO_POOL;
}

/* the pools on either side of the player, so the leap passes over them; at an end, the two nearest.
 * it leaves from the pool it is in when that is one of the two. */
static void choosePoolsAroundPlayer(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   DeceptusU8 left, right, index;
   if (settings->pool_count == 1)
   {
      angler->from_pool = angler->to_pool = 0;
      return;
   }
   right = (DeceptusU8)(settings->pool_count - 1);
   for (index = 0; index < settings->pool_count; ++index)
   {
      if (settings->pools[index].left > player->x)
      {
         right = index;
         break;
      }
   }
   left = (DeceptusU8)((right > 0) ? right - 1 : 0);
   if (left == right)
   {
      right = (DeceptusU8)((left + 1 < settings->pool_count) ? left + 1 : settings->pool_count - 1);
   }
   if (angler->from_pool == right)
   {
      angler->to_pool = left;
      return;
   }
   angler->from_pool = left;
   angler->to_pool = right;
}

static DeceptusFixed poolInset(const AnglerPool* pool, DeceptusFixed inset)
{
   return minFixed(inset, (DeceptusFixed)((pool->right - pool->left) / 2));
}

/* a leap leaves pool `from` at its far side and enters pool `to` at its far side. */
static void leapPoints(const AnglerSettings* settings, DeceptusU8 from, DeceptusU8 to, DeceptusFixed* from_x, DeceptusFixed* to_x)
{
   const AnglerPool* a;
   const AnglerPool* b;
   a = &settings->pools[from];
   b = &settings->pools[to];
   if ((from == to) || (a->left < b->left))
   {
      *from_x = (DeceptusFixed)(a->left + poolInset(a, LEAP_EDGE_INSET));
      *to_x = (DeceptusFixed)(b->right - poolInset(b, LEAP_EDGE_INSET));
      return;
   }
   *from_x = (DeceptusFixed)(a->right - poolInset(a, LEAP_EDGE_INSET));
   *to_x = (DeceptusFixed)(b->left + poolInset(b, LEAP_EDGE_INSET));
}

/* a breach rises straight up out of the pool by the ledge, close to it. */
static DeceptusFixed breachX(const Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   const AnglerPool* pool;
   pool = &settings->pools[angler->from_pool];
   return (DeceptusFixed)((player->x < pool->left) ? (pool->left + BREACH_EDGE_INSET) : (pool->right - BREACH_EDGE_INSET));
}

static void takeOffPoints(
   const Angler* angler,
   const AnglerSettings* settings,
   const AnglerPlayer* player,
   DeceptusFixed* from_x,
   DeceptusFixed* to_x
)
{
   if (angler->attack == ANGLER_BREACH)
   {
      *from_x = *to_x = breachX(angler, settings, player);
      return;
   }
   if (angler->attack == ANGLER_SOMERSAULT)
   {
      *from_x = *to_x = angler->high_jump_x;
      return;
   }
   leapPoints(settings, angler->from_pool, angler->to_pool, from_x, to_x);
}

/* the high jump comes out of the pool next to the player, at the pool edge nearest them. */
static DeceptusFixed highJumpX(const AnglerSettings* settings, const AnglerPlayer* player)
{
   DeceptusFixed best_x, best_distance, distance;
   DeceptusU8 index;
   best_x = 0;
   best_distance = -1;
   for (index = 0; index < settings->pool_count; ++index)
   {
      distance = absFixed((DeceptusFixed)(player->x - settings->pools[index].left));
      if ((best_distance < 0) || (distance < best_distance))
      {
         best_distance = distance;
         best_x = (DeceptusFixed)(settings->pools[index].left + HIGH_EDGE_GAP);
      }
      distance = absFixed((DeceptusFixed)(player->x - settings->pools[index].right));
      if (distance < best_distance)
      {
         best_distance = distance;
         best_x = (DeceptusFixed)(settings->pools[index].right - HIGH_EDGE_GAP);
      }
   }
   return best_x;
}

/* under the player, kept inside the pool they are in or nearest to. */
static DeceptusFixed ambushX(const AnglerSettings* settings, const AnglerPlayer* player)
{
   const AnglerPool* nearest;
   DeceptusFixed nearest_distance, distance;
   DeceptusU8 index;
   nearest = &settings->pools[0];
   nearest_distance = -1;
   for (index = 0; index < settings->pool_count; ++index)
   {
      const AnglerPool* pool = &settings->pools[index];
      distance = 0;
      if ((pool->left - player->x) > distance)
      {
         distance = (DeceptusFixed)(pool->left - player->x);
      }
      if ((player->x - pool->right) > distance)
      {
         distance = (DeceptusFixed)(player->x - pool->right);
      }
      if ((nearest_distance < 0) || (distance < nearest_distance))
      {
         nearest = pool;
         nearest_distance = distance;
      }
   }
   return clampFixed(player->x, (DeceptusFixed)(nearest->left + AMBUSH_POOL_INSET), (DeceptusFixed)(nearest->right - AMBUSH_POOL_INSET));
}

static int isPlayerInWater(const AnglerSettings* settings, const AnglerPlayer* player)
{
   DeceptusU8 index;
   if (player->y <= settings->surface_y)
   {
      return 0;
   }
   for (index = 0; index < settings->pool_count; ++index)
   {
      if ((player->x >= settings->pools[index].left) && (player->x <= settings->pools[index].right))
      {
         return 1;
      }
   }
   return 0;
}

/* ---------------------------------------------------------------------------------------------- */
/* the arc */

/* value times share / ARC_ONE, rounded half away from zero. */
static DeceptusI32 scaleByShare(DeceptusI32 value, DeceptusI32 share)
{
   if (value < 0)
   {
      return -(((-value) * share + ARC_ONE / 2) >> ARC_SHIFT);
   }
   return (value * share + ARC_ONE / 2) >> ARC_SHIFT;
}

static DeceptusFixed between(DeceptusFixed a, DeceptusFixed b, DeceptusI32 share)
{
   return (DeceptusFixed)(a + scaleByShare((DeceptusI32)b - a, share));
}

static DeceptusI32 arcShare(const Angler* angler)
{
   DeceptusU32 elapsed, length;
   elapsed = (DeceptusU32)angler->state_ticks * 1000UL;
   length = (DeceptusU32)angler->arc_ms * DECEPTUS_TICK_HZ;
   if (elapsed >= length)
   {
      return ARC_ONE;
   }
   return (DeceptusI32)((elapsed << ARC_SHIFT) / length);
}

/* a point on the cubic curve, by repeated interpolation. */
static DeceptusFixed curvePoint(const DeceptusFixed* points, DeceptusI32 share)
{
   DeceptusFixed a, b, c;
   a = between(points[0], points[1], share);
   b = between(points[1], points[2], share);
   c = between(points[2], points[3], share);
   return between(between(a, b, share), between(b, c, share), share);
}

/* along the current arc at an even pace; true at its end. */
static int followArc(Angler* angler)
{
   DeceptusI32 share;
   share = arcShare(angler);
   angler->x = curvePoint(angler->arc_x, share);
   angler->y = curvePoint(angler->arc_y, share);
   return hasReached(angler->state_ticks, angler->arc_ms, 1);
}

static void startArcAt(
   Angler* angler,
   DeceptusFixed from_x,
   DeceptusFixed from_y,
   DeceptusFixed to_x,
   DeceptusFixed to_y,
   DeceptusU16 duration_ms
)
{
   angler->x = angler->arc_x[0] = from_x;
   angler->y = angler->arc_y[0] = from_y;
   angler->arc_x[3] = to_x;
   angler->arc_y[3] = to_y;
   angler->arc_ms = duration_ms;
}

/* a parabola from (from_x, from_y) to (to_x, to_y) whose top lies at top_y, as a cubic curve: its
 * controls lie two thirds of the way to the parabola's control point. */
static void setArc(
   Angler* angler,
   DeceptusFixed from_x,
   DeceptusFixed from_y,
   DeceptusFixed to_x,
   DeceptusFixed to_y,
   DeceptusFixed top_y,
   DeceptusU16 duration_ms
)
{
   DeceptusI32 control_x, control_y;
   startArcAt(angler, from_x, from_y, to_x, to_y, duration_ms);
   control_x = ((DeceptusI32)from_x + to_x) / 2;
   control_y = 2L * top_y - ((DeceptusI32)from_y + to_y) / 2;
   angler->arc_x[1] = (DeceptusFixed)(from_x + 2L * (control_x - from_x) / 3);
   angler->arc_y[1] = (DeceptusFixed)(from_y + 2L * (control_y - from_y) / 3);
   angler->arc_x[2] = (DeceptusFixed)(to_x + 2L * (control_x - to_x) / 3);
   angler->arc_y[2] = (DeceptusFixed)(to_y + 2L * (control_y - to_y) / 3);
}

/* straight up out of the water at from_x, over, and straight down at to_x, topping out at top_y:
 * with both controls at the same height c the curve tops out at from_y + 3/4 (c - from_y). */
static void setUprightArc(
   Angler* angler,
   DeceptusFixed from_x,
   DeceptusFixed to_x,
   DeceptusFixed from_y,
   DeceptusFixed top_y,
   DeceptusU16 duration_ms
)
{
   DeceptusFixed control_y;
   startArcAt(angler, from_x, from_y, to_x, from_y, duration_ms);
   control_y = (DeceptusFixed)(from_y + 4L * (top_y - from_y) / 3);
   angler->arc_x[1] = from_x;
   angler->arc_x[2] = to_x;
   angler->arc_y[1] = angler->arc_y[2] = control_y;
}

/* an arc's top: min_apex above the surface, and a jump above the player when they are under it. */
static DeceptusFixed leapTopY(
   const AnglerSettings* settings,
   const AnglerPlayer* player,
   DeceptusFixed from_x,
   DeceptusFixed to_x,
   DeceptusFixed min_apex
)
{
   DeceptusFixed top_y;
   top_y = (DeceptusFixed)(settings->surface_y - min_apex);
   if ((player->x > minFixed(from_x, to_x)) && (player->x < ((from_x > to_x) ? from_x : to_x)))
   {
      top_y = minFixed(top_y, (DeceptusFixed)(player->y - LEAP_APEX_ABOVE_PLAYER));
   }
   return top_y;
}

/* straight up out of the water at x and back in, topping out above the player and the surface. */
static void setRiseAt(
   Angler* angler,
   const AnglerSettings* settings,
   const AnglerPlayer* player,
   DeceptusFixed x,
   DeceptusFixed min_apex,
   DeceptusFixed above_player,
   DeceptusU16 duration_ms
)
{
   DeceptusFixed start_y, top_y;
   start_y = (DeceptusFixed)(settings->surface_y + START_DEPTH);
   top_y = minFixed((DeceptusFixed)(settings->surface_y - min_apex), (DeceptusFixed)(player->y - above_player));
   setArc(angler, x, start_y, x, start_y, top_y, duration_ms);
}

/* out of the water for an attack, the lure struck and the player bitten at most once. */
static void surface(Angler* angler)
{
   angler->struck_this_attack = 0;
   angler->bit_this_attack = 0;
   angler->visible = 1;
}

/* ---------------------------------------------------------------------------------------------- */
/* bubbles */

static void addBubbles(Angler* angler, DeceptusFixed x, DeceptusFixed y, DeceptusU8 count, DeceptusFixed spread, DeceptusU16 duration_ms)
{
   AnglerBubbles* bubbles;
   if (angler->bubble_count >= ANGLER_BUBBLE_LIMIT)
   {
      return;
   }
   bubbles = &angler->bubbles[angler->bubble_count++];
   bubbles->x = x;
   bubbles->y = y;
   bubbles->count = count;
   bubbles->spread = spread;
   bubbles->duration_ms = duration_ms;
   bubbles->on_ring = 0;
}

static void addTellBubbles(Angler* angler, const AnglerSettings* settings, DeceptusFixed x, DeceptusU8 count, DeceptusFixed spread)
{
   addBubbles(angler, x, (DeceptusFixed)(settings->surface_y + BUBBLES_DEPTH), count, spread, BUBBLES_INTERVAL_MS);
}

/* counts the bubble interval down; true when the next bubbles are due, and starts the next interval. */
static int areBubblesDue(Angler* angler, DeceptusU16 interval_ms)
{
   angler->next_bubbles = (DeceptusI16)(angler->next_bubbles - TICK_TIME);
   if (angler->next_bubbles > 0)
   {
      return 0;
   }
   angler->next_bubbles = (DeceptusI16)(interval_ms * DECEPTUS_TICK_HZ);
   return 1;
}

/* the somersault's whirl sits deep enough that the bubbles circling at its top stay under water. */
static DeceptusFixed somersaultWhirlY(const AnglerSettings* settings)
{
   return (DeceptusFixed)(settings->surface_y + BUBBLES_DEPTH + SOMERSAULT_TELL_RADIUS);
}

/* a stream of bubbles in the pools from first_pool on, in the run's direction, up to last_pool. */
static void streamFuriousBubbles(Angler* angler, const AnglerSettings* settings, DeceptusU8 first_pool, DeceptusU8 last_pool)
{
   DeceptusI16 index;
   DeceptusFixed spread;
   if (!areBubblesDue(angler, BUBBLES_INTERVAL_MS))
   {
      return;
   }
   for (index = first_pool; (index >= 0) && (index < settings->pool_count); index = (DeceptusI16)(index + angler->furious_step))
   {
      const AnglerPool* pool = &settings->pools[index];
      spread = (DeceptusFixed)((pool->right - pool->left) / 2 - FURIOUS_BUBBLE_EDGE);
      addTellBubbles(angler, settings, (DeceptusFixed)((pool->left + pool->right) / 2), BUBBLES_HIGH_TAKE_OFF, (spread > 0) ? spread : 0);
      if (index == last_pool)
      {
         return;
      }
   }
}

/* ---------------------------------------------------------------------------------------------- */
/* the states' work */

/* every high_every-th attack is a chance to strike, announced by many bubbles: between the pools a
 * high jump, at a ledge a breach whose lure opens. badly hurt, a leap or a breach may become a
 * somersault instead: the first time for sure, later now and then. */
static void enterTell(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   DeceptusFixed from_x, to_x;
   DeceptusU8 ledge;
   ledge = ledgePool(settings, player);
   if (ledge != NO_POOL)
   {
      angler->attack = ANGLER_BREACH;
      angler->from_pool = angler->to_pool = ledge;
   }
   else
   {
      angler->attack = ANGLER_LEAP;
      choosePoolsAroundPlayer(angler, settings, player);
   }
   ++angler->attacks_since_chance;
   angler->is_chance = (DeceptusU8)(angler->attacks_since_chance >= phase_high_every[phaseIndex(angler)]);
   if (angler->is_chance)
   {
      angler->attacks_since_chance = 0;
      if (angler->attack == ANGLER_LEAP)
      {
         angler->attack = ANGLER_HIGH_JUMP;
         angler->high_jump_x = highJumpX(settings, player);
      }
   }
   else if ((injurySteps(angler) >= SOMERSAULT_FROM_INJURY_STEPS) &&
            ((angler->somersaults == 0) || (nextRandom(angler) < SOMERSAULT_CHANCE_256)))
   {
      angler->attack = ANGLER_SOMERSAULT;
      angler->high_jump_x = highJumpX(settings, player);
      ++angler->somersaults;
   }
   if (angler->attack == ANGLER_SOMERSAULT)
   {
      /* it turns counter-clockwise facing right, mirrored facing left; it faces the player. */
      angler->has_whirl = 1;
      angler->whirl.x = angler->high_jump_x;
      angler->whirl.y = somersaultWhirlY(settings);
      angler->whirl.radius = SOMERSAULT_TELL_RADIUS;
      angler->whirl.turn = (DeceptusI8)(isPlayerRightOf(player, angler->high_jump_x) ? -1 : 1);
      angler->whirl.hold_ms = (DeceptusU16)((tellDuration(angler) + INJURY_STEPS / 2) / INJURY_STEPS + SOMERSAULT_TELL_RELEASE_MS);
      angler->whirl.release_ms = SOMERSAULT_TELL_RELEASE_MS;
   }
   else
   {
      takeOffPoints(angler, settings, player, &from_x, &to_x);
      addBubbles(
         angler,
         (angler->attack == ANGLER_HIGH_JUMP) ? angler->high_jump_x : from_x,
         (DeceptusFixed)(settings->surface_y + BUBBLES_DEPTH),
         angler->is_chance ? BUBBLES_HIGH_TELL : BUBBLES_TELL,
         angler->is_chance ? BUBBLES_HIGH_SPREAD : BUBBLES_TELL_SPREAD,
         (DeceptusU16)((tellDuration(angler) + INJURY_STEPS / 2) / INJURY_STEPS)
      );
   }
   angler->next_bubbles = 0;
}

/* bubbles keep coming into the whirl, faster and faster, until it starts to let go. */
static void updateSomersaultTell(Angler* angler, const AnglerSettings* settings)
{
   DeceptusU32 building, passed;
   angler->next_bubbles = (DeceptusI16)(angler->next_bubbles - TICK_TIME);
   building = tellDuration(angler);
   if ((angler->next_bubbles > 0) || hasReached(angler->state_ticks, building, INJURY_STEPS))
   {
      return;
   }
   /* the interval in the countdown's unit shrinks from the first to the last over the tell. */
   passed = (DeceptusU32)angler->state_ticks * 1000UL * INJURY_STEPS;
   angler->next_bubbles =
      (DeceptusI16)((DeceptusI32)SOMERSAULT_TELL_INTERVAL_FIRST_MS * DECEPTUS_TICK_HZ -
                    (DeceptusI32)((SOMERSAULT_TELL_INTERVAL_FIRST_MS - SOMERSAULT_TELL_INTERVAL_LAST_MS) * passed / building));
   addBubbles(angler, angler->high_jump_x, somersaultWhirlY(settings), 1, SOMERSAULT_TELL_RING_SPREAD, 0);
   angler->bubbles[angler->bubble_count - 1].on_ring = 1;
}

/* bubbles rise where it will come out and, thinner, where it will land; many announce a chance. */
static void updateTell(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   DeceptusFixed from_x, to_x;
   if (angler->attack == ANGLER_SOMERSAULT)
   {
      updateSomersaultTell(angler, settings);
      return;
   }
   if (!areBubblesDue(angler, BUBBLES_INTERVAL_MS))
   {
      return;
   }
   takeOffPoints(angler, settings, player, &from_x, &to_x);
   if (angler->is_chance)
   {
      addTellBubbles(
         angler, settings, (angler->attack == ANGLER_HIGH_JUMP) ? angler->high_jump_x : from_x, BUBBLES_HIGH_TAKE_OFF, BUBBLES_HIGH_SPREAD
      );
      return;
   }
   addTellBubbles(angler, settings, from_x, BUBBLES_TAKE_OFF, BUBBLES_SPREAD);
   /* past half the tell: stateTime > tellTime / 2. */
   if (((DeceptusU32)angler->state_ticks * 2000UL * INJURY_STEPS) > (tellDuration(angler) * DECEPTUS_TICK_HZ))
   {
      addTellBubbles(angler, settings, to_x, BUBBLES_LANDING, BUBBLES_SPREAD);
   }
}

/* the first warning is long and builds up: more and more bubbles where it will come up, fixed when
 * the warning begins so the player can read where it comes from. */
static void enterAmbushTell(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   angler->ambush_x = ambushX(settings, player);
   angler->next_bubbles = 0;
   angler->events |= ANGLER_EVENT_FIGHT_STARTED;
}

static void updateAmbushTell(Angler* angler, const AnglerSettings* settings)
{
   DeceptusU32 passed, length;
   if (!areBubblesDue(angler, BUBBLES_INTERVAL_MS))
   {
      return;
   }
   passed = (DeceptusU32)angler->state_ticks * 1000UL;
   length = (DeceptusU32)AMBUSH_TELL_MS * DECEPTUS_TICK_HZ;
   addBubbles(
      angler,
      angler->ambush_x,
      (DeceptusFixed)(settings->surface_y + BUBBLES_DEPTH),
      (DeceptusU8)(AMBUSH_BUBBLES_FIRST + ((AMBUSH_BUBBLES_LAST - AMBUSH_BUBBLES_FIRST) * passed + length / 2) / length),
      BUBBLES_SPREAD,
      BUBBLES_INTERVAL_MS
   );
}

static void enterAmbush(Angler* angler, const AnglerSettings* settings)
{
   DeceptusFixed start_y;
   start_y = (DeceptusFixed)(settings->surface_y + AMBUSH_DEPTH);
   setArc(
      angler, angler->ambush_x, start_y, angler->ambush_x, start_y, (DeceptusFixed)(settings->surface_y - AMBUSH_ABOVE_SURFACE), AMBUSH_MS
   );
   angler->jaw_open = 1;
   surface(angler);
}

static void enterLeap(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   DeceptusFixed from_x, to_x;
   takeOffPoints(angler, settings, player, &from_x, &to_x);
   setUprightArc(
      angler,
      from_x,
      to_x,
      (DeceptusFixed)(settings->surface_y + LEAP_DEPTH),
      leapTopY(settings, player, from_x, to_x, LEAP_MIN_APEX),
      phase_leap_ms[phaseIndex(angler)]
   );
   angler->jaw_open = (DeceptusU8)(nextRandom(angler) >= JAW_CLOSED_CHANCE_256);
   surface(angler);
}

static void enterHighJump(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   setRiseAt(angler, settings, player, angler->high_jump_x, HIGH_MIN_APEX, HIGH_ABOVE_PLAYER, phase_high_ms[phaseIndex(angler)]);
   angler->jaw_open = 1;
   surface(angler);
}

static void enterSomersault(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   setRiseAt(angler, settings, player, angler->high_jump_x, HIGH_MIN_APEX, SOMERSAULT_ABOVE_PLAYER, SOMERSAULT_MS);
   angler->jaw_open = 1;
   surface(angler);
}

/* a player on a ledge: straight up out of the outermost pool, close to the ledge, and back in. */
static void riseByLedge(
   Angler* angler,
   const AnglerSettings* settings,
   const AnglerPlayer* player,
   DeceptusFixed above_player,
   DeceptusU16 duration_ms
)
{
   setRiseAt(angler, settings, player, breachX(angler, settings, player), LEAP_MIN_APEX, above_player, duration_ms);
   angler->jaw_open = 1;
   surface(angler);
}

/* struck from between the pools, the run goes through every pool from one end to the other, in a
 * random direction; struck from a ledge, it spits from the pool by the ledge instead. */
static void enterFuriousTell(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   DeceptusU8 ledge;
   angler->furious_run_due = 0;
   ledge = ledgePool(settings, player);
   if (ledge != NO_POOL)
   {
      angler->furious_attack = ANGLER_FURIOUS_SPIT;
      angler->from_pool = angler->to_pool = ledge;
      angler->furious_step = (DeceptusI8)((ledge > (settings->pool_count - 1 - ledge)) ? -1 : 1);
   }
   else
   {
      angler->furious_attack = ANGLER_FURIOUS_HOP;
      angler->furious_step = (DeceptusI8)((nextRandom(angler) < FURIOUS_LEFT_CHANCE_256) ? -1 : 1);
      angler->from_pool = (DeceptusU8)((angler->furious_step > 0) ? 0 : settings->pool_count - 1);
   }
   angler->next_bubbles = 0;
}

static void updateFuriousTell(Angler* angler, const AnglerSettings* settings)
{
   if (angler->furious_attack == ANGLER_FURIOUS_SPIT)
   {
      streamFuriousBubbles(angler, settings, angler->from_pool, angler->from_pool);
      return;
   }
   streamFuriousBubbles(angler, settings, (DeceptusU8)((angler->furious_step > 0) ? 0 : settings->pool_count - 1), NO_POOL);
}

static void enterFuriousHop(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   DeceptusFixed from_x, to_x;
   angler->to_pool = (DeceptusU8)(angler->from_pool + angler->furious_step);
   leapPoints(settings, angler->from_pool, angler->to_pool, &from_x, &to_x);
   setUprightArc(
      angler,
      from_x,
      to_x,
      (DeceptusFixed)(settings->surface_y + LEAP_DEPTH),
      leapTopY(settings, player, from_x, to_x, FURIOUS_MIN_APEX),
      FURIOUS_HOP_MS
   );
   angler->jaw_open = 1;
   surface(angler);
}

static int hasFuriousHopAhead(const Angler* angler, const AnglerSettings* settings)
{
   DeceptusI16 next_pool;
   next_pool = (DeceptusI16)(angler->from_pool + angler->furious_step);
   return (next_pool >= 0) && (next_pool < settings->pool_count);
}

/* struck for the last time: it stops in the air, seen in full, and the fight is over. */
static void enterDying(Angler* angler)
{
   angler->visible = 1;
   angler->fade = ANGLER_FADE_ONE;
   angler->events |= ANGLER_EVENT_FIGHT_OVER;
}

/* back in the water at the end of an arc: the next attack starts from the pool it went into. */
static void exitArc(Angler* angler)
{
   angler->visible = 0;
   angler->fade = 0;
   angler->from_pool = angler->to_pool;
}

/* ---------------------------------------------------------------------------------------------- */
/* the state machine */

/* one tick of the current state; true when it is done. */
static int updateState(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   switch (angler->state)
   {
      case ANGLER_DORMANT:
         return angler->woken || isPlayerInWater(settings, player);
      case ANGLER_AMBUSH_TELL:
         updateAmbushTell(angler, settings);
         return hasReached(angler->state_ticks, AMBUSH_TELL_MS, 1);
      case ANGLER_LURK:
         return hasReached(angler->state_ticks, lurkDuration(angler), INJURY_STEPS);
      case ANGLER_TELL:
         updateTell(angler, settings, player);
         return hasReached(angler->state_ticks, tellDuration(angler), INJURY_STEPS);
      case ANGLER_FURIOUS_TELL:
         updateFuriousTell(angler, settings);
         return hasReached(angler->state_ticks, FURIOUS_TELL_MS, 1);
      case ANGLER_FURIOUS_HOP:
         streamFuriousBubbles(angler, settings, angler->to_pool, NO_POOL);
         return followArc(angler);
      case ANGLER_DYING:
         return hasReached(angler->state_ticks, DYING_MS, 1);
      case ANGLER_GONE:
      case ANGLER_BONES:
         return 0;
      default:
         return followArc(angler);
   }
}

static DeceptusU8 chooseNextState(const Angler* angler, const AnglerSettings* settings)
{
   switch (angler->state)
   {
      case ANGLER_DORMANT:
         return ANGLER_AMBUSH_TELL;
      case ANGLER_AMBUSH_TELL:
         return ANGLER_AMBUSH;
      case ANGLER_LURK:
         return ANGLER_TELL;
      case ANGLER_TELL:
         return angler->attack;
      case ANGLER_FURIOUS_TELL:
         return angler->furious_attack;
      default:
         break;
   }
   if (!isArc(angler->state))
   {
      return ANGLER_BONES;
   }
   if (isBeaten(angler))
   {
      return ANGLER_DYING;
   }
   if ((angler->state == ANGLER_FURIOUS_HOP) && hasFuriousHopAhead(angler, settings))
   {
      return ANGLER_FURIOUS_HOP;
   }
   if (angler->furious_run_due && (settings->pool_count > 1))
   {
      return ANGLER_FURIOUS_TELL;
   }
   return ANGLER_LURK;
}

static void enterState(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   switch (angler->state)
   {
      case ANGLER_AMBUSH_TELL:
         enterAmbushTell(angler, settings, player);
         break;
      case ANGLER_AMBUSH:
         enterAmbush(angler, settings);
         break;
      case ANGLER_TELL:
         enterTell(angler, settings, player);
         break;
      case ANGLER_LEAP:
         enterLeap(angler, settings, player);
         break;
      case ANGLER_SOMERSAULT:
         enterSomersault(angler, settings, player);
         break;
      case ANGLER_HIGH_JUMP:
         enterHighJump(angler, settings, player);
         break;
      case ANGLER_BREACH:
         riseByLedge(angler, settings, player, BREACH_ABOVE_PLAYER, BREACH_MS);
         break;
      case ANGLER_FURIOUS_TELL:
         enterFuriousTell(angler, settings, player);
         break;
      case ANGLER_FURIOUS_SPIT:
         riseByLedge(angler, settings, player, FURIOUS_SPIT_ABOVE_PLAYER, FURIOUS_SPIT_MS);
         break;
      case ANGLER_FURIOUS_HOP:
         enterFuriousHop(angler, settings, player);
         break;
      case ANGLER_DYING:
         enterDying(angler);
         break;
      default:
         break;
   }
}

static void moveToNextState(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   if (isArc(angler->state))
   {
      exitArc(angler);
   }
   angler->state = chooseNextState(angler, settings);
   angler->state_ticks = 0;
   enterState(angler, settings, player);
}

/* ---------------------------------------------------------------------------------------------- */
/* bites */

static int touchesPlayer(
   const AnglerPlayer* player,
   DeceptusFixed centre_x,
   DeceptusFixed centre_y,
   DeceptusFixed width,
   DeceptusFixed height
)
{
   DeceptusFixed left, top;
   left = (DeceptusFixed)(centre_x - width / 2);
   top = (DeceptusFixed)(centre_y - height / 2);
   return (left < player->right) && (player->left < (left + width)) && (top < player->bottom) && (player->top < (top + height));
}

/* a leap or a furious hop bites whoever its body touches once it is out of the water, a breach
 * whoever its jaws touch, the ambush whatever it meets on its way up; ducking lets an arc pass. */
static void updateBite(Angler* angler, const AnglerPlayer* player)
{
   DeceptusFixed centre_x, centre_y, width, height, direction;
   int from_below, with_jaws;
   if ((angler->state != ANGLER_AMBUSH) && (angler->state != ANGLER_LEAP) && (angler->state != ANGLER_BREACH) &&
       (angler->state != ANGLER_FURIOUS_HOP))
   {
      return;
   }
   from_below = (angler->state == ANGLER_AMBUSH);
   with_jaws = (angler->state == ANGLER_BREACH);
   if (angler->bit_this_attack || ((!from_below) && (angler->fade < BITE_MIN_VISIBILITY)))
   {
      return;
   }
   if ((!from_below) && (!with_jaws) && player->crouching)
   {
      return;
   }
   centre_x = angler->x;
   centre_y = angler->y;
   width = from_below ? BITE_REACH_H : BITE_REACH_W;
   height = from_below ? BITE_REACH_W : BITE_REACH_H;
   if (with_jaws)
   {
      centre_x = (DeceptusFixed)(angler->x + (isPlayerRightOf(player, angler->x) ? MOUTH_X : -MOUTH_X));
      centre_y = (DeceptusFixed)(angler->y + MOUTH_Y);
      width = height = BITE_JAW;
   }
   if (!touchesPlayer(player, centre_x, centre_y, width, height))
   {
      return;
   }
   /* kicked on the way the fish flies, or away from it when it rises straight up. */
   angler->bit_this_attack = 1;
   angler->events |= ANGLER_EVENT_BITE;
   direction = (DeceptusFixed)(angler->arc_x[3] - angler->arc_x[0]);
   if (direction == 0)
   {
      direction = (DeceptusFixed)(player->x - angler->x);
   }
   angler->bite_direction = (DeceptusI8)((direction >= 0) ? 1 : -1);
}

/* ---------------------------------------------------------------------------------------------- */
/* visibility and the water line */

static DeceptusU16 waterFade(const AnglerSettings* settings, DeceptusFixed y)
{
   DeceptusI32 depth;
   depth = (DeceptusI32)y - settings->surface_y;
   if (depth <= 0)
   {
      return ANGLER_FADE_ONE;
   }
   if (depth >= FADE_UNDERWATER)
   {
      return 0;
   }
   return (DeceptusU16)(ANGLER_FADE_ONE - depth * ANGLER_FADE_ONE / FADE_UNDERWATER);
}

/* out of the water it fades in gradually; on every arc it fades out over the last part of the path. */
static void updateFade(Angler* angler, const AnglerSettings* settings)
{
   DeceptusI32 target, fade, arc_limit;
   target = angler->visible ? waterFade(settings, angler->y) : 0;
   fade = angler->fade;
   if (target > fade + FADE_STEP)
   {
      fade += FADE_STEP;
   }
   else if (target < fade - FADE_STEP)
   {
      fade -= FADE_STEP;
   }
   else
   {
      fade = target;
   }
   if (isArc(angler->state) && (angler->arc_ms > 0))
   {
      arc_limit = (ARC_ONE - arcShare(angler)) * FADE_ARC_SHARES * ANGLER_FADE_ONE / ARC_ONE;
      fade = (arc_limit < fade) ? arc_limit : fade;
   }
   angler->fade = (DeceptusU16)fade;
}

/* bubbles where it goes under the water line. */
static void updateWaterLine(Angler* angler, const AnglerSettings* settings)
{
   DeceptusU8 under;
   under = (DeceptusU8)(angler->y > settings->surface_y);
   if ((under == angler->under_water) || !angler->visible)
   {
      angler->under_water = under;
      return;
   }
   angler->under_water = under;
   if (under)
   {
      addBubbles(
         angler,
         angler->x,
         (DeceptusFixed)(settings->surface_y + WATER_ENTRY_DEPTH),
         WATER_ENTRY_BUBBLES,
         WATER_ENTRY_SPREAD,
         WATER_ENTRY_MS
      );
   }
}

/* ---------------------------------------------------------------------------------------------- */

void anglerStart(Angler* angler, const AnglerSettings* settings, DeceptusU16 random_seed)
{
   memset(angler, 0, sizeof(*angler));
   angler->x = settings->left;
   angler->y = (DeceptusFixed)(settings->surface_y + START_DEPTH);
   angler->state = ANGLER_DORMANT;
   angler->phase = 1;
   angler->attack = ANGLER_LEAP;
   angler->furious_attack = ANGLER_FURIOUS_HOP;
   angler->furious_step = 1;
   angler->to_pool = (DeceptusU8)((settings->pool_count > 1) ? 1 : 0);
   angler->under_water = 1;
   angler->jaw_open = 1;
   angler->random_seed = random_seed;
}

void anglerWake(Angler* angler)
{
   angler->woken = 1;
}

void anglerMarkBeaten(Angler* angler)
{
   if (angler->state == ANGLER_DORMANT)
   {
      angler->state = ANGLER_GONE;
   }
}

void anglerTick(Angler* angler, const AnglerSettings* settings, const AnglerPlayer* player)
{
   angler->events = 0;
   angler->bubble_count = 0;
   angler->has_whirl = 0;
   angler->bite_direction = 0;
   ++angler->state_ticks;
   /* beaten, it leaves its arc at once, to die where it was struck. */
   if (updateState(angler, settings, player) || (isArc(angler->state) && isBeaten(angler)))
   {
      moveToNextState(angler, settings, player);
   }
   updateBite(angler, player);
   updateWaterLine(angler, settings);
   updateFade(angler, settings);
}

DeceptusU8 anglerIsLureExposed(const Angler* angler)
{
   DeceptusU32 arc_half;
   if (angler->struck_this_attack || (angler->fade < LURE_VULNERABLE_FADE))
   {
      return 0;
   }
   /* the lure opens on the way down: from half the arc on. */
   arc_half = (DeceptusU32)angler->state_ticks * 2000UL;
   if (angler->state == ANGLER_HIGH_JUMP)
   {
      return (DeceptusU8)(arc_half >= (DeceptusU32)angler->arc_ms * DECEPTUS_TICK_HZ);
   }
   if (angler->state == ANGLER_BREACH)
   {
      return (DeceptusU8)(angler->is_chance && (arc_half >= (DeceptusU32)angler->arc_ms * DECEPTUS_TICK_HZ));
   }
   return 0;
}

AnglerStrike anglerStrike(Angler* angler, AnglerHitbox hitbox)
{
   if (isBeaten(angler) || (hitbox != ANGLER_HITBOX_LURE) || !anglerIsLureExposed(angler))
   {
      return ANGLER_STRIKE_CLANK;
   }
   angler->struck_this_attack = 1;
   angler->furious_run_due = 1;
   ++angler->phase_hits;
   if (angler->phase_hits < HITS_PER_PHASE)
   {
      return ANGLER_STRIKE_LURE;
   }
   ++angler->phase;
   angler->phase_hits = 0;
   return ANGLER_STRIKE_PHASE_ENDED;
}

DeceptusU16 anglerInjury(const Angler* angler)
{
   DeceptusU8 steps;
   steps = injurySteps(angler);
   return (DeceptusU16)(((steps < INJURY_STEPS) ? steps : INJURY_STEPS) * (DeceptusU32)ANGLER_FADE_ONE / INJURY_STEPS);
}
