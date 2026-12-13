/* original counterpart: src/game/mechanisms/moveablebox.cpp. there the box is a Box2D body the player
 * pushes; here it moves pixel by pixel through the collision cells, the solid mechanisms, the other
 * boxes and the box colliders, which stop boxes only. */
#include "deceptus/moveablebox.h"
#include "arith.h"
#include "deceptus/physics.h"
#include "deceptus/tickrate.h"

/* the player's default gravity and fall speed limit (deceptus.c): the source body has gravity scale 1. */
#define BOX_GRAVITY_256 DECEPTUS_ACCEL_256(14400L)
#define BOX_MAX_FALL DECEPTUS_SPEED(4800)
/* a box moves at this fraction of the pushing body's speed. the source has no fixed ratio: its Box2D
 * contact depends on the box's density and friction, so this is the console engine's choice. */
#define BOX_PUSH_DIVISOR 2
/* what stops a box: the room's collision cells, which never change, or a solid mechanism. */
#define STOPPED_BY_CELLS 1
#define STOPPED_BY_MECHANISM 2

DeceptusU8 deceptusMoveableBoxesInit(DeceptusEngine* engine)
{
   DeceptusMechanismSet* set;
   DeceptusMoveableBox* box;
   const DeceptusMechanismDef* definition;
   DeceptusU8 index;
   set = &engine->mechanisms;
   set->box_count = 0;
   for (index = 0; index < set->count; ++index)
   {
      definition = &set->definitions[index];
      if (definition->kind != DECEPTUS_MECH_MOVEABLE_BOX)
      {
         continue;
      }
      if (set->box_count == DECEPTUS_MOVEABLE_BOX_CAPACITY)
      {
         return 0;
      }
      box = &set->boxes[set->box_count++];
      box->bounds = definition->bounds;
      box->x = DECEPTUS_FIXED(definition->bounds.x);
      box->y = DECEPTUS_FIXED(definition->bounds.y);
      box->velocity_y = 0;
      box->gravity_fraction = 0;
      box->mechanism_index = index;
      box->resting_on_cells = 0;
   }
   return 1;
}

/* what stops the box with its top left corner at x, y, zero when it fits there. a box moving down
 * lands on a one-way cell whose top its bottom edge had reached, as the player does. */
static DeceptusU8 boxStop(
   const DeceptusEngine* engine,
   const DeceptusMoveableBox* box,
   DeceptusI16 x,
   DeceptusI16 y,
   DeceptusU8 moving_down
)
{
   DeceptusRect bounds;
   const DeceptusRoom* room;
   const DeceptusU8* cells;
   DeceptusI16 column, row, left, right, top, bottom, last;
   room = engine->room;
   left = deceptusPositionCell(DECEPTUS_FIXED(x));
   right = deceptusPositionCell(DECEPTUS_FIXED(x + box->bounds.width - 1));
   top = deceptusPositionCell(DECEPTUS_FIXED(y));
   bottom = deceptusPositionCell(DECEPTUS_FIXED(y + box->bounds.height - 1));
   /* cells beyond the room's sides and top are solid, those below it empty (roomCellReference). the
      rows inside are stepped by the room's width: one multiply for the whole box. */
   if ((left < 0) || (right >= room->columns) || (top < 0))
   {
      return STOPPED_BY_CELLS;
   }
   last = (bottom < room->rows) ? bottom : (DeceptusI16)(room->rows - 1);
   if (top <= last)
   {
      cells = room->collision + arithMulU16((DeceptusU16)top, (DeceptusU16)room->columns);
      for (row = top; row <= last; ++row, cells += room->columns)
      {
         for (column = left; column <= right; ++column)
         {
            if ((cells[column] & DECEPTUS_SOLID) != 0)
            {
               return STOPPED_BY_CELLS;
            }
            if (moving_down && ((cells[column] & DECEPTUS_ONE_WAY) != 0) && (row == bottom) &&
                (y - 1 + box->bounds.height <= row * DECEPTUS_CELL_SIZE))
            {
               return STOPPED_BY_CELLS;
            }
         }
      }
   }
   bounds.x = x;
   bounds.y = y;
   bounds.width = box->bounds.width;
   bounds.height = box->bounds.height;
   return deceptusMechanismBoxSolid(&engine->mechanisms, &bounds, box->mechanism_index) ? STOPPED_BY_MECHANISM : 0;
}

/* moves the box by distance along one axis, a pixel at a time; what stopped it, which leaves it where
 * it last fitted, or zero. */
static DeceptusU8 moveBox(DeceptusEngine* engine, DeceptusMoveableBox* box, DeceptusFixed distance, DeceptusU8 vertical)
{
   DeceptusRect previous;
   DeceptusFixed* position;
   DeceptusI16 pixel, target, step;
   DeceptusU8 stop;
   position = vertical ? &box->y : &box->x;
   pixel = deceptusFloor(*position);
   target = deceptusFloor(*position + distance);
   step = (target > pixel) ? 1 : -1;
   previous = box->bounds;
   stop = 0;
   while (pixel != target)
   {
      stop = boxStop(
         engine, box, vertical ? box->bounds.x : pixel + step, vertical ? pixel + step : box->bounds.y, (DeceptusU8)(vertical && (step > 0))
      );
      if (stop)
      {
         /* only whole pixels moved: the fraction stays, so a body against the box stays outside it. */
         *position = (step > 0) ? DECEPTUS_FIXED(pixel + 1) - 1 : DECEPTUS_FIXED(pixel);
         break;
      }
      pixel += step;
      if (vertical)
      {
         box->bounds.y = pixel;
      }
      else
      {
         box->bounds.x = pixel;
      }
      box->resting_on_cells = 0;
   }
   if (!stop)
   {
      *position += distance;
   }
   if ((previous.x != box->bounds.x) || (previous.y != box->bounds.y))
   {
      solidMechanismMoved(&engine->mechanisms, box->mechanism_index, &previous, &box->bounds);
   }
   return stop;
}

void deceptusMoveableBoxesFall(DeceptusEngine* engine)
{
   DeceptusMoveableBox* box;
   DeceptusU8 index, stop;
   for (index = 0; index < engine->mechanisms.box_count; ++index)
   {
      box = &engine->mechanisms.boxes[index];
      box->velocity_y += deceptusRateStep(&box->gravity_fraction, BOX_GRAVITY_256);
      if (box->velocity_y > BOX_MAX_FALL)
      {
         box->velocity_y = BOX_MAX_FALL;
      }
      /* a box the cells stopped from falling stays stopped until it moves: it would only test the same
         cells again, from the last fraction of its pixel, as moveBox leaves it. */
      if (box->resting_on_cells && (deceptusFloor(box->y + box->velocity_y) != box->bounds.y))
      {
         box->velocity_y = 0;
         continue;
      }
      stop = moveBox(engine, box, box->velocity_y, 1);
      if (stop)
      {
         box->velocity_y = 0;
         box->resting_on_cells = stop == STOPPED_BY_CELLS;
      }
   }
}

void deceptusMoveableBoxesPush(DeceptusEngine* engine, const DeceptusEntity* body, DeceptusU8 half_width, DeceptusU8 height)
{
   DeceptusMoveableBox* box;
   DeceptusFixed gap;
   DeceptusI16 top, bottom;
   DeceptusU8 index;
   if (body->velocity_x == 0)
   {
      return;
   }
   top = deceptusFloor(body->y) - height;
   bottom = deceptusFloor(body->y);
   for (index = 0; index < engine->mechanisms.box_count; ++index)
   {
      box = &engine->mechanisms.boxes[index];
      /* a body standing on the box, or passing below it, does not push it. */
      if ((top >= box->bounds.y + box->bounds.height) || (bottom <= box->bounds.y))
      {
         continue;
      }
      if (body->velocity_x > 0)
      {
         gap = box->x - (body->x + DECEPTUS_FIXED(half_width));
         if ((gap >= 0) && (gap < body->velocity_x))
         {
            moveBox(engine, box, body->velocity_x / BOX_PUSH_DIVISOR, 0);
         }
      }
      else
      {
         gap = (body->x - DECEPTUS_FIXED(half_width)) - (box->x + DECEPTUS_FIXED(box->bounds.width));
         if ((gap >= 0) && (gap < -body->velocity_x))
         {
            moveBox(engine, box, -(-body->velocity_x / BOX_PUSH_DIVISOR), 0);
         }
      }
   }
}
