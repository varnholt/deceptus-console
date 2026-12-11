/* original counterparts: mechanisms/rope.cpp and mechanisms/grabrope.cpp. the per-tick motion of the
   grab ropes: the hot part, which a platform may replace as a whole (src/platform/amiga/mechanisms). */
#include "arith.h"
#include "deceptus/physics.h"
#include "deceptus/tickrate.h"
#include "grabropemotion.h"

/* the rope loses a tenth of its speed once a second. */
#define ROPE_DAMPING_TICKS DECEPTUS_TICKS_MS(1000)
/* a node moves less than one collision cell per tick (include/deceptus/physics.h). */
#define ROPE_NODE_LIMIT (DECEPTUS_FIXED(DECEPTUS_CELL_SIZE) - 1)

/* value / 256 truncated toward zero, as c division, without a 32-bit divide call. */
static DeceptusI32 dividedBy256(DeceptusI32 value)
{
   if (value < 0)
   {
      return -(DeceptusI32)((DeceptusU32)-value >> 8);
   }
   return (DeceptusI32)((DeceptusU32)value >> 8);
}

/* the point's lookups cover the cells from (x - one, y - one) to (x, y); cell numbers grow with the
   position, so those cells lie in the open area exactly when both corners do. */
static DeceptusU8 isInOpenArea(const DeceptusGrabRope* rope, DeceptusFixed x, DeceptusFixed y)
{
   return ((DeceptusI32)x - DECEPTUS_ONE >= rope->open_left) && ((DeceptusI32)x < rope->open_right) &&
          ((DeceptusI32)y - DECEPTUS_ONE >= rope->open_top) && ((DeceptusI32)y < rope->open_bottom);
}

/* clear of the moving solids near the rope, if there are any. */
static DeceptusU8 ropePointClearOfMechanisms(const DeceptusEngine* engine, const DeceptusGrabRope* rope, DeceptusFixed x, DeceptusFixed y)
{
   DeceptusRect point;
   if (rope->dynamic_solids == 0)
   {
      return 1;
   }
   point.x = deceptusFloor(x) - 1;
   point.y = deceptusFloor(y) - 1;
   point.width = 2;
   point.height = 2;
   return deceptusMechanismProjectileSolid(&engine->mechanisms, &point) == 0;
}

static DeceptusU8 ropePointClear(const DeceptusEngine* engine, const DeceptusGrabRope* rope, DeceptusFixed x, DeceptusFixed y)
{
   DeceptusI16 column, row, first_column, last_column, last_row;
   if (isInOpenArea(rope, x, y))
   {
      return ropePointClearOfMechanisms(engine, rope, x, y);
   }
   first_column = deceptusPositionCell(x - DECEPTUS_ONE);
   last_column = deceptusPositionCell(x);
   last_row = deceptusPositionCell(y);
   for (row = deceptusPositionCell(y - DECEPTUS_ONE); row <= last_row; ++row)
   {
      for (column = first_column; column <= last_column; ++column)
      {
         if (deceptusCell(engine->room, column, row) & DECEPTUS_SOLID)
         {
            return 0;
         }
      }
   }
   return ropePointClearOfMechanisms(engine, rope, x, y);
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

static void ropeMoveNode(const DeceptusEngine* engine, DeceptusGrabRope* rope, DeceptusU8 node, DeceptusFixed x, DeceptusFixed y)
{
   if (x != rope->x[node] && ropePointClear(engine, rope, x, rope->y[node]))
   {
      rope->x[node] = x;
   }
   if (y != rope->y[node] && ropePointClear(engine, rope, rope->x[node], y))
   {
      rope->y[node] = y;
   }
}

static void ropeSolve(DeceptusEngine* engine, DeceptusGrabRope* rope, DeceptusU8 pinned, DeceptusFixed pin_x, DeceptusFixed pin_y)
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
               ropeMoveNode(
                  engine, rope, node, (DeceptusFixed)(rope->x[node] - correction_x), (DeceptusFixed)(rope->y[node] - correction_y)
               );
            }
         }
         else if (node == pinned)
         {
            ropeMoveNode(
               engine, rope, previous, (DeceptusFixed)(rope->x[previous] + correction_x), (DeceptusFixed)(rope->y[previous] + correction_y)
            );
         }
         else
         {
            correction_x /= 2;
            correction_y /= 2;
            ropeMoveNode(
               engine, rope, previous, (DeceptusFixed)(rope->x[previous] + correction_x), (DeceptusFixed)(rope->y[previous] + correction_y)
            );
            ropeMoveNode(engine, rope, node, (DeceptusFixed)(rope->x[node] - correction_x), (DeceptusFixed)(rope->y[node] - correction_y));
         }
      }
   }
   if (pinned && pinned < rope->node_count)
   {
      rope->x[pinned] = pin_x;
      rope->y[pinned] = pin_y;
   }
}

void deceptusGrabRopesTick(DeceptusEngine* engine)
{
   DeceptusGrabRope* rope;
   DeceptusFixed x, y;
   DeceptusFixed before[4][DECEPTUS_GRAB_ROPE_NODES];
   DeceptusI16 vx, vy, gravity;
   DeceptusU8 index, node, damp, attached;
   for (index = 0; index < engine->grab_ropes.count; ++index)
   {
      rope = &engine->grab_ropes.ropes[index];
      if (!engine->mechanisms.states[rope->mechanism_index].enabled)
      {
         continue;
      }
      damp = ++rope->damping_ticks >= ROPE_DAMPING_TICKS;
      if (damp)
      {
         rope->damping_ticks = 0;
      }
      attached = engine->player_rope.attached && engine->player_rope.rope_index == index;
      /* at rest every velocity is zero, so damping changes nothing and gravity is undone by the
         solve: the tick reproduces its input exactly. only moving solids or a hold can disturb it. */
      if (rope->settled && !rope->dynamic_solids && !attached)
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
         vx = x - rope->previous_x[node];
         vy = y - rope->previous_y[node];
         if (damp)
         {
            vx -= vx / 10;
            vy -= vy / 10;
         }
         vy += gravity;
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
         ropeMoveNode(engine, rope, node, x + vx, y + vy);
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

