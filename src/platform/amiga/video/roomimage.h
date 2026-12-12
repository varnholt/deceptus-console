#ifndef DECEPTUS_AMIGA_ROOMIMAGE_H
#define DECEPTUS_AMIGA_ROOMIMAGE_H
#include "deceptus/types.h"

/* the whole static scenery of the open room as one picture in Chip RAM, laid out like the display
   pages (per scanline one row of words per bitplane): on machines with Chip RAM to spare, scrolling
   copies stretches of it instead of composing cells. the A500 has no memory for it. */

/* startup, before the room banks: takes memory for the largest room only when the banks still fit. */
DeceptusU8 amigaRoomImageAllocate(void);
void amigaRoomImageRelease(void);
/* a room of columns x rows cells starts; 0 when there is no image memory or the room does not fit. */
DeceptusU8 amigaRoomImageBegin(DeceptusU16 columns, DeceptusU16 rows);
/* the first word of cell column, row (inside the room given to amigaRoomImageBegin). */
DeceptusU16* amigaRoomImageCell(DeceptusU16 column, DeceptusU16 row);
#endif
