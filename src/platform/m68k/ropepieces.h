#ifndef ROPE_PIECES_H
#define ROPE_PIECES_H
#include "deceptus/grabrope.h"

/* a rope piece in world pixels: the pieces do not depend on the camera. */
typedef struct RopePiece
{
   DeceptusI16 x, y;
   DeceptusU8 frame;
} RopePiece;

/* the pieces emitRopePieces (src/game/ropelink.c) emits for a rope on screen, before the camera:
   the same points, angles and cells, in one pass along the rope instead of a walk with three calls
   per point. returns the number of pieces, or capacity + 1 when the rope has more than capacity. */
DeceptusU8 ropePiecesFind(const DeceptusGrabRope* rope, RopePiece* pieces, DeceptusU8 capacity);
#endif
