#ifndef DECEPTUS_GRABROPE_H
#define DECEPTUS_GRABROPE_H
#include "deceptus/types.h"

#define DECEPTUS_GRAB_ROPE_CAPACITY 2
#define DECEPTUS_GRAB_ROPE_NODES 24

typedef struct DeceptusGrabRope
{
   DeceptusFixed x[DECEPTUS_GRAB_ROPE_NODES], y[DECEPTUS_GRAB_ROPE_NODES];
   DeceptusFixed previous_x[DECEPTUS_GRAB_ROPE_NODES], previous_y[DECEPTUS_GRAB_ROPE_NODES];
   DeceptusU16 cumulative_length[DECEPTUS_GRAB_ROPE_NODES], total_length;
   DeceptusU8 mechanism_index, node_count;
   /* the last tick left every node where it was: a rope at rest is a fixed point of the tick. */
   DeceptusU8 settled;
   /* with PLATFORM_GRAB_ROPE_SOLVE: the nodes moved since cumulative_length and total_length were
      measured (grabRopesMeasureOwed). */
   DeceptusU8 lengths_owed;
} DeceptusGrabRope;

typedef struct DeceptusGrabRopeSet
{
   DeceptusGrabRope ropes[DECEPTUS_GRAB_ROPE_CAPACITY];
   DeceptusU8 count;
} DeceptusGrabRopeSet;

struct DeceptusEngine;
DeceptusU8 deceptusGrabRopesInit(struct DeceptusEngine* engine);
void deceptusGrabRopesTick(struct DeceptusEngine* engine);
void deceptusGrabRopePin(struct DeceptusEngine* engine, DeceptusU8 rope, DeceptusU8 node, DeceptusFixed x, DeceptusFixed y);
DeceptusU16 deceptusGrabRopeDistance(DeceptusI32 x, DeceptusI32 y);
#ifdef PLATFORM_GRAB_ROPE_SOLVE
/* only drawing reads a rope's lengths, so with PLATFORM_GRAB_ROPE_SOLVE they are measured when owed,
   once before a picture's rope is drawn instead of after every tick; the platform calls this after
   the last tick of a picture and before it draws the ropes. */
void grabRopesMeasureOwed(struct DeceptusEngine* engine);
#endif
DeceptusU16 deceptusGrabRopeLength(const struct DeceptusEngine* engine, DeceptusU8 rope);
DeceptusU8 deceptusGrabRopePointAt(
   const struct DeceptusEngine* engine,
   DeceptusU8 rope,
   DeceptusU16 distance_px,
   DeceptusI16* x,
   DeceptusI16* y
);
/* deceptusGrabRopePointAt for non-decreasing distances: *node_hint starts at 1 and carries the link
   where the previous point lay, so a pass along the rope does not walk it from the anchor each time. */
DeceptusU8 deceptusGrabRopePointFrom(
   const struct DeceptusEngine* engine,
   DeceptusU8 index,
   DeceptusU16 distance_px,
   DeceptusU8* node_hint,
   DeceptusI16* x,
   DeceptusI16* y
);
#endif
