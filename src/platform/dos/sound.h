#ifndef DOS_SOUND_H
#define DOS_SOUND_H
#include "deceptus/adventure.h"

/* the game's side of the sound: the main loop calls these, a sound backend implements them.
 * src/platform/dos/audio/ holds the Sound Blaster backend when it is built; without it
 * src/platform/dos/silent.c plays nothing. */

/* finds and starts the card (the BLASTER variable); 0 when the game stays silent. */
DeceptusU8 soundOpen(void);
/* stops the card and gives its interrupt and DMA channel back, before the program ends. */
void soundClose(void);
/* once per picture, after the ticks: starts the queued sound cues (and empties the queue) and follows
 * the game's music track. */
void soundUpdate(DeceptusAdventure* game);
#endif
