#ifndef DECEPTUS_AMIGA_GRAPHICS_H
#define DECEPTUS_AMIGA_GRAPHICS_H
#include "deceptus/mechanisms.h"

#define AMIGA_GRAPHICS_RESOURCES 1254

/* a room's frame and clip tables (format AN04): blitter frames are stored without the blitter's zero
   shift word and with one mask plane, unmirrored. hardware sprite frames lie apart in Chip RAM,
   uncompressed in channel order (see amigaGraphicsHardwareFrame). */
typedef struct AmigaGraphics
{
   const DeceptusU8 *world, *sprites, *sprite_tail;
   const DeceptusU16* hardware_frames;
   DeceptusU32 world_size, sprite_size, sprite_first_size, hardware_size;
   DeceptusU32 palette, clips, sprite_table;
   DeceptusU16 sprite_count, clip_count;
   DeceptusU16 resources[AMIGA_GRAPHICS_RESOURCES];
} AmigaGraphics;

typedef struct AmigaGraphicsClip
{
   DeceptusRect bounds;
   DeceptusU16 frames, frame_ticks, required_flags, forbidden_flags;
   DeceptusU8 plane;
   DeceptusU32 durations, map;
} AmigaGraphicsClip;

typedef struct AmigaGraphicsSprite
{
   DeceptusI16 trim_x, flip_trim_x, trim_y;
   DeceptusU16 width, height, row_bytes;
   DeceptusU32 offset, bytes;
   /* mirrored once when the frame is decoded into a cache. */
   DeceptusU8 flip;
   /* drawn by sprite DMA: pixels hold hardware sprite colours 1-15 (0 transparent). */
   DeceptusU8 hardware;
   /* a blitter frame without a visible pixel. */
   DeceptusU8 empty;
} AmigaGraphicsSprite;

/* where a room's frames were loaded: the blitter frames' first first_size bytes at sprites, the rest
   at tail; the hardware sprite frames apart, in Chip RAM. */
typedef struct AmigaGraphicsFrames
{
   const DeceptusU8 *sprites, *tail;
   DeceptusU32 sprite_size, first_size;
   const DeceptusU16* hardware;
   DeceptusU32 hardware_size;
} AmigaGraphicsFrames;

DeceptusU8 amigaGraphicsInit(AmigaGraphics* graphics, const DeceptusU8* world, DeceptusU32 world_size, const AmigaGraphicsFrames* frames);
DeceptusU8 amigaGraphicsPalette(const AmigaGraphics* graphics, DeceptusU16* palette);
/* the palette entries the thunderstorm lights (tools/storm_sky.py), stored after the palette: at most 32. */
DeceptusU8 amigaGraphicsStormEntries(const AmigaGraphics* graphics, DeceptusU8* entries, DeceptusU8* count);
DeceptusU8 amigaGraphicsClip(const AmigaGraphics* graphics, DeceptusU16 index, AmigaGraphicsClip* clip);
/* trim offsets retain both facings. */
DeceptusU8 amigaGraphicsSpriteInfo(const AmigaGraphics* graphics, DeceptusU16 resource, DeceptusU8 flip, AmigaGraphicsSprite* sprite);
/* the same for a frame record amigaGraphicsInit accepted, without its checks (resource below AMIGA_GRAPHICS_RESOURCES). */
DeceptusU8 amigaGraphicsAcceptedSpriteInfo(const AmigaGraphics* graphics, DeceptusU16 resource, DeceptusU8 flip, AmigaGraphicsSprite* sprite);
/* a decoded blitter frame: for every line its colour rows, then for every line its mask row once
   per plane, each row (row_bytes - 2) bytes. the blitter's zero shift word is not stored: a blit
   reads one word past each row and masks it away. returns the frame's bytes, long-aligned. */
DeceptusU32 amigaGraphicsSpriteFrameBytes(const AmigaGraphicsSprite* sprite);
DeceptusU8 amigaGraphicsSpriteDecode(
   const AmigaGraphics* graphics,
   const AmigaGraphicsSprite* sprite,
   DeceptusU8* destination,
   DeceptusU32 capacity
);
/* a hardware frame's channel words, unmirrored: per 16-pixel column an attached pair of channels
   (planes 0-1, then planes 2-3), each height lines of two words, one channel after another.
   0 when the frame is no hardware frame or lies outside the hardware frames. */
const DeceptusU16* amigaGraphicsHardwareFrame(const AmigaGraphics* graphics, const AmigaGraphicsSprite* sprite);
/* the frame records in place, AMIGA_GRAPHICS_RECORD_BYTES apart in the order resources[] indexes:
   each holds a frame as amigaGraphicsAcceptedSpriteInfo returns it facing right (flip 0). */
#define AMIGA_GRAPHICS_RECORD_BYTES 28
const DeceptusU8* amigaGraphicsFrameRecords(const AmigaGraphics* graphics);
/* a compact native frame as stored: `planes` colour rows per line for every line, then one mask
   row per line, each (row_bytes - 2) bytes, mirrored when sprite->flip is set (decoding a mirrored
   frame flips these 5 rows per line, not the 8 of the widened frame). returns its byte size, 0 on failure. */
DeceptusU32 amigaGraphicsSpriteCompact(
   const AmigaGraphics* graphics,
   const AmigaGraphicsSprite* sprite,
   DeceptusU8* destination,
   DeceptusU32 capacity
);
#endif
