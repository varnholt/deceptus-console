/* original counterpart: src/game/mechanisms/destructibleblockingrect.cpp. */
/* private mechanism implementation; compiled through ../mechanisms.c. */
#include "deceptus/tickrate.h"

#define DESTRUCTION_FRAMES_PER_SECOND 40
/* a hit blocks the next one for 300 ms. */
#define HIT_IDLE_TICKS DECEPTUS_TICKS_MS(300)

static void destructibleBlockingRectConfigure(const DeceptusMechanismDef* definition, DeceptusMechanismState* state)
{
   state->cooldown = definition->value;
   state->active = state->enabled;
}

static void destructibleBlockingRectTick(DeceptusMechanismState* state)
{
   if (state->idle_ticks)
   {
      --state->idle_ticks;
   }
   if (!state->triggered || state->frame >= 49)
   {
      return;
   }
   /* the source advances destruction at 40fps and retains its final frame; fraction counts frames
    * times the tick rate. */
   state->fraction += DESTRUCTION_FRAMES_PER_SECOND;
   if (state->fraction >= DECEPTUS_TICK_HZ)
   {
      state->fraction -= DECEPTUS_TICK_HZ;
      ++state->frame;
   }
}

DeceptusU8 deceptusMechanismHit(DeceptusMechanismSet* set, DeceptusU16 source_id, DeceptusU16 damage)
{
   DeceptusI16 index;
   DeceptusMechanismState* state;
   index = deceptusMechanismFind(set, source_id);
   if ((index < 0) || (damage == 0) || (set->definitions[index].kind != DECEPTUS_MECH_DESTRUCTIBLE))
   {
      return 0;
   }
   state = &set->states[index];
   if (!state->enabled || state->triggered)
   {
      return 0;
   }
   state->idle_ticks = HIT_IDLE_TICKS;
   if (damage >= state->cooldown)
   {
      state->cooldown = 0;
      state->enabled = 0;
      state->active = 0;
      state->triggered = 1;
      state->frame = 0;
      state->fraction = 0;
   }
   else
   {
      state->cooldown -= damage;
   }
   return 1;
}
