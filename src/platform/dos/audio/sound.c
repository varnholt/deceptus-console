/* the Sound Blaster backend of the game's sound (../sound.h): the cues and the music track the game
 * asks for, played by the driver in audio.h. */
#include "../sound.h"
#include "audio.h"
#include "songs.h"

/* the track the card plays (include/deceptus/music.h numbering); it follows the game's. */
static DeceptusU8 music_track;

DeceptusU8 soundOpen(void)
{
   music_track = 0;
   return audioInit(0);
}

void soundClose(void)
{
   audioShutdown();
}

void soundUpdate(DeceptusAdventure* game)
{
   audioPlayCues(&game->sounds);
   if (game->music.track != music_track)
   {
      music_track = game->music.track;
      audioPlaySong(music_songs[music_track]);
   }
}
