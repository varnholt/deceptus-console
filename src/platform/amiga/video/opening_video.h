#ifndef DECEPTUS_AMIGA_OPENING_VIDEO_H
#define DECEPTUS_AMIGA_OPENING_VIDEO_H
#include "deceptus/adventure.h"

/* display frames per picture, one tick each at the machine's tick rate (tools/amiga_opening_assets.py):
   the A500 shows an even 25 pictures per second on a PAL display, the A1200 50. */
#ifndef AMIGA_FRAMES_PER_PICTURE
#define AMIGA_FRAMES_PER_PICTURE 2
#endif

/* startup and shutdown only: display memory taken from free Chip RAM before the room banks. */
DeceptusU8 amigaOpeningVideoAllocate(void);
void amigaOpeningVideoRelease(void);
DeceptusU8 amigaOpeningVideoDraw(const DeceptusAdventure* game, const DeceptusFrame* frame);
void amigaOpeningVideoSuspend(void);
void amigaOpeningVideoReset(void);
void amigaOpeningVideoClose(void);
DeceptusU32 amigaOpeningVideoFrames(void);
/* the display frame the next drawn picture shows from at the earliest: pictures keep an even rhythm. */
void amigaOpeningVideoShowAt(DeceptusU32 frame);
/* the display frame the latest drawn picture shows from (expected, while it still waits). */
DeceptusU32 amigaOpeningVideoShownFrame(void);
/* bytes of the room's message box file the renderer shows dialogues from; 0: none. */
DeceptusU32 amigaOpeningVideoMessageBoxBytes(DeceptusU8 room);
#endif
