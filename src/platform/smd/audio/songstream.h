/* the Mega Drive's song player: it reads each tick's outputs from the song's stream, which the build
 * traced from the shared player (tools/song_streams.py), instead of running the player. the outputs
 * are the shared player's, tick for tick. */
#ifndef SMD_SONG_STREAM_H
#define SMD_SONG_STREAM_H
#include "deceptus/song.h"
#include "smd_song_streams.h"

#define SONG_STREAM_CHANNELS 4

typedef struct SongStreamPlayer
{
   /* the song playing, or 0; its stream. */
   const Song* song;
   const SmdSongStream* stream;
   /* the next tick's bytes; inside a run of the loop's ticks, where the stream goes on after it and
      how many of its ticks are left. */
   const DeceptusU8 *cursor, *back;
   DeceptusU16 left;
   /* as in SongPlayer. */
   DeceptusU32 tick_due;
   DeceptusU8 bpm;
   SongOutput outputs[SONG_STREAM_CHANNELS];
} SongStreamPlayer;

/* as songStart and songAdvance. */
void songStreamStart(SongStreamPlayer* player, const Song* song);
void songStreamAdvance(SongStreamPlayer* player, DeceptusU16 frame_rate);

#endif
