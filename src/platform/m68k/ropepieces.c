/* the pieces of a grab rope, found in one pass along the rope for the 68000 systems' kept rope
   pieces (src/platform/amiga/video/ropecache.c, src/platform/smd/video/opening_sprites.h). */
#include "ropepieces.h"
#include "arith.h"
#include "deceptus/engine.h"
#include "deceptus/ropelink.h"

/* delta * remaining / link truncated toward zero, as grabRopeProduct and grabRopeQuotient work it out. */
static __inline__ DeceptusI32 linkShare(DeceptusI32 delta, DeceptusU16 remaining, DeceptusU16 link)
{
   DeceptusI32 product;
   if ((delta >= -32768L) && (delta <= 32767L) && (remaining <= 32767U))
   {
      product = arithMulS16((DeceptusI16)delta, (DeceptusI16)remaining);
   }
   else
   {
      product = delta * (DeceptusI32)remaining;
   }
   return arithDivS32U16(product, link);
}

DeceptusU8 ropePiecesFind(const DeceptusGrabRope* rope, RopePiece* pieces, DeceptusU8 capacity)
{
   RopePiece* piece;
   DeceptusU16 distance, length, covered, total, remaining, link;
   DeceptusU8 node, count;
   DeceptusI16 x0, y0, x1, y1, dx, dy;
   count = 0;
   /* deceptusGrabRopeLength: a rope on screen is enabled and has a length. */
   length = (DeceptusU16)((rope->total_length + 15) / 16);
   piece = pieces;
   node = 1;
   covered = 0;
   x0 = y0 = 0;
   for (distance = 0;; distance += covered)
   {
      /* the point distance px along the rope, as deceptusGrabRopePointFrom finds it from the last
         point's link on: the first link whose end it does not pass, a share of that link. */
      total = distance > 2047 ? 32752 : distance * 16;
      while (node < rope->node_count)
      {
         link = rope->cumulative_length[node] - rope->cumulative_length[node - 1];
         remaining = total - rope->cumulative_length[node - 1];
         if ((remaining <= link) && link)
         {
            break;
         }
         ++node;
      }
      if (node < rope->node_count)
      {
         x1 =
            deceptusFloor((DeceptusFixed)(rope->x[node - 1] + linkShare((DeceptusI32)rope->x[node] - rope->x[node - 1], remaining, link)));
         y1 =
            deceptusFloor((DeceptusFixed)(rope->y[node - 1] + linkShare((DeceptusI32)rope->y[node] - rope->y[node - 1], remaining, link)));
      }
      else
      {
         x1 = deceptusFloor(rope->x[rope->node_count - 1]);
         y1 = deceptusFloor(rope->y[rope->node_count - 1]);
      }
      if (count == capacity)
      {
         return (DeceptusU8)(capacity + 1);
      }
      if (distance == 0)
      {
         /* the knot hangs straight over the anchor. */
         piece->x = (DeceptusI16)(x1 - ROPE_LINK_CELL / 2);
         piece->y = (DeceptusI16)(y1 - ROPE_LINK_CELL / 2);
         piece->frame = ROPE_LINK_IMAGE_KNOT;
      }
      else
      {
         dx = (DeceptusI16)(x1 - x0);
         dy = (DeceptusI16)(y1 - y0);
         /* ropeLinkCell, inline; covered is never 0 here. */
         if (covered == ROPE_LINK_LENGTH)
         {
            piece->x = (DeceptusI16)(x1 - dx / 2 - ROPE_LINK_CELL / 2);
            piece->y = (DeceptusI16)(y1 - dy / 2 - ROPE_LINK_CELL / 2);
         }
         else
         {
            piece->x = (DeceptusI16)(x1 - (DeceptusI16)arithDivS32U16(arithMulS16(dx, ROPE_LINK_LENGTH), (DeceptusU16)(2 * covered)) -
                                     ROPE_LINK_CELL / 2);
            piece->y = (DeceptusI16)(y1 - (DeceptusI16)arithDivS32U16(arithMulS16(dy, ROPE_LINK_LENGTH), (DeceptusU16)(2 * covered)) -
                                     ROPE_LINK_CELL / 2);
         }
         piece->frame = ropeLinkAngle(dx, dy);
      }
      ++piece;
      ++count;
      if (distance >= length)
      {
         return count;
      }
      covered = ROPE_LINK_LENGTH;
      if (covered > length - distance)
      {
         covered = length - distance;
      }
      x0 = x1;
      y0 = y1;
   }
}
