#include "ropecache.h"
#include <string.h>
#include "arith.h"
#include "deceptus/engine.h"
#include "deceptus/ropelink.h"
#include "ropepieces.h"

/* room for the knot and a rope whose nodes lie up to a link apart; a rope with more pieces is drawn
   by the shared walk directly. */
#define ROPE_PIECES_MAX (DECEPTUS_GRAB_ROPE_NODES * 2 + 2)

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
   cache->piece_count = ropePiecesFind(rope, cache->pieces, ROPE_PIECES_MAX);
   cache->overflow = cache->piece_count > ROPE_PIECES_MAX;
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
