#ifndef EXTRA_H
#define EXTRA_H
#include "deceptus/mechanisms.h"

/* the heart's main animation (extra_animations.json heart_regular): EXTRA_HEART_FRAMES frames of
 * EXTRA_HEART_FRAME_MS each, EXTRA_HEART_SIZE square, in the order of the shared sprite family. */
#define EXTRA_HEART_FRAMES 24
#define EXTRA_HEART_FRAME_MS 40
#define EXTRA_HEART_SIZE 48

/* every extra of the room starts at the first frame of its animation. */
void extrasInit(DeceptusMechanismSet* set);
/* one tick of every extra still lying in the room: it animates, and the player at bounds takes the
 * one he touches. returns the maximum health the extras taken this tick add (their value, in the
 * source's quarter hearts); 0 when none was taken. */
DeceptusU16 extrasTick(DeceptusMechanismSet* set, const DeceptusRect* player);
/* the image and room position of the extra at mechanism index. */
void extraPart(const DeceptusMechanismSet* set, DeceptusU16 index, DeceptusU8* image, DeceptusI16* x, DeceptusI16* y);

#endif
