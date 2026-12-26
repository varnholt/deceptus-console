/* the DOS software mixer (mixer.h). a voice steps through its sample in 1/4096 sample steps; the
 * product of a sample value and a volume comes from a table, which the 486 reads faster than it
 * multiplies. the song player is the shared one (src/audio/song.c): a block is one of its frames. */
#include "mixer.h"

#define POSITION_SHIFT 12
/* the display rate the song is stepped at, in 1/SONG_FRAME_RATE_SCALE Hz: one block. */
#define BLOCK_RATE ((DeceptusU16)((MIXER_RATE * (DeceptusU32)SONG_FRAME_RATE_SCALE) / MIXER_BLOCK_SAMPLES))
/* a voice at full volume adds up to +-8,192; the GBA's mixer brings a mix to 8 bits with this shift,
   and the 16-bit output keeps the same loudness with eight more bits. */
#define MIX_SHIFT_8 8
#define VOICES (SONG_CHANNELS_MAX + MIXER_EFFECT_VOICES)

typedef struct Voice
{
   const DeceptusI8* data;
   DeceptusU32 position, step, end, loop_length;
   DeceptusU8 volume;
} Voice;

static Voice voices[VOICES];
static SongPlayer player;
static DeceptusU8 next_effect_voice;
/* sample value times volume, by volume and by the sample value plus 128. */
static DeceptusI16 products[SONG_VOLUME_MAX + 1][256];
static DeceptusI32 sums[MIXER_BLOCK_SAMPLES];

static void fillProducts(void)
{
   DeceptusU16 volume, value;
   for (volume = 0; volume <= SONG_VOLUME_MAX; ++volume)
   {
      for (value = 0; value < 256; ++value)
      {
         products[volume][value] = (DeceptusI16)(((DeceptusI16)value - 128) * (DeceptusI16)volume);
      }
   }
}

static void startVoice(Voice* voice, const SongOutput* output)
{
   const SongSample* sample;
   sample = output->sample;
   if (sample == 0)
   {
      voice->data = 0;
      return;
   }
   voice->data = sample->data;
   voice->position = output->offset << POSITION_SHIFT;
   voice->end = sample->length << POSITION_SHIFT;
   voice->loop_length = sample->loop_length << POSITION_SHIFT;
}

static void applyOutputs(void)
{
   SongOutput* output;
   Voice* voice;
   DeceptusU8 channel;
   if (player.song == 0)
   {
      return;
   }
   for (channel = 0; channel < player.song->channels; ++channel)
   {
      output = &player.outputs[channel];
      voice = &voices[channel];
      if (output->started)
      {
         output->started = 0;
         startVoice(voice, output);
      }
      /* frequency / MIXER_RATE samples per output sample, in 1/4096. */
      voice->step = (output->frequency << (POSITION_SHIFT - SONG_FREQUENCY_SHIFT)) / MIXER_RATE;
      voice->volume = output->volume;
   }
}

/* adds count samples from position on into sums; no end check, so the loop is only the add. */
static DeceptusU32 mixRun(DeceptusI32* sum, const DeceptusI16* row, const DeceptusI8* data, DeceptusU32 position,
                          DeceptusU32 step, DeceptusU16 count)
{
   while (count >= 4)
   {
      sum[0] += row[data[position >> POSITION_SHIFT]];
      position += step;
      sum[1] += row[data[position >> POSITION_SHIFT]];
      position += step;
      sum[2] += row[data[position >> POSITION_SHIFT]];
      position += step;
      sum[3] += row[data[position >> POSITION_SHIFT]];
      position += step;
      sum += 4;
      count = (DeceptusU16)(count - 4);
   }
   while (count)
   {
      *sum++ += row[data[position >> POSITION_SHIFT]];
      position += step;
      --count;
   }
   return position;
}

/* adds the voice's next MIXER_BLOCK_SAMPLES samples into sums, in runs that end where the sample
 * does: there it loops back by its loop length, or stops. */
static void mixVoice(Voice* voice)
{
   const DeceptusI16* row;
   DeceptusU32 position, run;
   DeceptusI32* sum;
   DeceptusU16 left;
   row = products[voice->volume] + 128;
   position = voice->position;
   sum = sums;
   left = MIXER_BLOCK_SAMPLES;
   while (left)
   {
      if (position >= voice->end)
      {
         if (voice->loop_length == 0)
         {
            voice->data = 0;
            return;
         }
         do
         {
            position -= voice->loop_length;
         } while (position >= voice->end);
      }
      /* the samples before the position reaches the end; a still voice never does. */
      run = voice->step ? (voice->end - position + voice->step - 1) / voice->step : left;
      if (run > left)
      {
         run = left;
      }
      position = mixRun(sum, row, voice->data, position, voice->step, (DeceptusU16)run);
      sum += run;
      left = (DeceptusU16)(left - run);
   }
   voice->position = position;
}

static void mixSums(void)
{
   DeceptusU16 index;
   Voice* voice;
   songAdvance(&player, BLOCK_RATE);
   applyOutputs();
   for (index = 0; index < MIXER_BLOCK_SAMPLES; ++index)
   {
      sums[index] = 0;
   }
   for (voice = voices; voice < voices + VOICES; ++voice)
   {
      if ((voice->data != 0) && (voice->volume != 0))
      {
         mixVoice(voice);
      }
   }
}

void mixerBlock8(DeceptusU8* output)
{
   DeceptusU16 index;
   DeceptusI32 value;
   mixSums();
   for (index = 0; index < MIXER_BLOCK_SAMPLES; ++index)
   {
      value = sums[index] >> MIX_SHIFT_8;
      if (value > 127)
      {
         value = 127;
      }
      else if (value < -128)
      {
         value = -128;
      }
      output[index] = (DeceptusU8)(value + 128);
   }
}

void mixerBlock16(DeceptusI16* output)
{
   DeceptusU16 index;
   DeceptusI32 value;
   mixSums();
   for (index = 0; index < MIXER_BLOCK_SAMPLES; ++index)
   {
      value = sums[index];
      if (value > 32767)
      {
         value = 32767;
      }
      else if (value < -32768)
      {
         value = -32768;
      }
      output[index] = (DeceptusI16)value;
   }
}

void mixerPlaySong(const Song* song)
{
   DeceptusU8 channel;
   songStart(&player, song);
   for (channel = 0; channel < SONG_CHANNELS_MAX; ++channel)
   {
      voices[channel].data = 0;
   }
}

void mixerPlayEffect(const SoundEffect* effect)
{
   Voice* voice;
   if (effect->length == 0)
   {
      return;
   }
   voice = &voices[SONG_CHANNELS_MAX + next_effect_voice];
   next_effect_voice = (DeceptusU8)((next_effect_voice + 1) % MIXER_EFFECT_VOICES);
   voice->data = effect->data;
   voice->position = 0;
   voice->step = 1UL << POSITION_SHIFT;
   voice->end = effect->length << POSITION_SHIFT;
   voice->loop_length = 0;
   voice->volume = SONG_VOLUME_MAX;
}

void mixerStart(const Song* song)
{
   DeceptusU8 index;
   fillProducts();
   for (index = 0; index < VOICES; ++index)
   {
      voices[index].data = 0;
   }
   next_effect_voice = 0;
   mixerPlaySong(song);
}
