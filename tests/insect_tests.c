#include <stdio.h>
#include <stdlib.h>
#include "deceptus/insect.h"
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

#define REGION_X 480
#define REGION_Y 96
#define HALF_FRAME (INSECT_FRAME_SIZE / 2)
/* tools/enemies.py at 60 Hz for the source speed of 12px/s: 12 * 16 * 256 / 60, and per axis on a
 * diagonal. */
#define TEST_AXIS_SPEED 819
#define TEST_DIAGONAL_SPEED 579
/* one tick of walking plus the 1/16px grid. */
#define POSITION_TOLERANCE 0.3
#define MS_TO_TIME(ms) ((DeceptusU16)((ms) * 60L * INSECT_TIME_ONE / 1000L))

static void regionSettings(InsectSettings* settings, int width, int height)
{
   int padding_x, padding_y;
   padding_x = (width / 2 < HALF_FRAME) ? width / 2 : HALF_FRAME;
   padding_y = (height / 2 < HALF_FRAME) ? height / 2 : HALF_FRAME;
   settings->left = DECEPTUS_FIXED(REGION_X + padding_x);
   settings->right = DECEPTUS_FIXED(REGION_X + width - padding_x);
   settings->top = DECEPTUS_FIXED(REGION_Y + padding_y);
   settings->bottom = DECEPTUS_FIXED(REGION_Y + height - padding_y);
   settings->axis_speed = TEST_AXIS_SPEED;
   settings->diagonal_speed = TEST_DIAGONAL_SPEED;
   settings->walk_minimum = MS_TO_TIME(1000);
   settings->walk_maximum = MS_TO_TIME(2000);
   settings->rest_minimum = MS_TO_TIME(3000);
   settings->rest_maximum = MS_TO_TIME(4000);
}

static void checkStaysInside(void)
{
   InsectSettings settings;
   Insect insect;
   unsigned tick, seen;
   regionSettings(&settings, 48, 40);
   insectStart(&insect, &settings, 7);
   seen = 0;
   for (tick = 0; tick < 60 * 600; ++tick)
   {
      insectTick(&insect, &settings);
      CHECK(insect.x >= settings.left && insect.x <= settings.right);
      CHECK(insect.y >= settings.top && insect.y <= settings.bottom);
      CHECK(insect.direction < INSECT_DIRECTION_COUNT);
      CHECK(insectFrame(&insect) < (insect.resting ? 9 : 4));
      seen |= 1U << insect.direction;
   }
   CHECK(seen == 255);
}

static void checkTinyRectangleOnlyRests(void)
{
   InsectSettings settings;
   Insect insect;
   unsigned tick;
   regionSettings(&settings, 20, 16);
   insectStart(&insect, &settings, 3);
   CHECK(insect.x == DECEPTUS_FIXED(REGION_X + 10) && insect.y == DECEPTUS_FIXED(REGION_Y + 8));
   for (tick = 0; tick < 60 * 30; ++tick)
   {
      insectTick(&insect, &settings);
      CHECK(insect.resting && insect.direction == 0);
      CHECK(insect.x == DECEPTUS_FIXED(REGION_X + 10) && insect.y == DECEPTUS_FIXED(REGION_Y + 8));
   }
}

static void checkNarrowRectangleWalksOneAxis(void)
{
   InsectSettings settings;
   Insect insect;
   unsigned tick, walked;
   regionSettings(&settings, 96, 20);
   insectStart(&insect, &settings, 11);
   walked = 0;
   for (tick = 0; tick < 60 * 120; ++tick)
   {
      insectTick(&insect, &settings);
      CHECK(insect.y == DECEPTUS_FIXED(REGION_Y + 10));
      if (!insect.resting)
      {
         CHECK(insect.direction == 2 || insect.direction == 3);
         ++walked;
      }
   }
   CHECK(walked > 0);
}

#ifdef DECEPTUS_HAVE_LUA_REFERENCE
static DeceptusU16 reference_seed;
static double reference_x, reference_y;
static unsigned reference_column, reference_row;

static int noop(lua_State* state)
{
   (void)state;
   return 0;
}

/* the reference draws from the port's generator: math.random() as a fraction of 256, math.random(n)
 * as 1..n. */
static int referenceRandom(lua_State* state)
{
   unsigned value;
   reference_seed = (DeceptusU16)(reference_seed * 17U + 31U);
   value = reference_seed >> 8;
   if (lua_gettop(state) == 0)
   {
      lua_pushnumber(state, value / 256.0);
   }
   else
   {
      lua_pushinteger(state, (lua_Integer)(value % (unsigned)lua_tointeger(state, 1) + 1));
   }
   return 1;
}

static int recordTransform(lua_State* state)
{
   reference_x = lua_tonumber(state, 1);
   reference_y = lua_tonumber(state, 2);
   return 0;
}

static int recordSprite(lua_State* state)
{
   reference_column = (unsigned)lua_tointeger(state, 2) / INSECT_FRAME_SIZE;
   reference_row = (unsigned)lua_tointeger(state, 3) / INSECT_FRAME_SIZE;
   return 0;
}

static unsigned luaResting(lua_State* reference)
{
   unsigned resting;
   lua_getglobal(reference, "mResting");
   resting = (unsigned)lua_toboolean(reference, -1);
   lua_pop(reference, 1);
   return resting;
}

/* the next frame of the same phase: walking frames 0..3 and resting frames 4..8 repeat. */
static unsigned nextFrame(unsigned frame)
{
   if (frame == 3)
   {
      return 0;
   }
   return (frame == 8) ? 4 : frame + 1;
}

/* positions keep the engine's 1/16px grid, so a walk that ends at the rectangle's edge can end a
 * fraction of a tick away from the source's. the comparison holds the phases in step: the same
 * order and directions, starts at most a tick apart, positions within POSITION_TOLERANCE and frames
 * at most one step apart while both are in the same phase. */
static void checkAgainstOriginalLua(void)
{
   static const char* const stubs[] = {"addShapeCircle", "setSpriteOrigin", "updateProperties", "setDamage"};
   InsectSettings settings;
   Insect insect;
   lua_State* reference;
   unsigned index, tick, seen, phase, reference_phase, resting, reference_resting, frame, phase_direction[2];
   unsigned phase_tick[2], drift, worst_drift;
   double difference;
   reference = luaL_newstate();
   CHECK(reference);
   luaL_openlibs(reference);
   for (index = 0; index < sizeof(stubs) / sizeof(stubs[0]); ++index)
   {
      lua_register(reference, stubs[index], noop);
   }
   lua_register(reference, "setTransform", recordTransform);
   lua_register(reference, "updateSpriteRect", recordSprite);
   lua_getglobal(reference, "math");
   lua_pushcfunction(reference, referenceRandom);
   lua_setfield(reference, -2, "random");
   lua_pop(reference, 1);
   CHECK(luaL_dofile(reference, DECEPTUS_SOURCE_ROOT "/data/scripts/enemies/insect.lua") == LUA_OK);
   CHECK(luaL_dostring(reference, "initialize(); movedTo(480, 96)") == LUA_OK);
   regionSettings(&settings, 96, 96);
   reference_seed = 1234;
   insectStart(&insect, &settings, 1234);
   seen = 0;
   phase = reference_phase = 0;
   resting = reference_resting = 0;
   worst_drift = 0;
   phase_tick[0] = phase_tick[1] = 0;
   phase_direction[0] = phase_direction[1] = 0;
   for (tick = 1; tick <= 60 * 300; ++tick)
   {
      insectTick(&insect, &settings);
      lua_getglobal(reference, "update");
      lua_pushnumber(reference, 1.0 / 60.0 + 1e-10);
      CHECK(lua_pcall(reference, 1, 0, 0) == LUA_OK);
      if (insect.resting != resting)
      {
         resting = insect.resting;
         ++phase;
         phase_tick[0] = tick;
         phase_direction[0] = insect.direction;
      }
      if (luaResting(reference) != reference_resting)
      {
         reference_resting = luaResting(reference);
         ++reference_phase;
         phase_tick[1] = tick;
         phase_direction[1] = reference_row;
      }
      if (phase != reference_phase)
      {
         CHECK(phase == reference_phase + 1 || reference_phase == phase + 1);
         continue;
      }
      CHECK(phase_direction[0] == phase_direction[1]);
      drift = (phase_tick[0] > phase_tick[1]) ? phase_tick[0] - phase_tick[1] : phase_tick[1] - phase_tick[0];
      worst_drift = (drift > worst_drift) ? drift : worst_drift;
      CHECK(insect.direction == reference_row);
      frame = insectFrame(&insect);
      CHECK(frame == reference_column || nextFrame(frame) == reference_column || nextFrame(reference_column) == frame);
      difference = insect.x / 16.0 - reference_x;
      CHECK(difference > -POSITION_TOLERANCE && difference < POSITION_TOLERANCE);
      difference = insect.y / 16.0 - reference_y;
      CHECK(difference > -POSITION_TOLERANCE && difference < POSITION_TOLERANCE);
      seen |= 1U << insect.direction;
   }
   CHECK(phase > 100);
   CHECK(seen == 255);
   CHECK(worst_drift <= 1);
   lua_close(reference);
   printf("insect phases agree with original Lua: %u phases, at most %u tick apart\n", phase, worst_drift);
}
#endif

int main(void)
{
   checkStaysInside();
   checkTinyRectangleOnlyRests();
   checkNarrowRectangleWalksOneAxis();
#ifdef DECEPTUS_HAVE_LUA_REFERENCE
   checkAgainstOriginalLua();
#endif
   puts("insect tests passed");
   return 0;
}
