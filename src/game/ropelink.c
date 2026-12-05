/* original counterpart: the textured strip src/game/mechanisms/rope.cpp draws along its chain. the
 * consoles draw it as pre-turned straight pieces, picked without trigonometry. */
#include "deceptus/ropelink.h"
#include "deceptus/engine.h"
#include "deceptus/grabrope.h"
#include "arith.h"

/* ceil(log2(ROPE_LINK_ANGLES)): the search narrows the ROPE_LINK_ANGLES answers to one. */
#define SEARCH_STEPS 5

/* tan of the angles halfway between two piece images, in 1/256. */
static const DeceptusI16 angle_bounds[ROPE_LINK_ANGLES - 1] =
   {-2599, -844, -479, -312, -210, -137, -78, -25, 25, 78, 137, 210, 312, 479, 844, 2599};

/* the pieces span at most ROPE_KNOT_LENGTH pixels, and a rope point rounds by a pixel either way: the
 * directions of every drawn piece fit this square, whose answers are found once and kept. a search per
 * piece took a tenth of the 65816's time in the grab rope room. */
#define CACHED_REACH (ROPE_KNOT_LENGTH + 2)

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
   return ((DeceptusI32)x + length + ROPE_LINK_CELL > engine->camera_x) &&
          ((DeceptusI32)x - length - ROPE_LINK_CELL < (DeceptusI32)engine->camera_x + engine->video.width) &&
          ((DeceptusI32)y + length + ROPE_LINK_CELL > engine->camera_y) &&
          ((DeceptusI32)y - length - ROPE_LINK_CELL < (DeceptusI32)engine->camera_y + engine->video.height);
}

/* each piece runs between two points along the rope: the knot piece from the anchor, then plain
 * links, the last one ending at the rope's end. */
DeceptusU8 emitRopePieces(const DeceptusEngine* engine, DeceptusU8 rope, DeceptusSpriteEmitter emit, void* context)
{
   DeceptusSpriteAppearance piece;
   DeceptusU16 distance, length, covered, full;
   DeceptusU8 node, image;
   DeceptusI16 x0, y0, x1, y1, x, y;
   piece.family = SPRITE_ROPE_LINK;
   piece.flip_x = 0;
   length = deceptusGrabRopeLength(engine, rope);
   node = 1;
   deceptusGrabRopePointFrom(engine, rope, 0, &node, &x0, &y0);
   for (distance = 0; distance < length; distance += covered)
   {
      full = distance ? ROPE_LINK_LENGTH : ROPE_KNOT_LENGTH;
      covered = full;
      if (covered > length - distance)
      {
         covered = length - distance;
      }
      deceptusGrabRopePointFrom(engine, rope, distance + covered, &node, &x1, &y1);
      image = ropeLinkAngle((DeceptusI16)(x1 - x0), (DeceptusI16)(y1 - y0));
      if (distance == 0)
      {
         image = (DeceptusU8)(image + ROPE_LINK_IMAGE_KNOT);
      }
      ropeLinkCell(x0, y0, x1, y1, covered, full, &x, &y);
      piece.frame = image;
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

