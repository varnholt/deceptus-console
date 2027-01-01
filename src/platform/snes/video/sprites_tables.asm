.include "hdr.asm"
.accu 16
.index 16
.16bit
.base $c0

; the sprite commit's palette and oam transfers on dma channel six, through the registers
; directly: the library's copy routines cost about three vblank lines each on top of their bytes.
.define DMA_CHANNEL_6 $4360

.section "snes_obj_tables" semisuperfree banks 2-15
; void snesObjRunTables(const DeceptusU8 *palettes, DeceptusU16 palette_bytes, const DeceptusU8 *oam,
;                       DeceptusU16 oam_bytes)
; the palettes go to cgram from colour 128, when palette_bytes is not zero; the first oam_bytes of
; the oam's low table from its first entry, then all 32 bytes of its high table.
snesObjRunTables:
    php
    rep #$30
    phd
    ; return address 3 bytes, saved state 3 bytes: palettes 7,s (bank 9,s), palette_bytes 11,s,
    ; oam 13,s (bank 15,s), oam_bytes 17,s.
    lda #DMA_CHANNEL_6 & $ff00
    tcd
    sep #$20
    ; one register, one byte per unit.
    stz.b DMA_CHANNEL_6 & $ff
    rep #$20
    lda 11,s
    beq obj_tables_oam
    sta.b (DMA_CHANNEL_6 & $ff) + 5
    lda 7,s
    sta.b (DMA_CHANNEL_6 & $ff) + 2
    sep #$20
    lda 9,s
    sta.b (DMA_CHANNEL_6 & $ff) + 4
    lda #$22
    sta.b (DMA_CHANNEL_6 & $ff) + 1
    lda #128
    sta.l $002121
    lda #$40
    sta.l $00420b
    rep #$20
obj_tables_oam:
    sep #$20
    lda 15,s
    sta.b (DMA_CHANNEL_6 & $ff) + 4
    lda #$04
    sta.b (DMA_CHANNEL_6 & $ff) + 1
    rep #$20
    lda 17,s
    beq obj_tables_high
    sta.b (DMA_CHANNEL_6 & $ff) + 5
    lda #0
    sta.l $002102
    lda 13,s
    sta.b (DMA_CHANNEL_6 & $ff) + 2
    sep #$20
    lda #$40
    sta.l $00420b
    rep #$20
obj_tables_high:
    lda #$0100
    sta.l $002102
    lda #32
    sta.b (DMA_CHANNEL_6 & $ff) + 5
    lda 13,s
    clc
    adc #512
    sta.b (DMA_CHANNEL_6 & $ff) + 2
    sep #$20
    lda #$40
    sta.l $00420b
    rep #$20
    pld
    plp
    rtl
.ends
