#ifndef DECEPTUS_AMIGA_ROOMLABEL_H
#define DECEPTUS_AMIGA_ROOMLABEL_H
#include "deceptus/adventure.h"

/* the room name banner as its own one-plane picture in Chip RAM. the copper points every bitplane
   at it for the banner's rows, so the pages never draw, clear or restore the banner. one picture
   serves all pages: it is rewritten only while no display list shows it. */

/* bytes per row: 21 fetched words, the first one left of the display window (as the scroll pages). */
#define AMIGA_ROOM_LABEL_ROW_BYTES 42

/* the banner picture for the open room; 0 when it holds another room's banner and may_rewrite is 0. */
const DeceptusU16* amigaRoomLabelPicture(const DeceptusAdventure* game, DeceptusU8 may_rewrite);
#endif
