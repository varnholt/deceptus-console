#ifndef INSECT_H
#define INSECT_H
#include "deceptus/types.h"

/* a wall insect roams a rectangle: it walks one of eight directions for a while, rests, and walks
 * again. original counterpart: data/scripts/enemies/insect.lua. times are in 1/INSECT_TIME_ONE tick
 * so that a phase ending inside a tick hands the rest of that tick to the next phase, as the source
 * does; tools/enemies.py converts the placement's milliseconds for the platform's tick rate. */
#define INSECT_TIME_ONE 16
/* sprite sheet rows, in the source order: up, down, right, left, up/right, up/left, down/right,
 * down/left. each row holds four walking frames followed by five resting frames. */
#define INSECT_DIRECTION_COUNT 8
#define INSECT_FRAME_SIZE 24

typedef struct InsectSettings
{
   /* where the sprite centre may go, in sub-pixels: the rectangle inset by half a frame. */
   DeceptusFixed left, top, right, bottom;
   /* 1/256 sub-pixel per tick, along an axis and per axis on a diagonal. */
   DeceptusU16 axis_speed, diagonal_speed;
   /* duration ranges, minimum first, in 1/INSECT_TIME_ONE tick; every duration is positive. */
   DeceptusU16 walk_minimum, walk_maximum, rest_minimum, rest_maximum;
} InsectSettings;

typedef struct Insect
{
   DeceptusFixed x, y, destination_x, destination_y;
   DeceptusU16 remaining, elapsed, random_seed;
   DeceptusU8 direction, resting;
} Insect;

/* the insect appears at the centre of its rectangle and starts its first walk. */
void insectStart(Insect* insect, const InsectSettings* settings, DeceptusU16 random_seed);
/* one tick of walking or resting. */
void insectTick(Insect* insect, const InsectSettings* settings);
/* the sprite sheet column; the row is insect->direction. */
DeceptusU8 insectFrame(const Insect* insect);

#endif
