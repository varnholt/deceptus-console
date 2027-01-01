/* the two loops of src/platform/smd/video/background.c that a scroll step runs for every cell it brings
 * into the window: a new edge column (loadEdgeColumn) and a new row (loadRow). each cell's pattern is
 * looked up in the tile cache as background.c's acquire does it. the compiled C spent about 1,000
 * cycles a cell, most of it moving its values between registers and the stack; these keep them in
 * registers. the rare cases (a row cursor that has to walk its row, a pattern that is not resident,
 * a pattern beyond the room's own) call background.c, so the cache takes the same slots in the same
 * order as the C did.
 *
 * registers in both loops:
 *    a2 the map, a4 the cache's hash, a5 its resident patterns, a0 its reference counts,
 *    a6 the cell being read, d3 the room's pattern count, d0-d2 scratch.
 * a call into C may change d0, d1, a0 and a1; a0 is loaded again after each. */

#include "backgroundlayout.h"

#define SAVED d2-d7/a2-a6
/* argument n on the stack below the saved registers and the return address; a word argument is the
   low half of its long. */
#define ARGUMENT(n) (11 * 4 + 4 + (n) * 4)
#define WORD_ARGUMENT(n) (ARGUMENT(n) + 2)
#define HASH_MASK_BYTES 8190

/* the slot of the pattern in d0 (1 .. pattern count - 1) into d2, with one more reference: the hash
   probe of hashFind, or acquireMissing below for a pattern that is not resident. */
.macro ACQUIRE references
   move.w   d0,d1
   mulu.w   #40503,d1
   lsr.w    #4,d1
   add.w    d1,d1
.Lprobe\@:
   move.w   (a4,d1.w),d2
   bmi.s    .Lmissing\@
   add.w    d2,d2
   cmp.w    (a5,d2.w),d0
   beq.s    .Lfound\@
   addq.w   #2,d1
   and.w    #HASH_MASK_BYTES,d1
   bra.s    .Lprobe\@
.Lfound\@:
   addq.w   #1,(a0,d2.w)
   lsr.w    #1,d2
   bra.s    .Ldone\@
.Lmissing\@:
   bsr      acquireMissing
   move.w   d0,d2
.Ldone\@:
.endm

/* the slot of the pattern in d0 into d2 as acquire takes it: slot 0 for pattern 0, background.c's
   acquire for a pattern at or past the room's pattern count, the probe otherwise. */
.macro ACQUIRE_CELL references
   tst.w    d0
   bne.s    .Lnumbered\@
   moveq    #0,d2
   bra      .Lacquired\@
.Lnumbered\@:
   cmp.w    d3,d0
   bcs.s    .Lroom\@
   and.l    #0xffff,d0
   move.l   d0,-(sp)
   jsr      smdTileAcquire
   addq.l   #4,sp
   move.w   d0,d2
   move.l   \references,a0
   bra      .Lacquired\@
.Lroom\@:
   ACQUIRE  \references
.Lacquired\@:
.endm

   .text
   .even

/* background.c's acquireMissing: a slot for the pattern in d0, which is not resident, with one
 * reference. the oldest slot of the free ring that nobody acquired again gives up its old pattern,
 * which leaves the hash by backward-shift deletion; the slot's tile is owed an upload. returns the
 * slot in d0, or 0 with smd_background_error 2 when the ring is empty or the hash is broken.
 * a4 the hash and a5 the resident patterns, at the start of the cache (backgroundlayout.h); a0 holds
 * the reference counts on return. changes d0, d1 and a1. */
acquireMissing:
   movem.l  d2-d6/a2,-(sp)
   move.w   d0,d4
   lea      CACHE_FREE_SLOTS(a5),a1
   lea      CACHE_REFERENCES(a5),a0
   lea      CACHE_PENDING(a5),a2
   move.w   CACHE_FREE_HEAD(a5),d2
   move.w   CACHE_FREE_COUNT(a5),d1
.Ltake:
   /* d3 the ring's oldest slot; a slot acquired again while queued leaves the ring here. */
   subq.w   #1,d1
   bcs      .Lring_empty
   move.w   d2,d0
   add.w    d0,d0
   move.w   (a1,d0.w),d3
   addq.w   #1,d2
   cmp.w    #CACHE_SLOTS,d2
   bcs.s    .Lhead
   moveq    #0,d2
.Lhead:
   bclr     #1,(a2,d3.w)
   move.w   d3,d0
   add.w    d0,d0
   tst.w    (a0,d0.w)
   bne.s    .Ltake
   move.w   d2,CACHE_FREE_HEAD(a5)
   move.w   d1,CACHE_FREE_COUNT(a5)
   /* d0 the slot's byte offset; its old pattern, if any, leaves the hash. */
   move.w   (a5,d0.w),d5
   cmp.w    #-1,d5
   beq.s    .Lclaim
   move.w   d5,d1
   mulu.w   #40503,d1
   lsr.w    #4,d1
   add.w    d1,d1
.Lold_probe:
   move.w   (a4,d1.w),d2
   bmi      .Lbroken
   add.w    d2,d2
   cmp.w    (a5,d2.w),d5
   beq.s    .Lold_found
   addq.w   #2,d1
   and.w    #CACHE_HASH_BYTES_MASK,d1
   bra.s    .Lold_probe
.Lold_found:
   cmp.w    d0,d2
   bne      .Lbroken
   /* d1 the hole, d2 the entry after it, d5 that entry's slot, d6 its home. an entry may fill the
      hole unless its home lies cyclically in (hole, next]. */
   move.w   d1,d2
.Lshift:
   addq.w   #2,d2
   and.w    #CACHE_HASH_BYTES_MASK,d2
   move.w   (a4,d2.w),d5
   bmi.s    .Lshifted
   move.w   d5,d6
   add.w    d6,d6
   move.w   (a5,d6.w),d6
   mulu.w   #40503,d6
   lsr.w    #4,d6
   add.w    d6,d6
   cmp.w    d2,d1
   bhi.s    .Lwrapped
   cmp.w    d1,d6
   bls.s    .Lfill
   cmp.w    d2,d6
   bhi.s    .Lfill
   bra.s    .Lshift
.Lwrapped:
   cmp.w    d1,d6
   bhi.s    .Lshift
   cmp.w    d2,d6
   bls.s    .Lshift
.Lfill:
   move.w   d5,(a4,d1.w)
   move.w   d2,d1
   bra.s    .Lshift
.Lshifted:
   move.w   #-1,(a4,d1.w)
   move.w   #-1,(a5,d0.w)
.Lclaim:
   /* the pattern's entry: the first empty one from its home. */
   move.w   d4,d1
   mulu.w   #40503,d1
   lsr.w    #4,d1
   add.w    d1,d1
.Lnew_probe:
   move.w   (a4,d1.w),d2
   bmi.s    .Lnew_found
   add.w    d2,d2
   cmp.w    (a5,d2.w),d4
   beq.s    .Lnew_found
   addq.w   #2,d1
   and.w    #CACHE_HASH_BYTES_MASK,d1
   bra.s    .Lnew_probe
.Lnew_found:
   move.w   d4,(a5,d0.w)
   /* queueUpload: the slot's tile goes up at the next commit. */
   bset     #0,(a2,d3.w)
   bne.s    .Lowed
   move.w   CACHE_UPLOAD_COUNT(a5),d2
   cmp.w    #CACHE_MAX_UPLOADS,d2
   bcc.s    .Lfull
   addq.w   #1,CACHE_UPLOAD_COUNT(a5)
   add.w    d2,d2
   lea      CACHE_UPLOADS(a5),a1
   move.w   d3,(a1,d2.w)
   bra.s    .Lcounted
.Lfull:
   move.b   #1,CACHE_RELOAD(a5)
   move.b   #1,smd_background_full
.Lcounted:
   add.w    #32,smd_background_dma_bytes
.Lowed:
   move.w   d3,(a4,d1.w)
   move.w   #1,(a0,d0.w)
   move.w   d3,d0
   movem.l  (sp)+,d2-d6/a2
   rts
.Lring_empty:
   move.w   d2,CACHE_FREE_HEAD(a5)
   clr.w    CACHE_FREE_COUNT(a5)
.Lbroken:
   move.b   #2,smd_background_error
   moveq    #0,d0
   movem.l  (sp)+,d2-d6/a2
   rts

/* DeceptusU16 smdTileAcquireMissing(DeceptusU16 pattern, void* cache)
 * acquireMissing above for background.c, with the cache (SmdBackgroundWork). */
   .global  smdTileAcquireMissing
smdTileAcquireMissing:
   movem.l  a4-a5,-(sp)
   move.l   16(sp),a5
   lea      CACHE_HASH(a5),a4
   move.w   14(sp),d0
   bsr      acquireMissing
   movem.l  (sp)+,a4-a5
   rts

/* void smdScrollColumn(DeceptusU16* map, void* cursors, const SmdRomBlob* blob, const DeceptusU16* hash,
 *                      const DeceptusU16* resident, DeceptusU16* references, DeceptusU16 x, DeceptusU16 top,
 *                      DeceptusU16 count, DeceptusU16 rows, DeceptusU16 pattern_count)
 * loadEdgeColumn's loop: count rows from top of column x into map (the column's entry of map row 0,
 * 64 entries a row, 32 rows), each through its row's cursor (cursors: row 0's cursor at this edge, 16
 * bytes a row). a row outside the room is empty. a cursor that does not hold the column walks its
 * row in background.c; a row it cannot read is skipped and flags smd_background_error.
 *    a3 the cursors, d7 x, d6 the row, d5 the rows left, d4 the room's rows. */
   .global  smdScrollColumn
smdScrollColumn:
   movem.l  SAVED,-(sp)
   move.l   ARGUMENT(0)(sp),a2
   move.l   ARGUMENT(1)(sp),a3
   move.l   ARGUMENT(3)(sp),a4
   move.l   ARGUMENT(4)(sp),a5
   move.l   ARGUMENT(5)(sp),a0
   move.w   WORD_ARGUMENT(6)(sp),d7
   move.w   WORD_ARGUMENT(7)(sp),d6
   move.w   WORD_ARGUMENT(8)(sp),d5
   move.w   WORD_ARGUMENT(9)(sp),d4
   move.w   WORD_ARGUMENT(10)(sp),d3
   subq.w   #1,d5
   bcs      .Lcolumn_done
.Lcolumn_row:
   cmp.w    d4,d6
   bcc      .Lcolumn_empty
   move.w   d6,d0
   and.w    #31,d0
   lsl.w    #4,d0
   lea      (a3,d0.w),a1
   /* the cursor holds this row, and the column lies in its run. */
   move.w   d6,d0
   addq.w   #1,d0
   cmp.w    4(a1),d0
   bne      .Lcolumn_walk
   move.w   d7,d1
   sub.w    6(a1),d1
   bcs      .Lcolumn_walk
   move.l   (a1),a6
   moveq    #0,d0
   move.b   (a6)+,d0
   bmi.s    .Lcolumn_repeat
   /* a literal run: code + 1 cells of 4 bytes. */
   cmp.w    d0,d1
   bhi      .Lcolumn_walk
   add.w    d1,d1
   add.w    d1,d1
   adda.w   d1,a6
   bra.s    .Lcolumn_cell
.Lcolumn_repeat:
   /* a repeat run: code - 127 copies of one cell. */
   sub.w    #127,d0
   cmp.w    d0,d1
   bcc      .Lcolumn_walk
.Lcolumn_cell:
   move.b   (a6)+,d0
   lsl.w    #8,d0
   move.b   (a6)+,d0
   ACQUIRE_CELL ARGUMENT(5)(sp)
   move.b   (a6)+,d0
   lsl.w    #8,d0
   move.b   (a6),d0
   or.w     d2,d0
.Lcolumn_put:
   move.w   d6,d1
   and.w    #31,d1
   lsl.w    #7,d1
   move.w   d0,(a2,d1.w)
.Lcolumn_next:
   addq.w   #1,d6
   dbra     d5,.Lcolumn_row
.Lcolumn_done:
   movem.l  (sp)+,SAVED
   rts
.Lcolumn_empty:
   moveq    #0,d0
   bra      .Lcolumn_put
.Lcolumn_walk:
   moveq    #0,d0
   move.w   d7,d0
   move.l   d0,-(sp)
   move.w   d6,d0
   move.l   d0,-(sp)
   move.l   ARGUMENT(2)+8(sp),-(sp)
   move.l   a1,-(sp)
   jsr      smdTileCursorCell
   lea      16(sp),sp
   move.l   ARGUMENT(5)(sp),a0
   move.l   d0,a6
   tst.l    d0
   bne      .Lcolumn_cell
   move.b   #1,smd_background_error
   bra      .Lcolumn_next

/* DeceptusU8 smdScrollRow(DeceptusU16* map, void* run, DeceptusU16 x, DeceptusU16 count, DeceptusU16 skip,
 *                         const DeceptusU16* hash, const DeceptusU16* resident, DeceptusU16* references,
 *                         DeceptusU16 pattern_count)
 * loadRow's loop over the window's columns inside the room: count cells read on from run (an
 * SmdCellRun, as cellRunNext reads it) into map (the row's 64 entries) at columns x & 63 on, except
 * column skip. returns 0 when the row's runs end early, 1 otherwise, and leaves run where it stopped.
 *    a3 the run's source, d7 x, d6 the cells left in the run, d5 the cells left, d4 the step from one
 *    cell to the next (4 in a literal run, 0 in a repeat). */
#define RUN_SOURCE 0
#define RUN_END 4
#define RUN_CELL 8
#define RUN_LEFT 12
#define RUN_LITERAL 14
   .global  smdScrollRow
smdScrollRow:
   movem.l  SAVED,-(sp)
   move.l   ARGUMENT(0)(sp),a2
   move.l   ARGUMENT(1)(sp),a1
   move.l   RUN_SOURCE(a1),a3
   move.l   RUN_CELL(a1),a6
   move.w   RUN_LEFT(a1),d6
   moveq    #0,d4
   tst.b    RUN_LITERAL(a1)
   beq.s    .Lrow_setup
   moveq    #4,d4
.Lrow_setup:
   move.w   WORD_ARGUMENT(2)(sp),d7
   move.w   WORD_ARGUMENT(3)(sp),d5
   move.l   ARGUMENT(5)(sp),a4
   move.l   ARGUMENT(6)(sp),a5
   move.l   ARGUMENT(7)(sp),a0
   move.w   WORD_ARGUMENT(8)(sp),d3
   subq.w   #1,d5
   bcs      .Lrow_done
.Lrow_cell:
   tst.w    d6
   bne      .Lrow_have
   /* the next run: code + 1 literal cells, or one cell repeated code - 127 times. */
   move.l   ARGUMENT(1)(sp),a1
   cmpa.l   RUN_END(a1),a3
   bcc      .Lrow_failed
   moveq    #0,d6
   move.b   (a3)+,d6
   move.l   a3,a6
   bmi      .Lrow_repeat
   addq.w   #1,d6
   moveq    #4,d4
   move.w   d6,d0
   add.w    d0,d0
   add.w    d0,d0
   adda.w   d0,a3
   bra      .Lrow_check
.Lrow_repeat:
   sub.w    #127,d6
   moveq    #0,d4
   addq.l   #4,a3
.Lrow_check:
   cmpa.l   RUN_END(a1),a3
   bhi      .Lrow_overrun
.Lrow_have:
   subq.w   #1,d6
   cmp.w    WORD_ARGUMENT(4)(sp),d7
   beq      .Lrow_advance
   move.b   (a6),d0
   lsl.w    #8,d0
   move.b   1(a6),d0
   ACQUIRE_CELL ARGUMENT(7)(sp)
   move.b   2(a6),d0
   lsl.w    #8,d0
   move.b   3(a6),d0
   or.w     d2,d0
   move.w   d7,d1
   and.w    #63,d1
   add.w    d1,d1
   move.w   d0,(a2,d1.w)
.Lrow_advance:
   adda.w   d4,a6
   addq.w   #1,d7
   dbra     d5,.Lrow_cell
.Lrow_done:
   move.l   ARGUMENT(1)(sp),a1
   move.l   a3,RUN_SOURCE(a1)
   move.l   a6,RUN_CELL(a1)
   move.w   d6,RUN_LEFT(a1)
   lsr.w    #2,d4
   move.b   d4,RUN_LITERAL(a1)
   moveq    #1,d0
   movem.l  (sp)+,SAVED
   rts
.Lrow_overrun:
   /* as cellRunNext: a run that passes the row's end leaves the reader at the end. */
   move.l   RUN_END(a1),RUN_SOURCE(a1)
   clr.w    RUN_LEFT(a1)
.Lrow_failed:
   moveq    #0,d0
   movem.l  (sp)+,SAVED
   rts
