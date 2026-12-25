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
#endif
