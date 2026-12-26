/* original counterpart: src/game/mechanisms/gamemechanism.cpp. */
/* private mechanism implementation; compiled through ../mechanisms.c. */
#include "mechanisminternal.h"

static DeceptusU8 overlaps(const DeceptusRect* first, const DeceptusRect* second)
{
   return first->x < second->x + second->width && first->x + first->width > second->x && first->y < second->y + second->height &&
          first->y + first->height > second->y;
}

static void emit(DeceptusMechanismSet* set, DeceptusU16 source_id, DeceptusU8 kind, DeceptusU16 value)
{
   DeceptusMechanismEvent* event;
   if (set->event_count == DECEPTUS_MECHANISM_EVENT_CAPACITY)
   {
      set->overflow = 1;
      return;
   }
   event = &set->events[set->event_count++];
   event->source_id = source_id;
   event->kind = kind;
   event->value = value;
}

#include "blockingrect.c"
#include "checkpoint.c"
#include "collapsingplatform.c"
#include "damagerect.c"
#include "destructibleblockingrect.c"
#include "door.c"
#include "lever.c"
#include "onoffblock.c"
#include "sensorrect.c"
#include "spikeblock.c"
#include "switchanimation.c"
#include "wind.c"

/* the kinds deceptusMechanismsTick has work for whatever their timings: a tick of their own, or a
   reaction to the player. */
#define TICKING_KINDS                                                                                                                   \
   (MECHANISM_KIND_BIT(DECEPTUS_MECH_DOOR) | MECHANISM_KIND_BIT(DECEPTUS_MECH_DESTRUCTIBLE) | MECHANISM_KIND_BIT(DECEPTUS_MECH_LEVER) | \
    MECHANISM_KIND_BIT(DECEPTUS_MECH_CHECKPOINT) | MECHANISM_KIND_BIT(DECEPTUS_MECH_SENSOR) | MECHANISM_KIND_BIT(DECEPTUS_MECH_WIND) |  \
    MECHANISM_KIND_BIT(DECEPTUS_MECH_DAMAGE) | MECHANISM_KIND_BIT(DECEPTUS_MECH_SPIKES))

/* a kind's bit for a kind known only at run time: the 65816 compiler has no 32-bit shift by a variable
   amount, and both callers run once per room. */
static DeceptusU32 kindBit(DeceptusU8 kind)
{
   DeceptusU32 bit = 1;
   while (kind != 0)
   {
      bit <<= 1;
      --kind;
   }
   return bit;
}

/* lists the mechanisms deceptusMechanismsTick visits. the others would only record whether the
   player overlaps them, which only checkpoints and sensors read. a switch whose only work is its
   animation is marked, so the tick can pass it while it is settled; a moving one takes the full
   visit, whose overlap record nothing reads. each run of consecutive spike blocks is one entry at
   its first index, so resting ones away from the player cost one test together. kinds and timings
   stay fixed until the next init or configure, which list again. */
static void listTickMechanisms(DeceptusMechanismSet* set)
{
   DeceptusU8 index, kind, timed;
   set->tick_count = 0;
   for (index = 0; index < set->count; ++index)
   {
      kind = set->definitions[index].kind;
      timed = (set->timings != 0) ? (DeceptusU8)(set->timings[index].flags & (DECEPTUS_TIMED_ANIMATION | DECEPTUS_TIMED_INTERVAL)) : 0;
      if (kind == DECEPTUS_MECH_SPIKES)
      {
         if ((index == 0) || (set->definitions[index - 1].kind != DECEPTUS_MECH_SPIKES))
         {
            set->tick_entries[set->tick_count++] = (DeceptusU8)(index | MECHANISM_TICK_SPIKE_BLOCKS);
         }
      }
      else if (((TICKING_KINDS & kindBit(kind)) != 0) || ((set->timings != 0) && (kind == DECEPTUS_MECH_COLLAPSING)))
      {
         set->tick_entries[set->tick_count++] = index;
      }
      else if (timed != 0)
      {
         set->tick_entries[set->tick_count++] =
            (DeceptusU8)((timed == DECEPTUS_TIMED_ANIMATION) ? (index | MECHANISM_TICK_SWITCH_ONLY) : index);
      }
   }
   spikeBlocksSurvey(set);
}

/* lists the mechanisms behind the player that can show a sprite (mechanismparts.c draws them): a
   block without an animation is part of the background, and sensors, damage areas, flags, wind,
   cannon bodies, ropes and colliders show none. timings stay fixed until the next configure. */
static void listBackMechanisms(DeceptusMechanismSet* set)
{
   const DeceptusMechanismDef* definition;
   DeceptusU8 index, drawn;
   set->back_count = 0;
   definition = set->definitions;
   for (index = 0; index < set->count; ++index, ++definition)
   {
      if (definition->flags & (MECHANISM_IN_FRONT | MECHANISM_IN_SCENERY))
      {
         continue;
      }
      switch (definition->kind)
      {
         case DECEPTUS_MECH_BLOCK:
            /* if, not &&: 816-tcc mis-stores some && results (docs/SNES.md). */
            drawn = 0;
            if ((set->timings != 0) && (set->timings[index].flags & DECEPTUS_TIMED_ANIMATION))
            {
               drawn = 1;
            }
            break;
         case DECEPTUS_MECH_LEVER:
         case DECEPTUS_MECH_SPIKES:
         case DECEPTUS_MECH_COLLAPSING:
         case DECEPTUS_MECH_DOOR:
         case DECEPTUS_MECH_DESTRUCTIBLE:
         case DECEPTUS_MECH_MOVEABLE_BOX:
         case DECEPTUS_MECH_CHECKPOINT:
         case MECHANISM_CRUSHER:
         case MECHANISM_FLOOR_SPIKES:
         case MECHANISM_SPIKE_BALL:
         case MECHANISM_EXTRA:
            drawn = 1;
            break;
         default:
            drawn = 0;
            break;
      }
      if (drawn)
      {
         set->back_indices[set->back_count++] = index;
      }
   }
}

DeceptusI16 deceptusMechanismFind(const DeceptusMechanismSet* set, DeceptusU16 source_id)
{
   DeceptusU16 index;
   for (index = 0; index < set->count; ++index)
   {
      if (set->definitions[index].source_id == source_id)
      {
         return (DeceptusI16)index;
      }
   }
   return -1;
}

DeceptusU8 deceptusMechanismsInit(
   DeceptusMechanismSet* set,
   const DeceptusMechanismDef* definitions,
   DeceptusU16 count,
   const DeceptusU16* targets,
   DeceptusU16 target_count
)
{
   DeceptusU16 index, previous, target;
   memset(set, 0, sizeof(*set));
   if (count > DECEPTUS_MECHANISM_CAPACITY || (count && !definitions) || (target_count && !targets))
   {
      return 0;
   }
   for (index = 0; index < count; ++index)
   {
      if (definitions[index].flags & MECHANISM_IN_FRONT)
      {
         set->front_indices[set->front_count++] = (DeceptusU8)index;
      }
      if (definitions[index].kind >= MECHANISM_KIND_LIMIT)
      {
         return 0;
      }
      if (definitions[index].target_first > target_count ||
          definitions[index].target_count > target_count - definitions[index].target_first)
      {
         return 0;
      }
      for (previous = 0; previous < index; ++previous)
      {
         if (definitions[index].source_id == definitions[previous].source_id)
         {
            return 0;
         }
      }
   }
   for (target = 0; target < target_count; ++target)
   {
      for (index = 0; index < count; ++index)
      {
         if (definitions[index].source_id == targets[target])
         {
            break;
         }
      }
      if (index == count)
      {
         return 0;
      }
   }
   set->definitions = definitions;
   set->targets = targets;
   set->target_count = target_count;
   set->count = (DeceptusU8)count;
   for (index = 0; index < count; ++index)
   {
      switch (definitions[index].kind)
      {
         case DECEPTUS_MECH_BLOCK:
         case DECEPTUS_MECH_COLLAPSING:
         case DECEPTUS_MECH_DOOR:
         case DECEPTUS_MECH_DESTRUCTIBLE:
         case DECEPTUS_MECH_CANNON_BODY:
         case DECEPTUS_MECH_BOX_COLLIDER:
         case DECEPTUS_MECH_MOVEABLE_BOX:
            bindSolidMechanism(set, index);
            break;
         default:
            break;
      }
      set->kinds |= kindBit(definitions[index].kind);
      set->states[index].enabled = definitions[index].enabled != 0;
      set->states[index].visible = 1;
      set->states[index].active = set->states[index].enabled;
      set->states[index].handle_available = !(definitions[index].flags & DECEPTUS_MECH_MISSING_HANDLE);
      if (definitions[index].kind == DECEPTUS_MECH_DOOR)
      {
         doorConfigure(&set->states[index]);
      }
      else if (definitions[index].kind == DECEPTUS_MECH_DESTRUCTIBLE)
      {
         destructibleBlockingRectConfigure(&definitions[index], &set->states[index]);
      }
      else if (definitions[index].kind == DECEPTUS_MECH_CANNON_BODY)
      {
         set->states[index].visible = 0;
      }
   }
   listTickMechanisms(set);
   listBackMechanisms(set);
   return 1;
}

void deceptusMechanismsConfigure(DeceptusMechanismSet* set, const DeceptusMechanismTiming* timings)
{
   DeceptusU16 index;
   DeceptusMechanismState* state;
   set->timings = timings;
   for (index = 0; index < set->count; ++index)
   {
      state = &set->states[index];
      if (set->definitions[index].kind == DECEPTUS_MECH_SPIKES)
      {
         spikeBlockConfigure(state);
      }
      else if (set->definitions[index].kind == DECEPTUS_MECH_BLOCK)
      {
         onOffBlockConfigure(&set->definitions[index], state);
      }
      else if (set->definitions[index].kind == DECEPTUS_MECH_LEVER)
      {
         leverConfigure(state);
      }
      state->target_frame = state->frame;
   }
   listTickMechanisms(set);
   listBackMechanisms(set);
}

DeceptusU8 deceptusMechanismEnable(DeceptusMechanismSet* set, DeceptusU16 source_id, DeceptusU8 enabled)
{
   DeceptusI16 index;
   index = deceptusMechanismFind(set, source_id);
   if (index < 0)
   {
      return 0;
   }
   enabled = enabled != 0;
   if (set->states[index].enabled != enabled)
   {
      if (set->definitions[index].kind == DECEPTUS_MECH_DOOR)
      {
         doorEnable(&set->states[index], enabled);
         emit(set, source_id, DECEPTUS_MECH_ENABLED, enabled);
         return 1;
      }
      if (set->timings && (set->timings[index].flags & DECEPTUS_TIMED_ANIMATION) &&
          (set->definitions[index].kind == DECEPTUS_MECH_BLOCK || set->definitions[index].kind == DECEPTUS_MECH_SPIKES))
      {
         if (set->states[index].pending_count >= 8)
         {
            set->overflow = 1;
            return 0;
         }
         if (enabled)
         {
            set->states[index].pending |= (DeceptusU8)(1U << set->states[index].pending_count);
         }
         ++set->states[index].pending_count;
         if ((set->definitions[index].kind == DECEPTUS_MECH_SPIKES) && (set->spike_block_rest != MECHANISM_SPIKES_TIMED))
         {
            set->spike_block_rest = MECHANISM_SPIKES_MOVING;
         }
      }
      else if ((set->definitions[index].kind == MECHANISM_FLOOR_SPIKES) && (set->floor_spike_rest == MECHANISM_SPIKES_RESTING))
      {
         /* toggled floor spikes follow their enabled state. */
         set->floor_spike_rest = MECHANISM_SPIKES_MOVING;
      }
      set->states[index].enabled = enabled;
      emit(set, source_id, DECEPTUS_MECH_ENABLED, enabled);
   }
   return 1;
}

/* one tick of the spike blocks from index first on, in index order like every other mechanism; whether
   all of them rest afterwards. spikeblock.cpp runs its interval timer, then tests the frame shown
   for damage, then animates. */
static DeceptusU8 spikeBlocksTick(DeceptusMechanismSet* set, DeceptusU16 first, const DeceptusRect* player)
{
   DeceptusU16 index;
   DeceptusU8 resting;
   DeceptusMechanismState* state;
   const DeceptusMechanismDef* definition;
   resting = 1;
   definition = &set->definitions[first];
   state = &set->states[first];
   for (index = first; (index < set->count) && (definition->kind == DECEPTUS_MECH_SPIKES); ++index, ++definition, ++state)
   {
      if (set->timings == 0)
      {
         if (state->enabled && overlaps(player, &definition->bounds))
         {
            spikeBlockContact(set, index);
         }
         continue;
      }
      if (set->timings[index].flags & DECEPTUS_TIMED_INTERVAL)
      {
         if (++state->timer >= (state->enabled ? set->timings[index].on_ticks : set->timings[index].off_ticks))
         {
            state->timer = 0;
            deceptusMechanismEnable(set, definition->source_id, !state->enabled);
         }
      }
      if (overlaps(player, &definition->bounds))
      {
         spikeBlockContact(set, index);
      }
      if (set->timings[index].flags & DECEPTUS_TIMED_ANIMATION)
      {
         animateSwitch(set, index);
      }
      resting &= spikeBlockResting(state);
   }
   return resting;
}

void deceptusMechanismsTick(DeceptusMechanismSet* set, const DeceptusRect* player, DeceptusU8 interact_pressed)
{
   DeceptusU16 index;
   DeceptusU8 entry, inside, entering;
   DeceptusMechanismState* state;
   const DeceptusMechanismDef* definition;
   DeceptusU8 spike_blocks_resting;
   set->event_count = 0;
   set->overflow = 0;
   spike_blocks_resting = 1;
   if (set->spike_block_rest == MECHANISM_SPIKES_MOVING)
   {
      set->spike_block_rest = MECHANISM_SPIKES_CHECKING;
   }
   for (entry = 0; entry < set->tick_count; ++entry)
   {
      index = (DeceptusU16)(set->tick_entries[entry] & MECHANISM_TICK_INDEX);
      if (set->tick_entries[entry] & MECHANISM_TICK_SPIKE_BLOCKS)
      {
         if ((set->spike_block_rest != MECHANISM_SPIKES_RESTING) || overlaps(player, &set->spike_block_area))
         {
            spike_blocks_resting &= spikeBlocksTick(set, index, player);
         }
         continue;
      }
      definition = &set->definitions[index];
      state = &set->states[index];
      /* animateSwitch, all a switch-only visit does, changes nothing on a settled switch without a
         queued change. */
      if ((set->tick_entries[entry] & MECHANISM_TICK_SWITCH_ONLY) && (state->frame == state->target_frame) && (state->pending_count == 0))
      {
         continue;
      }
      inside = overlaps(player, &definition->bounds);
      entering = inside && !state->inside;
      if (definition->kind == DECEPTUS_MECH_DOOR)
      {
         doorTick(state);
      }
      else if (definition->kind == DECEPTUS_MECH_DESTRUCTIBLE)
      {
         destructibleBlockingRectTick(state);
      }
      if (set->timings)
      {
         if (set->timings[index].flags & DECEPTUS_TIMED_INTERVAL)
         {
            if (++state->timer >= (state->enabled ? set->timings[index].on_ticks : set->timings[index].off_ticks))
            {
               state->timer = 0;
               deceptusMechanismEnable(set, definition->source_id, !state->enabled);
            }
         }
         if (definition->kind == DECEPTUS_MECH_COLLAPSING && state->enabled)
         {
            collapseTick(set, index, player);
         }
         else if (set->timings[index].flags & DECEPTUS_TIMED_ANIMATION)
         {
            if (definition->kind == DECEPTUS_MECH_LEVER)
            {
               animateLever(state);
            }
            else
            {
               animateSwitch(set, index);
            }
         }
      }
      if (definition->kind == DECEPTUS_MECH_LEVER)
      {
         if (!leverInteract(set, index, inside, interact_pressed))
         {
            state->inside = inside;
            continue;
         }
      }
      else if (state->enabled)
      {
         if (definition->kind == DECEPTUS_MECH_CHECKPOINT)
         {
            checkpointContact(set, index, entering);
         }
         else if (definition->kind == DECEPTUS_MECH_SENSOR)
         {
            sensorRectContact(set, index, inside);
         }
         else if (inside)
         {
            if (definition->kind == DECEPTUS_MECH_WIND)
            {
               windContact(set, index);
            }
            else if (definition->kind == DECEPTUS_MECH_DAMAGE)
            {
               damageRectContact(set, index);
            }
         }
      }
      state->inside = inside;
   }
   /* a switch during this tick has set them moving again. */
   if (set->spike_block_rest == MECHANISM_SPIKES_CHECKING)
   {
      set->spike_block_rest = spike_blocks_resting ? MECHANISM_SPIKES_RESTING : MECHANISM_SPIKES_MOVING;
   }
}
