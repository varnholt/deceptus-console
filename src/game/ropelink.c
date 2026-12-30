/* original counterpart: the textured strip src/game/mechanisms/rope.cpp draws along its chain. the
 * consoles draw it as pre-turned straight pieces, picked without trigonometry. */
#include "deceptus/ropelink.h"
#include "arith.h"
#include "deceptus/engine.h"
#include "deceptus/grabrope.h"
#include "deceptus/mechanismparts.h"

/* ceil(log2(ROPE_LINK_ANGLES)): the search narrows the ROPE_LINK_ANGLES answers to one. */
#define SEARCH_STEPS 5

/* tan of the angles halfway between two piece images, in 1/256. */
static const DeceptusI16 angle_bounds[ROPE_LINK_ANGLES - 1] =
   {-2599, -844, -479, -312, -210, -137, -78, -25, 25, 78, 137, 210, 312, 479, 844, 2599};

/* the turned pieces span at most a link, and a rope point rounds by a pixel either way: the directions of
 * every drawn piece fit this square, whose answers are found once and kept. a search per piece took a
 * tenth of the 65816's time in the grab rope room. */
#define CACHED_REACH (ROPE_LINK_LENGTH + 2)

/* image + 1 per direction, with dy made non-negative as the search makes it; 0 when not found yet. */
static DeceptusU8 cached_angles[CACHED_REACH + 1][2 * CACHED_REACH + 1];

static DeceptusU8 searchAngle(DeceptusI16 dx, DeceptusI16 dy)
{
   DeceptusI32 across;
   DeceptusI16 down;
   DeceptusU8 low, high, middle, step;
   across = dx;
   down = dy;
   if (down < 0)
   {
      across = -across;
      down = (DeceptusI16)-down;
   }
   across <<= 8;
   /* the image is the number of bounds the direction lies at or beyond: a binary search over them,
    * since every comparison is a multiply. both factors are 16-bit; the primitive keeps gcc from
    * widening a constant-folded bound into a 32-bit library multiply. */
   low = 0;
   high = ROPE_LINK_ANGLES - 1;
   for (step = 0; step < SEARCH_STEPS; ++step)
   {
      if (low == high)
      {
         break;
      }
      middle = (DeceptusU8)((low + high) / 2);
      if (across < arithMulS16(down, angle_bounds[middle]))
      {
         high = middle;
      }
      else
      {
         low = (DeceptusU8)(middle + 1);
      }
   }
   return low;
}

DeceptusU8 ropeLinkAngle(DeceptusI16 dx, DeceptusI16 dy)
{
   DeceptusU8* cached;
   DeceptusI16 across, down;
   if ((dx < -CACHED_REACH) || (dx > CACHED_REACH) || (dy < -CACHED_REACH) || (dy > CACHED_REACH))
   {
      return searchAngle(dx, dy);
   }
   across = (dy < 0) ? (DeceptusI16)-dx : dx;
   down = (dy < 0) ? (DeceptusI16)-dy : dy;
   cached = &cached_angles[down][across + CACHED_REACH];
   if (*cached == 0)
   {
      *cached = (DeceptusU8)(searchAngle(dx, dy) + 1);
   }
   return (DeceptusU8)(*cached - 1);
}

void ropeLinkCell(
   DeceptusI16 x0,
   DeceptusI16 y0,
   DeceptusI16 x1,
   DeceptusI16 y1,
   DeceptusU16 covered,
   DeceptusU16 full,
   DeceptusI16* x,
   DeceptusI16* y
)
{
   DeceptusI16 dx, dy;
   dx = (DeceptusI16)(x1 - x0);
   dy = (DeceptusI16)(y1 - y0);
   if (covered == full)
   {
      /* every piece but the last: its centre is the middle of its points, without a division. */
      *x = (DeceptusI16)(x1 - dx / 2 - ROPE_LINK_CELL / 2);
      *y = (DeceptusI16)(y1 - dy / 2 - ROPE_LINK_CELL / 2);
      return;
   }
   if (covered == 0)
   {
      covered = 1;
   }
   /* the piece's centre lies half a full piece back from its end along the rope. */
   *x = (DeceptusI16)(x1 - (DeceptusI16)((DeceptusI32)dx * full / (2 * (DeceptusI32)covered)) - ROPE_LINK_CELL / 2);
   *y = (DeceptusI16)(y1 - (DeceptusI16)((DeceptusI32)dy * full / (2 * (DeceptusI32)covered)) - ROPE_LINK_CELL / 2);
}

/* a rope never reaches farther from its anchor than its length, and a piece's cell than ROPE_LINK_CELL
   around it: a rope wholly off screen draws nothing. */
DeceptusU8 isRopeOnScreen(const DeceptusEngine* engine, DeceptusU8 rope)
{
   DeceptusU16 length;
   DeceptusI16 x, y;
   DeceptusU8 node;
   length = deceptusGrabRopeLength(engine, rope);
   node = 1;
   if ((length == 0) || (deceptusGrabRopePointFrom(engine, rope, 0, &node, &x, &y) == 0))
   {
      return 0;
   }
   return isAreaOnScreen(
      engine,
      (DeceptusI32)x - length - ROPE_LINK_CELL,
      (DeceptusI32)y - length - ROPE_LINK_CELL,
      (DeceptusI32)x + length + ROPE_LINK_CELL,
      (DeceptusI32)y + length + ROPE_LINK_CELL
   );
}

/* the knot hangs straight over the anchor, then each link runs between two points along the rope,
 * the last one ending at the rope's end. */
DeceptusU8 emitRopePieces(const DeceptusEngine* engine, DeceptusU8 rope, DeceptusSpriteEmitter emit, void* context)
{
   DeceptusSpriteAppearance piece;
   DeceptusU16 distance, length, covered;
   DeceptusU8 node;
   DeceptusI16 x0, y0, x1, y1, x, y;
   piece.family = SPRITE_ROPE_LINK;
   piece.flip_x = 0;
   length = deceptusGrabRopeLength(engine, rope);
   node = 1;
   deceptusGrabRopePointFrom(engine, rope, 0, &node, &x0, &y0);
   piece.frame = ROPE_LINK_IMAGE_KNOT;
   piece.x = (DeceptusI16)(x0 - ROPE_LINK_CELL / 2 - engine->camera_x);
   piece.y = (DeceptusI16)(y0 - ROPE_LINK_CELL / 2 - engine->camera_y);
   if (!emit(context, &piece))
   {
      return 0;
   }
   for (distance = 0; distance < length; distance += covered)
   {
      covered = ROPE_LINK_LENGTH;
      if (covered > length - distance)
      {
         covered = length - distance;
      }
      deceptusGrabRopePointFrom(engine, rope, distance + covered, &node, &x1, &y1);
      ropeLinkCell(x0, y0, x1, y1, covered, ROPE_LINK_LENGTH, &x, &y);
      piece.frame = ropeLinkAngle((DeceptusI16)(x1 - x0), (DeceptusI16)(y1 - y0));
      piece.x = (DeceptusI16)(x - engine->camera_x);
      piece.y = (DeceptusI16)(y - engine->camera_y);
      if (!emit(context, &piece))
      {
         return 0;
      }
      x0 = x1;
      y0 = y1;
   }
   return 1;
}

/* one coordinate of the points along a rope link: start + delta * remaining / length, truncated
 * toward zero as deceptusGrabRopePointFrom computes it, kept as the quotient and remainder of
 * |delta| * remaining so that each further piece only adds its step. */
typedef struct RopeAxis
{
   DeceptusFixed start;
   DeceptusU16 magnitude, quotient, remainder, step_quotient, step_remainder;
   DeceptusU8 negative;
} RopeAxis;

static void ropeAxisStart(RopeAxis* axis, DeceptusFixed start, DeceptusI32 delta, DeceptusU16 remaining, DeceptusU16 length)
{
   DeceptusI32 product;
   axis->start = start;
   axis->negative = delta < 0;
   axis->magnitude = (DeceptusU16)(axis->negative ? -delta : delta);
   product = arithMulS16((DeceptusI16)axis->magnitude, (DeceptusI16)remaining);
   axis->quotient = (DeceptusU16)arithDivS32U16(product, length);
   axis->remainder = (DeceptusU16)(product - arithMulS16((DeceptusI16)axis->quotient, (DeceptusI16)length));
}

static void ropeAxisSetStep(RopeAxis* axis, DeceptusU16 step, DeceptusU16 length)
{
   DeceptusI32 product;
   product = arithMulS16((DeceptusI16)axis->magnitude, (DeceptusI16)step);
   axis->step_quotient = (DeceptusU16)arithDivS32U16(product, length);
   axis->step_remainder = (DeceptusU16)(product - arithMulS16((DeceptusI16)axis->step_quotient, (DeceptusI16)length));
}

static void ropeAxisAdvance(RopeAxis* axis, DeceptusU16 length)
{
   axis->quotient += axis->step_quotient;
   axis->remainder += axis->step_remainder;
   if (axis->remainder >= length)
   {
      axis->remainder -= length;
      ++axis->quotient;
   }
}

static DeceptusI16 ropeAxisPixel(const RopeAxis* axis)
{
   if (axis->negative)
   {
      return deceptusFloor((DeceptusFixed)(axis->start - (DeceptusI16)axis->quotient));
   }
   return deceptusFloor((DeceptusFixed)(axis->start + (DeceptusI16)axis->quotient));
}

/* whether every link's coordinate deltas and length fit the 16-bit products the stepping uses. */
static DeceptusU8 isRopeSteppable(const DeceptusGrabRope* chain)
{
   DeceptusI32 dx, dy;
   DeceptusU8 node;
   for (node = 1; node < chain->node_count; ++node)
   {
      dx = (DeceptusI32)chain->x[node] - chain->x[node - 1];
      dy = (DeceptusI32)chain->y[node] - chain->y[node - 1];
      if ((dx > 32767L) || (dx < -32767L) || (dy > 32767L) || (dy < -32767L) ||
          ((DeceptusU16)(chain->cumulative_length[node] - chain->cumulative_length[node - 1]) > 32767U))
      {
         return 0;
      }
   }
   return 1;
}

DeceptusU8 emitRopePiecesStepped(const DeceptusEngine* engine, DeceptusU8 rope, DeceptusSpriteEmitter emit, void* context)
{
   const DeceptusGrabRope* chain;
   DeceptusSpriteAppearance piece;
   RopeAxis axis_x, axis_y;
   DeceptusU16 distance, previous_distance, length, covered, total, previous_total, remaining, link, step;
   DeceptusU8 node, started;
   DeceptusI16 x, y, previous_x, previous_y, cell_x, cell_y;
   length = deceptusGrabRopeLength(engine, rope);
   chain = &engine->grab_ropes.ropes[rope];
   if ((length == 0) || !isRopeSteppable(chain))
   {
      return emitRopePieces(engine, rope, emit, context);
   }
   piece.family = SPRITE_ROPE_LINK;
   piece.flip_x = 0;
   node = 1;
   started = 0;
   step = 0;
   previous_total = 0;
   link = remaining = 0;
   previous_distance = 0;
   previous_x = previous_y = 0;
   /* the points at 0, then every ROPE_LINK_LENGTH and at the rope's end; the knot hangs at the first. */
   covered = 0;
   for (distance = 0; distance <= length; distance += covered)
   {
      total = (distance > 2047) ? 32752 : distance * 16;
      /* the link holding the point: the first whose end is not passed, as the shared walk. */
      while (node < chain->node_count)
      {
         link = chain->cumulative_length[node] - chain->cumulative_length[node - 1];
         remaining = total - chain->cumulative_length[node - 1];
         if ((remaining <= link) && (link != 0))
         {
            break;
         }
         ++node;
         started = 0;
      }
      if (node >= chain->node_count)
      {
         x = deceptusFloor(chain->x[chain->node_count - 1]);
         y = deceptusFloor(chain->y[chain->node_count - 1]);
      }
      else
      {
         if (started == 0)
         {
            ropeAxisStart(&axis_x, chain->x[node - 1], (DeceptusI32)chain->x[node] - chain->x[node - 1], remaining, link);
            ropeAxisStart(&axis_y, chain->y[node - 1], (DeceptusI32)chain->y[node] - chain->y[node - 1], remaining, link);
            started = 1;
            step = 0;
         }
         else
         {
            if ((DeceptusU16)(total - previous_total) != step)
            {
               step = total - previous_total;
               ropeAxisSetStep(&axis_x, step, link);
               ropeAxisSetStep(&axis_y, step, link);
            }
            ropeAxisAdvance(&axis_x, link);
            ropeAxisAdvance(&axis_y, link);
         }
         x = ropeAxisPixel(&axis_x);
         y = ropeAxisPixel(&axis_y);
      }
      previous_total = total;
      if (distance == 0)
      {
         piece.frame = ROPE_LINK_IMAGE_KNOT;
         cell_x = (DeceptusI16)(x - ROPE_LINK_CELL / 2);
         cell_y = (DeceptusI16)(y - ROPE_LINK_CELL / 2);
      }
      else
      {
         piece.frame = ropeLinkAngle((DeceptusI16)(x - previous_x), (DeceptusI16)(y - previous_y));
         ropeLinkCell(previous_x, previous_y, x, y, (DeceptusU16)(distance - previous_distance), ROPE_LINK_LENGTH, &cell_x, &cell_y);
      }
      piece.x = (DeceptusI16)(cell_x - engine->camera_x);
      piece.y = (DeceptusI16)(cell_y - engine->camera_y);
      if (!emit(context, &piece))
      {
         return 0;
      }
      if (distance >= length)
      {
         break;
      }
      covered = ROPE_LINK_LENGTH;
      if (covered > length - distance)
      {
         covered = length - distance;
      }
      previous_distance = distance;
      previous_x = x;
      previous_y = y;
   }
   return 1;
}
