#ifndef DECEPTUS_PLAYERROPE_H
#define DECEPTUS_PLAYERROPE_H
#include "deceptus/types.h"

#define DECEPTUS_PLAYER_ROPE_HAND_OFFSET 20
/* the rope climb images (the frame count is a power of two): eight frames facing right, eight facing left, then the same with the sword on his back. */
#define DECEPTUS_PLAYER_ROPE_FRAMES 8
#define DECEPTUS_PLAYER_ROPE_SWORD_FIRST 16
#define DECEPTUS_PLAYER_ROPE_IMAGES 32

typedef struct DeceptusPlayerRope
{
   /* radius: how far his hands may be from the anchor, the rope above them and its slack, in sub-pixels.
      slide_speed: his speed down the rope after the catch, in 1/256 sub-pixels per tick. */
   DeceptusU16 radius, link_length, slide_speed;
   DeceptusU8 attached, rope_index, node_index, released_rope, regrab_ticks, grace_ticks;
   DeceptusU8 control_fraction, slide_fraction, brake_fraction_x, brake_fraction_y;
} DeceptusPlayerRope;

struct DeceptusEngine;
struct DeceptusInput;
void deceptusPlayerRopeReset(struct DeceptusEngine* engine);
DeceptusU8 deceptusPlayerRopeTick(struct DeceptusEngine* engine, const struct DeceptusInput* input);
#endif
