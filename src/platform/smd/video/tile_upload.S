/* the commit's loop over the tiles the cache owes video memory (smdBackgroundCommit in background.c),
 * for the room's own tiles, packed as row codes (Writer.tile_rows in tools/smd_opening_assets.py).
 * a scroll step in a busy room sends forty of them at once. the compiled C spent about 1,000 cycles a
 * tile, most of them on the call, the checks and the video address; this keeps the loop's values in
 * registers and writes the rows unrolled. */

#include "backgroundlayout.h"

#define SAVED d2-d7/a2-a6
#define ARGUMENT(n) (11 * 4 + 4 + (n) * 4)
#define WORD_ARGUMENT(n) (ARGUMENT(n) + 2)
#define VDP_DATA 0xc00000
#define VDP_CONTROL_OFFSET 4

/* one row of the tile at a3 to the data port a0, by the next code in the top bits of d0: 1x a new
   row, 01 a zero row, 00 the row above again (d2). */
.macro ROW
   add.w    d0,d0
   bcc.s    .Lold\@
   add.w    d0,d0
   move.l   (a3)+,d2
   bra.s    .Lwrite\@
.Lold\@:
   add.w    d0,d0
   bcc.s    .Lwrite\@
   moveq    #0,d2
.Lwrite\@:
   move.l   d2,(a0)
.endm

   .text
   .even

/* DeceptusU16 smdUploadRoomTiles(SmdBackgroundWork* cache, const SmdRomBlob* patterns,
 *                                DeceptusU16 pattern_count)
 * every slot of the cache's upload list that still owes its tile: a room tile is written to video
 * memory and its debt cleared. a clip's tile (a pattern at or past pattern_count) keeps its debt and
 * moves to the front of the list for background.c; returns how many did. video memory must step by
 * 2 bytes a write.
 *    a5 the cache (its resident patterns first), a1 its pending flags, a2 the list, a0 the data port,
 *    d5 the tiles' data, a6 their group bases, a4 their offsets, d6 the group shift, d7 pattern_count,
 *    d4 the slots left, d3 the slot; on the stack, where the next clip slot goes. */
   .global  smdUploadRoomTiles
smdUploadRoomTiles:
   movem.l  SAVED,-(sp)
   move.l   ARGUMENT(0)(sp),a5
   move.l   ARGUMENT(1)(sp),a4
   move.w   WORD_ARGUMENT(2)(sp),d7
   move.l   BLOB_DATA(a4),d5
   move.l   BLOB_BASES(a4),a6
   moveq    #0,d6
   move.b   BLOB_GROUP_SHIFT(a4),d6
   move.l   BLOB_OFFSETS(a4),a4
   lea      CACHE_UPLOADS(a5),a2
   move.l   a2,-(sp)
   lea      CACHE_PENDING(a5),a1
   lea      VDP_DATA,a0
   move.w   CACHE_UPLOAD_COUNT(a5),d4
   bra      .Lnext
.Lslot:
   move.w   (a2)+,d3
   btst     #0,(a1,d3.w)
   beq      .Lnext
   move.w   d3,d0
   add.w    d0,d0
   move.w   (a5,d0.w),d0
   cmp.w    #-1,d0
   beq      .Lsent
   cmp.w    d7,d0
   bcc      .Lclip
   /* the slot's video address (slot * 32) as the control port takes it. */
   move.w   d3,d1
   lsl.w    #5,d1
   move.w   d1,d2
   and.w    #0x3fff,d1
   or.w     #0x4000,d1
   swap     d1
   rol.w    #2,d2
   and.w    #3,d2
   move.w   d2,d1
   move.l   d1,VDP_CONTROL_OFFSET(a0)
   /* the tile's packed rows: data + bases[pattern >> shift] + offsets[pattern]. */
   moveq    #0,d1
   move.w   d0,d1
   move.l   d1,d2
   lsr.l    d6,d1
   add.l    d1,d1
   add.l    d1,d1
   move.l   d5,a3
   adda.l   (a6,d1.l),a3
   add.l    d2,d2
   moveq    #0,d1
   move.w   (a4,d2.l),d1
   adda.l   d1,a3
   move.w   (a3)+,d0
   moveq    #0,d2
   ROW
   ROW
   ROW
   ROW
   ROW
   ROW
   ROW
   ROW
.Lsent:
   bclr     #0,(a1,d3.w)
.Lnext:
   dbra     d4,.Lslot
   move.l   (sp)+,d0
   lea      CACHE_UPLOADS(a5),a3
   sub.l    a3,d0
   lsr.l    #1,d0
   movem.l  (sp)+,SAVED
   rts
.Lclip:
   move.l   (sp),a3
   move.w   d3,(a3)+
   move.l   a3,(sp)
   bra      .Lnext
