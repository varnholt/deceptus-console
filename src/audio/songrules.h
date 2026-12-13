/* FastTracker 2's numbers for the song player (src/audio/song.c). plain #defines only, so a platform's
 * assembler player includes the same values (src/platform/amiga/audio/song.S). */
#ifndef SONG_RULES_H
#define SONG_RULES_H

/* XM's linear period of C-0 and of the note that plays at 8363 Hz (C-4), in 1/64 semitones. */
#define PERIOD_C0 7680
#define PERIOD_MIDDLE 4608
#define SEMITONE 64
/* periods outside this range would leave the frequency table's reach. */
#define PERIOD_MIN 1
#define PERIOD_MAX 7680
#define FADEOUT_START 32768
/* the display frames and the song's ticks (bpm * 2 / 5 per second) meet on this common scale. */
#define TICKS_PER_BEAT_NUMERATOR 2
#define TICKS_PER_BEAT_DENOMINATOR 5

/* a quarter sine wave of FT2's vibrato and tremolo, 0 .. 255, 32 values. */
#define SONG_SINE_VALUES                                                                                                         \
   0, 24, 49, 74, 97, 120, 141, 161, 180, 197, 212, 224, 235, 244, 250, 253, 255, 253, 250, 244, 235, 224, 212, 197, 180, 161, \
      141, 120, 97, 74, 49, 24

/* the volume change of FT2's multi retrigger (Rxy) by x: a step, or for 6, 7, 14 and 15 a scale; 16 values. */
#define SONG_RETRIGGER_STEPS 0, -1, -2, -4, -8, -16, 0, 0, 0, 1, 2, 4, 8, 16, 0, 0

#endif
