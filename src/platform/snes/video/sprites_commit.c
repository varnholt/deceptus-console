/* the S-CPU half of the sprites: OBJ video setup and the transfers sprites.c staged. the stagings
 * may live in SA-1 BW-RAM, so they are reached through their 24-bit address. */
#include <snes.h>
#include "../system/ppu_timing.h"
#include "sprites.h"

/* the stagings by index from a table: indexing the array itself multiplies by the staging size in a
 * library routine, several times in every commit vblank. */
static SnesSpriteStaging* const staging_table[SNES_SPRITE_STAGINGS] = {&snes_sprite_stagings[0], &snes_sprite_stagings[1]};
typedef char SnesStagingTableComplete[(SNES_SPRITE_STAGINGS == 2) ? 1 : -1];

static SnesSpriteStaging* stagingAt(DeceptusU8 index)
{
   return staging_table[index];
}

void snesSpritesInitVideo(void)
{
   oamInitGfxAttr(0x6000, OBJ_SIZE8_L16);
   oamClear(0, 0);
}

void snesSpritesUploadTiles(DeceptusU8 index)
{
   SnesSpriteStaging* staging;
   DeceptusU16 first, count, eighths;
   staging = stagingAt(index);
   if (staging->blank)
   {
      setScreenOff();
   }
   if (staging->deferred)
   {
      return;
   }
   for (first = 0; first < staging->tile_dma_count; first += count)
   {
      count = 1;
      eighths = snesTransferEighths(staging->tile_dma[first].bytes);
      while ((first + count < staging->tile_dma_count) &&
             (eighths + snesTransferEighths(staging->tile_dma[first + count].bytes) <= SNES_PRELOAD_EIGHTHS))
      {
         eighths += snesTransferEighths(staging->tile_dma[first + count].bytes);
         ++count;
      }
      if (!staging->forced_blank)
      {
         snesWaitForVblank();
      }
      snesVramRunDma(&staging->tile_dma[first], count);
   }
   staging->tile_dma_count = 0;
   staging->tile_lines = 0;
}

/* the tiles of a staging that needs no forced blank, as soon as it is staged: a forced blank would
 * turn off the picture still showing. */
void snesSpritesUploadTilesEarly(DeceptusU8 index)
{
   if (!stagingAt(index)->forced_blank)
   {
      snesSpritesUploadTiles(index);
   }
}

DeceptusU16 snesSpritesCommitLines(DeceptusU8 index)
{
   const SnesSpriteStaging* staging;
   staging = stagingAt(index);
   return SNES_COMMIT_FIXED_LINES + staging->tile_lines;
}

/* every video transfer of the sprite commit: palettes, oam and the staged tiles the oam refers to,
   all in one vblank. */
void snesSpritesCommitTransfers(DeceptusU8 index)
{
   SnesSpriteStaging* staging;
   staging = stagingAt(index);
   snesObjRunTables((const DeceptusU8*)staging->palette_buffer, staging->palette_bytes, staging->oam, staging->oam_bytes);
   snesVramRunDma(staging->tile_dma, staging->tile_dma_count);
   staging->tile_dma_count = 0;
}

DeceptusU8 snesSpritesBlank(DeceptusU8 index)
{
   return stagingAt(index)->blank;
}

DeceptusU8 snesSpritesOverflow(void)
{
   const DeceptusU8* overflow;
   overflow = &snes_sprite_overflow;
   return *overflow;
}

DeceptusU16 snesSpritesUploadBytes(DeceptusU8 index)
{
   return stagingAt(index)->upload_bytes;
}

DeceptusU16 snesSpritesObjects(void)
{
   const DeceptusU16* count;
   count = &snes_obj_count;
   return *count;
}

DeceptusU16 snesSpritesPalettes(DeceptusU8 index)
{
   return stagingAt(index)->palette_count;
}
