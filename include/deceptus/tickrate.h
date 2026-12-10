#ifndef DECEPTUS_TICKRATE_H
#define DECEPTUS_TICKRATE_H

#include "arith.h"
#include "deceptus/types.h"

/* the simulation states its rates in real time - durations in milliseconds, speeds in sub-pixels
 * (1/DECEPTUS_ONE pixel) per second, accelerations in sub-pixels per second squared - and these
 * macros turn them into per-tick values for the platform's tick rate. a platform picks its rate
 * with DECEPTUS_TICK_HZ on the compiler command line; the content tools take the same rate.
 *
 * every value is written so that at 60 Hz the conversion gives exactly the per-tick value the
 * simulation was tuned with: 60 Hz builds behave identically. */
#ifndef DECEPTUS_TICK_HZ
#define DECEPTUS_TICK_HZ 60
#endif

/* whole ticks for a duration, rounded to nearest; a positive duration lasts at least one tick. */
#define DECEPTUS_TICKS_MS(ms) \
   (((ms) * (long)DECEPTUS_TICK_HZ + 500L) / 1000L ? ((ms) * (long)DECEPTUS_TICK_HZ + 500L) / 1000L : ((ms) > 0 ? 1L : 0L))

/* ticks for a duration in 1/60 s, rounded to nearest; unchanged at 60 Hz. */
#if DECEPTUS_TICK_HZ == 60
#define TICKS_FROM_SIXTIETHS(sixtieths) (sixtieths)
#else
#define TICKS_FROM_SIXTIETHS(sixtieths) (((sixtieths) * (long)DECEPTUS_TICK_HZ + 30L) / 60L)
#endif

/* sub-pixels per tick for a non-negative speed in sub-pixels per second, rounded to nearest. */
#define DECEPTUS_SPEED(per_second) (((per_second) + DECEPTUS_TICK_HZ / 2L) / (long)DECEPTUS_TICK_HZ)

/* 1/256 sub-pixel per tick, per tick, for a non-negative acceleration in sub-pixels per second
 * squared: accelerations need the fraction because one tick's share is small. */
#define DECEPTUS_ACCEL_256(per_second_squared) \
   (((per_second_squared) * 256L + (long)DECEPTUS_TICK_HZ * DECEPTUS_TICK_HZ / 2L) / ((long)DECEPTUS_TICK_HZ * DECEPTUS_TICK_HZ))

/* the frame an animation of `frames` frames per `seconds` seconds has reached after `ticks` ticks:
 * ticks * frames / (seconds * rate), for a 16-bit tick count. when a frame lasts a whole number of
 * ticks this is a division by a constant, otherwise a 16x16 product divided by a 16-bit value. */
#define DECEPTUS_CLOCK_FRAME(ticks, frames, seconds) \
   (((seconds) * (long)DECEPTUS_TICK_HZ) % (frames) == 0 \
       ? (DeceptusU16)((ticks) / (DeceptusU16)(((seconds) * (long)DECEPTUS_TICK_HZ) / (frames))) \
       : (DeceptusU16)arithDivU32U16(arithMulU16((ticks), (frames)), (DeceptusU16)((seconds) * DECEPTUS_TICK_HZ)))

/* whole sub-pixels a per-tick rate in 1/256 sub-pixel adds this tick; the fraction carries to the
 * next tick in *fraction. */
DeceptusI16 deceptusRateStep(DeceptusU8* fraction, DeceptusU16 per_tick_256);

#endif
