#ifndef DOS_CLOCK_H
#define DOS_CLOCK_H
#include "deceptus/types.h"

/* the game's clock: the timer chip's counter read through DJGPP's uclock, about a microsecond per
 * step, needing no interrupt. it counts in display frames of mode 13h (vga.h) so the pacing can treat
 * the 70 Hz display like any other (include/deceptus/pacing.h). */
void clockOpen(void);
/* display frames since clockOpen. */
DeceptusU32 clockFrames(void);
/* microseconds since clockOpen, for measurements. */
DeceptusU32 clockMicroseconds(void);
#endif
