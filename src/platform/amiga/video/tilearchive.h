#ifndef DECEPTUS_AMIGA_TILEARCHIVE_H
#define DECEPTUS_AMIGA_TILEARCHIVE_H

#include "amiga_native_assets.h"
#include "deceptus/types.h"

/* each 16x16 cell refers to four 8x8 dictionary tiles: rows outermost, one byte per plane. */
#define AMIGA_NATIVE_TILES_PER_BANK 32
#define AMIGA_NATIVE_TILE_BYTES (8 * AMIGA_NATIVE_PLANES)
#define AMIGA_NATIVE_MASK_BYTES 8
#define AMIGA_NATIVE_BANK_BYTES (AMIGA_NATIVE_TILES_PER_BANK * AMIGA_NATIVE_TILE_BYTES)
/* a foreground or animation cell number with this bit names a colour quad whose mask covers the
   whole cell; without it, a masked cell (0: nothing to draw). */
#define AMIGA_TILE_OPAQUE 0x8000U

typedef struct AmigaTileArchive
{
   const DeceptusU8* bytes;
   DeceptusU32 size, color_map, foreground_map, cell_table, quad_table, masked_table, color_table, mask_table, payload;
   /* cells: distinct colour quads, quads: distinct mask quads, masked: distinct (colour quad, mask quad)
      pairs. the renderer caches composed cells by these numbers. */
   DeceptusU16 width, height, columns, rows, colors, masks, cells, quads, masked;
} AmigaTileArchive;

/* bytes remain caller-owned for the lifetime of the archive. */
DeceptusU8 amigaTileArchiveInit(AmigaTileArchive* archive, const DeceptusU8* bytes, DeceptusU32 size);
/* the colour quad id of a 16x16 cell, below archive->cells; the caller checks the bounds. */
DeceptusU16 amigaTileArchiveCellId(const AmigaTileArchive* archive, DeceptusU16 column, DeceptusU16 row);
/* the four colour quarters of a colour quad, top-left first, read in place. */
const DeceptusU16* amigaTileArchiveQuadColors(const AmigaTileArchive* archive, DeceptusU16 cell);
/* the cell number of the static foreground of a 16x16 cell (see AMIGA_TILE_OPAQUE); 0 when the
   cell has no foreground. the caller checks the bounds. */
DeceptusU16 amigaTileArchiveForegroundId(const AmigaTileArchive* archive, DeceptusU16 column, DeceptusU16 row);
/* whether a foreground or animation cell number names a cell of the archive. */
DeceptusU8 amigaTileArchiveValidNumber(const AmigaTileArchive* archive, DeceptusU16 number);
/* the four colour and four mask quarters of masked cell masked (1 and up), top-left first. */
void amigaTileArchiveMaskedQuarters(const AmigaTileArchive* archive, DeceptusU16 masked, DeceptusU16* colors, DeceptusU16* masks);
/* mask_bank selects the one-plane mask dictionary instead of the five-plane colors. */
const DeceptusU8* amigaTileArchiveRawBank(const AmigaTileArchive* archive, DeceptusU8 mask_bank, DeceptusU16 bank);
DeceptusU8 amigaTileArchiveDecode(
   const AmigaTileArchive* archive,
   DeceptusU8 mask_bank,
   DeceptusU16 bank,
   DeceptusU8* destination,
   DeceptusU32 capacity
);

#endif
