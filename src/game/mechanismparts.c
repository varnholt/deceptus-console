/* the sprites of the room's mechanisms, the frames and positions the original draws them at. */
#include "deceptus/mechanismparts.h"
#include "deceptus/appearance.h"
#include "deceptus/checkpointclock.h"
#include "deceptus/crusher.h"
#include "deceptus/extra.h"
#include "deceptus/floorspikes.h"
#include "deceptus/spikeball.h"
#include "deceptus/tickrate.h"

/* the source's tile size: the offsets below are whole tiles in the original sprite layouts. */
#define SOURCE_TILE 24
/* collapsingplatform.cpp: the platform's blocks, each one tile wide, are drawn a tile above the body
 * and alternate between four block images of COLLAPSE_FRAMES frames each. */
#define COLLAPSE_FRAMES 38
#define COLLAPSE_VARIANTS 4
#define COLLAPSE_FALLEN_FRAME 38
#define COLLAPSE_PHASE_FALLEN 2
#define COLLAPSE_PHASE_FALLING 1
/* the falling blocks move this many pixels per second; shaking blocks take this many steps per second. */
#define COLLAPSE_FALL_PIXELS_PER_SECOND 6
#define COLLAPSE_SHAKE_STEPS_PER_SECOND 30
/* the lever image for a missing handle, after the 32 frames of its switch animation. */
#define LEVER_IMAGE_NO_HANDLE 32
/* destructibleblockingrect.cpp: planks mirrored for a right-aligned barrier follow the 50 left-aligned
 * frames, and their 150px frame begins 102px left of the 48px body. */
#define PLANKS_RIGHT_IMAGES 50
#define PLANKS_RIGHT_SHIFT 102

static DeceptusU8 isCollapsedOrFallen(const DeceptusMechanismState* state)
{
   return (state->frame >= COLLAPSE_FALLEN_FRAME) || (state->phase == COLLAPSE_PHASE_FALLEN);
}

DeceptusU8 isAreaOnScreen(const DeceptusEngine* engine, DeceptusI32 left, DeceptusI32 top, DeceptusI32 right, DeceptusI32 bottom)
{
   return (right > engine->camera_x) && (left < (DeceptusI32)engine->camera_x + engine->video.width) &&
          (bottom > engine->camera_y) && (top < (DeceptusI32)engine->camera_y + engine->video.height);
}

/* how far past its bounds a mechanism's frames can reach, in pixels. the widest frames are the
 * planks of a right-aligned barrier, which begin 102px left of the body in a 150px frame, a door's,
 * a tile above and left of its body and 124px tall, and a lever's 72px square. */
#define MECHANISM_FRAME_REACH 192

/* whether bounds, at least least_width by least_height, grown by reach on every side and by reach_down
 * below, lie wholly off screen. room positions and their distance to the camera fit 16 bits, which the
 * 68000 and the 65816 compare in one step each. */
static DeceptusU8 isReachOffScreen(
   const DeceptusEngine* engine,
   const DeceptusRect* bounds,
   DeceptusI16 reach,
   DeceptusI16 reach_down,
   DeceptusI16 least_width,
   DeceptusI16 least_height
)
{
   DeceptusI16 left, top;
   left = (DeceptusI16)(bounds->x - engine->camera_x);
   top = (DeceptusI16)(bounds->y - engine->camera_y);
   return (left - reach >= (DeceptusI16)engine->video.width) ||
          (left + (bounds->width > least_width ? bounds->width : least_width) + reach <= 0) ||
          (top - reach >= (DeceptusI16)engine->video.height) ||
          (top + (bounds->height > least_height ? bounds->height : least_height) + reach_down <= 0);
}

DeceptusU8 isMechanismOffScreen(const DeceptusEngine* engine, DeceptusU16 index)
{
   const DeceptusMechanismDef* definition;
   definition = &engine->mechanisms.definitions[index];
   switch (definition->kind)
   {
      case DECEPTUS_MECH_SPIKES:
      case MECHANISM_FLOOR_SPIKES:
      case DECEPTUS_MECH_BLOCK:
      case MECHANISM_EXTRA:
         /* one frame of one source tile at their position, an extra's within its larger rectangle. */
         return isReachOffScreen(engine, &definition->bounds, 0, 0, SOURCE_TILE, SOURCE_TILE);
      case MECHANISM_SPIKE_BALL:
         /* its chain can be longer than the reach: mechanismPartCount tests where it swings. */
         return 0;
      case MECHANISM_CRUSHER:
         /* the blade is lowered by up to its travel. */
         return isReachOffScreen(
            engine, &definition->bounds, MECHANISM_FRAME_REACH, (DeceptusI16)(MECHANISM_FRAME_REACH + definition->value), 0, 0
         );
      case DECEPTUS_MECH_MOVEABLE_BOX:
         /* a box is drawn where it has moved to. */
         return isReachOffScreen(
            engine, deceptusMechanismBounds(&engine->mechanisms, index), MECHANISM_FRAME_REACH, MECHANISM_FRAME_REACH, 0, 0
         );
      default:
         return isReachOffScreen(engine, &definition->bounds, MECHANISM_FRAME_REACH, MECHANISM_FRAME_REACH, 0, 0);
   }
}

/* a spike ball works out its chain link by link: one entirely off screen shows nothing. */
static DeceptusU8 isSpikeBallOnScreen(const DeceptusEngine* engine, DeceptusU16 index)
{
   DeceptusRect area;
   spikeBallDrawArea(&engine->mechanisms, index, &area);
   return isAreaOnScreen(engine, area.x, area.y, (DeceptusI32)area.x + area.width, (DeceptusI32)area.y + area.height);
}

DeceptusU8 mechanismSinglePart(const DeceptusEngine* engine, DeceptusU16 index, MechanismPart* result)
{
   const DeceptusMechanismDef* definition;
   const DeceptusMechanismState* state;
   definition = &engine->mechanisms.definitions[index];
   state = &engine->mechanisms.states[index];
   if (definition->kind == DECEPTUS_MECH_SPIKES)
   {
      result->family = DECEPTUS_SPRITE_SPIKES;
      result->image = state->frame;
   }
   else if (definition->kind == MECHANISM_FLOOR_SPIKES)
   {
      result->family = SPRITE_FLOOR_SPIKES;
      result->image = floorSpikesImage(&engine->mechanisms, index);
   }
   else
   {
      return MECHANISM_NOT_SINGLE_PART;
   }
   result->x = definition->bounds.x;
   result->y = definition->bounds.y;
   if (!state->visible)
   {
      return 0;
   }
   /* fully retracted floor spikes show nothing. */
   return ((definition->kind != MECHANISM_FLOOR_SPIKES) || (state->frame != FLOOR_SPIKES_RETRACTED)) ? 1 : 0;
}

DeceptusU8 mechanismPartCount(const DeceptusEngine* engine, DeceptusU16 index)
{
   MechanismPart unused;
   const DeceptusMechanismDef* definition;
   const DeceptusMechanismState* state;
   definition = &engine->mechanisms.definitions[index];
   state = &engine->mechanisms.states[index];
   if (!state->visible)
   {
      return 0;
   }
   switch (definition->kind)
   {
      case DECEPTUS_MECH_SPIKES:
      case MECHANISM_FLOOR_SPIKES:
         return mechanismSinglePart(engine, index, &unused);
      case DECEPTUS_MECH_LEVER:
      case DECEPTUS_MECH_DOOR:
      case DECEPTUS_MECH_DESTRUCTIBLE:
      case DECEPTUS_MECH_MOVEABLE_BOX:
         return 1;
      case DECEPTUS_MECH_BLOCK:
         /* on/off blocks without an animation are part of the background. */
         return ((engine->mechanisms.timings != 0) && (engine->mechanisms.timings[index].flags & DECEPTUS_TIMED_ANIMATION)) ? 1 : 0;
      case DECEPTUS_MECH_COLLAPSING:
         return isCollapsedOrFallen(state) ? 0 : (DeceptusU8)(definition->bounds.width / SOURCE_TILE);
      case MECHANISM_CRUSHER:
         return crusherPartCount(&engine->mechanisms, index);
      case MECHANISM_SPIKE_BALL:
         return isSpikeBallOnScreen(engine, index) ? SPIKE_BALL_PART_COUNT : 0;
      case DECEPTUS_MECH_CHECKPOINT:
         return checkpointClockVisible(&engine->mechanisms, index);
      case MECHANISM_EXTRA:
         /* most of the time the hearts lie off screen: they show nothing there. */
         return isAreaOnScreen(
                   engine,
                   definition->bounds.x,
                   definition->bounds.y,
                   (DeceptusI32)definition->bounds.x + definition->bounds.width,
                   (DeceptusI32)definition->bounds.y + definition->bounds.height
                )
                   ? 1
                   : 0;
      default:
         return 0;
   }
}

void mechanismPart(const DeceptusEngine* engine, DeceptusU16 index, DeceptusU8 part, MechanismPart* result)
{
   const DeceptusMechanismDef* definition;
   const DeceptusMechanismState* state;
   const DeceptusRect* bounds;
   DeceptusU8 image;
   definition = &engine->mechanisms.definitions[index];
   state = &engine->mechanisms.states[index];
   bounds = deceptusMechanismBounds(&engine->mechanisms, index);
   result->image = state->frame;
   result->x = bounds->x;
   result->y = bounds->y;
   switch (definition->kind)
   {
      case DECEPTUS_MECH_LEVER:
         result->family = DECEPTUS_SPRITE_LEVER;
         result->image = state->handle_available ? state->frame : LEVER_IMAGE_NO_HANDLE;
         break;
      case DECEPTUS_MECH_BLOCK:
         result->family = DECEPTUS_SPRITE_BLOCK;
         break;
      case DECEPTUS_MECH_SPIKES:
      case MECHANISM_FLOOR_SPIKES:
         (void)mechanismSinglePart(engine, index, result);
         break;
      case DECEPTUS_MECH_COLLAPSING:
         result->family = DECEPTUS_SPRITE_COLLAPSING;
         result->image = (DeceptusU16)(state->frame + (part % COLLAPSE_VARIANTS) * COLLAPSE_FRAMES);
         result->x += part * SOURCE_TILE;
         result->y -= SOURCE_TILE;
         if (state->phase == COLLAPSE_PHASE_FALLING)
         {
            result->y += DECEPTUS_CLOCK_FRAME(state->timer, COLLAPSE_FALL_PIXELS_PER_SECOND, 1);
         }
         else if (state->timer)
         {
            /* updateShakeBlocks: each block shakes a step out of phase with its neighbour. */
            result->y += (DeceptusI16)((DECEPTUS_CLOCK_FRAME(state->timer, COLLAPSE_SHAKE_STEPS_PER_SECOND, 1) + part) & 3) - 1;
         }
         break;
      case DECEPTUS_MECH_DOOR:
         result->family = DECEPTUS_SPRITE_IRON_DOOR;
         result->x -= SOURCE_TILE;
         result->y -= SOURCE_TILE;
         break;
      case DECEPTUS_MECH_DESTRUCTIBLE:
         result->family = DECEPTUS_SPRITE_WOODEN_PLANKS;
         if (definition->flags & DECEPTUS_MECH_RIGHT_ALIGNED)
         {
            result->image += PLANKS_RIGHT_IMAGES;
            result->x -= PLANKS_RIGHT_SHIFT;
         }
         break;
      case DECEPTUS_MECH_MOVEABLE_BOX:
         /* moveablebox.cpp draws the box's lip one tile above its body. */
         result->family = DECEPTUS_SPRITE_MOVEABLE_BOX;
         result->image = 0;
         result->y -= SOURCE_TILE;
         break;
      case MECHANISM_CRUSHER:
         result->family = SPRITE_CRUSHER;
         crusherPart(&engine->mechanisms, index, part, &image, &result->x, &result->y);
         result->image = image;
         break;
      case MECHANISM_SPIKE_BALL:
         result->family = SPRITE_SPIKE_BALL;
         spikeBallPart(&engine->mechanisms, index, part, &image, &result->x, &result->y);
         result->image = image;
         break;
      case DECEPTUS_MECH_CHECKPOINT:
         result->family = SPRITE_CHECKPOINT_CLOCK;
         checkpointClockPart(&engine->mechanisms, index, &image, &result->x, &result->y);
         result->image = image;
         break;
      case MECHANISM_EXTRA:
         result->family = SPRITE_EXTRA_HEART;
         extraPart(&engine->mechanisms, index, &image, &result->x, &result->y);
         result->image = image;
         break;
      default:
         break;
   }
}
