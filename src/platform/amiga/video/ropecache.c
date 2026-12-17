#include "ropecache.h"
#include <string.h>
#include "arith.h"
#include "deceptus/engine.h"
#include "deceptus/ropelink.h"

/* room for a rope whose nodes lie up to a knot length apart; a rope with more pieces is drawn by
   the shared walk directly. */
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

/* delta * remaining / length truncated toward zero, as the shared point walk works it out
   (grabRopeProduct, grabRopeQuotient), with one call where the walk makes three. */
static __attribute__((noinline)) DeceptusI32 pointOffset(DeceptusI32 delta, DeceptusU16 remaining, DeceptusU16 length)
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
   return arithDivS32U16(product, length);
}

/* the point distance_px along an enabled rope, exactly as deceptusGrabRopePointFrom finds it from the
   link *node_hint on. */
static void ropePoint(const DeceptusGrabRope* rope, DeceptusU16 distance_px, DeceptusU8* node_hint, DeceptusI16* x, DeceptusI16* y)
{
   DeceptusU16 remaining, length;
   DeceptusU8 node;
   remaining = distance_px > 2047 ? 32752 : distance_px * 16;
   node = *node_hint;
   if (node < rope->node_count)
   {
      remaining -= rope->cumulative_length[node - 1];
   }
   for (; node < rope->node_count; ++node)
   {
      length = rope->cumulative_length[node] - rope->cumulative_length[node - 1];
      if (remaining <= length && length)
      {
         *node_hint = node;
         *x = deceptusFloor((DeceptusFixed)(rope->x[node - 1] + pointOffset((DeceptusI32)rope->x[node] - rope->x[node - 1], remaining, length)));
         *y = deceptusFloor((DeceptusFixed)(rope->y[node - 1] + pointOffset((DeceptusI32)rope->y[node] - rope->y[node - 1], remaining, length)));
         return;
      }
      remaining -= length;
   }
   *node_hint = rope->node_count;
   *x = deceptusFloor(rope->x[rope->node_count - 1]);
   *y = deceptusFloor(rope->y[rope->node_count - 1]);
}

/* one coordinate of ropeLinkCell's corner for a piece ending at end after delta that covers covered
   of full px (never 0 here), inline: as a call it would be another copy of the shared function. */
static DeceptusI16 cellCorner(DeceptusI16 end, DeceptusI16 delta, DeceptusU16 covered, DeceptusU16 full)
{
   if (covered == full)
   {
      return (DeceptusI16)(end - delta / 2 - ROPE_LINK_CELL / 2);
   }
   return (DeceptusI16)(end - (DeceptusI16)arithDivS32U16(arithMulS16(delta, (DeceptusI16)full), (DeceptusU16)(2 * covered)) -
                        ROPE_LINK_CELL / 2);
}

/* the pieces emitRopePieces emits for a rope on screen, without a call per point; more than the
   cache holds marks it overflowed. small: the points are the work. */
static __attribute__((noinline, optimize("Os"))) void recordPieces(const DeceptusGrabRope* rope, RopeCache* cache)
{
   RopePiece* piece;
   DeceptusU16 distance, length, covered, full;
   DeceptusU8 node, image;
   DeceptusI16 x0, y0, x1, y1;
   cache->piece_count = 0;
   cache->overflow = 0;
   /* deceptusGrabRopeLength: a rope on screen is enabled and has a length. */
   length = (DeceptusU16)((rope->total_length + 15) / 16);
   node = 1;
   ropePoint(rope, 0, &node, &x0, &y0);
   for (distance = 0; distance < length; distance += covered)
   {
      if (cache->piece_count == ROPE_PIECES_MAX)
      {
         cache->overflow = 1;
         return;
      }
      full = distance ? ROPE_LINK_LENGTH : ROPE_KNOT_LENGTH;
      covered = full;
      if (covered > length - distance)
      {
         covered = length - distance;
      }
      ropePoint(rope, distance + covered, &node, &x1, &y1);
      image = ropeLinkAngle((DeceptusI16)(x1 - x0), (DeceptusI16)(y1 - y0));
      if (distance == 0)
      {
         image = (DeceptusU8)(image + ROPE_LINK_IMAGE_KNOT);
      }
      piece = &cache->pieces[cache->piece_count++];
      piece->x = cellCorner(x1, (DeceptusI16)(x1 - x0), covered, full);
      piece->y = cellCorner(y1, (DeceptusI16)(y1 - y0), covered, full);
      piece->frame = image;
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
