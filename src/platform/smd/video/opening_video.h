#ifndef DECEPTUS_SMD_OPENING_VIDEO_H
#define DECEPTUS_SMD_OPENING_VIDEO_H

#include "smd_assets.h"

/* 16x16 sprite pieces take four tiles each. the crypt's crusher alone needs about 40 pieces, so
   with the player, head torch and beam 64 pieces ran out; the background cache gives up 64 tiles. */
#define SMD_OBJECT_TILES_PER_SLOT 4
#define SMD_WORLD_SLOTS 1088
#define SMD_OBJECT_FIRST SMD_WORLD_SLOTS
#define SMD_OBJECT_SLOTS 80
#define SMD_FONT_FIRST 1408
#if SMD_OBJECT_FIRST + SMD_OBJECT_SLOTS * SMD_OBJECT_TILES_PER_SLOT != SMD_FONT_FIRST
#error the sprite piece slots must end where the font begins
#endif

extern DeceptusU8 smd_graphics_error, smd_background_error, smd_background_full;
extern DeceptusU16 smd_background_dma_bytes, smd_background_uploads;

DeceptusU16 smdGraphicsTile(DeceptusU16 logical);
/* where a block's packed bytes start; the block after the last one gives the end of the data. */
const DeceptusU8* smdBlockStart(const SmdRomBlob* blob, DeceptusU16 block);
DeceptusU8 smdDecodeBlock(const SmdRomBlob* blob, DeceptusU16 block, DeceptusU8* destination);
/* a block of byte runs (unit 1) unpacked straight into video memory from tile on, as smdDecodeBlock
   followed by smdWriteTiles would; 0 (and smd_graphics_error) when the block cannot be read. */
DeceptusU8 smdUnpackTiles(const SmdRomBlob* blob, DeceptusU16 block, DeceptusU16 tile);
/* count tiles from data into video memory from tile on, written through the data port. */
void smdWriteTiles(const DeceptusU32* data, DeceptusU16 tile, DeceptusU16 count);
/* count words from data to video memory from address on, by the 68000; the auto-increment must be 2. */
void smdWriteWords(const DeceptusU16* data, DeceptusU16 address, DeceptusU16 count);
const DeceptusU8* smdCell(const SmdRomBlob* blob, DeceptusU16 row, DeceptusU16 column);
void smdBackgroundLoad(DeceptusU8 room);
void smdBackgroundSetFlags(DeceptusU16 flags);
void smdBackgroundPrepare(DeceptusI16 camera_x, DeceptusI16 camera_y);
void smdBackgroundCommit(void);

#endif
