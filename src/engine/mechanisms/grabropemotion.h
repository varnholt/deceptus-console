#ifndef GRAB_ROPE_MOTION_H
#define GRAB_ROPE_MOTION_H
/* shared between the grab rope's set-up and queries (grabrope.c) and its per-tick motion
   (grabropemotion.c, which a platform may replace as a whole). */
#include "deceptus/engine.h"

/* the room's player gravity per tick, at 60 Hz ticks. */
DeceptusI16 grabRopeGravity(const DeceptusEngine* engine);
/* left * right; a 16x16 product where both factors fit. */
DeceptusI32 grabRopeProduct(DeceptusI32 left, DeceptusI32 right);
/* a node's speed after a tick of the original's grab rope damping. */
DeceptusI16 grabRopeDamped(DeceptusI16 speed);
/* numerator / denominator truncated toward zero, as c division, for a positive denominator. */
DeceptusI32 grabRopeQuotient(DeceptusI32 numerator, DeceptusU16 denominator);
/* each node's distance along the rope from the anchor, and the rope's length. */
void grabRopeMeasure(DeceptusGrabRope* rope);

#ifdef PLATFORM_GRAB_ROPE_SOLVE
/* a platform whose cpu solves the rope faster defines PLATFORM_GRAB_ROPE_SOLVE on its compiler command
   line and provides these two, giving exactly the positions and lengths the portable code in
   grabropemotion.c gives for every rope. lengths holds each node's distance along the rope from the
   last measure; a platform may use it as a first guess. */
void platformGrabRopeSolve(
   DeceptusFixed* x,
   DeceptusFixed* y,
   const DeceptusU16* lengths,
   DeceptusU8 count,
   DeceptusFixed anchor_x,
   DeceptusFixed anchor_y,
   DeceptusU16 rest,
   DeceptusU8 pinned,
   DeceptusFixed pin_x,
   DeceptusFixed pin_y
);
/* fills lengths with each node's distance along the rope from the anchor; returns the rope's length. */
DeceptusU16 platformGrabRopeMeasure(const DeceptusFixed* x, const DeceptusFixed* y, DeceptusU16* lengths, DeceptusU8 count);
#endif
#endif
