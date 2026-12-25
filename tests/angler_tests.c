#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "deceptus/angler.h"
#include "deceptus/tickrate.h"
#ifdef DECEPTUS_HAVE_LUA_REFERENCE
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
#endif

#define CHECK(condition)                                                 \
   do                                                                    \
   {                                                                     \
      if (!(condition))                                                  \
      {                                                                  \
         fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
         exit(1);                                                        \
      }                                                                  \
   } while (0)

/* the atrium's four pools, moved into a room: 72px of water with 96px of stone between them. */
#define LEFT_PX 96
#define SURFACE_PX 400
#define POOL_PX 72
#define POOL_STEP_PX 168
#define POOLS_TEXT "96-168,264-336,432-504,600-672"
/* a player standing on a stone or a ledge, and their body. */
#define STANDING_Y_PX (SURFACE_PX - 24)
#define BODY_HALF_WIDTH_PX 10
#define BODY_ABOVE_PX 32
#define BODY_BELOW_PX 24
/* where the player stands: on a ledge, on a stone between two pools, in the water. */
#define LEFT_LEDGE_PX 60
#define RIGHT_LEDGE_PX 720
#define SWIMMING_Y_PX (SURFACE_PX + 30)
#define TICKS_PER_SECOND DECEPTUS_TICK_HZ

static void atriumSettings(AnglerSettings* settings)
{
   unsigned index;
   memset(settings, 0, sizeof(*settings));
   settings->left = DECEPTUS_FIXED(LEFT_PX);
   settings->surface_y = DECEPTUS_FIXED(SURFACE_PX);
   settings->pool_count = 4;
   for (index = 0; index < settings->pool_count; ++index)
   {
      settings->pools[index].left = DECEPTUS_FIXED(LEFT_PX + POOL_STEP_PX * index);
      settings->pools[index].right = DECEPTUS_FIXED(LEFT_PX + POOL_STEP_PX * index + POOL_PX);
   }
}

static void placePlayer(AnglerPlayer* player, int x_px, int y_px, DeceptusU8 crouching)
{
   player->x = DECEPTUS_FIXED(x_px);
   player->y = DECEPTUS_FIXED(y_px);
   player->left = DECEPTUS_FIXED(x_px - BODY_HALF_WIDTH_PX);
   player->right = DECEPTUS_FIXED(x_px + BODY_HALF_WIDTH_PX);
   player->top = DECEPTUS_FIXED(y_px - BODY_ABOVE_PX);
   player->bottom = DECEPTUS_FIXED(y_px + BODY_BELOW_PX);
   player->crouching = crouching;
}

/* the middle of the stone between pool `stone` and the next. */
static int stoneX(unsigned stone)
{
   return LEFT_PX + POOL_PX + POOL_STEP_PX * stone + (POOL_STEP_PX - POOL_PX) / 2;
}

static int poolMiddleX(unsigned pool)
{
   return LEFT_PX + POOL_STEP_PX * pool + POOL_PX / 2;
}

/* the route the scripted player takes: they start on the left ledge, jump into the water, then
 * move between stones and ledges every few seconds, ducking now and then. */
static void scriptedPlayer(AnglerPlayer* player, unsigned tick)
{
   static const int spots[] = {0, 1, RIGHT_LEDGE_PX, 2, LEFT_LEDGE_PX, 1, 0, RIGHT_LEDGE_PX, 2, 1};
   unsigned segment;
   int spot;
   if (tick < 2 * TICKS_PER_SECOND)
   {
      placePlayer(player, LEFT_LEDGE_PX, STANDING_Y_PX, 0);
      return;
   }
   if (tick < 4 * TICKS_PER_SECOND)
   {
      placePlayer(player, poolMiddleX(1), SWIMMING_Y_PX, 0);
      return;
   }
   segment = (tick / (7 * TICKS_PER_SECOND)) % (sizeof(spots) / sizeof(spots[0]));
   spot = spots[segment];
   placePlayer(player, (spot < 3) ? stoneX((unsigned)spot) : spot, STANDING_Y_PX, (DeceptusU8)((tick / (3 * TICKS_PER_SECOND)) % 4 == 3));
}

static void checkDormantUntilWaterOrWake(void)
{
   AnglerSettings settings;
   AnglerPlayer player;
   Angler angler;
   unsigned tick;
   atriumSettings(&settings);
   anglerStart(&angler, &settings, 5);
   placePlayer(&player, stoneX(1), STANDING_Y_PX, 0);
   for (tick = 0; tick < 10 * TICKS_PER_SECOND; ++tick)
   {
      anglerTick(&angler, &settings, &player);
      CHECK(angler.state == ANGLER_DORMANT && angler.events == 0 && angler.bubble_count == 0 && angler.fade == 0);
   }
   anglerWake(&angler);
   anglerTick(&angler, &settings, &player);
   CHECK(angler.state == ANGLER_AMBUSH_TELL && angler.events == ANGLER_EVENT_FIGHT_STARTED);

   anglerStart(&angler, &settings, 5);
   anglerMarkBeaten(&angler);
   placePlayer(&player, poolMiddleX(2), SWIMMING_Y_PX, 0);
   anglerWake(&angler);
   for (tick = 0; tick < 10 * TICKS_PER_SECOND; ++tick)
   {
      anglerTick(&angler, &settings, &player);
      CHECK(angler.state == ANGLER_GONE && angler.events == 0);
   }
}

/* the lure is the only weak spot: body hits clank, and so does the lure outside its chances. nine
 * hits on it end the fight, with a furious run after every hit. */
static void checkNineLureHitsEndTheFight(void)
{
   AnglerSettings settings;
   AnglerPlayer player;
   Angler angler;
   unsigned tick, hits, phases, furious, started, over;
   AnglerStrike strike;
   atriumSettings(&settings);
   anglerStart(&angler, &settings, 77);
   hits = phases = furious = started = over = 0;
   for (tick = 0; (tick < 600 * TICKS_PER_SECOND) && (angler.state != ANGLER_BONES); ++tick)
   {
      scriptedPlayer(&player, tick);
      anglerTick(&angler, &settings, &player);
      started += (angler.events & ANGLER_EVENT_FIGHT_STARTED) != 0;
      over += (angler.events & ANGLER_EVENT_FIGHT_OVER) != 0;
      furious += (angler.state == ANGLER_FURIOUS_TELL) && (angler.state_ticks == 1);
      CHECK(anglerStrike(&angler, ANGLER_HITBOX_BODY) == ANGLER_STRIKE_CLANK);
      if (!anglerIsLureExposed(&angler))
      {
         CHECK(anglerStrike(&angler, ANGLER_HITBOX_LURE) == ANGLER_STRIKE_CLANK);
         continue;
      }
      CHECK((angler.state == ANGLER_HIGH_JUMP) || ((angler.state == ANGLER_BREACH) && angler.is_chance));
      strike = anglerStrike(&angler, ANGLER_HITBOX_LURE);
      CHECK(strike != ANGLER_STRIKE_CLANK);
      ++hits;
      phases += (strike == ANGLER_STRIKE_PHASE_ENDED);
      CHECK(!anglerIsLureExposed(&angler));
      CHECK(anglerStrike(&angler, ANGLER_HITBOX_LURE) == ANGLER_STRIKE_CLANK);
   }
   CHECK(angler.state == ANGLER_BONES);
   CHECK(hits == 9 && phases == 3 && started == 1 && over == 1);
   CHECK(anglerInjury(&angler) == ANGLER_FADE_ONE);
   CHECK(furious >= 8);
   printf("angler beaten after %u s\n", tick / TICKS_PER_SECOND);
}

#ifdef DECEPTUS_HAVE_LUA_REFERENCE
/* states in AnglerState order. */
static const char* const state_names[] = {
   "dormant",
   "ambush_tell",
   "ambush",
   "lurk",
   "tell",
   "leap",
   "somersault",
   "high_jump",
   "breach",
   "furious_tell",
   "furious_spit",
   "furious_hop",
   "dying",
   "bones"
};
static const DeceptusU8 state_values[] = {
   ANGLER_DORMANT,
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
};

#define RECORD_LIMIT 16
#define RING_SPREAD_PX 3
/* bubbles where the fish goes under: it crosses the surface a tick apart when the source's path
 * and the port's 1/16px grid lie on either side of it. */
#define WATER_ENTRY_Y_PX (SURFACE_PX + 10)

typedef struct ReferenceTick
{
   double bubble_x[RECORD_LIMIT];
   int bubble_count[RECORD_LIMIT];
   unsigned bubbles, ring_bubbles, water_entries, events, whirls;
   double whirl_x, whirl_hold_s, whirl_turns;
} ReferenceTick;

static DeceptusU16 reference_seed;
static ReferenceTick reference_tick;
static AnglerPlayer reference_player;
static int reference_hitboxes;

static int noop(lua_State* state)
{
   (void)state;
   return 0;
}

/* the source draws from math.random for the attacks the port decides (in the state's enter
 * function) and for what the port leaves to the caller (orbs, the whirl's ring); only the first
 * come from the port's generator, so both draw the same values. */
static int referenceRandom(lua_State* state)
{
   lua_Debug caller;
   if (lua_getstack(state, 1, &caller) && lua_getinfo(state, "n", &caller) && (caller.name != NULL) && (strcmp(caller.name, "enter") == 0))
   {
      reference_seed = (DeceptusU16)(reference_seed * 17U + 31U);
      lua_pushnumber(state, (reference_seed >> 8) / 256.0);
      return 1;
   }
   lua_pushnumber(state, 0.5);
   return 1;
}

static int recordBubbles(lua_State* state)
{
   if (lua_tonumber(state, 4) == RING_SPREAD_PX && lua_tonumber(state, 5) == 0.0)
   {
      ++reference_tick.ring_bubbles;
      return 0;
   }
   if (lua_tonumber(state, 2) == WATER_ENTRY_Y_PX)
   {
      ++reference_tick.water_entries;
      return 0;
   }
   CHECK(reference_tick.bubbles < RECORD_LIMIT);
   reference_tick.bubble_x[reference_tick.bubbles] = lua_tonumber(state, 1);
   reference_tick.bubble_count[reference_tick.bubbles] = (int)lua_tointeger(state, 3);
   ++reference_tick.bubbles;
   return 0;
}

static int recordWhirl(lua_State* state)
{
   ++reference_tick.whirls;
   reference_tick.whirl_x = lua_tonumber(state, 1);
   reference_tick.whirl_turns = lua_tonumber(state, 4);
   reference_tick.whirl_hold_s = lua_tonumber(state, 5);
   return 0;
}

static int recordEvent(lua_State* state)
{
   reference_tick.events |= (strcmp(lua_tostring(state, 2), "started") == 0) ? ANGLER_EVENT_FIGHT_STARTED : ANGLER_EVENT_FIGHT_OVER;
   return 0;
}

static int recordBite(lua_State* state)
{
   (void)state;
   reference_tick.events |= ANGLER_EVENT_BITE;
   return 0;
}

static int referenceIntersects(lua_State* state)
{
   double left, top, width, height;
   left = lua_tonumber(state, 1);
   top = lua_tonumber(state, 2);
   width = lua_tonumber(state, 3);
   height = lua_tonumber(state, 4);
   lua_pushboolean(
      state,
      (left < reference_player.right / 16.0) && (reference_player.left / 16.0 < left + width) && (top < reference_player.bottom / 16.0) &&
         (reference_player.top / 16.0 < top + height)
   );
   return 1;
}

static int referenceCrouching(lua_State* state)
{
   lua_pushboolean(state, reference_player.crouching);
   return 1;
}

static int referenceHitbox(lua_State* state)
{
   lua_pushinteger(state, reference_hitboxes++);
   return 1;
}

static int referenceLight(lua_State* state)
{
   lua_pushinteger(state, 1);
   return 1;
}

static void run(lua_State* reference, const char* code)
{
   if (luaL_dostring(reference, code) != LUA_OK)
   {
      fprintf(stderr, "%s\n", lua_tostring(reference, -1));
      exit(1);
   }
}

static lua_State* loadReference(void)
{
   static const char* const stubs[] = {
      "addSample",
      "addShapeCircle",
      "addSprite",
      "addWeapon",
      "boom",
      "die",
      "flash",
      "knockBackPlayer",
      "playSample",
      "setActive",
      "setDamage",
      "setHitboxEnabled",
      "setHitboxOffset",
      "setLightColor",
      "setLightEnabled",
      "setLightOffset",
      "setSpriteColor",
      "setSpriteOffset",
      "setSpriteOrigin",
      "setSpriteRotation",
      "setSpriteScale",
      "setTransform",
      "setZ",
      "spawnExtra",
      "splashWater",
      "updateProjectileAnimation",
      "updateProperties",
      "updateSpriteRect",
      "useWeaponHoming"
   };
   lua_State* reference;
   unsigned index;
   reference = luaL_newstate();
   CHECK(reference);
   luaL_openlibs(reference);
   for (index = 0; index < sizeof(stubs) / sizeof(stubs[0]); ++index)
   {
      lua_register(reference, stubs[index], noop);
   }
   lua_register(reference, "spawnBubbles", recordBubbles);
   lua_register(reference, "addBubbleWhirl", recordWhirl);
   lua_register(reference, "raiseEvent", recordEvent);
   lua_register(reference, "damage", recordBite);
   lua_register(reference, "intersectsWithPlayer", referenceIntersects);
   lua_register(reference, "isPlayerCrouching", referenceCrouching);
   lua_register(reference, "addHitbox", referenceHitbox);
   lua_register(reference, "addLight", referenceLight);
   lua_getglobal(reference, "math");
   lua_pushcfunction(reference, referenceRandom);
   lua_setfield(reference, -2, "random");
   lua_pop(reference, 1);
   run(reference, "package.path = '" DECEPTUS_SOURCE_ROOT "/?.lua;' .. package.path; WeaponType = {Gun = 1}");
   CHECK(luaL_dofile(reference, DECEPTUS_SOURCE_ROOT "/data/scripts/enemies/angler.lua") == LUA_OK);
   run(reference, "setStartPosition(96, 400); initialize(); writeProperty('pools', '" POOLS_TEXT "')");
   return reference;
}

static DeceptusU8 referenceState(lua_State* reference)
{
   const char* name;
   unsigned index;
   lua_getglobal(reference, "mState");
   name = lua_tostring(reference, -1);
   lua_pop(reference, 1);
   for (index = 0; index < sizeof(state_names) / sizeof(state_names[0]); ++index)
   {
      if (strcmp(name, state_names[index]) == 0)
      {
         return state_values[index];
      }
   }
   fprintf(stderr, "unknown state %s\n", name);
   exit(1);
}

static double referenceNumber(lua_State* reference, const char* expression)
{
   double value;
   char code[96];
   sprintf(code, "return %s", expression);
   run(reference, code);
   value = lua_tonumber(reference, -1);
   lua_pop(reference, 1);
   return value;
}

static void checkNear(double port, double source, double tolerance)
{
   if (port - source > tolerance || source - port > tolerance)
   {
      fprintf(stderr, "port %f, source %f\n", port, source);
   }
   CHECK(port - source <= tolerance && source - port <= tolerance);
}

/* the port's bubble requests of this tick, besides the whirl's ring, match the source's. */
static void checkBubbles(const Angler* angler, unsigned* ring_bubbles, unsigned* water_entries)
{
   unsigned index, compared;
   compared = 0;
   for (index = 0; index < angler->bubble_count; ++index)
   {
      if (angler->bubbles[index].on_ring)
      {
         ++*ring_bubbles;
         continue;
      }
      if (angler->bubbles[index].y == DECEPTUS_FIXED(WATER_ENTRY_Y_PX))
      {
         ++*water_entries;
         continue;
      }
      CHECK(compared < reference_tick.bubbles);
      checkNear(angler->bubbles[index].x / 16.0, reference_tick.bubble_x[compared], 0.1);
      CHECK(angler->bubbles[index].count == reference_tick.bubble_count[compared]);
      ++compared;
   }
   CHECK(compared == reference_tick.bubbles);
}

/* both play the same fight against the scripted player, who strikes the lure whenever the port has
 * shown it open for a few ticks, and the body now and then. states, their ticks, attacks, hits,
 * bites, events and bubbles agree exactly; the fish's centre and visibility within the 1/16px grid
 * and the 1/ANGLER_FADE_ONE steps. */
static void checkAgainstOriginalLua(void)
{
   AnglerSettings settings;
   AnglerPlayer player;
   Angler angler;
   lua_State* reference;
   unsigned tick, exposed_ticks, hits, ring_bubbles, water_entries, attacks_seen, bites;
   char code[64];
   atriumSettings(&settings);
   reference = loadReference();
   reference_seed = 4321;
   anglerStart(&angler, &settings, 4321);
   exposed_ticks = hits = ring_bubbles = water_entries = attacks_seen = bites = 0;
   reference_tick.ring_bubbles = reference_tick.water_entries = 0;
   for (tick = 0; (tick < 900 * TICKS_PER_SECOND) && (angler.state != ANGLER_BONES); ++tick)
   {
      scriptedPlayer(&player, tick);
      reference_player = player;
      memset(reference_tick.bubble_x, 0, sizeof(reference_tick.bubble_x));
      reference_tick.bubbles = reference_tick.events = reference_tick.whirls = 0;
      sprintf(code, "playerMovedTo(%d, %d)", player.x / 16, player.y / 16);
      run(reference, code);
      anglerTick(&angler, &settings, &player);
      lua_getglobal(reference, "update");
      lua_pushnumber(reference, 1.0 / TICKS_PER_SECOND + 1e-10);
      CHECK(lua_pcall(reference, 1, 0, 0) == LUA_OK);

      CHECK(angler.state == referenceState(reference));
      attacks_seen |= 1U << angler.state;
      /* lurking and warning, the source moves its centre through the back of the pool: a picture
       * the port leaves to the caller. */
      if ((angler.state != ANGLER_LURK) && (angler.state != ANGLER_TELL))
      {
         checkNear(angler.x / 16.0, referenceNumber(reference, "mHead:getX()"), 0.25);
         checkNear(angler.y / 16.0, referenceNumber(reference, "mHead:getY()"), 0.25);
      }
      checkNear((double)angler.fade / ANGLER_FADE_ONE, referenceNumber(reference, "mFade"), 0.01);
      CHECK(angler.events == reference_tick.events);
      bites += (angler.events & ANGLER_EVENT_BITE) != 0;
      CHECK(angler.has_whirl == reference_tick.whirls);
      if (angler.has_whirl)
      {
         checkNear(angler.whirl.x / 16.0, reference_tick.whirl_x, 0.01);
         CHECK((angler.whirl.turn > 0) == (reference_tick.whirl_turns > 0));
         checkNear(angler.whirl.hold_ms / 1000.0, reference_tick.whirl_hold_s, 0.001);
      }
      checkBubbles(&angler, &ring_bubbles, &water_entries);
      CHECK(water_entries + 1 >= reference_tick.water_entries && reference_tick.water_entries + 1 >= water_entries);

      if ((tick % 97) == 0)
      {
         CHECK(anglerStrike(&angler, ANGLER_HITBOX_BODY) == ANGLER_STRIKE_CLANK);
         run(reference, "hit(1, mBodyHitbox)");
      }
      exposed_ticks = anglerIsLureExposed(&angler) ? exposed_ticks + 1 : 0;
      if (exposed_ticks >= 3)
      {
         CHECK(anglerStrike(&angler, ANGLER_HITBOX_LURE) != ANGLER_STRIKE_CLANK);
         run(reference, "hit(1, mLureHitbox)");
         ++hits;
      }
      CHECK(angler.phase == (unsigned)referenceNumber(reference, "mPhase"));
      CHECK(angler.phase_hits == (unsigned)referenceNumber(reference, "mPhaseHits"));
   }
   CHECK(angler.state == ANGLER_BONES && hits == 9 && bites > 0);
   /* every attack and the rage, from stones and from ledges. */
   CHECK(
      (attacks_seen & ((1U << ANGLER_LEAP) | (1U << ANGLER_HIGH_JUMP) | (1U << ANGLER_BREACH) | (1U << ANGLER_SOMERSAULT) |
                       (1U << ANGLER_FURIOUS_HOP) | (1U << ANGLER_FURIOUS_SPIT))) ==
      ((1U << ANGLER_LEAP) | (1U << ANGLER_HIGH_JUMP) | (1U << ANGLER_BREACH) | (1U << ANGLER_SOMERSAULT) | (1U << ANGLER_FURIOUS_HOP) |
       (1U << ANGLER_FURIOUS_SPIT))
   );
   /* the whirl's ring takes a bubble whenever its shrinking interval runs out; a tick either way at
    * each bubble may add or drop one. */
   CHECK(ring_bubbles + 4 >= reference_tick.ring_bubbles && reference_tick.ring_bubbles + 4 >= ring_bubbles);
   lua_close(reference);
   printf(
      "angler fight agrees with original Lua: %u s, %u bites, %u ring bubbles (source %u)\n",
      tick / TICKS_PER_SECOND,
      bites,
      ring_bubbles,
      reference_tick.ring_bubbles
   );
}
#endif

int main(void)
{
   checkDormantUntilWaterOrWake();
   checkNineLureHitsEndTheFight();
#ifdef DECEPTUS_HAVE_LUA_REFERENCE
   checkAgainstOriginalLua();
#endif
   puts("angler tests passed");
   return 0;
}
