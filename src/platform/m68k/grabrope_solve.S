/* the grab rope's solve and measure for the 68000 (src/engine/mechanisms/grabropemotion.h), giving
   exactly what the portable code gives. most of the portable solve's time went to the square root of
   every link, twice per tick and once more to measure the rope: the general root narrows the value
   down from a table and a divide. a link barely changes length from one tick to the next, so here
   the root starts from the link's length at the last measure and steps to the exact floor(sqrt) by
   adding odd numbers to the square. links that are far off, and the rare values outside the 16-bit
   products, take the portable helpers in grabrope.c, so every result stays exact.

   registers while a pass walks the links:
      a4, a5   x and y of the current node; its previous node sits 2 bytes below.
      a2       lengths of the current node, the guess for the root.
      a3       dy of the link, d6 its dx, both 32-bit.
      a6       rest, the link's length at rest.
      d3       pinned node (255 when none), d4 current node, d5 node count. */

/* floor(sqrt(dx * dx + dy * dy)) into d1 as an unsigned long, for dx in d6, dy in a3 and the guess in
   d1. branches to \slow when either factor leaves the 16-bit products or the guess, after a newton
   step where it is far off, is still more than eight steps away. clobbers d0, d2 and d7. */
.macro ROOT slow
   cmp.l   #46340, d1
   bhi     \slow
   move.l  d6, d0
   bpl.s   1f
   neg.l   d0
1: cmp.l   #32767, d0
   bhi     \slow
   move.l  a3, d7
   tst.l   d7
   bpl.s   2f
   neg.l   d7
2: cmp.l   #32767, d7
   bhi     \slow
   mulu.w  d0, d0
   mulu.w  d7, d7
   add.l   d7, d0
   /* d0 = value - guess * guess; a root r fits when 0 <= value - r * r < 2 * r + 1. */
   move.w  d1, d7
   mulu.w  d7, d7
   sub.l   d7, d0
   /* more than about eight steps away: one newton step first, guess + d0 / (2 * guess). its
      remainder less the step's square is what is left of the value over the new guess's square. */
   move.l  d1, d7
   lsl.l   #4, d7
   cmp.l   d7, d0
   bgt.s   6f
   neg.l   d7
   cmp.l   d7, d0
   bge.s   7f
6: tst.w   d1
   beq     \slow
   cmp.w   #16383, d1
   bhi     \slow
   move.l  d1, d7
   add.l   d7, d7
   divs.w  d7, d0
   bvs     \slow
   move.w  d0, d2
   add.w   d2, d1
   cmp.l   #46340, d1
   bhi     \slow
   swap    d0
   ext.l   d0
   move.w  d2, d7
   muls.w  d7, d7
   sub.l   d7, d0
7: moveq   #7, d2
   tst.l   d0
   bmi.s   4f
3: move.l  d1, d7
   add.l   d7, d7
   addq.l  #1, d7
   cmp.l   d7, d0
   bcs.s   5f
   sub.l   d7, d0
   addq.l  #1, d1
   dbra    d2, 3b
   bra     \slow
4: subq.l  #1, d1
   move.l  d1, d7
   add.l   d7, d7
   addq.l  #1, d7
   add.l   d7, d0
   dbpl    d2, 4b
   bmi     \slow
5:
.endm

/* value / 256 truncated toward zero, as c division, for the long in \reg. */
.macro BY256 reg
   tst.l   \reg
   bpl.s   1f
   add.l   #255, \reg
1: asr.l   #8, \reg
.endm

   .text

/* void platformGrabRopeSolve(DeceptusFixed* x, DeceptusFixed* y, const DeceptusU16* lengths,
      DeceptusU8 count, DeceptusFixed anchor_x, DeceptusFixed anchor_y, DeceptusU16 rest,
      DeceptusU8 pinned, DeceptusFixed pin_x, DeceptusFixed pin_y) */
   .globl  platformGrabRopeSolve
platformGrabRopeSolve:
   movem.l d2-d7/a2-a6, -(sp)
   moveq   #0, d5
   move.b  63(sp), d5
   moveq   #0, d3
   move.b  79(sp), d3
   moveq   #0, d0
   move.w  74(sp), d0
   move.l  d0, a6
   bsr     solvePass
   bsr     solvePass
   tst.w   d3
   beq.s   1f
   cmp.w   d5, d3
   bcc.s   1f
   move.l  48(sp), a0
   move.l  52(sp), a1
   add.w   d3, d3
   move.w  82(sp), 0(a0, d3.w)
   move.w  86(sp), 0(a1, d3.w)
1: movem.l (sp)+, d2-d7/a2-a6
   rts

/* one pass over the links; the arguments sit 4 bytes further up behind the return address. */
solvePass:
   move.l  52(sp), a4
   move.l  56(sp), a5
   move.l  60(sp), a2
   move.w  70(sp), (a4)
   move.w  74(sp), (a5)
   tst.w   d3
   beq.s   1f
   cmp.w   d5, d3
   bcc.s   1f
   move.w  d3, d0
   add.w   d0, d0
   move.w  86(sp), 0(a4, d0.w)
   move.w  90(sp), 0(a5, d0.w)
1: moveq   #1, d4
   cmp.w   d5, d4
   bcc     passDone
linkLoop:
   addq.l  #2, a4
   addq.l  #2, a5
   addq.l  #2, a2
   move.w  (a4), d6
   ext.l   d6
   move.w  -2(a4), d0
   ext.l   d0
   sub.l   d0, d6
   move.w  (a5), d0
   ext.l   d0
   move.w  -2(a5), d1
   ext.l   d1
   sub.l   d1, d0
   move.l  d0, a3
   moveq   #0, d1
   move.w  (a2), d1
   sub.w   -2(a2), d1
   ROOT    rootSlow
rooted:
   tst.w   d1
   beq     linkNext
   /* correction scale: (distance - rest) * 256 / distance, truncated toward zero. */
   move.l  d1, d0
   sub.l   a6, d0
   asl.l   #8, d0
   cmp.w   #32767, d1
   bhi     divideSlow
   divs.w  d1, d0
   bvs     divideSlow
   ext.l   d0
divided:
   tst.l   d0
   beq     linkNext
   move.l  d0, d2
   /* correction x: dx * scale / 256. */
   move.l  d6, d0
   move.w  d0, d1
   ext.l   d1
   cmp.l   d0, d1
   bne     productXSlow
   move.w  d2, d1
   ext.l   d1
   cmp.l   d2, d1
   bne     productXSlow
   muls.w  d2, d0
productX:
   BY256   d0
   move.l  d0, d7
   /* correction y: dy * scale / 256. */
   move.l  a3, d0
   move.w  d0, d1
   ext.l   d1
   cmp.l   d0, d1
   bne     productYSlow
   move.w  d2, d1
   ext.l   d1
   cmp.l   d2, d1
   bne     productYSlow
   muls.w  d2, d0
productY:
   BY256   d0
   move.l  d0, d1
   or.l    d7, d1
   beq     linkNext
   /* the anchor and the pinned node stay put; a free pair shares the correction. */
   move.w  d4, d1
   subq.w  #1, d1
   beq.s   previousFixed
   cmp.w   d3, d1
   beq.s   previousFixed
   cmp.w   d3, d4
   beq.s   nodeFixed
   tst.l   d7
   bpl.s   1f
   addq.l  #1, d7
1: asr.l   #1, d7
   tst.l   d0
   bpl.s   2f
   addq.l  #1, d0
2: asr.l   #1, d0
   add.w   d7, -2(a4)
   add.w   d0, -2(a5)
   sub.w   d7, (a4)
   sub.w   d0, (a5)
   bra.s   linkNext
previousFixed:
   cmp.w   d3, d4
   beq.s   linkNext
   sub.w   d7, (a4)
   sub.w   d0, (a5)
   bra.s   linkNext
nodeFixed:
   add.w   d7, -2(a4)
   add.w   d0, -2(a5)
linkNext:
   addq.w  #1, d4
   cmp.w   d5, d4
   bcs     linkLoop
passDone:
   rts

rootSlow:
   move.l  a3, -(sp)
   move.l  d6, -(sp)
   jsr     deceptusGrabRopeDistance
   addq.l  #8, sp
   moveq   #0, d1
   move.w  d0, d1
   bra     rooted

divideSlow:
   move.l  d1, -(sp)
   move.l  d0, -(sp)
   jsr     grabRopeQuotient
   addq.l  #8, sp
   bra     divided

productXSlow:
   move.l  d2, -(sp)
   move.l  d6, -(sp)
   jsr     grabRopeProduct
   addq.l  #8, sp
   bra     productX

productYSlow:
   move.l  d2, -(sp)
   move.l  a3, -(sp)
   jsr     grabRopeProduct
   addq.l  #8, sp
   bra     productY

/* DeceptusU16 platformGrabRopeMeasure(const DeceptusFixed* x, const DeceptusFixed* y,
      DeceptusU16* lengths, DeceptusU8 count): each link's guess is its length at the last measure,
   the difference of the old lengths, read before they are overwritten. */
   .globl  platformGrabRopeMeasure
platformGrabRopeMeasure:
   movem.l d2-d7/a2-a6, -(sp)
   move.l  48(sp), a4
   move.l  52(sp), a5
   move.l  56(sp), a2
   moveq   #0, d5
   move.b  63(sp), d5
   moveq   #0, d3
   move.w  (a2), d4
   clr.w   (a2)
   subq.w  #2, d5
   bmi     measureDone
measureLoop:
   addq.l  #2, a4
   addq.l  #2, a5
   addq.l  #2, a2
   move.w  (a4), d6
   ext.l   d6
   move.w  -2(a4), d0
   ext.l   d0
   sub.l   d0, d6
   move.w  (a5), d0
   ext.l   d0
   move.w  -2(a5), d1
   ext.l   d1
   sub.l   d1, d0
   move.l  d0, a3
   move.w  (a2), d0
   moveq   #0, d1
   move.w  d0, d1
   sub.w   d4, d1
   move.w  d0, d4
   ROOT    measureSlow
measured:
   add.w   d1, d3
   move.w  d3, (a2)
   dbra    d5, measureLoop
measureDone:
   moveq   #0, d0
   move.w  d3, d0
   movem.l (sp)+, d2-d7/a2-a6
   rts

measureSlow:
   move.l  a3, -(sp)
   move.l  d6, -(sp)
   jsr     deceptusGrabRopeDistance
   addq.l  #8, sp
   moveq   #0, d1
   move.w  d0, d1
   bra     measured
