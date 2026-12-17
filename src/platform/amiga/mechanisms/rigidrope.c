/* the Amiga's grab rope: replaces src/engine/mechanisms/grabropemotion.c in the Amiga builds. the
   engine's rope is a chain of points solved twice per tick against the walls; on a stock A500 that
   cost a fifth of every picture in the rope room, and the A1200 at 50 ticks a second lost most of its
   late pictures to it. here the rope is one straight line from the anchor:
   free, its end swings as a pendulum; held, it runs through the player's hand. at rest its points
   are exactly the engine's, so a hanging rope is grabbed the same way. it does not touch walls.

   every node keeps its rest distance from the anchor in cumulative_length, so the rope's length and
   the drawn pieces along it stay fixed; a node's place on the line is that distance's share of the
   line, found once per rope. */
#include "../../../engine/mechanisms/grabropemotion.h"
#include "arith.h"
#include "deceptus/physics.h"
#include "deceptus/tickrate.h"

/* the rope loses a tenth of its speed once a second, as the engine's does. */
#define ROPE_DAMPING_TICKS DECEPTUS_TICKS_MS(1000)
/* the rope's end moves less than one collision cell per tick, as the engine's nodes do. */
#define ROPE_END_LIMIT (DECEPTUS_FIXED(DECEPTUS_CELL_SIZE) - 1)
/* a node's rest distance from the anchor as a share of the whole rope, in 1/SHARE_ONE. */
#define SHARE_BITS 12
#define SHARE_ONE (1 << SHARE_BITS)

typedef struct RopeShares
{
   /* the rest distances the shares were found for: another room's rope may have other ones. */
   DeceptusU16 lengths[DECEPTUS_GRAB_ROPE_NODES];
   DeceptusU16 shares[DECEPTUS_GRAB_ROPE_NODES];
   DeceptusU8 node_count;
} RopeShares;

static RopeShares rope_shares[DECEPTUS_GRAB_ROPE_CAPACITY];

static const DeceptusU16* ropeShares(DeceptusU8 index, const DeceptusGrabRope* rope)
{
   RopeShares* found;
   DeceptusU8 node;
   found = &rope_shares[index];
   for (node = 0; node < rope->node_count && found->node_count == rope->node_count; ++node)
   {
      if (found->lengths[node] != rope->cumulative_length[node])
      {
         break;
      }
   }
   if (node == rope->node_count && found->node_count == rope->node_count)
   {
      return found->shares;
   }
   found->node_count = rope->node_count;
   for (node = 0; node < rope->node_count; ++node)
   {
      found->lengths[node] = rope->cumulative_length[node];
      found->shares[node] = (DeceptusU16)arithDivU32U16((DeceptusU32)rope->cumulative_length[node] << SHARE_BITS, rope->total_length);
   }
   return found->shares;
}

/* origin + offset * share / SHARE_ONE; the product as grabRopeProduct finds it, inline: every node
   of a moving rope takes two each tick. */
static DeceptusFixed alongLine(DeceptusFixed origin, DeceptusI32 offset, DeceptusU16 share)
{
   DeceptusI32 product;
   if ((offset >= -32768L) && (offset <= 32767L) && (share <= 32767U))
   {
      product = arithMulS16((DeceptusI16)offset, (DeceptusI16)share);
   }
   else
   {
      product = offset * (DeceptusI32)share;
   }
   return (DeceptusFixed)(origin + (product >> SHARE_BITS));
}

static DeceptusI16 limitedSpeed(DeceptusI16 speed)
{
   if (speed > ROPE_END_LIMIT)
   {
      return ROPE_END_LIMIT;
   }
   if (speed < -ROPE_END_LIMIT)
   {
      return -ROPE_END_LIMIT;
   }
   return speed;
}

/* the nodes are collinear with the anchor: each one's distance along the rope is its distance from it. */
void grabRopeMeasure(DeceptusGrabRope* rope)
{
   DeceptusU8 node;
   for (node = 0; node < rope->node_count; ++node)
   {
      rope->cumulative_length[node] =
         deceptusGrabRopeDistance((DeceptusI32)rope->x[node] - rope->x[0], (DeceptusI32)rope->y[node] - rope->y[0]);
   }
   rope->total_length = rope->cumulative_length[rope->node_count - 1];
}

static void swingFreely(const DeceptusEngine* engine, DeceptusU8 index, DeceptusGrabRope* rope, DeceptusU8 damp)
{
   const DeceptusU16* shares;
   DeceptusI32 dx, dy;
   DeceptusFixed end_x, end_y;
   DeceptusI16 vx, vy;
   DeceptusU8 still;
   DeceptusU16 distance;
   DeceptusU8 last, node;
   last = (DeceptusU8)(rope->node_count - 1);
   end_x = rope->x[last];
   end_y = rope->y[last];
   vx = (DeceptusI16)(end_x - rope->previous_x[last]);
   vy = (DeceptusI16)(end_y - rope->previous_y[last]);
   still = vx == 0 && vy == 0;
   if (damp)
   {
      vx -= vx / 10;
      vy -= vy / 10;
   }
   vx = limitedSpeed(vx);
   vy = limitedSpeed((DeceptusI16)(vy + grabRopeGravity(engine)));
   /* the end moves on, then back onto the circle the rope's length allows around the anchor. */
   dx = (DeceptusI32)end_x + vx - rope->x[0];
   dy = (DeceptusI32)end_y + vy - rope->y[0];
   distance = deceptusGrabRopeDistance(dx, dy);
   if (distance)
   {
      dx = grabRopeQuotient(grabRopeProduct(dx, rope->total_length), distance);
      dy = grabRopeQuotient(grabRopeProduct(dy, rope->total_length), distance);
   }
   rope->previous_x[last] = end_x;
   rope->previous_y[last] = end_y;
   shares = ropeShares(index, rope);
   for (node = 1; node < rope->node_count; ++node)
   {
      rope->x[node] = alongLine(rope->x[0], dx, shares[node]);
      rope->y[node] = alongLine(rope->y[0], dy, shares[node]);
   }
   /* at rest the end falls by the gravity and returns to where it was: the tick changes nothing. */
   rope->settled = still && rope->x[last] == end_x && rope->y[last] == end_y;
}

void deceptusGrabRopesTick(DeceptusEngine* engine)
{
   DeceptusGrabRope* rope;
   DeceptusU8 index, damp;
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
      /* a held rope is placed by the player's hand after the player moved (deceptusGrabRopePin). */
      if (engine->player_rope.attached && engine->player_rope.rope_index == index)
      {
         rope->settled = 0;
         continue;
      }
      if (rope->settled)
      {
         continue;
      }
      swingFreely(engine, index, rope, damp);
   }
}

void deceptusGrabRopePin(DeceptusEngine* engine, DeceptusU8 index, DeceptusU8 node, DeceptusFixed x, DeceptusFixed y)
{
   DeceptusGrabRope* rope;
   const DeceptusEntity* player;
   DeceptusI32 dx, dy, beyond, reach;
   DeceptusU16 distance, held, share;
   DeceptusU8 other, last;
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
   player = &engine->entities[0];
   last = (DeceptusU8)(rope->node_count - 1);
   dx = (DeceptusI32)x - rope->x[0];
   dy = (DeceptusI32)y - rope->y[0];
   distance = deceptusGrabRopeDistance(dx, dy);
   held = rope->cumulative_length[node];
   /* up to the hand the nodes share the line to it as they share the rope up to the held node. */
   for (other = 1; other <= node; ++other)
   {
      share = (DeceptusU16)(other == node ? SHARE_ONE : arithDivU32U16((DeceptusU32)rope->cumulative_length[other] << SHARE_BITS, held));
      rope->x[other] = alongLine(rope->x[0], dx, share);
      rope->y[other] = alongLine(rope->y[0], dy, share);
   }
   /* past the hand the rope runs on in the same direction, its nodes at their rest spacing. */
   for (other = (DeceptusU8)(node + 1); other < rope->node_count && distance; ++other)
   {
      beyond = rope->cumulative_length[other] - held;
      rope->x[other] = (DeceptusFixed)(x + grabRopeQuotient(grabRopeProduct(dx, beyond), distance));
      rope->y[other] = (DeceptusFixed)(y + grabRopeQuotient(grabRopeProduct(dy, beyond), distance));
   }
   rope->previous_x[node] = x - player->velocity_x;
   rope->previous_y[node] = y - player->velocity_y;
   /* the end moves with the hand, faster by its greater distance from the anchor: let go, it swings on. */
   if (distance && node != last)
   {
      reach = (DeceptusI32)distance + rope->cumulative_length[last] - held;
      rope->previous_x[last] = (DeceptusFixed)(rope->x[last] - grabRopeQuotient(grabRopeProduct(player->velocity_x, reach), distance));
      rope->previous_y[last] = (DeceptusFixed)(rope->y[last] - grabRopeQuotient(grabRopeProduct(player->velocity_y, reach), distance));
   }
}
