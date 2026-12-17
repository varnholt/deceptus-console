/* the renderer's per-sprite request (bobrequest.h) in 68000 assembler. it finishes the requests that
 * make up most of a picture's object list exactly as the full request in C would:
 *    - an anchor so far off screen that no frame of the room can show (returns 1, adds no bob);
 *    - a blitter frame: the next bob slot keeps the frame it held last picture, or takes the frame's
 *      record as it is stored (the record holds the frame as the bob uses it), then the bob is placed,
 *      culled and counted.
 *    - a hardware frame of the player's sprite object.
 * everything else (the worn item, the item icon, invalid requests and a full list) goes on to the
 * full request, with the arguments unchanged. only the scratch registers d0, d1, a0
 * and a1 are used.
 *
 * DeceptusU8 amigaRequestBob(void* requests, const DeceptusSpriteAppearance* appearance) */
#include "bobrequest.h"

#define REQUESTS 4(sp)
#define APPEARANCE 8(sp)

   .text
   .even
   /* ahead of the entry, where the short branches of the checks reach them. */
.Lfull:
   move.l   REQUESTS,a0
   move.l   BOB_REQUEST_FULL(a0),a0
   jmp      (a0)
.Lhidden:
   moveq    #1,d0
   rts

   .globl   amigaRequestBob
amigaRequestBob:
   move.l   APPEARANCE,a1
   move.l   REQUESTS,a0
   moveq    #0,d0
   move.b   APPEARANCE_FAMILY(a1),d0
   cmp.b    #BOB_REQUEST_HEADTORCH,d0
   beq.s    .Lfull
   cmp.b    #BOB_REQUEST_ITEM_ICON,d0
   beq.s    .Lfull
   cmp.b    #BOB_REQUEST_FAMILY_COUNT,d0
   bcc.s    .Lfull
   add.w    d0,d0
   move.w   BOB_REQUEST_FAMILIES(a0,d0.w),d0
   add.w    APPEARANCE_FRAME(a1),d0
   cmp.w    #BOB_REQUEST_RESOURCES,d0
   bcc.s    .Lfull
   move.l   BOB_REQUEST_NEXT(a0),d1
   cmp.l    BOB_REQUEST_END(a0),d1
   beq.s    .Lfull
   /* an anchor beyond the room's widest frame reach shows nothing. */
   move.w   APPEARANCE_X(a1),d1
   cmp.w    BOB_REQUEST_X_MAX(a0),d1
   bge.s    .Lhidden
   cmp.w    BOB_REQUEST_X_MIN(a0),d1
   ble.s    .Lhidden
   move.w   APPEARANCE_Y(a1),d1
   cmp.w    BOB_REQUEST_Y_MAX(a0),d1
   bge.s    .Lhidden
   cmp.w    BOB_REQUEST_Y_MIN(a0),d1
   ble.s    .Lhidden
   /* the player's sprite object keeps the hardware frame it showed last picture, and each bob slot
      the blitter frame it held: such a frame serves when it is this frame in this facing (the slots
      only ever hold blitter frames of the open room). */
   move.l   BOB_REQUEST_NEXT(a0),a0
   clr.b    BOB_KEPT(a0)
   move.l   a0,d1
   move.l   REQUESTS,a0
   move.l   BOB_REQUEST_HARDWARE(a0),a0
   cmp.w    BOB_RESOURCE(a0),d0
   bne.s    .Lslot
   move.b   APPEARANCE_FLIP(a1),d0
   cmp.b    BOB_FLIP(a0),d0
   beq.w    .Lsprite
   move.w   BOB_RESOURCE(a0),d0
.Lslot:
   move.l   d1,a0
   cmp.w    BOB_RESOURCE(a0),d0
   bne.s    .Lrecord
   move.b   APPEARANCE_FLIP(a1),d1
   cmp.b    BOB_FLIP(a0),d1
   beq.s    .Lframe
   /* otherwise the frame's record, unless the room lacks it. */
.Lrecord:
   move.l   REQUESTS,a1
   move.l   BOB_REQUEST_INDICES(a1),a1
   move.w   d0,d1
   add.w    d1,d1
   move.w   (a1,d1.w),d1
   cmp.w    #-1,d1
   beq.w    .Lfull
   mulu.w   #BOB_REQUEST_RECORD_BYTES,d1
   move.l   REQUESTS,a1
   move.l   BOB_REQUEST_RECORDS(a1),a1
   add.l    d1,a1
   tst.b    BOB_HARDWARE(a1)
   bne.w    .Lsprite_record
   move.w   d0,BOB_RESOURCE(a0)
   move.l   (a1)+,(a0)+
   move.l   (a1)+,(a0)+
   move.l   (a1)+,(a0)+
   move.l   (a1)+,(a0)+
   move.l   (a1)+,(a0)+
   move.l   (a1)+,(a0)+
   lea      -24(a0),a0
   move.l   APPEARANCE,a1
   move.b   APPEARANCE_FLIP(a1),BOB_FLIP(a0)
.Lframe:
   /* an empty frame saves, blits and restores nothing. */
   tst.b    BOB_EMPTY(a0)
   bne.s    .Lshown
   move.w   APPEARANCE_X(a1),d1
   tst.b    BOB_FLIP(a0)
   beq.s    .Lunflipped
   add.w    BOB_FLIP_TRIM_X(a0),d1
   bra.s    .Lplaced
.Lunflipped:
   add.w    BOB_TRIM_X(a0),d1
.Lplaced:
   move.w   d1,BOB_X(a0)
   move.w   APPEARANCE_Y(a1),d0
   add.w    BOB_TRIM_Y(a0),d0
   move.w   d0,BOB_Y(a0)
   /* wholly outside the screen: no bob. the sums are signed, as in C (N xor V is the true sign). */
   cmp.w    #320,d1
   bge.s    .Lshown
   add.w    BOB_WIDTH(a0),d1
   ble.s    .Lshown
   cmp.w    #224,d0
   bge.s    .Lshown
   add.w    BOB_HEIGHT(a0),d0
   ble.s    .Lshown
   move.l   REQUESTS,a1
   move.w   BOB_REQUEST_CAMERA_X(a1),d0
   add.w    d0,BOB_X(a0)
   move.w   BOB_REQUEST_CAMERA_Y(a1),d0
   add.w    d0,BOB_Y(a0)
   lea      BOB_BYTES(a0),a0
   move.l   a0,BOB_REQUEST_NEXT(a1)
#ifdef AMIGA_PERFCOUNT
   addq.l   #1,amiga_debug+28*4
#endif
.Lshown:
   moveq    #1,d0
   rts

/* a hardware frame: the player is one sprite object in screen coordinates (no save, blit or re-mask),
   the first of the picture; the frames are stored in sprite channel order, which the blitter cannot
   draw, so a later object with one stays hidden. a0 the player's object, holding the frame. */
.Lsprite:
   move.l   REQUESTS,a1
   tst.b    BOB_REQUEST_HARDWARE_USED(a1)
   bne.s    .Lsprite_hidden
   move.l   APPEARANCE,a1
   bra.s    .Lsprite_place
/* a1 the hardware frame's record, d0 its resource. */
.Lsprite_record:
   move.l   REQUESTS,a0
   tst.b    BOB_REQUEST_HARDWARE_USED(a0)
   bne.s    .Lsprite_hidden
   move.l   BOB_REQUEST_HARDWARE(a0),a0
   move.w   d0,BOB_RESOURCE(a0)
   move.l   (a1)+,(a0)+
   move.l   (a1)+,(a0)+
   move.l   (a1)+,(a0)+
   move.l   (a1)+,(a0)+
   move.l   (a1)+,(a0)+
   move.l   (a1)+,(a0)+
   lea      -24(a0),a0
   move.l   APPEARANCE,a1
   move.b   APPEARANCE_FLIP(a1),BOB_FLIP(a0)
.Lsprite_place:
   move.w   APPEARANCE_X(a1),d1
   tst.b    BOB_FLIP(a0)
   beq.s    .Lsprite_unflipped
   add.w    BOB_FLIP_TRIM_X(a0),d1
   bra.s    .Lsprite_placed
.Lsprite_unflipped:
   add.w    BOB_TRIM_X(a0),d1
.Lsprite_placed:
   move.w   d1,BOB_X(a0)
   move.w   APPEARANCE_Y(a1),d1
   add.w    BOB_TRIM_Y(a0),d1
   move.w   d1,BOB_Y(a0)
   move.l   REQUESTS,a1
   move.b   #1,BOB_REQUEST_HARDWARE_USED(a1)
   move.l   BOB_REQUEST_NEXT(a1),BOB_REQUEST_FRONT(a1)
.Lsprite_hidden:
   moveq    #1,d0
   rts
