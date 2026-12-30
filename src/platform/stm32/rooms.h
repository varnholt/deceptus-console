#ifndef STM32_ROOMS_H
#define STM32_ROOMS_H
#include "deceptus/adventure.h"
#include "video/roomgfx.h"

/* the room provider (include/deceptus/adventure.h) over the room image tools/build_stm32.py writes:
 * the MS-DOS port's room files ROOMnn.DRM and ROOMnn.GFX, one after the other, read where they are
 * (memory-mapped flash on the board), with nothing copied. */

/* 0 when the image is damaged. */
DeceptusU8 roomsOpen(const DeceptusU8* image, DeceptusU32 size);
const DeceptusRoom* roomsLoad(void* context, DeceptusU8 room);
const RoomGraphics* roomsGraphics(void);
/* counts room loads, so the renderer notices a new room. */
DeceptusU16 roomsLoadCount(void);
#endif
