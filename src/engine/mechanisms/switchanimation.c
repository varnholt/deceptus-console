/* shared onoffblock/spikeblock animation, retaining their original frame rules. */
/* private mechanism implementation; compiled through ../mechanisms.c. */
#include "deceptus/tickrate.h"

#define SWITCH_FRAMES_PER_SECOND 40

static void animateSwitch(DeceptusMechanismSet* set, DeceptusU16 index)
{
   DeceptusMechanismState* state;
   DeceptusU8 end, enabled;
   state = &set->states[index];
   end = set->definitions[index].kind == DECEPTUS_MECH_SPIKES ? 39 : 31;
   if (state->frame != state->target_frame)
   {
      /* 40 frames per second; fraction counts frames times the tick rate. below 40 ticks per second a
         tick takes more than one frame, as the source steps by the time passed; like the source at its
         own frame rate, the animation stops on its target frame. */
      state->fraction += SWITCH_FRAMES_PER_SECOND;
      while (state->fraction >= DECEPTUS_TICK_HZ)
      {
         state->fraction -= DECEPTUS_TICK_HZ;
         ++state->frame;
         if (state->frame >= end)
         {
            state->frame = 0;
            state->target_frame = 0;
         }
         if (state->frame == state->target_frame)
         {
            break;
         }
      }
   }
   else if (state->pending_count)
   {
      enabled = state->pending & 1;
      state->pending >>= 1;
      --state->pending_count;
      if (set->definitions[index].kind == DECEPTUS_MECH_BLOCK && (set->definitions[index].flags & DECEPTUS_MECH_INVERTED))
      {
         enabled = !enabled;
      }
      state->active = enabled;
      state->target_frame = enabled ? (end == 39 ? 32 : 14) : end;
      state->fraction = 0;
   }
}
