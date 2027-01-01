/* the song as the outputs the shared player leaves after each tick (songstream.h). */
#include "songstream.h"
#include <string.h>
#include "../../../audio/songrules.h"

typedef char StreamChannelsMatch[(SONG_STREAM_CHANNELS <= SONG_CHANNELS_MAX) ? 1 : -1];

void songStreamStart(SongStreamPlayer* player, const Song* song)
{
   DeceptusU16 index;
   memset(player, 0, sizeof(*player));
   if (song == 0)
   {
      return;
   }
   for (index = 0; index < SMD_SONG_STREAMS; ++index)
   {
      if (smd_song_streams[index].song == song)
      {
         player->song = song;
         player->stream = &smd_song_streams[index];
         player->cursor = player->stream->data;
         player->bpm = player->stream->bpm;
         return;
      }
   }
}

/* one tick's changes, as tools/song_streams.py writes them. */
static void streamTick(SongStreamPlayer* player)
{
   const DeceptusU8* cursor;
   SongOutput* output;
   DeceptusU8 mask, flags;
   cursor = player->cursor;
   if (cursor == player->stream->end)
   {
      cursor = player->stream->loop;
   }
   if (*cursor & SMD_SONG_TICK_RUN)
   {
      player->left = (DeceptusU16)((cursor[1] << 8) | cursor[2]);
      player->back = cursor + 6;
      cursor = player->stream->loop + (((DeceptusU32)cursor[3] << 16) | ((DeceptusU16)cursor[4] << 8) | cursor[5]);
   }
   mask = *cursor++;
   if (mask & SMD_SONG_TICK_BPM)
   {
      player->bpm = *cursor++;
   }
   for (output = player->outputs; mask & 15; mask >>= 1, ++output)
   {
      if (!(mask & 1))
      {
         continue;
      }
      flags = *cursor++;
      if (flags & SMD_SONG_CHANGE_START)
      {
         output->sample = (*cursor == SMD_SONG_NO_SAMPLE) ? 0 : &player->song->samples[*cursor];
         ++cursor;
         output->offset = 0;
         if (flags & SMD_SONG_CHANGE_OFFSET)
         {
            output->offset = ((DeceptusU32)cursor[0] << 24) | ((DeceptusU32)cursor[1] << 16) | ((DeceptusU16)cursor[2] << 8) | cursor[3];
            cursor += 4;
         }
         output->started = 1;
      }
      if (flags & SMD_SONG_CHANGE_FREQUENCY)
      {
         output->frequency = player->stream->frequencies[(cursor[0] << 8) | cursor[1]];
         cursor += 2;
      }
      if (flags & SMD_SONG_CHANGE_VOLUME)
      {
         output->volume = *cursor++;
      }
   }
   if (player->left && !--player->left)
   {
      cursor = player->back;
   }
   player->cursor = cursor;
}

void songStreamAdvance(SongStreamPlayer* player, DeceptusU16 frame_rate)
{
   DeceptusU32 tick_cost;
   if (player->stream == 0)
   {
      return;
   }
   tick_cost = (DeceptusU32)frame_rate * TICKS_PER_BEAT_DENOMINATOR;
   player->tick_due += (DeceptusU32)player->bpm * TICKS_PER_BEAT_NUMERATOR * SONG_FRAME_RATE_SCALE;
   while (player->tick_due >= tick_cost)
   {
      player->tick_due -= tick_cost;
      streamTick(player);
   }
}
