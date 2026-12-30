/* the song player of include/deceptus/song.h in 68000 assembler, for the Amiga and Mega Drive builds in
 * place of src/audio/song.c. it follows song.c step by step and leaves every field of the player as song.c
 * does; song.c stays the reference. the compiled C spends most of its time on the per-tick channel
 * updates; here they keep their values in registers (below), and the game's song plays in some 57%
 * of the C's time.
 *
 * registers while a tick runs:
 *    a5 the player, a4 its song, a3 the channel, a2 the channel's output,
 *    d7 the song's channel count, d6 the channel loop counter.
 * the helpers may use d0-d5, a0 and a1, unless they say otherwise. */
#include "songlayout.h"
#include "../../../audio/songfrequencies.h"
#include "../../../audio/songrules.h"

#define SAVED d2-d7/a2-a6
/* the first argument on the stack below the saved registers and the return address. */
#define FIRST_ARGUMENT (11 * 4 + 4)
#define SECOND_ARGUMENT (FIRST_ARGUMENT + 4)
#define NO_SAMPLE 255

/* clamps the signed word in reg to 0 .. SONG_VOLUME_MAX. */
.macro CLAMP_VOLUME reg
   tst.w    \reg
   bpl.s    .Lvolume_positive\@
   moveq    #0,\reg
   bra.s    .Lvolume_done\@
.Lvolume_positive\@:
   cmp.w    #SONG_VOLUME_MAX,\reg
   ble.s    .Lvolume_done\@
   moveq    #SONG_VOLUME_MAX,\reg
.Lvolume_done\@:
.endm

/* clamps the signed word in reg to PERIOD_MIN .. PERIOD_MAX. */
.macro CLAMP_PERIOD reg
   cmp.w    #PERIOD_MIN,\reg
   bge.s    .Lperiod_above\@
   moveq    #PERIOD_MIN,\reg
   bra.s    .Lperiod_done\@
.Lperiod_above\@:
   cmp.w    #PERIOD_MAX,\reg
   ble.s    .Lperiod_done\@
   move.w   #PERIOD_MAX,\reg
.Lperiod_done\@:
.endm

/* the parameter in d1 (zero-extended) becomes the channel's memory at offset when it is not zero;
   d1 then holds the memory, zero-extended. */
.macro REMEMBER offset
   tst.b    d1
   beq.s    .Lremember_keep\@
   move.b   d1,\offset(a3)
.Lremember_keep\@:
   moveq    #0,d1
   move.b   \offset(a3),d1
.endm

   .text
   .even

/* ---------------------------------------------------------------------------------------------- */
/* the public functions */

   .globl   songFrequency
songFrequency:
   move.w   6(sp),d0
   bra      frequency

   .globl   songTick
songTick:
   movem.l  SAVED,-(sp)
   move.l   FIRST_ARGUMENT(sp),a5
   bsr      tickPlayer
   movem.l  (sp)+,SAVED
   rts

   .globl   songAdvance
songAdvance:
   movem.l  SAVED,-(sp)
   move.l   FIRST_ARGUMENT(sp),a5
   moveq    #0,d0
   tst.l    PLAYER_SONG(a5)
   beq.s    .Ladvance_return
   /* a6 the cost of one tick, frame_rate * TICKS_PER_BEAT_DENOMINATOR; the ticks played count on the stack. */
   move.w   SECOND_ARGUMENT+2(sp),d0
   mulu.w   #TICKS_PER_BEAT_DENOMINATOR,d0
   move.l   d0,a6
   moveq    #0,d0
   move.b   PLAYER_BPM(a5),d0
   mulu.w   #TICKS_PER_BEAT_NUMERATOR*SONG_FRAME_RATE_SCALE,d0
   add.l    d0,PLAYER_TICK_DUE(a5)
   clr.w    -(sp)
.Ladvance_loop:
   move.l   PLAYER_TICK_DUE(a5),d0
   cmp.l    a6,d0
   blo.s    .Ladvance_done
   sub.l    a6,d0
   move.l   d0,PLAYER_TICK_DUE(a5)
   bsr      tickPlayer
   addq.w   #1,(sp)
   bra.s    .Ladvance_loop
.Ladvance_done:
   moveq    #0,d0
   move.w   (sp)+,d0
   and.w    #255,d0
.Ladvance_return:
   movem.l  (sp)+,SAVED
   rts

   .globl   songStart
songStart:
   movem.l  SAVED,-(sp)
   move.l   FIRST_ARGUMENT(sp),a5
   move.l   SECOND_ARGUMENT(sp),a4
   move.l   a4,PLAYER_SONG(a5)
   clr.b    PLAYER_ORDER(a5)
   clr.b    PLAYER_TICK(a5)
   move.b   #SONG_VOLUME_MAX,PLAYER_GLOBAL_VOLUME(a5)
   clr.b    PLAYER_PATTERN_DELAY(a5)
   clr.b    PLAYER_JUMP(a5)
   clr.l    PLAYER_TICK_DUE(a5)
   lea      PLAYER_CHANNELS(a5),a3
   lea      PLAYER_OUTPUTS(a5),a2
   moveq    #SONG_CHANNELS_MAX-1,d6
.Lstart_channel:
   /* the fields song.c resets; the note, envelope and arpeggio keep theirs until a note sets them. */
   clr.l    CHANNEL_INSTRUMENT(a3)
   clr.l    CHANNEL_SAMPLE(a3)
   clr.b    CHANNEL_VOLUME(a3)
   clr.b    CHANNEL_KEY_ON(a3)
   move.w   #PERIOD_C0,CHANNEL_PERIOD(a3)
   move.w   #PERIOD_C0,CHANNEL_TARGET_PERIOD(a3)
   clr.w    CHANNEL_VIBRATO_OFFSET(a3)
   clr.w    CHANNEL_OUTPUT_PERIOD(a3)
   clr.b    CHANNEL_TREMOLO_VOLUME(a3)
   clr.b    CHANNEL_PORTA_UP(a3)
   clr.b    CHANNEL_PORTA_DOWN(a3)
   clr.b    CHANNEL_PORTA_SPEED(a3)
   clr.b    CHANNEL_VOLUME_SLIDE(a3)
   clr.b    CHANNEL_FINE_PORTA_UP(a3)
   clr.b    CHANNEL_FINE_PORTA_DOWN(a3)
   clr.b    CHANNEL_EXTRA_FINE_UP(a3)
   clr.b    CHANNEL_EXTRA_FINE_DOWN(a3)
   clr.b    CHANNEL_FINE_VOLUME_UP(a3)
   clr.b    CHANNEL_FINE_VOLUME_DOWN(a3)
   clr.b    CHANNEL_SAMPLE_OFFSET(a3)
   clr.b    CHANNEL_RETRIGGER(a3)
   clr.b    CHANNEL_GLOBAL_SLIDE(a3)
   clr.b    CHANNEL_VIBRATO_SPEED(a3)
   clr.b    CHANNEL_VIBRATO_DEPTH(a3)
   clr.b    CHANNEL_VIBRATO_POSITION(a3)
   clr.b    CHANNEL_TREMOLO_SPEED(a3)
   clr.b    CHANNEL_TREMOLO_DEPTH(a3)
   clr.b    CHANNEL_TREMOLO_POSITION(a3)
   clr.b    CHANNEL_RETRIGGER_TICKS(a3)
   clr.b    CHANNEL_EFFECT(a3)
   clr.b    CHANNEL_PARAMETER(a3)
   clr.b    CHANNEL_CELL_NOTE(a3)
   clr.b    CHANNEL_CELL_INSTRUMENT(a3)
   clr.b    CHANNEL_CELL_VOLUME(a3)
   clr.l    OUTPUT_SAMPLE(a2)
   clr.l    OUTPUT_OFFSET(a2)
   clr.l    OUTPUT_FREQUENCY(a2)
   clr.b    OUTPUT_VOLUME(a2)
   clr.b    OUTPUT_STARTED(a2)
   lea      CHANNEL_SIZE(a3),a3
   lea      OUTPUT_SIZE(a2),a2
   dbra     d6,.Lstart_channel
   move.l   a4,d0
   beq.s    .Lstart_return
   move.b   SONG_SPEED(a4),PLAYER_SPEED(a5)
   move.b   SONG_BPM(a4),PLAYER_BPM(a5)
   moveq    #0,d0
   bsr      seekRow
.Lstart_return:
   movem.l  (sp)+,SAVED
   rts

/* ---------------------------------------------------------------------------------------------- */
/* one tick: a5 the player. */

tickPlayer:
   move.l   PLAYER_SONG(a5),a4
   moveq    #0,d7
   move.b   SONG_CHANNEL_COUNT(a4),d7
   tst.b    PLAYER_TICK(a5)
   bne.s    .Ltick_later
   bsr      readRow
   lea      PLAYER_CHANNELS(a5),a3
   lea      PLAYER_OUTPUTS(a5),a2
   move.w   d7,d6
   bra.s    .Ltick_first_next
.Ltick_first_channel:
   /* a note delay (EDx, x > 0) starts the cell on its later tick. */
   cmp.b    #0xe,CHANNEL_EFFECT(a3)
   bne.s    .Ltick_start
   move.b   CHANNEL_PARAMETER(a3),d0
   move.b   d0,d1
   and.b    #0xf0,d1
   cmp.b    #0xd0,d1
   bne.s    .Ltick_start
   and.b    #15,d0
   bne.s    .Ltick_row_effect
.Ltick_start:
   bsr      startCell
.Ltick_row_effect:
   bsr      rowEffect
   lea      CHANNEL_SIZE(a3),a3
   lea      OUTPUT_SIZE(a2),a2
.Ltick_first_next:
   dbra     d6,.Ltick_first_channel
   bra.s    .Ltick_outputs
.Ltick_later:
   lea      PLAYER_CHANNELS(a5),a3
   lea      PLAYER_OUTPUTS(a5),a2
   move.w   d7,d6
   bra.s    .Ltick_later_next
.Ltick_later_channel:
   bsr      tickEffect
   lea      CHANNEL_SIZE(a3),a3
   lea      OUTPUT_SIZE(a2),a2
.Ltick_later_next:
   dbra     d6,.Ltick_later_channel
.Ltick_outputs:
   lea      PLAYER_CHANNELS(a5),a3
   lea      PLAYER_OUTPUTS(a5),a2
   move.w   d7,d6
   bra.s    .Ltick_output_next
.Ltick_output_channel:
   bsr      updateOutput
   lea      CHANNEL_SIZE(a3),a3
   lea      OUTPUT_SIZE(a2),a2
.Ltick_output_next:
   dbra     d6,.Ltick_output_channel
   /* the row ends after speed * (1 + pattern delay) ticks; the tick count is a byte, as in song.c. */
   moveq    #0,d0
   move.b   PLAYER_TICK(a5),d0
   addq.b   #1,d0
   move.b   d0,PLAYER_TICK(a5)
   moveq    #0,d1
   move.b   PLAYER_SPEED(a5),d1
   tst.b    PLAYER_PATTERN_DELAY(a5)
   beq.s    .Ltick_compare
   moveq    #0,d2
   move.b   PLAYER_PATTERN_DELAY(a5),d2
   addq.w   #1,d2
   mulu.w   d2,d1
.Ltick_compare:
   cmp.l    d1,d0
   blo.s    .Ltick_return
   clr.b    PLAYER_TICK(a5)
   clr.b    PLAYER_PATTERN_DELAY(a5)
   bra      nextRow
.Ltick_return:
   rts

/* the next row's cells into the channels. */
readRow:
   move.l   PLAYER_CURSOR(a5),a0
   lea      PLAYER_CHANNELS(a5),a3
   move.w   d7,d6
   bra.s    .Lread_next
.Lread_channel:
   lea      CHANNEL_CELL_NOTE(a3),a1
   move.b   (a0),d0
   bpl.s    .Lread_full
   /* a packed cell: a flag bit for each field present, note first. */
   addq.l   #1,a0
   moveq    #4,d1
.Lread_field:
   lsr.b    #1,d0
   bcc.s    .Lread_empty
   move.b   (a0)+,(a1)+
   dbra     d1,.Lread_field
   bra.s    .Lread_done
.Lread_empty:
   clr.b    (a1)+
   dbra     d1,.Lread_field
   bra.s    .Lread_done
.Lread_full:
   move.b   (a0)+,(a1)+
   move.b   (a0)+,(a1)+
   move.b   (a0)+,(a1)+
   move.b   (a0)+,(a1)+
   move.b   (a0)+,(a1)+
.Lread_done:
   clr.w    CHANNEL_VIBRATO_OFFSET(a3)
   clr.b    CHANNEL_RETRIGGER_TICKS(a3)
   tst.b    CHANNEL_EFFECT(a3)
   beq.s    .Lread_keep_arpeggio
   clr.b    CHANNEL_ARPEGGIO(a3)
.Lread_keep_arpeggio:
   lea      CHANNEL_SIZE(a3),a3
.Lread_next:
   dbra     d6,.Lread_channel
   move.l   a0,PLAYER_CURSOR(a5)
   rts

/* ---------------------------------------------------------------------------------------------- */
/* a cell's note, instrument and volume take effect. uses d2-d4. */

startCell:
   moveq    #0,d2
   move.b   CHANNEL_CELL_NOTE(a3),d2
   moveq    #0,d3
   move.b   CHANNEL_CELL_VOLUME(a3),d3
   /* d4: a tone portamento (3xx, 5xx or volume column Fx) slides to the note instead of starting it. */
   moveq    #1,d4
   move.b   CHANNEL_EFFECT(a3),d0
   cmp.b    #3,d0
   beq.s    .Lcell_instrument
   cmp.b    #5,d0
   beq.s    .Lcell_instrument
   move.b   d3,d0
   lsr.b    #4,d0
   cmp.b    #0xf,d0
   beq.s    .Lcell_instrument
   moveq    #0,d4
.Lcell_instrument:
   moveq    #0,d0
   move.b   CHANNEL_CELL_INSTRUMENT(a3),d0
   beq.s    .Lcell_note
   cmp.b    SONG_INSTRUMENT_COUNT(a4),d0
   bhi.s    .Lcell_note
   subq.w   #1,d0
   mulu.w   #INSTRUMENT_SIZE,d0
   add.l    SONG_INSTRUMENTS(a4),d0
   move.l   d0,CHANNEL_INSTRUMENT(a3)
.Lcell_note:
   cmp.b    #SONG_NOTE_OFF,d2
   bne.s    .Lcell_key
   bsr      keyOff
   bra      .Lcell_volume_column
.Lcell_key:
   tst.b    d2
   beq.s    .Lcell_sample_volume
   move.l   CHANNEL_INSTRUMENT(a3),d0
   beq.s    .Lcell_sample_volume
   cmp.b    #SONG_KEYS,d2
   bhi.s    .Lcell_sample_volume
   move.l   d0,a0
   move.l   INSTRUMENT_KEYS(a0),a0
   moveq    #0,d0
   move.b   -1(a0,d2.w),d0
   cmp.b    #NO_SAMPLE,d0
   beq.s    .Lcell_sample_volume
   mulu.w   #SAMPLE_SIZE,d0
   add.l    SONG_SAMPLES(a4),d0
   move.l   d0,a1
   tst.b    d4
   beq.s    .Lcell_trigger
   move.l   CHANNEL_SAMPLE(a3),d0
   beq.s    .Lcell_trigger
   move.l   d0,a0
   bsr      notePeriod
   move.w   d0,CHANNEL_TARGET_PERIOD(a3)
   bra.s    .Lcell_sample_volume
.Lcell_trigger:
   move.l   a1,CHANNEL_SAMPLE(a3)
   move.b   d2,CHANNEL_NOTE(a3)
   move.l   a1,a0
   bsr      notePeriod
   move.w   d0,CHANNEL_PERIOD(a3)
   move.w   d0,CHANNEL_TARGET_PERIOD(a3)
   moveq    #0,d0
   cmp.b    #9,CHANNEL_EFFECT(a3)
   bne.s    .Lcell_start
   /* 9xx starts the sample xx * 256 samples in. */
   moveq    #0,d1
   move.b   CHANNEL_PARAMETER(a3),d1
   REMEMBER CHANNEL_SAMPLE_OFFSET
   move.l   d1,d0
   lsl.l    #8,d0
.Lcell_start:
   bsr      trigger
.Lcell_sample_volume:
   tst.b    CHANNEL_CELL_INSTRUMENT(a3)
   beq.s    .Lcell_volume_column
   move.l   CHANNEL_SAMPLE(a3),d0
   beq.s    .Lcell_volume_column
   cmp.b    #SONG_NOTE_OFF,d2
   beq.s    .Lcell_volume_column
   move.l   d0,a0
   move.b   SAMPLE_VOLUME(a0),CHANNEL_VOLUME(a3)
   bsr      keyOn
.Lcell_volume_column:
   move.b   d3,d0
   cmp.b    #0x10,d0
   blo.s    .Lcell_volume_command
   cmp.b    #0x50,d0
   bhi.s    .Lcell_volume_command
   sub.b    #0x10,d0
   move.b   d0,CHANNEL_VOLUME(a3)
   rts
.Lcell_volume_command:
   lsr.b    #4,d0
   moveq    #15,d1
   and.b    d3,d1
   cmp.b    #0x8,d0
   bne.s    .Lcell_volume_up
   moveq    #0,d0
   move.b   CHANNEL_VOLUME(a3),d0
   sub.w    d1,d0
   CLAMP_VOLUME d0
   move.b   d0,CHANNEL_VOLUME(a3)
   rts
.Lcell_volume_up:
   cmp.b    #0x9,d0
   bne.s    .Lcell_vibrato_speed
   moveq    #0,d0
   move.b   CHANNEL_VOLUME(a3),d0
   add.w    d1,d0
   CLAMP_VOLUME d0
   move.b   d0,CHANNEL_VOLUME(a3)
   rts
.Lcell_vibrato_speed:
   cmp.b    #0xa,d0
   bne.s    .Lcell_vibrato_depth
   move.b   d1,CHANNEL_VIBRATO_SPEED(a3)
   rts
.Lcell_vibrato_depth:
   cmp.b    #0xb,d0
   bne.s    .Lcell_porta_speed
   tst.b    d1
   beq.s    .Lcell_return
   move.b   d1,CHANNEL_VIBRATO_DEPTH(a3)
   rts
.Lcell_porta_speed:
   cmp.b    #0xf,d0
   bne.s    .Lcell_return
   tst.b    d1
   beq.s    .Lcell_return
   lsl.b    #4,d1
   move.b   d1,CHANNEL_PORTA_SPEED(a3)
.Lcell_return:
   rts

/* d0.w the period of note d2 (1 .. SONG_KEYS) on sample a0. uses d1. */
notePeriod:
   move.b   SAMPLE_RELATIVE_NOTE(a0),d0
   ext.w    d0
   add.w    d2,d0
   subq.w   #1,d0
   lsl.w    #6,d0
   move.w   #PERIOD_C0,d1
   sub.w    d0,d1
   /* minus finetune / 2, rounded toward zero as C divides. */
   move.b   SAMPLE_FINETUNE(a0),d0
   ext.w    d0
   bpl.s    .Lnote_halve
   addq.w   #1,d0
.Lnote_halve:
   asr.w    #1,d0
   sub.w    d0,d1
   move.w   d1,d0
   rts

/* the channel's sample restarts at offset d0.l. uses d1, a0. */
trigger:
   move.l   CHANNEL_SAMPLE(a3),a0
   move.l   a0,OUTPUT_SAMPLE(a2)
   move.l   d0,OUTPUT_OFFSET(a2)
   move.b   #1,OUTPUT_STARTED(a2)
   move.l   a0,d1
   beq.s    .Ltrigger_return
   cmp.l    SAMPLE_LENGTH(a0),d0
   blo.s    .Ltrigger_return
   clr.l    OUTPUT_SAMPLE(a2)
.Ltrigger_return:
   rts

keyOn:
   move.b   #1,CHANNEL_KEY_ON(a3)
   clr.w    CHANNEL_ENVELOPE_TICK(a3)
   clr.b    CHANNEL_ENVELOPE_POINT(a3)
   move.w   #FADEOUT_START,CHANNEL_FADEOUT(a3)
   clr.b    CHANNEL_VIBRATO_POSITION(a3)
   clr.b    CHANNEL_TREMOLO_POSITION(a3)
   rts

/* uses d0, a0. */
keyOff:
   clr.b    CHANNEL_KEY_ON(a3)
   move.l   CHANNEL_INSTRUMENT(a3),d0
   beq.s    .Lkey_off_silence
   move.l   d0,a0
   tst.b    ENVELOPE_COUNT(a0)
   bne.s    .Lkey_off_return
.Lkey_off_silence:
   clr.b    CHANNEL_VOLUME(a3)
.Lkey_off_return:
   rts

/* ---------------------------------------------------------------------------------------------- */
/* the effects that act once, on the row's first tick: d1 the parameter. */

rowEffect:
   moveq    #0,d0
   move.b   CHANNEL_EFFECT(a3),d0
   cmp.w    #0x21,d0
   bhi.s    .Lrow_none
   moveq    #0,d1
   move.b   CHANNEL_PARAMETER(a3),d1
   add.w    d0,d0
   move.w   .Lrow_table(pc,d0.w),d0
   jmp      .Lrow_table(pc,d0.w)
.Lrow_none:
   rts
.Lrow_table:
   .word    .Lrow_arpeggio-.Lrow_table, .Lrow_porta_up-.Lrow_table, .Lrow_porta_down-.Lrow_table
   .word    .Lrow_porta_speed-.Lrow_table, .Lrow_vibrato-.Lrow_table, .Lrow_volume_slide-.Lrow_table
   .word    .Lrow_volume_slide-.Lrow_table, .Lrow_tremolo-.Lrow_table, .Lrow_none-.Lrow_table
   .word    .Lrow_none-.Lrow_table, .Lrow_volume_slide-.Lrow_table, .Lrow_jump-.Lrow_table
   .word    .Lrow_volume-.Lrow_table, .Lrow_break-.Lrow_table, .Lrow_extended-.Lrow_table
   .word    .Lrow_speed-.Lrow_table, .Lrow_global_volume-.Lrow_table, .Lrow_global_slide-.Lrow_table
   .word    .Lrow_none-.Lrow_table, .Lrow_none-.Lrow_table, .Lrow_key_off-.Lrow_table
   .word    .Lrow_none-.Lrow_table, .Lrow_none-.Lrow_table, .Lrow_none-.Lrow_table
   .word    .Lrow_none-.Lrow_table, .Lrow_none-.Lrow_table, .Lrow_none-.Lrow_table
   .word    .Lrow_retrigger-.Lrow_table, .Lrow_none-.Lrow_table, .Lrow_none-.Lrow_table
   .word    .Lrow_none-.Lrow_table, .Lrow_none-.Lrow_table, .Lrow_none-.Lrow_table
   .word    .Lrow_extra_fine-.Lrow_table
.Lrow_arpeggio:
   move.b   d1,CHANNEL_ARPEGGIO(a3)
   rts
.Lrow_porta_up:
   REMEMBER CHANNEL_PORTA_UP
   rts
.Lrow_porta_down:
   REMEMBER CHANNEL_PORTA_DOWN
   rts
.Lrow_porta_speed:
   REMEMBER CHANNEL_PORTA_SPEED
   rts
.Lrow_volume_slide:
   REMEMBER CHANNEL_VOLUME_SLIDE
   rts
.Lrow_vibrato:
   move.b   d1,d0
   lsr.b    #4,d0
   beq.s    .Lrow_vibrato_depth
   move.b   d0,CHANNEL_VIBRATO_SPEED(a3)
.Lrow_vibrato_depth:
   and.b    #15,d1
   beq      .Lrow_return
   move.b   d1,CHANNEL_VIBRATO_DEPTH(a3)
   rts
.Lrow_tremolo:
   move.b   d1,d0
   lsr.b    #4,d0
   beq.s    .Lrow_tremolo_depth
   move.b   d0,CHANNEL_TREMOLO_SPEED(a3)
.Lrow_tremolo_depth:
   and.b    #15,d1
   beq      .Lrow_return
   move.b   d1,CHANNEL_TREMOLO_DEPTH(a3)
   rts
.Lrow_jump:
   move.b   d1,PLAYER_JUMP_ORDER(a5)
   clr.b    PLAYER_BREAK_ROW(a5)
   move.b   #1,PLAYER_JUMP(a5)
   rts
.Lrow_volume:
   cmp.w    #SONG_VOLUME_MAX,d1
   bls.s    .Lrow_volume_set
   moveq    #SONG_VOLUME_MAX,d1
.Lrow_volume_set:
   move.b   d1,CHANNEL_VOLUME(a3)
   rts
.Lrow_break:
   tst.b    PLAYER_JUMP(a5)
   bne.s    .Lrow_break_row
   move.b   PLAYER_ORDER(a5),d0
   addq.b   #1,d0
   move.b   d0,PLAYER_JUMP_ORDER(a5)
.Lrow_break_row:
   /* the row is decimal: high * 10 + low. */
   moveq    #0,d0
   move.b   d1,d0
   lsr.b    #4,d0
   mulu.w   #10,d0
   and.b    #15,d1
   add.b    d1,d0
   move.b   d0,PLAYER_BREAK_ROW(a5)
   move.b   #1,PLAYER_JUMP(a5)
   rts
.Lrow_speed:
   tst.b    d1
   beq.s    .Lrow_return
   cmp.b    #32,d1
   bhs.s    .Lrow_bpm
   move.b   d1,PLAYER_SPEED(a5)
   rts
.Lrow_bpm:
   move.b   d1,PLAYER_BPM(a5)
   rts
.Lrow_global_volume:
   cmp.w    #SONG_VOLUME_MAX,d1
   bls.s    .Lrow_global_volume_set
   moveq    #SONG_VOLUME_MAX,d1
.Lrow_global_volume_set:
   move.b   d1,PLAYER_GLOBAL_VOLUME(a5)
   rts
.Lrow_global_slide:
   REMEMBER CHANNEL_GLOBAL_SLIDE
   rts
.Lrow_key_off:
   tst.b    d1
   bne.s    .Lrow_return
   bra      keyOff
.Lrow_retrigger:
   move.b   d1,d0
   and.b    #0xf0,d0
   beq.s    .Lrow_retrigger_ticks
   move.b   CHANNEL_RETRIGGER(a3),d2
   and.b    #15,d2
   or.b     d0,d2
   move.b   d2,CHANNEL_RETRIGGER(a3)
.Lrow_retrigger_ticks:
   and.b    #15,d1
   beq.s    .Lrow_return
   move.b   CHANNEL_RETRIGGER(a3),d2
   and.b    #0xf0,d2
   or.b     d1,d2
   move.b   d2,CHANNEL_RETRIGGER(a3)
.Lrow_return:
   rts
.Lrow_extra_fine:
   move.b   d1,d0
   lsr.b    #4,d0
   and.w    #15,d1
   cmp.b    #1,d0
   bne.s    .Lrow_extra_fine_down
   REMEMBER CHANNEL_EXTRA_FINE_UP
   move.w   CHANNEL_PERIOD(a3),d0
   sub.w    d1,d0
   bra      .Lrow_set_period
.Lrow_extra_fine_down:
   cmp.b    #2,d0
   bne.s    .Lrow_return
   REMEMBER CHANNEL_EXTRA_FINE_DOWN
   move.w   CHANNEL_PERIOD(a3),d0
   add.w    d1,d0
   bra      .Lrow_set_period
.Lrow_extended:
   move.b   d1,d0
   lsr.b    #4,d0
   and.w    #15,d1
   cmp.b    #0x1,d0
   bne.s    .Lrow_fine_down
   REMEMBER CHANNEL_FINE_PORTA_UP
   lsl.w    #2,d1
   move.w   CHANNEL_PERIOD(a3),d0
   sub.w    d1,d0
   bra.s    .Lrow_set_period
.Lrow_fine_down:
   cmp.b    #0x2,d0
   bne.s    .Lrow_fine_volume_up
   REMEMBER CHANNEL_FINE_PORTA_DOWN
   lsl.w    #2,d1
   move.w   CHANNEL_PERIOD(a3),d0
   add.w    d1,d0
   bra.s    .Lrow_set_period
.Lrow_fine_volume_up:
   cmp.b    #0xa,d0
   bne.s    .Lrow_fine_volume_down
   REMEMBER CHANNEL_FINE_VOLUME_UP
   moveq    #0,d0
   move.b   CHANNEL_VOLUME(a3),d0
   add.w    d1,d0
   bra.s    .Lrow_set_volume
.Lrow_fine_volume_down:
   cmp.b    #0xb,d0
   bne.s    .Lrow_pattern_delay
   REMEMBER CHANNEL_FINE_VOLUME_DOWN
   moveq    #0,d0
   move.b   CHANNEL_VOLUME(a3),d0
   sub.w    d1,d0
   bra.s    .Lrow_set_volume
.Lrow_pattern_delay:
   cmp.b    #0xe,d0
   bne.s    .Lrow_extended_return
   tst.b    PLAYER_PATTERN_DELAY(a5)
   bne.s    .Lrow_extended_return
   move.b   d1,PLAYER_PATTERN_DELAY(a5)
.Lrow_extended_return:
   rts
.Lrow_set_period:
   CLAMP_PERIOD d0
   move.w   d0,CHANNEL_PERIOD(a3)
   rts
.Lrow_set_volume:
   CLAMP_VOLUME d0
   move.b   d0,CHANNEL_VOLUME(a3)
   rts

/* ---------------------------------------------------------------------------------------------- */
/* the effects that act on the row's later ticks. */

tickEffect:
   move.b   CHANNEL_CELL_VOLUME(a3),d0
   moveq    #15,d1
   and.b    d0,d1
   lsr.b    #4,d0
   cmp.b    #0x6,d0
   bne.s    .Lcolumn_volume_up
   moveq    #0,d0
   move.b   CHANNEL_VOLUME(a3),d0
   sub.w    d1,d0
   CLAMP_VOLUME d0
   move.b   d0,CHANNEL_VOLUME(a3)
   bra.s    .Leffect
.Lcolumn_volume_up:
   cmp.b    #0x7,d0
   bne.s    .Lcolumn_vibrato
   moveq    #0,d0
   move.b   CHANNEL_VOLUME(a3),d0
   add.w    d1,d0
   CLAMP_VOLUME d0
   move.b   d0,CHANNEL_VOLUME(a3)
   bra.s    .Leffect
.Lcolumn_vibrato:
   cmp.b    #0xb,d0
   bne.s    .Lcolumn_porta
   bsr      vibrato
   bra.s    .Leffect
.Lcolumn_porta:
   cmp.b    #0xf,d0
   bne.s    .Leffect
   bsr      tonePortamento
.Leffect:
   moveq    #0,d0
   move.b   CHANNEL_EFFECT(a3),d0
   cmp.w    #0x1b,d0
   bhi.s    .Leffect_none
   add.w    d0,d0
   move.w   .Leffect_table(pc,d0.w),d0
   jmp      .Leffect_table(pc,d0.w)
.Leffect_none:
   rts
.Leffect_table:
   .word    .Leffect_none-.Leffect_table, .Leffect_porta_up-.Leffect_table, .Leffect_porta_down-.Leffect_table
   .word    tonePortamento-.Leffect_table, vibrato-.Leffect_table, .Leffect_porta_slide-.Leffect_table
   .word    .Leffect_vibrato_slide-.Leffect_table, tremolo-.Leffect_table, .Leffect_none-.Leffect_table
   .word    .Leffect_none-.Leffect_table, .Leffect_volume_slide-.Leffect_table, .Leffect_none-.Leffect_table
   .word    .Leffect_none-.Leffect_table, .Leffect_none-.Leffect_table, .Leffect_extended-.Leffect_table
   .word    .Leffect_none-.Leffect_table, .Leffect_none-.Leffect_table, .Leffect_global_slide-.Leffect_table
   .word    .Leffect_none-.Leffect_table, .Leffect_none-.Leffect_table, .Leffect_key_off-.Leffect_table
   .word    .Leffect_none-.Leffect_table, .Leffect_none-.Leffect_table, .Leffect_none-.Leffect_table
   .word    .Leffect_none-.Leffect_table, .Leffect_none-.Leffect_table, .Leffect_none-.Leffect_table
   .word    .Leffect_retrigger-.Leffect_table
.Leffect_porta_up:
   moveq    #0,d1
   move.b   CHANNEL_PORTA_UP(a3),d1
   lsl.w    #2,d1
   move.w   CHANNEL_PERIOD(a3),d0
   sub.w    d1,d0
   CLAMP_PERIOD d0
   move.w   d0,CHANNEL_PERIOD(a3)
   rts
.Leffect_porta_down:
   moveq    #0,d1
   move.b   CHANNEL_PORTA_DOWN(a3),d1
   lsl.w    #2,d1
   move.w   CHANNEL_PERIOD(a3),d0
   add.w    d1,d0
   CLAMP_PERIOD d0
   move.w   d0,CHANNEL_PERIOD(a3)
   rts
.Leffect_porta_slide:
   bsr      tonePortamento
   bra.s    .Leffect_volume_slide
.Leffect_vibrato_slide:
   bsr      vibrato
.Leffect_volume_slide:
   move.b   CHANNEL_VOLUME_SLIDE(a3),d1
   moveq    #0,d0
   move.b   CHANNEL_VOLUME(a3),d0
   moveq    #0,d2
   move.b   d1,d2
   lsr.b    #4,d2
   beq.s    .Leffect_slide_down
   add.w    d2,d0
   bra.s    .Leffect_slide_set
.Leffect_slide_down:
   and.w    #15,d1
   sub.w    d1,d0
.Leffect_slide_set:
   CLAMP_VOLUME d0
   move.b   d0,CHANNEL_VOLUME(a3)
   rts
.Leffect_extended:
   move.b   CHANNEL_PARAMETER(a3),d0
   moveq    #15,d1
   and.b    d0,d1
   lsr.b    #4,d0
   cmp.b    #0x9,d0
   bne.s    .Leffect_note_cut
   /* E9x retriggers the note every x ticks. */
   tst.b    d1
   beq.s    .Leffect_extended_return
   moveq    #0,d0
   move.b   PLAYER_TICK(a5),d0
   divu.w   d1,d0
   swap     d0
   tst.w    d0
   bne.s    .Leffect_extended_return
   moveq    #0,d0
   bsr      trigger
   bra      keyOn
.Leffect_note_cut:
   cmp.b    #0xc,d0
   bne.s    .Leffect_note_delay
   cmp.b    PLAYER_TICK(a5),d1
   bne.s    .Leffect_extended_return
   clr.b    CHANNEL_VOLUME(a3)
   rts
.Leffect_note_delay:
   cmp.b    #0xd,d0
   bne.s    .Leffect_extended_return
   cmp.b    PLAYER_TICK(a5),d1
   beq      startCell
.Leffect_extended_return:
   rts
.Leffect_global_slide:
   move.b   CHANNEL_GLOBAL_SLIDE(a3),d1
   moveq    #0,d0
   move.b   PLAYER_GLOBAL_VOLUME(a5),d0
   moveq    #0,d2
   move.b   d1,d2
   lsr.b    #4,d2
   beq.s    .Leffect_global_down
   add.w    d2,d0
   bra.s    .Leffect_global_set
.Leffect_global_down:
   and.w    #15,d1
   sub.w    d1,d0
.Leffect_global_set:
   CLAMP_VOLUME d0
   move.b   d0,PLAYER_GLOBAL_VOLUME(a5)
   rts
.Leffect_key_off:
   move.b   PLAYER_TICK(a5),d0
   cmp.b    CHANNEL_PARAMETER(a3),d0
   beq      keyOff
   rts
.Leffect_retrigger:
   moveq    #15,d0
   and.b    CHANNEL_RETRIGGER(a3),d0
   beq.s    .Leffect_retrigger_return
   move.b   CHANNEL_RETRIGGER_TICKS(a3),d1
   addq.b   #1,d1
   move.b   d1,CHANNEL_RETRIGGER_TICKS(a3)
   cmp.b    d0,d1
   blo.s    .Leffect_retrigger_return
   clr.b    CHANNEL_RETRIGGER_TICKS(a3)
   bsr.s    retriggerVolume
   moveq    #0,d0
   bra      trigger
.Leffect_retrigger_return:
   rts

/* Rxy's volume change by x. uses d0, d1, a0. */
retriggerVolume:
   moveq    #0,d1
   move.b   CHANNEL_RETRIGGER(a3),d1
   lsr.b    #4,d1
   moveq    #0,d0
   move.b   CHANNEL_VOLUME(a3),d0
   cmp.b    #6,d1
   bne.s    .Lretrigger_half
   add.w    d0,d0
   divu.w   #3,d0
   move.b   d0,CHANNEL_VOLUME(a3)
   rts
.Lretrigger_half:
   cmp.b    #7,d1
   bne.s    .Lretrigger_and_half
   lsr.w    #1,d0
   move.b   d0,CHANNEL_VOLUME(a3)
   rts
.Lretrigger_and_half:
   cmp.b    #14,d1
   bne.s    .Lretrigger_double
   move.w   d0,d1
   add.w    d0,d0
   add.w    d1,d0
   lsr.w    #1,d0
   bra.s    .Lretrigger_set
.Lretrigger_double:
   cmp.b    #15,d1
   bne.s    .Lretrigger_step
   add.w    d0,d0
   bra.s    .Lretrigger_set
.Lretrigger_step:
   lea      retrigger_steps(pc),a0
   move.b   0(a0,d1.w),d1
   ext.w    d1
   add.w    d1,d0
.Lretrigger_set:
   CLAMP_VOLUME d0
   move.b   d0,CHANNEL_VOLUME(a3)
   rts

/* uses d0, d1. */
tonePortamento:
   moveq    #0,d0
   move.b   CHANNEL_PORTA_SPEED(a3),d0
   lsl.w    #2,d0
   move.w   CHANNEL_PERIOD(a3),d1
   cmp.w    CHANNEL_TARGET_PERIOD(a3),d1
   bgt.s    .Lporta_down
   beq.s    .Lporta_return
   add.w    d0,d1
   cmp.w    CHANNEL_TARGET_PERIOD(a3),d1
   ble.s    .Lporta_set
   move.w   CHANNEL_TARGET_PERIOD(a3),d1
   bra.s    .Lporta_set
.Lporta_down:
   sub.w    d0,d1
   cmp.w    CHANNEL_TARGET_PERIOD(a3),d1
   bge.s    .Lporta_set
   move.w   CHANNEL_TARGET_PERIOD(a3),d1
.Lporta_set:
   move.w   d1,CHANNEL_PERIOD(a3)
.Lporta_return:
   rts

/* d0.w FT2's wave at position d1 (its sign bit is 32) times depth d2, shifted right by the macro's shift.
   uses a0. */
.macro WAVE shift
   moveq    #31,d0
   and.w    d1,d0
   lea      sine(pc),a0
   move.b   0(a0,d0.w),d0
   mulu.w   d2,d0
   lsr.l    #\shift,d0
   btst     #5,d1
   beq.s    .Lwave_positive\@
   neg.w    d0
.Lwave_positive\@:
.endm

/* uses d0-d2, a0. */
vibrato:
   moveq    #0,d1
   move.b   CHANNEL_VIBRATO_POSITION(a3),d1
   moveq    #0,d2
   move.b   CHANNEL_VIBRATO_DEPTH(a3),d2
   WAVE     5
   move.w   d0,CHANNEL_VIBRATO_OFFSET(a3)
   add.b    CHANNEL_VIBRATO_SPEED(a3),d1
   and.b    #63,d1
   move.b   d1,CHANNEL_VIBRATO_POSITION(a3)
   rts

/* uses d0-d2, a0. */
tremolo:
   moveq    #0,d1
   move.b   CHANNEL_TREMOLO_POSITION(a3),d1
   moveq    #0,d2
   move.b   CHANNEL_TREMOLO_DEPTH(a3),d2
   WAVE     6
   add.b    #64,d0
   move.b   d0,CHANNEL_TREMOLO_VOLUME(a3)
   add.b    CHANNEL_TREMOLO_SPEED(a3),d1
   and.b    #63,d1
   move.b   d1,CHANNEL_TREMOLO_POSITION(a3)
   rts

/* ---------------------------------------------------------------------------------------------- */
/* what the channel plays after this tick. d3 the volume. */

updateOutput:
   move.w   CHANNEL_PERIOD(a3),d0
   add.w    CHANNEL_VIBRATO_OFFSET(a3),d0
   tst.b    CHANNEL_EFFECT(a3)
   bne.s    .Loutput_frequency
   moveq    #0,d1
   move.b   CHANNEL_ARPEGGIO(a3),d1
   beq.s    .Loutput_frequency
   /* the arpeggio's three notes take turns by tick: base, + high nibble, + low nibble semitones. */
   moveq    #0,d2
   move.b   PLAYER_TICK(a5),d2
   divu.w   #3,d2
   swap     d2
   subq.w   #1,d2
   bne.s    .Loutput_arpeggio_low
   lsr.b    #4,d1
   bra.s    .Loutput_arpeggio
.Loutput_arpeggio_low:
   subq.w   #1,d2
   bne.s    .Loutput_frequency
   and.b    #15,d1
.Loutput_arpeggio:
   lsl.w    #6,d1
   sub.w    d1,d0
.Loutput_frequency:
   CLAMP_PERIOD d0
   /* a note mostly keeps its period from tick to tick: the frequency is looked up only when it changes. */
   cmp.w    CHANNEL_OUTPUT_PERIOD(a3),d0
   beq.s    .Loutput_volume
   move.w   d0,CHANNEL_OUTPUT_PERIOD(a3)
   bsr      frequency
   move.l   d0,OUTPUT_FREQUENCY(a2)
.Loutput_volume:
   moveq    #0,d3
   move.b   CHANNEL_VOLUME(a3),d3
   cmp.b    #7,CHANNEL_EFFECT(a3)
   bne.s    .Loutput_envelope
   moveq    #0,d0
   move.b   CHANNEL_TREMOLO_VOLUME(a3),d0
   add.w    d0,d3
   sub.w    #64,d3
   CLAMP_VOLUME d3
.Loutput_envelope:
   move.l   CHANNEL_INSTRUMENT(a3),d0
   beq.s    .Loutput_global
   move.l   d0,a1
   tst.b    ENVELOPE_COUNT(a1)
   beq.s    .Loutput_global
   bsr      envelopeStep
   mulu.w   d0,d3
   lsr.l    #6,d3
   tst.b    CHANNEL_KEY_ON(a3)
   bne.s    .Loutput_global
   /* after the key is released the volume fades out by the instrument's fadeout per tick. */
   move.w   CHANNEL_FADEOUT(a3),d0
   lsr.w    #7,d0
   mulu.w   d0,d3
   lsr.l    #8,d3
   move.w   CHANNEL_FADEOUT(a3),d0
   sub.w    INSTRUMENT_FADEOUT(a1),d0
   bhi.s    .Loutput_fadeout
   moveq    #0,d0
.Loutput_fadeout:
   move.w   d0,CHANNEL_FADEOUT(a3)
.Loutput_global:
   moveq    #0,d0
   move.b   PLAYER_GLOBAL_VOLUME(a5),d0
   mulu.w   d0,d3
   lsr.l    #6,d3
   move.b   d3,OUTPUT_VOLUME(a2)
   rts

/* d0.l the frequency of linear period d0.w, in 1/256 Hz. uses d1, a0. */
frequency:
   move.w   #PERIOD_MIDDLE,d1
   sub.w    d0,d1
   moveq    #0,d0
   tst.w    d1
   bpl.s    .Lfrequency_above
.Lfrequency_below:
   add.w    #SONG_OCTAVE_STEPS,d1
   subq.w   #1,d0
   tst.w    d1
   bmi.s    .Lfrequency_below
   bra.s    .Lfrequency_lookup
.Lfrequency_above:
   cmp.w    #SONG_OCTAVE_STEPS,d1
   blt.s    .Lfrequency_lookup
   sub.w    #SONG_OCTAVE_STEPS,d1
   addq.w   #1,d0
   bra.s    .Lfrequency_above
.Lfrequency_lookup:
   add.w    d1,d1
   add.w    d1,d1
   lea      song_frequencies(pc),a0
   move.l   0(a0,d1.w),d1
   tst.w    d0
   bmi.s    .Lfrequency_lower
   lsl.l    d0,d1
   move.l   d1,d0
   rts
.Lfrequency_lower:
   neg.w    d0
   lsr.l    d0,d1
   move.l   d1,d0
   rts

/* d0.l the volume envelope's value now (0 .. 255 in the low byte), one tick further along it;
   a1 the channel's instrument, kept. uses d1, d2, d4, d5, a0. */
envelopeStep:
   move.l   ENVELOPE_TICKS(a1),a0
   moveq    #0,d4
   move.b   ENVELOPE_COUNT(a1),d4
   moveq    #0,d1
   move.b   CHANNEL_ENVELOPE_POINT(a3),d1
   move.w   CHANNEL_ENVELOPE_TICK(a3),d2
.Lenvelope_seek:
   move.w   d1,d0
   addq.w   #1,d0
   cmp.w    d4,d0
   bge.s    .Lenvelope_point
   add.w    d0,d0
   cmp.w    0(a0,d0.w),d2
   blo.s    .Lenvelope_point
   addq.w   #1,d1
   bra.s    .Lenvelope_seek
.Lenvelope_point:
   move.b   d1,CHANNEL_ENVELOPE_POINT(a3)
   move.w   d1,d0
   addq.w   #1,d0
   cmp.w    d4,d0
   blt.s    .Lenvelope_between
   /* past the last point: the last point's value, even once the tick count wraps. */
   add.w    d4,d4
   move.w   -2(a0,d4.w),d0
   move.l   ENVELOPE_CURVE(a1),a0
   move.b   0(a0,d0.w),d5
   bra.s    .Lenvelope_sustain
.Lenvelope_between:
   move.w   d1,d0
   add.w    d0,d0
   move.w   0(a0,d0.w),d4
   cmp.w    d4,d2
   blo.s    .Lenvelope_before
   /* between two points the converter's curve holds the interpolated value. */
   move.l   ENVELOPE_CURVE(a1),a0
   move.b   0(a0,d2.w),d5
   bra.s    .Lenvelope_sustain
.Lenvelope_before:
   /* a tick before its point: curve[start] + rise * elapsed / (end - start), as song.c divides with
      arithDivS32U16. */
   move.w   2(a0,d0.w),d1
   move.w   d2,d5
   sub.w    d4,d5
   move.l   ENVELOPE_CURVE(a1),a0
   /* the rise, curve[end] - curve[start], as a signed word. */
   moveq    #0,d0
   move.b   0(a0,d1.w),d0
   sub.b    0(a0,d4.w),d0
   bcc.s    .Lenvelope_rise
   or.w     #0xff00,d0
.Lenvelope_rise:
   muls.w   d5,d0
   lea      0(a0,d4.w),a0
   sub.w    d4,d1
   move.w   d1,d4
   bsr      divideEnvelope
   add.b    (a0),d0
   move.b   d0,d5
.Lenvelope_sustain:
   /* d5 the value; a held key stops on the sustain point. */
   tst.b    CHANNEL_KEY_ON(a3)
   beq.s    .Lenvelope_advance
   moveq    #SONG_ENVELOPE_SUSTAIN,d0
   and.b    ENVELOPE_FLAGS(a1),d0
   beq.s    .Lenvelope_advance
   move.l   ENVELOPE_TICKS(a1),a0
   moveq    #0,d0
   move.b   ENVELOPE_SUSTAIN(a1),d0
   add.w    d0,d0
   cmp.w    0(a0,d0.w),d2
   beq.s    .Lenvelope_return
.Lenvelope_advance:
   addq.w   #1,d2
   move.w   d2,CHANNEL_ENVELOPE_TICK(a3)
   moveq    #SONG_ENVELOPE_LOOP,d0
   and.b    ENVELOPE_FLAGS(a1),d0
   beq.s    .Lenvelope_return
   move.l   ENVELOPE_TICKS(a1),a0
   moveq    #0,d0
   move.b   ENVELOPE_LOOP_END(a1),d0
   add.w    d0,d0
   cmp.w    0(a0,d0.w),d2
   bls.s    .Lenvelope_return
   moveq    #0,d0
   move.b   ENVELOPE_LOOP_START(a1),d0
   move.b   d0,CHANNEL_ENVELOPE_POINT(a3)
   add.w    d0,d0
   move.w   0(a0,d0.w),CHANNEL_ENVELOPE_TICK(a3)
.Lenvelope_return:
   moveq    #0,d0
   move.b   d5,d0
   rts

/* d0.l = d0.l / d4.w, the signed numerator by the unsigned denominator, rounded toward zero as C
   divides. divs when the quotient fits 16 bits (it always does for the envelopes tools/song_assets.py
   writes), else two unsigned word divisions. uses d4, d5 (d5 kept). */
divideEnvelope:
   tst.w    d4
   bmi.s    .Ldivide_long
   move.l   d4,-(sp)
   and.l    #0xffff,d4
   swap     d4
   lsr.l    #1,d4
   /* d4 = denominator << 15, the bound of a 16-bit quotient. */
   cmp.l    d4,d0
   bge.s    .Ldivide_long_restore
   neg.l    d4
   cmp.l    d4,d0
   ble.s    .Ldivide_long_restore
   move.l   (sp)+,d4
   divs.w   d4,d0
   ext.l    d0
   rts
.Ldivide_long_restore:
   move.l   (sp)+,d4
.Ldivide_long:
   move.l   d5,-(sp)
   move.l   d0,d5
   bpl.s    .Ldivide_magnitude
   neg.l    d0
.Ldivide_magnitude:
   move.l   d2,-(sp)
   move.l   d0,d2
   clr.w    d2
   swap     d2
   divu.w   d4,d2
   /* d2 upper word the remainder, lower the high quotient; the remainder heads the second division. */
   move.w   d2,-(sp)
   move.w   d0,d2
   divu.w   d4,d2
   move.w   (sp)+,d0
   swap     d0
   move.w   d2,d0
   tst.l    d5
   bpl.s    .Ldivide_sign
   neg.l    d0
.Ldivide_sign:
   move.l   (sp)+,d2
   move.l   (sp)+,d5
   rts

/* ---------------------------------------------------------------------------------------------- */
/* moving through the song. */

nextRow:
   moveq    #0,d0
   tst.b    PLAYER_JUMP(a5)
   beq.s    .Lnext_advance
   clr.b    PLAYER_JUMP(a5)
   move.b   PLAYER_BREAK_ROW(a5),d0
   /* the last order jumping to itself holds the ending forever: that is the song's end. */
   move.b   PLAYER_JUMP_ORDER(a5),d1
   cmp.b    PLAYER_ORDER(a5),d1
   bne.s    .Lnext_jump
   moveq    #0,d1
   move.b   PLAYER_ORDER(a5),d1
   addq.w   #1,d1
   moveq    #0,d2
   move.b   SONG_ORDER_COUNT(a4),d2
   cmp.w    d2,d1
   blt.s    .Lnext_jump
   move.b   SONG_ORDER_COUNT(a4),PLAYER_ORDER(a5)
   moveq    #0,d0
   bra.s    .Lnext_check_end
.Lnext_jump:
   move.b   PLAYER_JUMP_ORDER(a5),PLAYER_ORDER(a5)
   bra.s    .Lnext_check_end
.Lnext_advance:
   move.w   PLAYER_ROW(a5),d0
   addq.w   #1,d0
   bsr    patternRows
   cmp.w    d1,d0
   bhs.s    .Lnext_order
   move.w   d0,PLAYER_ROW(a5)
   rts
.Lnext_order:
   addq.b   #1,PLAYER_ORDER(a5)
   moveq    #0,d0
.Lnext_check_end:
   move.b   PLAYER_ORDER(a5),d1
   cmp.b    SONG_ORDER_COUNT(a4),d1
   blo.s    .Lnext_seek
   /* past the end the song starts over at its restart order with its starting volume and tempo. */
   move.b   SONG_RESTART(a4),d1
   cmp.b    SONG_ORDER_COUNT(a4),d1
   blo.s    .Lnext_restart
   moveq    #0,d1
.Lnext_restart:
   move.b   d1,PLAYER_ORDER(a5)
   move.b   #SONG_VOLUME_MAX,PLAYER_GLOBAL_VOLUME(a5)
   move.b   SONG_SPEED(a4),PLAYER_SPEED(a5)
   move.b   SONG_BPM(a4),PLAYER_BPM(a5)
.Lnext_seek:
   bsr.s    patternRows
   cmp.w    d1,d0
   blo.s    seekRow
   moveq    #0,d0
   /* falls through */

/* the cursor at the first cell of row d0.w of the current order's pattern. uses d1, d2, a0, a1. */
seekRow:
   move.w   d0,PLAYER_ROW(a5)
   moveq    #0,d1
   move.b   PLAYER_ORDER(a5),d1
   move.l   SONG_ORDERS(a4),a0
   move.b   0(a0,d1.w),d1
   add.w    d1,d1
   add.w    d1,d1
   move.l   SONG_PATTERNS(a4),a0
   move.l   0(a0,d1.w),a0
   moveq    #0,d1
   move.b   SONG_CHANNEL_COUNT(a4),d1
   mulu.w   d0,d1
   lea      cell_bytes(pc),a1
   bra.s    .Lseek_next
.Lseek_cell:
   move.b   (a0),d2
   bmi.s    .Lseek_packed
   addq.l   #5,a0
   bra.s    .Lseek_next
.Lseek_packed:
   and.w    #31,d2
   move.b   0(a1,d2.w),d2
   ext.w    d2
   add.w    d2,a0
.Lseek_next:
   dbra     d1,.Lseek_cell
   move.l   a0,PLAYER_CURSOR(a5)
   rts

/* d1.w the rows of the current order's pattern. uses a0. */
patternRows:
   moveq    #0,d1
   move.b   PLAYER_ORDER(a5),d1
   move.l   SONG_ORDERS(a4),a0
   move.b   0(a0,d1.w),d1
   add.w    d1,d1
   move.l   SONG_PATTERN_ROWS(a4),a0
   move.w   0(a0,d1.w),d1
   rts

/* ---------------------------------------------------------------------------------------------- */

sine:
   .byte    SONG_SINE_VALUES
retrigger_steps:
   .byte    SONG_RETRIGGER_STEPS
/* the bytes of a packed cell by its five field flags: the flag byte and one per field present. */
cell_bytes:
   .byte    1, 2, 2, 3, 2, 3, 3, 4, 2, 3, 3, 4, 3, 4, 4, 5, 2, 3, 3, 4, 3, 4, 4, 5, 3, 4, 4, 5, 4, 5, 5, 6
   .even
song_frequencies:
   .long    SONG_FREQUENCY_VALUES
