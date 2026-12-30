#ifndef DOS_ROOMGFX_H
#define DOS_ROOMGFX_H
#include "deceptus/types.h"

/* one room's graphics file (tools/dos_assets.py): its palette, 8x8 tiles at one byte per pixel,
 * background and foreground maps, animated cells and sprite frames. the whole file stays in memory
 * while the player is in the room. the STM32 port reads the same files from flash. */

#define ROOMGFX_TILE_BYTES 64
#define ROOMGFX_LIGHT_LEVELS 4
#define ROOMGFX_SPRITE_LIGHT 1

typedef struct __attribute__((packed)) RoomClip
{
   DeceptusI16 x, y, width, height;
   DeceptusU16 frame_count, frame_ticks, required_flags, forbidden_flags;
   DeceptusU8 plane, reserved[3];
   DeceptusU32 durations, map;
} RoomClip;

typedef struct __attribute__((packed)) RoomSprite
{
   DeceptusU16 width, height;
   DeceptusI16 trim_x, flip_trim_x, trim_y;
   DeceptusU8 kind, reserved;
   DeceptusU32 pixels;
} RoomSprite;

typedef struct RoomGraphics
{
   const DeceptusU8* data;
   DeceptusU32 size;
   DeceptusU16 width, height, columns, rows, tile_count, resource_count, clip_count, storm_count;
   const DeceptusU8 *palette, *storm, *light, *tiles, *opaque, *sprite_pixels;
   const DeceptusU16 *background, *foreground;
   const RoomClip* clips;
   const RoomSprite* sprites;
} RoomGraphics;

/* takes a room's file of size bytes, which stays where it is while the room is shown; 0 when it is
   damaged. */
DeceptusU8 roomGraphicsOpen(RoomGraphics* graphics, const DeceptusU8* data, DeceptusU32 size);
void roomGraphicsRelease(RoomGraphics* graphics);
/* a resource's sprite frame, or 0 when the room has none for it. */
const RoomSprite* roomGraphicsSprite(const RoomGraphics* graphics, DeceptusU16 resource);
#endif
