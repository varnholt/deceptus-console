#ifndef DECEPTUS_PACING_H
#define DECEPTUS_PACING_H

#include "deceptus/tickrate.h"
#include "deceptus/types.h"

/* the simulation runs DECEPTUS_TICK_HZ ticks per second (include/deceptus/tickrate.h). a backend measures how many display
 * frames passed since its previous presentation and runs the number of ticks this returns, so the
 * game keeps its speed when drawing takes longer than a frame and on displays of another rate.
 *
 * time behind the limit is discarded rather than banked: catching it up would make every
 * following frame heavier (more ticks, more camera travel) and the game would never recover.
 * below DECEPTUS_TICK_HZ / max_ticks presentations per second the game slows down instead. a backend whose
 * renderer streams the background incrementally keeps max_ticks low: each extra tick is extra
 * camera travel that the next presentation has to draw.
 *
 * builds with DECEPTUS_PACING_LOCKED run exactly one tick per presentation. the emulator route
 * verifiers need that: they replay ordinary inputs tick for tick, and a presentation that runs
 * several ticks would apply an input change late. */
typedef struct DeceptusPacing
{
   DeceptusU16 phase;         /* display time not yet spent on a tick, in 1/(DECEPTUS_TICK_HZ x display_hz) s */
   DeceptusU16 dropped_ticks; /* ticks discarded by the limit since init, for diagnostics */
   DeceptusU8 display_hz;     /* 60 (NTSC) or 50 (PAL) */
   DeceptusU8 max_ticks;      /* most ticks one presentation may run */
} DeceptusPacing;

void deceptusPacingInit(DeceptusPacing* pacing, DeceptusU8 display_hz, DeceptusU8 max_ticks);

/* forgets banked time. call after a room load or any other pause the game must not make up for. */
void deceptusPacingReset(DeceptusPacing* pacing);

/* ticks to run for a presentation that came elapsed_frames display frames after the previous one. */
DeceptusU8 deceptusPacingTicks(DeceptusPacing* pacing, DeceptusU16 elapsed_frames);

/* how far the display has moved past the latest tick's end, in 1/256 tick: the fraction a picture
 * drawn now sits between that tick and the next (include/deceptus/renderblend.h). always 0 on a
 * display of the tick rate and in DECEPTUS_PACING_LOCKED builds. */
DeceptusU8 pacingTickFraction(const DeceptusPacing* pacing);

#endif
