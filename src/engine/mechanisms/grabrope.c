/* original counterparts: mechanisms/rope.cpp and mechanisms/grabrope.cpp. */
#include <string.h>
#include "arith.h"
#include "deceptus/physics.h"
#include "deceptus/tickrate.h"
#include "grabropemotion.h"

/* a rope node gets the gravity per tick a 60 Hz tick gives, at any tick rate: each tick stretches the links
   by the gravity of a tick and the solve takes back only part of it, so the rope hangs longer the more
   gravity a tick carries. 60 Hz gravity per tick keeps the rope's length and shape; a free rope then swings
   slower in real time at lower rates, a player on it does not (src/engine/player/playerrope.c). */
#define ROPE_SHAPE_HZ 60L
/* the gravity in rooms that set no player gravity: 14400 sub-pixels per second squared, 4 per 60 Hz tick. */
#define ROPE_GRAVITY_TICK ((14400L + ROPE_SHAPE_HZ * ROPE_SHAPE_HZ / 2) / (ROPE_SHAPE_HZ * ROPE_SHAPE_HZ))
/* the room's player gravity per tick, at 60 Hz ticks (ROPE_SHAPE_HZ). */
DeceptusI16 grabRopeGravity(const DeceptusEngine* engine)
{
   if (engine->room->player_gravity == 0)
   {
      return ROPE_GRAVITY_TICK;
   }
   if (DECEPTUS_TICK_HZ == ROPE_SHAPE_HZ)
   {
      return engine->room->player_gravity;
   }
   return (DeceptusI16)(((long)engine->room->player_gravity * DECEPTUS_TICK_HZ * DECEPTUS_TICK_HZ + ROPE_SHAPE_HZ * ROPE_SHAPE_HZ / 2) /
                        (ROPE_SHAPE_HZ * ROPE_SHAPE_HZ));
}

/* exact 16x16 products where both factors fit; 16-bit cpus otherwise pay a 32-bit multiply call. */
static DeceptusU32 square(DeceptusI32 value)
{
   DeceptusU32 magnitude;
   magnitude = value < 0 ? (DeceptusU32)-value : (DeceptusU32)value;
   if (magnitude <= 65535UL)
   {
      return arithSquareU16((DeceptusU16)magnitude);
   }
   return (DeceptusU32)(value * value);
}

DeceptusI32 grabRopeProduct(DeceptusI32 left, DeceptusI32 right)
{
   if (left >= -32768L && left <= 32767L && right >= -32768L && right <= 32767L)
   {
      return arithMulS16((DeceptusI16)left, (DeceptusI16)right);
   }
   return left * right;
}

/* numerator / denominator truncated toward zero, as c division; every caller passes a positive
   denominator. */
DeceptusI32 grabRopeQuotient(DeceptusI32 numerator, DeceptusU16 denominator)
{
   return arithDivS32U16(numerator, denominator);
}

DeceptusU16 deceptusGrabRopeDistance(DeceptusI32 x, DeceptusI32 y)
{
   return arithRootU32(square(x) + square(y));
}

/* fixed-point units per map cell. */
#define CELL_FIXED ((DeceptusI32)DECEPTUS_CELL_SIZE * DECEPTUS_ONE)

/* how far, in pixels, the rope and a player on it can reach from the anchor: the full chain,
   attachment link, anchor slack and player extent. */
static DeceptusI32 ropeReach(const DeceptusMechanismDef* rope)
{
   return (DeceptusI32)rope->bounds.height + rope->bounds.height / rope->value + 36;
}

static DeceptusU8 ropeDynamicSolids(const DeceptusEngine* engine, const DeceptusMechanismDef* rope)
{
   const DeceptusMechanismDef* definition;
   DeceptusI32 reach, left, right, top, bottom;
   DeceptusU8 index;
   reach = ropeReach(rope);
   left = (DeceptusI32)rope->bounds.x - reach;
   right = (DeceptusI32)rope->bounds.x + reach;
   top = (DeceptusI32)rope->bounds.y - reach;
   bottom = (DeceptusI32)rope->bounds.y + reach;
   for (index = 0; index < engine->mechanisms.count; ++index)
   {
      definition = &engine->mechanisms.definitions[index];
      switch (definition->kind)
      {
         case DECEPTUS_MECH_BLOCK:
         case DECEPTUS_MECH_COLLAPSING:
         case DECEPTUS_MECH_DOOR:
         case DECEPTUS_MECH_DESTRUCTIBLE:
            /* these source families never move their immutable collision bounds. */
            if ((DeceptusI32)definition->bounds.x <= right && (DeceptusI32)definition->bounds.x + definition->bounds.width >= left &&
                (DeceptusI32)definition->bounds.y <= bottom && (DeceptusI32)definition->bounds.y + definition->bounds.height >= top)
            {
               return 1;
            }
            break;
         case DECEPTUS_MECH_CHECKPOINT:
         case DECEPTUS_MECH_SENSOR:
         case DECEPTUS_MECH_LEVER:
         case DECEPTUS_MECH_DAMAGE:
         case DECEPTUS_MECH_FLAG:
         case DECEPTUS_MECH_SPIKES:
         case DECEPTUS_MECH_WIND:
         case DECEPTUS_MECH_CANNON_BODY:
         case DECEPTUS_MECH_GRAB_ROPE:
         /* box colliders stop moveable boxes only; the rope's projectile query never sees them. */
         case DECEPTUS_MECH_BOX_COLLIDER:
            break;
         default:
            /* future moving or unknown solid families must retain the full query. */
            return 1;
      }
   }
   return 0;
}

/* the map cell holding pixel, rounding toward negative infinity: deceptusPositionCell's rounding for a
 * 32-bit pixel, because anchor +- reach can leave the 16-bit fixed-point range that function takes. */
static DeceptusI16 pixelCell(DeceptusI32 pixel)
{
   return (DeceptusI16)(pixel >= 0 ? pixel / DECEPTUS_CELL_SIZE : -1 - ((-1 - pixel) / DECEPTUS_CELL_SIZE));
}

/* whether no cell of columns [left, right) x rows [top, bottom) is solid. */
static DeceptusU8 areCellsOpen(const DeceptusRoom* room, DeceptusI16 left, DeceptusI16 top, DeceptusI16 right, DeceptusI16 bottom)
{
   DeceptusI16 column, row;
   for (row = top; row < bottom; ++row)
   {
      for (column = left; column < right; ++column)
      {
         if (deceptusCell(room, column, row) & DECEPTUS_SOLID)
         {
            return 0;
         }
      }
   }
   return 1;
}

/* the open area's sides in cells, in the order they grow; odd sides grow toward higher numbers. */
#define SIDE_LEFT 0
#define SIDE_RIGHT 1
#define SIDE_TOP 2
#define SIDE_BOTTOM 3
#define SIDES 4

/* whether the strip of cells just outside one side of the area is open. */
static DeceptusU8 isStripOpen(const DeceptusRoom* room, const DeceptusI16* sides, DeceptusU8 side)
{
   DeceptusI16 strip;
   strip = (DeceptusI16)(((side & 1) != 0) ? sides[side] : sides[side] - 1);
   if (side < SIDE_TOP)
   {
      return areCellsOpen(room, strip, sides[SIDE_TOP], (DeceptusI16)(strip + 1), sides[SIDE_BOTTOM]);
   }
   return areCellsOpen(room, sides[SIDE_LEFT], strip, sides[SIDE_RIGHT], (DeceptusI16)(strip + 1));
}

/* grows the open area from the cell of the rope's first link, one row or column of cells at a time,
   up to the rope's reach on every side. a side that meets a solid cell stays where it is: its next
   strip only gets longer, and keeps that cell. */
static void findOpenArea(const DeceptusEngine* engine, DeceptusGrabRope* rope, const DeceptusMechanismDef* definition)
{
   DeceptusI16 sides[SIDES], limits[SIDES];
   DeceptusI32 reach;
   DeceptusU8 side, growing;
   rope->open_left = rope->open_top = rope->open_right = rope->open_bottom = 0;
   sides[SIDE_LEFT] = deceptusPositionCell(rope->x[1]);
   sides[SIDE_TOP] = deceptusPositionCell(rope->y[1]);
   sides[SIDE_RIGHT] = (DeceptusI16)(sides[SIDE_LEFT] + 1);
   sides[SIDE_BOTTOM] = (DeceptusI16)(sides[SIDE_TOP] + 1);
   if (!areCellsOpen(engine->room, sides[SIDE_LEFT], sides[SIDE_TOP], sides[SIDE_RIGHT], sides[SIDE_BOTTOM]))
   {
      return;
   }
   reach = ropeReach(definition);
   limits[SIDE_LEFT] = pixelCell((DeceptusI32)definition->bounds.x - reach);
   limits[SIDE_RIGHT] = (DeceptusI16)(pixelCell((DeceptusI32)definition->bounds.x + reach) + 1);
   limits[SIDE_TOP] = pixelCell((DeceptusI32)definition->bounds.y - reach);
   limits[SIDE_BOTTOM] = (DeceptusI16)(pixelCell((DeceptusI32)definition->bounds.y + reach) + 1);
   /* one bit per side still growing. */
   growing = (1 << SIDES) - 1;
   while (growing != 0)
   {
      for (side = 0; side < SIDES; ++side)
      {
         if (((growing >> side) & 1) == 0)
         {
            continue;
         }
         if ((sides[side] == limits[side]) || (isStripOpen(engine->room, sides, side) == 0))
         {
            growing = (DeceptusU8)(growing & ~(1 << side));
            continue;
         }
         sides[side] = (DeceptusI16)(sides[side] + (((side & 1) != 0) ? 1 : -1));
      }
   }
   rope->open_left = sides[SIDE_LEFT] * CELL_FIXED;
   rope->open_top = sides[SIDE_TOP] * CELL_FIXED;
   rope->open_right = sides[SIDE_RIGHT] * CELL_FIXED;
   rope->open_bottom = sides[SIDE_BOTTOM] * CELL_FIXED;
}

DeceptusU8 deceptusGrabRopesInit(DeceptusEngine* engine)
{
   const DeceptusMechanismDef* definition;
   DeceptusGrabRope* rope;
   DeceptusFixed rest, stretch;
   DeceptusU8 index, node, gravity;
   memset(&engine->grab_ropes, 0, sizeof(engine->grab_ropes));
   for (index = 0; index < engine->mechanisms.count; ++index)
   {
      definition = &engine->mechanisms.definitions[index];
      if (definition->kind != DECEPTUS_MECH_GRAB_ROPE)
      {
         continue;
      }
      if (engine->grab_ropes.count >= DECEPTUS_GRAB_ROPE_CAPACITY || definition->value < 2 ||
          definition->value > DECEPTUS_GRAB_ROPE_NODES || definition->bounds.height <= 0 || definition->bounds.height > 512)
      {
         return 0;
      }
      rope = &engine->grab_ropes.ropes[engine->grab_ropes.count++];
      rope->mechanism_index = index;
      rope->node_count = (DeceptusU8)definition->value;
      rope->dynamic_solids = ropeDynamicSolids(engine, definition);
      /* the rope starts hanging at rest: each link is stretched by half the gravity per node below
         it, the shape the tick settles into after many seconds of bouncing from unstretched links. */
      gravity = (DeceptusU8)grabRopeGravity(engine);
      rest = (DeceptusFixed)(definition->bounds.height * 16 / rope->node_count);
      rope->x[0] = rope->previous_x[0] = DECEPTUS_FIXED(definition->bounds.x);
      rope->y[0] = rope->previous_y[0] = DECEPTUS_FIXED(definition->bounds.y) + 8;
      for (node = 1; node < rope->node_count; ++node)
      {
         stretch = (DeceptusFixed)((DeceptusU16)gravity * (rope->node_count - node) / 2);
         rope->x[node] = rope->previous_x[node] = rope->x[0];
         rope->y[node] = rope->previous_y[node] = rope->y[node - 1] + rest + stretch;
      }
      grabRopeMeasure(rope);
      findOpenArea(engine, rope, definition);
   }
   return 1;
}

DeceptusU16 deceptusGrabRopeLength(const DeceptusEngine* engine, DeceptusU8 index)
{
   const DeceptusGrabRope* rope;
   if (index >= engine->grab_ropes.count)
   {
      return 0;
   }
   rope = &engine->grab_ropes.ropes[index];
   if (!engine->mechanisms.states[rope->mechanism_index].enabled)
   {
      return 0;
   }
   return (rope->total_length + 15) / 16;
}

DeceptusU8 deceptusGrabRopePointFrom(
   const DeceptusEngine* engine,
   DeceptusU8 index,
   DeceptusU16 distance_px,
   DeceptusU8* node_hint,
   DeceptusI16* x,
   DeceptusI16* y
)
{
   const DeceptusGrabRope* rope;
   DeceptusU16 remaining, length;
   DeceptusI32 dx, dy;
   DeceptusU8 node;
   if ((index >= engine->grab_ropes.count) || (x == 0) || (y == 0) || (node_hint == 0) || (*node_hint == 0))
   {
      return 0;
   }
   rope = &engine->grab_ropes.ropes[index];
   if (!engine->mechanisms.states[rope->mechanism_index].enabled)
   {
      return 0;
   }
   remaining = distance_px > 2047 ? 32752 : distance_px * 16;
   node = *node_hint;
   if (node < rope->node_count)
   {
      /* the links before the hint were passed by a shorter distance, so they are passed again: the
         walk from the anchor would arrive here with exactly this remainder. */
      remaining -= rope->cumulative_length[node - 1];
   }
   for (; node < rope->node_count; ++node)
   {
      dx = (DeceptusI32)rope->x[node] - rope->x[node - 1];
      dy = (DeceptusI32)rope->y[node] - rope->y[node - 1];
      length = rope->cumulative_length[node] - rope->cumulative_length[node - 1];
      if (remaining <= length && length)
      {
         *node_hint = node;
         *x = deceptusFloor((DeceptusFixed)(rope->x[node - 1] + grabRopeQuotient(grabRopeProduct(dx, remaining), length)));
         *y = deceptusFloor((DeceptusFixed)(rope->y[node - 1] + grabRopeQuotient(grabRopeProduct(dy, remaining), length)));
         return 1;
      }
      remaining -= length;
   }
   *node_hint = rope->node_count;
   *x = deceptusFloor(rope->x[rope->node_count - 1]);
   *y = deceptusFloor(rope->y[rope->node_count - 1]);
   return 1;
}

DeceptusU8 deceptusGrabRopePointAt(const DeceptusEngine* engine, DeceptusU8 index, DeceptusU16 distance_px, DeceptusI16* x, DeceptusI16* y)
{
   DeceptusU8 node;
   node = 1;
   return deceptusGrabRopePointFrom(engine, index, distance_px, &node, x, y);
}
