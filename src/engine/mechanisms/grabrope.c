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

/* grabrope.cpp damps the chain by 3 per second, the air the rope moves through: a node keeps 1 / (1 + 3 / rate)
   of its speed each tick, in 1/256. the free end trails behind a swinging player instead of flying out. */
#define ROPE_SPEED_KEPT_256 ((256L * DECEPTUS_TICK_HZ + (DECEPTUS_TICK_HZ + 3L) / 2L) / (DECEPTUS_TICK_HZ + 3L))

DeceptusI16 grabRopeDamped(DeceptusI16 speed)
{
   DeceptusI32 kept;
   kept = arithMulS16(speed, ROPE_SPEED_KEPT_256);
   /* truncated toward zero, so a slow node comes to rest. */
   return (DeceptusI16)(kept < 0 ? -(DeceptusI32)((DeceptusU32)-kept >> 8) : (DeceptusI32)((DeceptusU32)kept >> 8));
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
