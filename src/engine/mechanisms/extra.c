/* original counterpart: src/game/mechanisms/extra.cpp for the extras the consoles import as
 * mechanisms, the health extras (health_max_add).
 *
 * an extra lying in the room loops its main animation; the player takes it by touching its
 * rectangle, and it is gone for good: its hidden state is saved with the room's mechanisms, as the
 * source saves its active flag. what taking it does to the player stays in the game layer. */
#include "deceptus/extra.h"
#include "deceptus/tickrate.h"

#define EXTRA_FRAMES_PER_SECOND (1000 / EXTRA_HEART_FRAME_MS)
typedef char extra_frames_last_whole_milliseconds[((1000 % EXTRA_HEART_FRAME_MS) == 0) ? 1 : -1];
/* the loop of 0.96 s is no whole number of ticks at 60 Hz; 24 s hold 25 loops and whole ticks at every rate. */
#define EXTRA_LOOP_SECONDS EXTRA_HEART_FRAMES
#define EXTRA_LOOP_TICKS ((DeceptusU16)(EXTRA_LOOP_SECONDS * DECEPTUS_TICK_HZ))

static DeceptusU8 touches(const DeceptusRect* extra, const DeceptusRect* player)
{
   return (player->x < extra->x + extra->width) && (player->x + player->width > extra->x) && (player->y < extra->y + extra->height) &&
          (player->y + player->height > extra->y);
}

void extrasInit(DeceptusMechanismSet* set)
{
   DeceptusU16 index;
   set->extra_first = set->count;
   set->extra_end = 0;
   if (!MECHANISM_KIND_PRESENT(set, MECHANISM_EXTRA))
   {
      return;
   }
   for (index = 0; index < set->count; ++index)
   {
      if (set->definitions[index].kind != MECHANISM_EXTRA)
      {
         continue;
      }
      if (set->extra_first > index)
      {
         set->extra_first = (DeceptusU8)index;
      }
      set->extra_end = (DeceptusU8)(index + 1);
      set->states[index].timer = 0;
   }
}

DeceptusU16 extrasTick(DeceptusMechanismSet* set, const DeceptusRect* player)
{
   DeceptusMechanismState* state;
   DeceptusU16 index, added;
   added = 0;
   /* a room holds a few extras among many mechanisms: only their run of indices is visited. */
   for (index = set->extra_first; index < set->extra_end; ++index)
   {
      state = &set->states[index];
      if ((set->definitions[index].kind != MECHANISM_EXTRA) || (state->visible == 0))
      {
         continue;
      }
      /* only the time advances here: extraPart works out the frame when the heart is drawn. */
      ++state->timer;
      if (state->timer == EXTRA_LOOP_TICKS)
      {
         state->timer = 0;
      }
      if (touches(&set->definitions[index].bounds, player))
      {
         state->visible = 0;
         added = (DeceptusU16)(added + set->definitions[index].value);
      }
   }
   return added;
}

void extraPart(const DeceptusMechanismSet* set, DeceptusU16 index, DeceptusU8* image, DeceptusI16* x, DeceptusI16* y)
{
   *image = (DeceptusU8)(DECEPTUS_CLOCK_FRAME(set->states[index].timer, EXTRA_FRAMES_PER_SECOND, 1) % EXTRA_HEART_FRAMES);
   *x = set->definitions[index].bounds.x;
   *y = set->definitions[index].bounds.y;
}
