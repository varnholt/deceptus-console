#ifndef DOS_AUDIO_H
#define DOS_AUDIO_H
#include "deceptus/song.h"
#include "deceptus/soundcue.h"

/* music and sound cues through a Sound Blaster (SB 2.0, SB Pro or SB16, found from the BLASTER
 * variable). the card's interrupt mixes the next block (mixer.h), so the song keeps time while the
 * game loads a room or runs late. without a card, or with BLASTER unset, everything is silent and
 * these calls do nothing. */

/* finds and starts the card, playing the song from its start (a null song is silence); returns 1 when
 * a card plays, 0 when the game runs silent. undone at exit even when audioShutdown is not called. */
DeceptusU8 audioInit(const Song* song);
/* switches to another song from its start; a null song is silence. cues play on. */
void audioPlaySong(const Song* song);
/* starts the queued sound cues, then empties the queue. */
void audioPlayCues(SoundQueue* queue);
/* stops the card and gives back its interrupt and memory. */
void audioShutdown(void);

#endif
