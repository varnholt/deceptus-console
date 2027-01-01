/* ropePiecesFind (ropepieces.h) in 68000 assembler, for the Mega Drive: the pieces of a grab rope for
 * its kept rope sprites. it follows ropePiecesFindReference in ropepieces.c step by step, with the
 * rope's point, the node walk and the piece in registers; the compiled C spent most of its time on
 * 32-bit index and sign work around the two divisions per point. a point whose numbers leave the
 * 68000's 16-bit divide (a link longer than 2,047 pixels, nodes 2,048 pixels apart, a quotient that
 * overflows) hands the whole rope to the C, which gives the same pieces. ropepieces.c checks the
 * offsets and constants below against the C structures. */

#define SAVED d2-d7/a2-a6
#define LOCALS 6
#define ARGUMENT(n) (11 * 4 + LOCALS + 4 + (n) * 4)
/* DeceptusGrabRope: x[24], y[24], the previous points, cumulative_length[24], total_length, the
   mechanism's index, node_count. */
#define ROPE_Y 48
#define ROPE_CUMULATIVE 192
#define ROPE_TOTAL 240
#define ROPE_NODE_COUNT 243
/* RopePiece: x, y, frame. */
#define PIECE_Y 2
#define PIECE_FRAME 4
#define PIECE_SIZE 6
/* ropelink.h */
#define LINK_LENGTH 8
#define HALF_CELL 12
#define IMAGE_KNOT 17
/* ropePiecesInit's table: rows of dy 0 .. ANGLE_REACH, each dx -ANGLE_REACH .. ANGLE_REACH. */
#define ANGLE_REACH 10
/* the locals: the last point, then the capacity. */
#define X0 0
#define Y0 2
#define CAPACITY 4

/* registers: a3 the rope, a4 the next piece, a6 the cumulative lengths, a2 the node count,
   a5 the point's dy while the angle is found; d2 the distance along the rope in pixels, d3 the
   length the piece covers, d4 the node, d5 the piece count, d6 the rope's length in pixels. */

   .text
   .globl   ropePiecesFind
ropePiecesFind:
   movem.l  SAVED,-(sp)
   lea      -LOCALS(sp),sp
   move.l   ARGUMENT(0)(sp),a3
   move.l   ARGUMENT(1)(sp),a4
   moveq    #0,d0
   move.b   ARGUMENT(2)+3(sp),d0
   move.w   d0,CAPACITY(sp)
   lea      ROPE_CUMULATIVE(a3),a6
   moveq    #0,d0
   move.b   ROPE_NODE_COUNT(a3),d0
   move.w   d0,a2
   /* the length in pixels, rounded up. */
   moveq    #0,d6
   move.w   ROPE_TOTAL(a3),d6
   moveq    #15,d0
   add.l    d0,d6
   lsr.l    #4,d6
   moveq    #1,d4
   moveq    #0,d3
   moveq    #0,d2
   moveq    #0,d5
   clr.l    X0(sp)
.Lpoint:
   /* d1 the point's distance in 1/16 pixels, capped as the C caps it. */
   move.w   d2,d1
   cmp.w    #2047,d1
   bls.s    .Lscale
   move.w   #32752,d1
   bra.s    .Lnode
.Lscale:
   lsl.w    #4,d1
.Lnode:
   /* the first link whose end the point does not pass: d0 its length, d7 the point's way into it. */
   cmp.w    a2,d4
   bhs.s    .Lrope_end
   move.w   d4,d0
   add.w    d0,d0
   lea      -2(a6,d0.w),a0
   move.w   2(a0),d0
   sub.w    (a0),d0
   move.w   d1,d7
   sub.w    (a0),d7
   tst.w    d0
   beq.s    .Lnext_node
   cmp.w    d0,d7
   bls.s    .Lin_link
.Lnext_node:
   addq.w   #1,d4
   bra.s    .Lnode
.Lin_link:
   /* the C's muls/divs fast path holds for a way and a link below 32,768. */
   tst.w    d7
   bmi      .Lreference
   tst.w    d0
   bmi      .Lreference
   move.w   d4,d1
   add.w    d1,d1
   lea      -2(a3,d1.w),a0
   /* x: the link's start plus its delta times way / length, truncated toward zero. the delta's word
      subtraction overflows exactly when it leaves 16 bits. */
   move.w   2(a0),d1
   sub.w    (a0),d1
   bvs      .Lreference
   muls.w   d7,d1
   divs.w   d0,d1
   add.w    (a0),d1
   asr.w    #4,d1
   move.w   d1,a1
   move.w   ROPE_Y+2(a0),d1
   sub.w    ROPE_Y(a0),d1
   bvs      .Lreference
   muls.w   d7,d1
   divs.w   d0,d1
   add.w    ROPE_Y(a0),d1
   asr.w    #4,d1
   move.w   a1,d0
   bra.s    .Lpiece
.Lrope_end:
   move.w   a2,d0
   add.w    d0,d0
   lea      -2(a3,d0.w),a0
   move.w   (a0),d0
   asr.w    #4,d0
   move.w   ROPE_Y(a0),d1
   asr.w    #4,d1
.Lpiece:
   /* d0, d1 the point in pixels. */
   cmp.w    CAPACITY(sp),d5
   beq      .Lfull
   move.w   d0,d7
   sub.w    X0(sp),d7
   move.w   d0,X0(sp)
   move.w   d1,d0
   sub.w    Y0(sp),d0
   move.w   d1,Y0(sp)
   move.w   d0,a5
   tst.w    d2
   bne.s    .Llink
   /* the knot hangs straight over the anchor. */
   move.w   X0(sp),d0
   sub.w    #HALF_CELL,d0
   move.w   d0,(a4)
   move.w   Y0(sp),d0
   sub.w    #HALF_CELL,d0
   move.w   d0,PIECE_Y(a4)
   move.b   #IMAGE_KNOT,PIECE_FRAME(a4)
   bra      .Lstored
.Llink:
   /* d7 dx, a5 dy: the piece's image by its direction, from ropePiecesInit's table when both are
      within its reach, as ropeLinkAngle takes them: dy non-negative, dx turned with it. */
   move.w   a5,d0
   move.w   d7,d1
   tst.w    d0
   bpl.s    .Langle_down
   neg.w    d0
   neg.w    d1
.Langle_down:
   cmp.w    #ANGLE_REACH,d0
   bhi.s    .Langle_search
   add.w    #ANGLE_REACH,d1
   cmp.w    #2*ANGLE_REACH,d1
   bhi.s    .Langle_search
   /* row dy of 21 entries: dy * 16 + dy * 4 + dy. */
   move.w   d0,a0
   lsl.w    #2,d0
   add.w    d0,a0
   lsl.w    #2,d0
   add.w    d0,a0
   add.w    d1,a0
   add.l    #rope_piece_angles,a0
   move.b   (a0),PIECE_FRAME(a4)
   bra.s    .Langle_done
.Langle_search:
   move.w   a5,d0
   ext.l    d0
   move.l   d0,-(sp)
   move.w   d7,d0
   ext.l    d0
   move.l   d0,-(sp)
   jsr      ropeLinkAngle
   addq.l   #8,sp
   move.b   d0,PIECE_FRAME(a4)
.Langle_done:
   cmp.w    #LINK_LENGTH,d3
   bne.s    .Lshort
   /* a full piece's centre is the middle of its points: x1 - dx / 2, the division toward zero. */
   move.w   d7,d0
   bpl.s    .Lhalf_x
   addq.w   #1,d0
.Lhalf_x:
   asr.w    #1,d0
   move.w   X0(sp),d1
   sub.w    d0,d1
   sub.w    #HALF_CELL,d1
   move.w   d1,(a4)
   move.w   a5,d0
   tst.w    d0
   bpl.s    .Lhalf_y
   addq.w   #1,d0
.Lhalf_y:
   asr.w    #1,d0
   move.w   Y0(sp),d1
   sub.w    d0,d1
   sub.w    #HALF_CELL,d1
   move.w   d1,PIECE_Y(a4)
   bra.s    .Lstored
.Lshort:
   /* the last, shorter piece: half a full piece back from its end, dx * 8 / (2 * covered). */
   move.w   d7,d0
   muls.w   #LINK_LENGTH,d0
   move.w   d3,d1
   add.w    d1,d1
   divs.w   d1,d0
   bvs.s    .Lreference
   move.w   X0(sp),d1
   sub.w    d0,d1
   sub.w    #HALF_CELL,d1
   move.w   d1,(a4)
   move.w   a5,d0
   muls.w   #LINK_LENGTH,d0
   move.w   d3,d1
   add.w    d1,d1
   divs.w   d1,d0
   bvs.s    .Lreference
   move.w   Y0(sp),d1
   sub.w    d0,d1
   sub.w    #HALF_CELL,d1
   move.w   d1,PIECE_Y(a4)
.Lstored:
   addq.l   #PIECE_SIZE,a4
   addq.w   #1,d5
   cmp.w    d6,d2
   bhs.s    .Ldone
   /* the next piece covers a full link, or what is left of the rope. */
   move.w   d6,d3
   sub.w    d2,d3
   cmp.w    #LINK_LENGTH,d3
   bls.s    .Lcovered
   moveq    #LINK_LENGTH,d3
.Lcovered:
   add.w    d3,d2
   bra      .Lpoint
.Lfull:
   move.w   CAPACITY(sp),d5
   addq.w   #1,d5
.Ldone:
   moveq    #0,d0
   move.b   d5,d0
   lea      LOCALS(sp),sp
   movem.l  (sp)+,SAVED
   rts
.Lreference:
   /* the C takes the same arguments, still on the stack. */
   lea      LOCALS(sp),sp
   movem.l  (sp)+,SAVED
   jmp      ropePiecesFindReference
