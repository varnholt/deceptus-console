/* original counterparts: mechanisms/rope.cpp and mechanisms/grabrope.cpp. the per-tick motion of the
   grab ropes: the hot part, which a platform may replace as a whole (src/platform/amiga/mechanisms),
   or only its solve and measure (PLATFORM_GRAB_ROPE_SOLVE, grabropemotion.h). as in the original, the chain
   touches nothing: the player holds on through his hand alone. */
#include "grabropemotion.h"
#include "arith.h"
#include "deceptus/physics.h"
#include "deceptus/tickrate.h"

/* a node moves less than one collision cell per tick (include/deceptus/physics.h). */
#define ROPE_NODE_LIMIT (DECEPTUS_FIXED(DECEPTUS_CELL_SIZE) - 1)

#ifdef PLATFORM_GRAB_ROPE_SOLVE
void grabRopeMeasure(DeceptusGrabRope* rope)
{
   rope->lengths_owed = 1;
}

void grabRopesMeasureOwed(DeceptusEngine* engine)
{
   DeceptusGrabRope* rope;
   DeceptusU8 index;
   for (index = 0; index < engine->grab_ropes.count; ++index)
   {
      rope = &engine->grab_ropes.ropes[index];
      if (rope->lengths_owed)
      {
         rope->total_length = platformGrabRopeMeasure(rope->x, rope->y, rope->cumulative_length, rope->node_count);
         rope->lengths_owed = 0;
      }
   }
}

static void ropeSolve(const DeceptusEngine* engine, DeceptusGrabRope* rope, DeceptusU8 pinned, DeceptusFixed pin_x, DeceptusFixed pin_y)
{
   const DeceptusMechanismDef* definition;
   definition = &engine->mechanisms.definitions[rope->mechanism_index];
   platformGrabRopeSolve(
      rope->x,
      rope->y,
      rope->cumulative_length,
      rope->node_count,
      DECEPTUS_FIXED(definition->bounds.x),
      (DeceptusFixed)(DECEPTUS_FIXED(definition->bounds.y) + 8),
      (DeceptusU16)(definition->bounds.height * 16 / rope->node_count),
      pinned,
      pin_x,
      pin_y
   );
}
#else
/* value / 256 truncated toward zero, as c division, without a 32-bit divide call. */
static DeceptusI32 dividedBy256(DeceptusI32 value)
{
   if (value < 0)
   {
      return -(DeceptusI32)((DeceptusU32)-value >> 8);
   }
   return (DeceptusI32)((DeceptusU32)value >> 8);
}

void grabRopeMeasure(DeceptusGrabRope* rope)
{
   DeceptusU8 node;
   rope->cumulative_length[0] = 0;
   for (node = 1; node < rope->node_count; ++node)
   {
      rope->cumulative_length[node] =
         rope->cumulative_length[node - 1] +
         deceptusGrabRopeDistance((DeceptusI32)rope->x[node] - rope->x[node - 1], (DeceptusI32)rope->y[node] - rope->y[node - 1]);
   }
   rope->total_length = rope->cumulative_length[rope->node_count - 1];
}

static void ropeSolve(const DeceptusEngine* engine, DeceptusGrabRope* rope, DeceptusU8 pinned, DeceptusFixed pin_x, DeceptusFixed pin_y)
{
   const DeceptusMechanismDef* definition;
   DeceptusI32 dx, dy, correction_x, correction_y, correction_scale;
   DeceptusU16 distance, rest;
   DeceptusU8 iteration, node, previous;
   definition = &engine->mechanisms.definitions[rope->mechanism_index];
   rest = (DeceptusU16)(definition->bounds.height * 16 / rope->node_count);
   for (iteration = 0; iteration < 2; ++iteration)
   {
      rope->x[0] = DECEPTUS_FIXED(definition->bounds.x);
      rope->y[0] = DECEPTUS_FIXED(definition->bounds.y) + 8;
      if (pinned < rope->node_count && pinned)
      {
         rope->x[pinned] = pin_x;
         rope->y[pinned] = pin_y;
      }
      for (node = 1; node < rope->node_count; ++node)
      {
         previous = node - 1;
         dx = (DeceptusI32)rope->x[node] - rope->x[previous];
         dy = (DeceptusI32)rope->y[node] - rope->y[previous];
         distance = deceptusGrabRopeDistance(dx, dy);
         if (!distance)
         {
            continue;
         }
         correction_scale = grabRopeQuotient(((DeceptusI32)distance - rest) * 256, distance);
         if (!correction_scale)
         {
            continue;
         }
         correction_x = dividedBy256(grabRopeProduct(dx, correction_scale));
         correction_y = dividedBy256(grabRopeProduct(dy, correction_scale));
         if (!correction_x && !correction_y)
         {
            continue;
         }
         if (!previous || previous == pinned)
         {
            if (node != pinned)
            {
               rope->x[node] = (DeceptusFixed)(rope->x[node] - correction_x);
               rope->y[node] = (DeceptusFixed)(rope->y[node] - correction_y);
            }
         }
         else if (node == pinned)
         {
            rope->x[previous] = (DeceptusFixed)(rope->x[previous] + correction_x);
            rope->y[previous] = (DeceptusFixed)(rope->y[previous] + correction_y);
         }
         else
         {
            correction_x /= 2;
            correction_y /= 2;
            rope->x[previous] = (DeceptusFixed)(rope->x[previous] + correction_x);
            rope->y[previous] = (DeceptusFixed)(rope->y[previous] + correction_y);
            rope->x[node] = (DeceptusFixed)(rope->x[node] - correction_x);
            rope->y[node] = (DeceptusFixed)(rope->y[node] - correction_y);
         }
      }
   }
   if (pinned && pinned < rope->node_count)
   {
      rope->x[pinned] = pin_x;
      rope->y[pinned] = pin_y;
   }
}
#endif

void deceptusGrabRopesTick(DeceptusEngine* engine)
{
   DeceptusGrabRope* rope;
   DeceptusFixed x, y;
   DeceptusFixed before[4][DECEPTUS_GRAB_ROPE_NODES];
   DeceptusI16 vx, vy, gravity;
   DeceptusU8 index, node, attached;
   for (index = 0; index < engine->grab_ropes.count; ++index)
   {
      rope = &engine->grab_ropes.ropes[index];
      if (!engine->mechanisms.states[rope->mechanism_index].enabled)
      {
         continue;
      }
      attached = engine->player_rope.attached && engine->player_rope.rope_index == index;
      /* at rest every velocity is zero, so damping changes nothing and gravity is undone by the
         solve: the tick reproduces its input exactly. only a hold can disturb it. */
      if (rope->settled && !attached)
      {
         continue;
      }
      for (node = 0; node < rope->node_count; ++node)
      {
         before[0][node] = rope->x[node];
         before[1][node] = rope->y[node];
         before[2][node] = rope->previous_x[node];
         before[3][node] = rope->previous_y[node];
      }
      gravity = grabRopeGravity(engine);
      for (node = 1; node < rope->node_count; ++node)
      {
         x = rope->x[node];
         y = rope->y[node];
         vx = grabRopeDamped((DeceptusI16)(x - rope->previous_x[node]));
         vy = (DeceptusI16)(grabRopeDamped((DeceptusI16)(y - rope->previous_y[node])) + gravity);
         if (vx > ROPE_NODE_LIMIT)
         {
            vx = ROPE_NODE_LIMIT;
         }
         if (vx < -ROPE_NODE_LIMIT)
         {
            vx = -ROPE_NODE_LIMIT;
         }
         if (vy > ROPE_NODE_LIMIT)
         {
            vy = ROPE_NODE_LIMIT;
         }
         if (vy < -ROPE_NODE_LIMIT)
         {
            vy = -ROPE_NODE_LIMIT;
         }
         rope->previous_x[node] = x;
         rope->previous_y[node] = y;
         rope->x[node] = (DeceptusFixed)(x + vx);
         rope->y[node] = (DeceptusFixed)(y + vy);
      }
      /* attached chains receive their single final solve after player integration. */
      if (!attached)
      {
         ropeSolve(engine, rope, 255, 0, 0);
         grabRopeMeasure(rope);
      }
      rope->settled = !attached;
      for (node = 0; rope->settled && node < rope->node_count; ++node)
      {
         rope->settled = before[0][node] == rope->x[node] && before[1][node] == rope->y[node] &&
                         before[2][node] == rope->previous_x[node] && before[3][node] == rope->previous_y[node];
      }
   }
}

void deceptusGrabRopePin(DeceptusEngine* engine, DeceptusU8 index, DeceptusU8 node, DeceptusFixed x, DeceptusFixed y)
{
   DeceptusGrabRope* rope;
   if (index >= engine->grab_ropes.count)
   {
      return;
   }
   rope = &engine->grab_ropes.ropes[index];
   if (!node || node >= rope->node_count)
   {
      return;
   }
   rope->settled = 0;
   ropeSolve(engine, rope, node, x, y);
   rope->previous_x[node] = x - engine->entities[0].velocity_x;
   rope->previous_y[node] = y - engine->entities[0].velocity_y;
   grabRopeMeasure(rope);
}
