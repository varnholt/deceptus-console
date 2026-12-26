#ifndef MECHANISM_PARTS_H
#define MECHANISM_PARTS_H
#include "deceptus/engine.h"

/* one sprite a mechanism shows: a frame of a shared sprite family (appearance.h) at a room position.
 * every platform draws mechanisms from these parts, so their layout is described once. */
typedef struct MechanismPart
{
   DeceptusU16 image;
   DeceptusI16 x;
   DeceptusI16 y;
   DeceptusU8 family;
} MechanismPart;

/* whether the room area from left, top up to right, bottom (both excluded) overlaps the screen:
 * every target leaves sprites outside its screen undrawn. */
DeceptusU8 isAreaOnScreen(const DeceptusEngine* engine, DeceptusI32 left, DeceptusI32 top, DeceptusI32 right, DeceptusI32 bottom);
/* whether none of the frames the mechanism at index can show reaches the screen: it then shows
 * nothing, and a picture can pass it without working out its parts. */
DeceptusU8 isMechanismOffScreen(const DeceptusEngine* engine, DeceptusU16 index);
/* how many parts the mechanism at index shows this frame; zero when it is hidden or has no sprite,
 * and for a spike ball entirely off screen. */
DeceptusU8 mechanismPartCount(const DeceptusEngine* engine, DeceptusU16 index);
/* one of those parts, part < mechanismPartCount. */
void mechanismPart(const DeceptusEngine* engine, DeceptusU16 index, DeceptusU8 part, MechanismPart* result);
/* mechanismSinglePart for the kinds that do not show one frame at their bounds. */
#define MECHANISM_NOT_SINGLE_PART 255
/* spike blocks and floor spikes, the most numerous mechanisms of a room, show at most one frame at their
 * bounds: how many parts they show (0 or 1), with that part, in one step instead of mechanismPartCount and
 * mechanismPart; MECHANISM_NOT_SINGLE_PART for the other kinds. */
DeceptusU8 mechanismSinglePart(const DeceptusEngine* engine, DeceptusU16 index, MechanismPart* result);

#endif
