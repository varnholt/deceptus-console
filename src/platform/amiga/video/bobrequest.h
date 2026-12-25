#ifndef DECEPTUS_AMIGA_BOBREQUEST_H
#define DECEPTUS_AMIGA_BOBREQUEST_H

/* the renderer's per-sprite request (src/platform/amiga/video/bobrequest.S): the common cases, a
   sprite off screen, a blitter frame or the player's hardware frame, run in 68000 assembler from a table the renderer readies per
   room and per picture and from the room's frame records (graphics.h), which hold each frame as the
   bob uses it. every other request goes on to the full request in C. the layouts below are shared
   with the assembler and checked by the renderer. */

/* AmigaBobRequests */
#define BOB_REQUEST_NEXT 0
#define BOB_REQUEST_END 4
#define BOB_REQUEST_FULL 8
#define BOB_REQUEST_X_MIN 12
#define BOB_REQUEST_X_MAX 14
#define BOB_REQUEST_Y_MIN 16
#define BOB_REQUEST_Y_MAX 18
#define BOB_REQUEST_CAMERA_X 20
#define BOB_REQUEST_CAMERA_Y 22
#define BOB_REQUEST_INDICES 24
#define BOB_REQUEST_RECORDS 28
#define BOB_REQUEST_HARDWARE 32
#define BOB_REQUEST_FRONT 36
#define BOB_REQUEST_HARDWARE_USED 40
#define BOB_REQUEST_FAMILIES 42
#define BOB_REQUEST_RECORD_BYTES 28

/* AmigaNativeBob and its AmigaGraphicsSprite */
#define BOB_TRIM_X 0
#define BOB_FLIP_TRIM_X 2
#define BOB_TRIM_Y 4
#define BOB_WIDTH 6
#define BOB_HEIGHT 8
#define BOB_FLIP 20
#define BOB_HARDWARE 21
#define BOB_EMPTY 22
#define BOB_X 24
#define BOB_Y 26
#define BOB_RESOURCE 28
#define BOB_KEPT 30
#define BOB_BYTES 32

/* DeceptusSpriteAppearance */
#define APPEARANCE_X 0
#define APPEARANCE_Y 2
#define APPEARANCE_FRAME 4
#define APPEARANCE_FAMILY 6
#define APPEARANCE_FLIP 7

/* constants of deceptus/appearance.h and graphics.h the assembler needs */
#define BOB_REQUEST_FAMILY_COUNT 32
#define BOB_REQUEST_HEADTORCH 17
#define BOB_REQUEST_ITEM_ICON 30
#define BOB_REQUEST_RESOURCES 1254

#ifndef __ASSEMBLER__
#include "deceptus/appearance.h"

struct AmigaNativeBob;

typedef struct AmigaBobRequests
{
   /* the next free bob slot and the end of the slots. */
   struct AmigaNativeBob *next, *end;
   /* the full request, for every request the assembler does not finish. */
   DeceptusSpriteEmitter full;
   /* an anchor outside these bounds shows no frame of the room (from the room's widest frame reach). */
   DeceptusI16 x_min, x_max, y_min, y_max;
   DeceptusI16 camera_x, camera_y;
   /* the room's record per resource (AmigaGraphics.resources, 65535 for none) and its frame records
      (amigaGraphicsFrameRecords). */
   const DeceptusU16* indices;
   const DeceptusU8* records;
   /* the player's hardware sprite object; the bob slot next when the picture's first took it (the bobs
      before it are drawn in front of the player) and whether one did. */
   struct AmigaNativeBob *hardware, *front;
   DeceptusU8 hardware_used;
   /* each family's first resource (amiga_sprite_families). */
   DeceptusU16 families[DECEPTUS_SPRITE_FAMILY_COUNT];
} AmigaBobRequests;

/* a DeceptusSpriteEmitter; its context is the AmigaBobRequests. */
DeceptusU8 amigaRequestBob(void* requests, const DeceptusSpriteAppearance* appearance);
#endif

#endif
