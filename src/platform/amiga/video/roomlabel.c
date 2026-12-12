#include "roomlabel.h"
#include "opening_ui.h"

#include <string.h>

#define CHIP __attribute__((section(".MEMF_CHIP")))
#define NO_ROOM 255

static DeceptusU16 label_rows[AMIGA_UI_LABEL_ROWS * AMIGA_ROOM_LABEL_ROW_BYTES / 2] CHIP;
static DeceptusU8 label_room = NO_ROOM;

const DeceptusU16* amigaRoomLabelPicture(const DeceptusAdventure* game, DeceptusU8 may_rewrite)
{
   if (label_room == game->campaign.room_index)
   {
      return label_rows;
   }
   if (!may_rewrite)
   {
      return 0;
   }
   memset(label_rows, 0, sizeof(label_rows));
   /* screen pixel 0 is the first bit of the second fetched word. */
   amigaOpeningUiDrawRoomLabel(game, (DeceptusU8*)label_rows + 2, AMIGA_ROOM_LABEL_ROW_BYTES);
   label_room = game->campaign.room_index;
   return label_rows;
}
