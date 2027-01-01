/* the shared song player (src/audio/song.c) run on the build machine, tick by tick, for
   tools/song_streams.py: what the player's outputs hold after each tick, and the player's whole
   state, by which the script finds where the song starts to repeat. */
#include <string.h>
#include "deceptus/song.h"
#include "songs.h"

#ifdef _WIN32
#define TRACE_EXPORT __declspec(dllexport)
#else
#define TRACE_EXPORT
#endif

#define TRACE_CHANNELS 4
/* per channel: the sample's index (two bytes, 65535 for none), the offset and frequency (four bytes
   each), the volume and whether the sample restarted; then the player's bpm. little endian. */
#define TRACE_RECORD_BYTES (TRACE_CHANNELS * 12 + 1)

static void putLong(unsigned char* out, DeceptusU32 value)
{
   out[0] = (unsigned char)value;
   out[1] = (unsigned char)(value >> 8);
   out[2] = (unsigned char)(value >> 16);
   out[3] = (unsigned char)(value >> 24);
}

TRACE_EXPORT int songTraceRecordBytes(void)
{
   return TRACE_RECORD_BYTES;
}

TRACE_EXPORT int songTraceStateBytes(void)
{
   return (int)sizeof(SongPlayer);
}

TRACE_EXPORT int songTraceTracks(void)
{
   return MUSIC_TRACK_COUNT;
}

TRACE_EXPORT int songTraceBpm(int track)
{
   return music_songs[track] ? music_songs[track]->bpm : 0;
}

/* plays ticks ticks of the track's song from its start. a platform clears an output's started flag
   once it has started the sample; here that happens after every tick, so the flag marks the ticks
   that restart a sample. the state after a tick leaves the tick time out, which the caller owns. */
TRACE_EXPORT int songTrace(int track, int ticks, unsigned char* records, unsigned char* states)
{
   static SongPlayer player;
   const Song* song;
   SongOutput* output;
   unsigned char* record;
   int tick, index;
   song = music_songs[track];
   if ((song == 0) || (song->channels > TRACE_CHANNELS))
   {
      return 0;
   }
   memset(&player, 0, sizeof(player));
   songStart(&player, song);
   for (tick = 0; tick < ticks; ++tick)
   {
      songTick(&player);
      record = records + (long)tick * TRACE_RECORD_BYTES;
      for (index = 0; index < TRACE_CHANNELS; ++index)
      {
         output = &player.outputs[index];
         if (output->sample == 0)
         {
            record[0] = record[1] = 255;
         }
         else
         {
            record[0] = (unsigned char)(output->sample - song->samples);
            record[1] = (unsigned char)((output->sample - song->samples) >> 8);
         }
         putLong(record + 2, output->offset);
         putLong(record + 6, output->frequency);
         record[10] = output->volume;
         record[11] = output->started;
         output->started = 0;
         record += 12;
      }
      record[0] = player.bpm;
      player.tick_due = 0;
      memcpy(states + (long)tick * sizeof(player), &player, sizeof(player));
   }
   return 1;
}
