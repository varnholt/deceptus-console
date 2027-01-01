#ifndef SNES_SPRITES_H
#define SNES_SPRITES_H

/* sprites in two halves: preparation (sprites.c) builds the OAM shadow and stages tile and palette
 * transfers without video access, so on the SA-1 cartridge it runs on the SA-1; the S-CPU half
 * (sprites_commit.c) sets up OBJ video and performs the transfers. */
#include "../system/vram_dma.h"
#include "deceptus/adventure.h"

#define SNES_OBJ_PIECES 128
#define SNES_OBJ_OAM_BYTES 544
/* vblank lines the sprite commit needs, measured: about two for the check and the calls, palettes
   and oam about five, then the tile transfers (snesTransferEighths); plus a margin. */
#define SNES_COMMIT_FIXED_LINES 10
/* the vblank time of one tile transfer in eighths of a line: its bytes move at 170 a line, and it
   costs five eighths on top. */
#define snesTransferEighths(bytes) (((bytes) >> 5) + ((bytes) >> 6) + 5)
/* newly needed pieces the commit vblank takes; more are uploaded in vblanks of their own. */
#define SNES_DEFERRED_PIECES 8
/* tile transfer eighths of a line one vblank of its own takes, after the sdk's five lines of interrupt
   handler, within the 37 lines of vblank. */
#define SNES_PRELOAD_EIGHTHS (28 * 8)
/* bytes of one staging's tile buffer on the SA-1 cartridge: 64 pieces. */
#define SNES_SPRITE_TILE_BUFFER 8192

typedef struct SnesObjSlot
{
   DeceptusU16 resource;
   DeceptusU8 piece, valid, used, held, pending, next;
} SnesObjSlot;

/* what preparation hands to the transfers of one presentation. there are two, as for the
 * background: the preparation fills one while the S-CPU commits the other. */
#define SNES_SPRITE_STAGINGS 2
typedef struct SnesSpriteStaging
{
   /* the frame's object palettes in cgram order, so one transfer carries them all. palette_bytes
    * is zero when cgram holds them already, and the buffer is not filled then. */
   DeceptusU16 palette_buffer[8][16];
   DeceptusU16 palette_count, palette_bytes;
   /* the bytes of the oam's low table the commit writes: the entries this frame or the previous
    * one wrote. the others are hidden in oam already. */
   DeceptusU16 oam_bytes;
   /* both 64-byte halves of every newly needed piece, neighbours in video memory in one transfer:
    * on the SA-1 cartridge from copies in buffer, whose first buffer_used bytes are taken. */
   SnesVramDmaCommand tile_dma[SNES_OBJ_PIECES * 2];
   DeceptusU16 tile_dma_count, upload_bytes, buffer_used;
   /* vblank lines the tile transfers take, rounded up. */
   DeceptusU16 tile_lines;
   DeceptusU8* buffer;
   /* blank: tile pressure needs forced blank. forced_blank: the tiles go up without waiting for
    * vblank. deferred: few enough tiles for the commit vblank to carry them. */
   DeceptusU8 blank, forced_blank, deferred;
   /* the frame's oam. with a second cpu it is the copy below, since the next preparation rebuilds
    * the shadow while this staging is committed; without one it is the shadow itself. */
   const DeceptusU8* oam;
   DeceptusU8 oam_copy[SNES_OBJ_OAM_BYTES];
} SnesSpriteStaging;

/* the OAM shadow and the tile slots (shared with sprites_*.asm), the stagings, the frame counters. */
extern DeceptusU8 snes_obj_oam[SNES_OBJ_OAM_BYTES];
extern SnesObjSlot snes_obj_slots[SNES_OBJ_PIECES];
extern SnesSpriteStaging snes_sprite_stagings[SNES_SPRITE_STAGINGS];
extern DeceptusU16 snes_obj_count;
extern DeceptusU8 snes_sprite_overflow;

/* preparation: once per room, once per presentation, then staging of its transfers into one of
 * the stagings. */
void snesSpritesReset(void);
void snesSpritesPrepare(const DeceptusAdventure* game, const DeceptusFrame* frame);
void snesSpritesStage(DeceptusU8 staging);
/* vblank lines the commit of a staging needs (snesSpritesCommitLines), known at staging. */
DeceptusU16 snesSpritesStagedLines(DeceptusU8 staging);

/* S-CPU, on a staging the preparation is done with: OBJ video setup at room load; the tiles that
 * do not wait for the commit vblank (forced blank at tile pressure, then vblanks of their own);
 * the commit, which writes oam itself. */
void snesSpritesInitVideo(void);
void snesSpritesUploadTiles(DeceptusU8 staging);
void snesSpritesUploadTilesEarly(DeceptusU8 staging);
DeceptusU16 snesSpritesCommitLines(DeceptusU8 staging);
void snesSpritesCommitTransfers(DeceptusU8 staging);
/* the commit's palette and oam transfers (sprites_tables.asm). */
void snesObjRunTables(const DeceptusU8* palettes, DeceptusU16 palette_bytes, const DeceptusU8* oam, DeceptusU16 oam_bytes);

/* the prepared presentation, for the main loop and the emulator checks. */
DeceptusU8 snesSpritesBlank(DeceptusU8 staging);
DeceptusU8 snesSpritesOverflow(void);
DeceptusU16 snesSpritesUploadBytes(DeceptusU8 staging);
DeceptusU16 snesSpritesObjects(void);
DeceptusU16 snesSpritesPalettes(DeceptusU8 staging);

#endif
