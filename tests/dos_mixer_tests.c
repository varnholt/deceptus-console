/* the DOS port's software mixer (src/platform/dos/audio/mixer.h): cues play once at full volume, the
 * oldest of the cue voices gives way, a song note sounds at its pitch, and the 8-bit and 16-bit
 * outputs are equally loud. */
#include <assert.h>
#include <stdlib.h>
#include "mixer.h"

static DeceptusU8 block8[MIXER_BLOCK_SAMPLES];
static DeceptusI16 block16[MIXER_BLOCK_SAMPLES];

static void testCuePlaysOnce(void)
{
   static const DeceptusI8 data[] = {100, -100, 50, -50, 8, -8};
   SoundEffect effect = {data, sizeof(data)};
   DeceptusU16 index;
   mixerStart(0);
   mixerPlayEffect(&effect);
   mixerBlock16(block16);
   for (index = 0; index < sizeof(data); ++index)
   {
      assert(block16[index] == data[index] * SONG_VOLUME_MAX);
   }
   for (; index < MIXER_BLOCK_SAMPLES; ++index)
   {
      assert(block16[index] == 0);
   }
   mixerBlock8(block8);
   for (index = 0; index < MIXER_BLOCK_SAMPLES; ++index)
   {
      assert(block8[index] == 128);
   }
}

static void testOldestCueGivesWay(void)
{
   static const DeceptusI8 one[] = {10}, two[] = {20}, three[] = {40};
   SoundEffect first = {one, 1}, second = {two, 1}, third = {three, 1};
   mixerStart(0);
   mixerPlayEffect(&first);
   mixerPlayEffect(&second);
   mixerPlayEffect(&third);
   mixerBlock16(block16);
   assert(block16[0] == (20 + 40) * SONG_VOLUME_MAX);
}

/* a loop of 32 samples: a square wave whose period, at C-4 (8,363 Hz), is 32 * MIXER_RATE / 8,363 output samples. */
static const DeceptusI8 square[32] = {
   64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64, 64,
   -64, -64, -64, -64, -64, -64, -64, -64, -64, -64, -64, -64, -64, -64, -64, -64};
static const SongSample samples[1] = {{square, 32, 0, 32, 64, 0, 0}};
static DeceptusU8 keys[SONG_KEYS];
static const SongInstrument instruments[1] = {{keys, {0, 0, 0, 0, 0, 0, 0}, 0}};
/* C-4 (note 49) with instrument 1 in XM's packed cell form, then empty rows: the note is not
   restarted within the second the test listens. */
#define ROWS 64
static DeceptusU8 pattern[3 + ROWS - 1] = {0x83, 49, 1};
static const DeceptusU8* const patterns[1] = {pattern};
static const DeceptusU16 pattern_rows[1] = {ROWS};
static const DeceptusU8 orders[1] = {0};

static void emptyLaterRows(void)
{
   DeceptusU16 index;
   for (index = 3; index < sizeof(pattern); ++index)
   {
      pattern[index] = 0x80;
   }
}

static const Song song = {orders, patterns, pattern_rows, instruments, samples, 1, 1, 0, 6, 125, 1};

static void testNoteSoundsAtItsPitch(void)
{
   DeceptusU16 index, blocks;
   DeceptusU32 crossings, samples_seen;
   DeceptusI16 previous;
   double period, expected;
   mixerStart(&song);
   crossings = 0;
   samples_seen = 0;
   previous = 0;
   for (blocks = 0; blocks < 64; ++blocks)
   {
      mixerBlock16(block16);
      for (index = 0; index < MIXER_BLOCK_SAMPLES; ++index)
      {
         if ((previous < 0) && (block16[index] >= 0))
         {
            ++crossings;
         }
         if (block16[index] != 0)
         {
            previous = block16[index];
         }
         ++samples_seen;
      }
   }
   assert(crossings > 100);
   period = (double)samples_seen / crossings;
   expected = 32.0 * MIXER_RATE / 8363.0;
   assert(period > expected * 0.98 && period < expected * 1.02);
}

static void testOutputsEquallyLoud(void)
{
   DeceptusU16 index;
   mixerStart(&song);
   mixerBlock16(block16);
   mixerStart(&song);
   mixerBlock8(block8);
   for (index = 0; index < MIXER_BLOCK_SAMPLES; ++index)
   {
      assert(abs(((DeceptusI16)block8[index] - 128) * 256 - block16[index]) < 256);
   }
}

int main(void)
{
   emptyLaterRows();
   testCuePlaysOnce();
   testOldestCueGivesWay();
   testNoteSoundsAtItsPitch();
   testOutputsEquallyLoud();
   return 0;
}
