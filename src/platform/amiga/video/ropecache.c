#include "ropecache.h"
#include <string.h>
#include "arith.h"
#include "deceptus/engine.h"
#include "deceptus/ropelink.h"

/* room for the knot and a rope whose nodes lie up to a link apart; a rope with more pieces is drawn
   by the shared walk directly. */
#define ROPE_PIECES_MAX (DECEPTUS_GRAB_ROPE_NODES * 2 + 2)

/* a piece in world pixels: the pieces do not depend on the camera. */
typedef struct RopePiece
{
   DeceptusI16 x, y;
   DeceptusU8 frame;
} RopePiece;

typedef struct RopeCache
{
   DeceptusFixed x[DECEPTUS_GRAB_ROPE_NODES], y[DECEPTUS_GRAB_ROPE_NODES];
   /* fixed within a room, but another room's rope may stop on the same points with other lengths. */
   DeceptusU16 cumulative_length[DECEPTUS_GRAB_ROPE_NODES];
   DeceptusU8 node_count, valid, overflow;
   DeceptusU8 piece_count;
   RopePiece pieces[ROPE_PIECES_MAX];
} RopeCache;

static RopeCache caches[DECEPTUS_GRAB_ROPE_CAPACITY];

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

/* the pieces emitRopePieces emits for a rope on screen, in one pass along the rope instead of a walk
   with three calls per point: the same points, angles and cells. more pieces than the cache holds
   mark it overflowed. */
static __attribute__((noinline)) void recordPieces(const DeceptusGrabRope* rope, RopeCache* cache)
{
   RopePiece* piece;
   DeceptusU16 distance, length, covered, total, remaining, link;
   DeceptusU8 node;
   DeceptusI16 x0, y0, x1, y1, dx, dy;
   cache->piece_count = 0;
   cache->overflow = 0;
   /* deceptusGrabRopeLength: a rope on screen is enabled and has a length. */
   length = (DeceptusU16)((rope->total_length + 15) / 16);
   piece = cache->pieces;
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
      if (cache->piece_count == ROPE_PIECES_MAX)
      {
         cache->overflow = 1;
         return;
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
      ++cache->piece_count;
      if (distance >= length)
      {
         return;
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

static DeceptusU8 ropeUnchanged(const RopeCache* cache, const DeceptusGrabRope* rope)
{
   DeceptusU8 node;
   if (!cache->valid || (cache->node_count != rope->node_count))
   {
      return 0;
   }
   for (node = 0; node < rope->node_count; ++node)
   {
      if ((cache->x[node] != rope->x[node]) || (cache->y[node] != rope->y[node]) ||
          (cache->cumulative_length[node] != rope->cumulative_length[node]))
      {
         return 0;
      }
   }
   return 1;
}

static void recordRope(const DeceptusEngine* engine, DeceptusU8 index, RopeCache* cache)
{
   const DeceptusGrabRope* rope;
   rope = &engine->grab_ropes.ropes[index];
   recordPieces(rope, cache);
   memcpy(cache->x, rope->x, rope->node_count * sizeof(rope->x[0]));
   memcpy(cache->y, rope->y, rope->node_count * sizeof(rope->y[0]));
   memcpy(cache->cumulative_length, rope->cumulative_length, rope->node_count * sizeof(rope->cumulative_length[0]));
   cache->node_count = rope->node_count;
   cache->valid = !cache->overflow;
}

DeceptusU8 amigaRopeSprites(const DeceptusEngine* engine, DeceptusSpriteEmitter emit, void* context)
{
   DeceptusSpriteAppearance sprite;
   RopeCache* cache;
   DeceptusU8 rope, piece;
   sprite.family = SPRITE_ROPE_LINK;
   sprite.flip_x = 0;
   for (rope = 0; rope < engine->grab_ropes.count; ++rope)
   {
      if (!isRopeOnScreen(engine, rope))
      {
         continue;
      }
      cache = &caches[rope];
      if (!ropeUnchanged(cache, &engine->grab_ropes.ropes[rope]))
      {
         recordRope(engine, rope, cache);
      }
      if (!cache->valid)
      {
         /* more pieces than kept: the shared drawing emits them directly. */
         if (!emitRopePieces(engine, rope, emit, context))
         {
            return 0;
         }
         continue;
      }
      for (piece = 0; piece < cache->piece_count; ++piece)
      {
         sprite.x = (DeceptusI16)(cache->pieces[piece].x - engine->camera_x);
         sprite.y = (DeceptusI16)(cache->pieces[piece].y - engine->camera_y);
         sprite.frame = cache->pieces[piece].frame;
         if (!emit(context, &sprite))
         {
            return 0;
         }
      }
   }
   return 1;
}
