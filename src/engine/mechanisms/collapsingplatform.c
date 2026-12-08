/* original counterpart: src/game/mechanisms/collapsingplatform.cpp. */
/* private mechanism implementation; compiled through ../mechanisms.c. */
#include "deceptus/tickrate.h"

/* the collapse plays at 30 frames per second and holds its last frame; the tick that first shows it. */
#define COLLAPSE_LAST_FRAME 38
#define COLLAPSE_FRAMES_PER_SECOND 30
#define COLLAPSE_LAST_FRAME_TICK \
   ((COLLAPSE_LAST_FRAME * (long)DECEPTUS_TICK_HZ + COLLAPSE_FRAMES_PER_SECOND - 1) / COLLAPSE_FRAMES_PER_SECOND)

static void collapseTick(DeceptusMechanismSet* set, DeceptusU16 index, const DeceptusRect* player)
{
   DeceptusMechanismState* state;
   const DeceptusMechanismDef* definition;
   const DeceptusMechanismTiming* timing;
   DeceptusU8 standing;
   state = &set->states[index];
   definition = &set->definitions[index];
   timing = &set->timings[index];
   standing = player->y + player->height == definition->bounds.y && player->x < definition->bounds.x + definition->bounds.width &&
              player->x + player->width > definition->bounds.x;
   if (!state->phase)
   {
      if (standing)
      {
         state->triggered = 1;
      }
      if (standing || ((timing->flags & DECEPTUS_COLLAPSE_ONCE_TOUCHED) && state->triggered))
      {
         if (++state->timer > timing->collapse_ticks)
         {
            state->phase = 1;
            state->active = 0;
            state->timer = 0;
            state->triggered = 0;
            emit(set, definition->source_id, DECEPTUS_MECH_COLLAPSED, 1);
         }
      }
      else
      {
         state->timer = 0;
      }
   }
   else if (state->phase == 1)
   {
      if (state->timer < 65535)
      {
         ++state->timer;
      }
      state->frame = state->timer < COLLAPSE_LAST_FRAME_TICK ? (DeceptusU8)DECEPTUS_CLOCK_FRAME(state->timer, COLLAPSE_FRAMES_PER_SECOND, 1)
                                                             : COLLAPSE_LAST_FRAME;
      if (state->timer > timing->respawn_ticks && !overlaps(player, &definition->bounds))
      {
         state->phase = 2;
         state->timer = 0;
         state->frame = 0;
      }
   }
   else if (++state->timer > timing->fade_ticks)
   {
      state->phase = 0;
      state->timer = 0;
      state->active = state->enabled;
      emit(set, definition->source_id, DECEPTUS_MECH_RESTORED, 1);
   }
}

static DeceptusU8 collapsingPlatformSolid(const DeceptusMechanismSet* set, DeceptusU16 index, const DeceptusRect* bounds)
{
   return set->states[index].active && set->states[index].enabled && overlaps(bounds, &set->definitions[index].bounds);
}
