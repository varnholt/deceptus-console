/* original counterpart: src/game/mechanisms/door.cpp, animated version 2. */
/* private mechanism implementation; compiled through ../mechanisms.c. */
#include "deceptus/tickrate.h"

/* the door ignores a second switch for a second after the first. */
#define DOOR_COOLDOWN_TICKS DECEPTUS_TICKS_MS(1000)
/* the source has 57 authored frames of 20 ms each, played at 50 frames per second; the door shows
 * its end frame after 1150 ms. */
#define DOOR_FRAMES_PER_SECOND 50
#define DOOR_ANIMATION_TICKS DECEPTUS_TICKS_MS(1150)

static void doorConfigure(DeceptusMechanismState* state)
{
   state->active = !state->enabled;
   state->visible = state->active;
   state->frame = state->enabled ? 56 : 0;
}

static void doorEnable(DeceptusMechanismState* state, DeceptusU8 enabled)
{
   state->enabled = enabled;
   state->phase = enabled ? 1 : 2;
   state->frame = enabled ? 0 : 57;
   state->fraction = 0;
   state->timer = 0;
   state->cooldown = DOOR_COOLDOWN_TICKS;
   state->visible = 1;
}

static void doorTick(DeceptusMechanismState* state)
{
   if (state->cooldown)
   {
      --state->cooldown;
   }
   if (!state->phase)
   {
      return;
   }
   ++state->timer;
   if (state->timer >= DOOR_ANIMATION_TICKS)
   {
      state->phase = 0;
      state->active = !state->enabled;
      state->visible = state->active;
      state->frame = state->enabled ? 56 : 0;
      return;
   }
   /* fraction counts frames times the tick rate: one frame per DECEPTUS_TICK_HZ. */
   state->fraction += DOOR_FRAMES_PER_SECOND;
   if (state->fraction >= DECEPTUS_TICK_HZ)
   {
      state->fraction -= DECEPTUS_TICK_HZ;
      ++state->frame;
   }
}
