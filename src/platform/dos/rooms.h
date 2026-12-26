#ifndef DOS_ROOMS_H
#define DOS_ROOMS_H
#include "deceptus/adventure.h"
#include "video/roomgfx.h"

/* the room provider (include/deceptus/adventure.h): a room's simulation file ROOMS\ROOMnn.DRM and
 * its graphics file, read from disk when the player enters it. */
const DeceptusRoom* roomsLoad(void* context, DeceptusU8 room);
const RoomGraphics* roomsGraphics(void);
/* counts room loads, so the renderer notices a new room. */
DeceptusU16 roomsLoadCount(void);
void roomsRelease(void);
#endif
