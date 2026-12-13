/* original counterpart: src/game/mechanisms/spikeblock.cpp. */
/* private mechanism implementation; compiled through ../mechanisms.c. */

static void spikeBlockConfigure(DeceptusMechanismState* state)
{
   state->frame = state->enabled ? 32 : 0;
}

static void spikeBlockContact(DeceptusMechanismSet* set, DeceptusU16 index)
{
   if (!set->timings || (set->states[index].frame >= 29 && set->states[index].frame <= 35))
   {
      damageRectContact(set, index);
   }
}

static void growArea(DeceptusRect* area, const DeceptusRect* bounds)
{
   DeceptusI16 right, bottom;
   if (area->width == 0)
   {
      *area = *bounds;
      return;
   }
   right = (DeceptusI16)((area->x + area->width > bounds->x + bounds->width) ? area->x + area->width : bounds->x + bounds->width);
   bottom = (DeceptusI16)((area->y + area->height > bounds->y + bounds->height) ? area->y + area->height : bounds->y + bounds->height);
   area->x = (area->x < bounds->x) ? area->x : bounds->x;
   area->y = (area->y < bounds->y) ? area->y : bounds->y;
   area->width = (DeceptusI16)(right - area->x);
   area->height = (DeceptusI16)(bottom - area->y);
}

/* the area every spike block lies in; an interval timer keeps them all busy. otherwise the next tick
   finds out whether they rest. */
static void spikeBlocksSurvey(DeceptusMechanismSet* set)
{
   DeceptusU16 index;
   memset(&set->spike_block_area, 0, sizeof(set->spike_block_area));
   set->spike_block_rest = MECHANISM_SPIKES_MOVING;
   for (index = 0; index < set->count; ++index)
   {
      if (set->definitions[index].kind == DECEPTUS_MECH_SPIKES)
      {
         growArea(&set->spike_block_area, &set->definitions[index].bounds);
         if (set->timings && (set->timings[index].flags & DECEPTUS_TIMED_INTERVAL))
         {
            set->spike_block_rest = MECHANISM_SPIKES_TIMED;
         }
      }
   }
}

/* a spike block rests when its animation has reached its target with nothing queued: then only a
   touch of the player gives it work. */
static DeceptusU8 spikeBlockResting(const DeceptusMechanismState* state)
{
   return (state->frame == state->target_frame) && (state->pending_count == 0);
}
