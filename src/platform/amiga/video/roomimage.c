#include "roomimage.h"
#include "../system/system.h"
#include "amiga_native_assets.h"

/* one cell: 16 scanlines of one word per bitplane. */
#define CELL_WORDS (16 * AMIGA_NATIVE_PLANES)
/* what the image must leave of the largest Chip block: both room banks at their budget (on a machine
   with Chip RAM only, the non-chip bank comes out of Chip RAM as well) and room to spare. */
#define LEFT_FOR_BANKS (AMIGA_RESOURCE_CHIP_BYTES + 2 * AMIGA_RESOURCE_NORMAL_BYTES + 64UL * 1024)

static DeceptusU16* image;
static DeceptusU16 image_columns;

DeceptusU8 amigaRoomImageAllocate(void)
{
   if (amigaSystemLargest(1) >= AMIGA_ROOM_IMAGE_BYTES + LEFT_FOR_BANKS)
   {
      image = (DeceptusU16*)amigaSystemAllocate(AMIGA_ROOM_IMAGE_BYTES, 1);
   }
   return image != 0;
}

void amigaRoomImageRelease(void)
{
   amigaSystemFree(image, image ? AMIGA_ROOM_IMAGE_BYTES : 0);
   image = 0;
}

DeceptusU8 amigaRoomImageBegin(DeceptusU16 columns, DeceptusU16 rows)
{
   image_columns = columns;
   return image && ((DeceptusU32)columns * rows * CELL_WORDS * 2 <= AMIGA_ROOM_IMAGE_BYTES);
}

DeceptusU16* amigaRoomImageCell(DeceptusU16 column, DeceptusU16 row)
{
   return image + (DeceptusU32)row * CELL_WORDS * image_columns + column;
}
