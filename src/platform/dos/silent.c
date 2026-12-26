/* the silent sound backend (sound.h), for builds without src/platform/dos/audio/. */
#include "sound.h"
#include "deceptus/soundcue.h"

DeceptusU8 soundOpen(void)
{
   return 0;
}

void soundClose(void)
{
}

void soundUpdate(DeceptusAdventure* game)
{
   soundQueueClear(&game->sounds);
}
