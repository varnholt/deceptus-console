.include "hdr.asm"
.accu 16
.index 16
.16bit
.base $c0

; streamed background cells. scrolling loads and releases a column or row of
; cells per plane each presentation, and the compiled c spent most of every cell
; on far-pointer arithmetic into the bank-7f work area. these entry points
; handle the common cases and call the c reference functions in background.c,
; before changing any state, for everything else:
; - load: cell inside the room and outside the union of the plane's enabled
;   clip rectangles, row in the row table, pattern zero, resident, or placed in
;   a free slot the plane can address (acquirePattern); a static cell whose
;   fixed slot is valid (placeStaticPattern).
; - release: every case (releaseCell); the slot keeps its pattern until it is
;   taken for another one.
; - place: a load whose pattern and attributes the caller already read.
; - direct clip refresh: both passes of the animated refresh in
;   snesBackgroundPrepare for a clip that is the topmost source of its cells.
; - upload staging: one transfer command per queued pattern (stageUploads), the
;   vblank batches of the staged list (batchDma), and the queue reset after
;   staging.
; the offsets are those of SnesBackgroundWork and SnesBackgroundCellView;
; background.c fails to compile if the layouts move them.
.define SNES_BG_RESIDENT 0
.define SNES_BG_REFERENCES 2288
.define SNES_BG_HASH_KEYS 6864
.define SNES_BG_HASH_SLOTS 10960
.define SNES_BG_MAPS 15056
.define SNES_BG_UPLOADS 23248
.define SNES_BG_DMA_COUNT 25600
.define SNES_BG_DMA 25602
.define SNES_BG_DMA_COMMANDS 192
.define SNES_BG_DMA_BATCH_COUNT 32536
.define SNES_BG_DMA_BATCH_ENDS 32538
.define SNES_BG_DMA_LAST_BUDGET 32546
.define DMA_BATCHES 4
.define DMA_BUDGET 36000
.define DMA_COMMAND_COST 768
.define SNES_BG_PENDING 27186
.define SNES_BG_DOMAINS 28330
.define SNES_BG_DIRTY_COLUMNS 29474
.define SCROLL_CELLS 3
.define SNES_BG_REFRESH_CHANGED 29482
.define SNES_BG_DIRTY_ROWS 30440
.define SNES_BG_DMA_BYTES 30448
.define SNES_BG_SLOTS 1144
; the heads of the slot lists in snes_background_slot_next and _prev (background_work.h).
.define SNES_BG_FREE_LIST SNES_BG_SLOTS
.define SNES_BG_COOLING_LIST SNES_BG_SLOTS+3
.define SNES_BG_UPLOAD_COUNT 30452
.define SNES_BG_ROOM_CELLS 30456
.define SNES_BG_HASH_TOMBSTONES 30458
.define SNES_BG_ROW_OFFSETS 30466
.define SNES_BG_STATUS_ERROR 32524
.define VIEW_COLUMNS 0
.define VIEW_ROWS 2
.define VIEW_PATTERNS 4
.define VIEW_CHUNKS 8
.define VIEW_CLIP_LEFT 16
.define VIEW_CLIP_TOP 20
.define VIEW_CLIP_RIGHT 24
.define VIEW_CLIP_BOTTOM 28
.define VIEW_POOL_FIRST 32
.define VIEW_POOL_END 34
.define VIEW_SHARED_PATTERNS 36
.define OVERFLOW_TILE 136
.define OVERFLOW_ADDRESS $1880
.define REFRESH_CHUNKS 0
.define REFRESH_PLANE 4
.define REFRESH_LEFT 6
.define REFRESH_TOP 8
.define REFRESH_RIGHT 10
.define REFRESH_BOTTOM 12
.define REFRESH_OFFSET 14
.define REFRESH_COLUMNS 16

.section "snes_background_cell" semisuperfree banks 2-15
; byte offset of the cell in the plane's map, mapAddress(x, y) * 2 plus 4096
; per plane, into a. expects plane, x, y at 13,s, 15,s, 17,s (one jsr deeper).
cell_map_offset:
    lda 17,s
    and #31
    asl a
    asl a
    asl a
    asl a
    asl a
    sta.b tcc__r1
    lda 15,s
    and #63
    cmp #32
    bcc cell_map_low
    ; carry set: (x - 32) + 1024
    adc #1024-32-1
cell_map_low:
    ora.b tcc__r1
    asl a
    sta.b tcc__r1
    lda 13,s
    xba
    asl a
    asl a
    asl a
    asl a
    ora.b tcc__r1
    rts

cell_bits:
    .dw 1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768

; a = slot, kept. carry clear when the plane at 15,s (one jsr deeper than the
; entry points) can address the slot: slotAddressable in background.c.
slot_addressable:
    pha
    lda 15,s
    beq slot_addressable_zero
    pla
    cmp #768
    bcc slot_addressable_done
    cmp #1024
    bcs slot_addressable_yes
    sec
    rts
slot_addressable_yes:
    clc
slot_addressable_done:
    rts
slot_addressable_zero:
    pla
    cmp #1024
    rts

; a = domain key. removes its hash entry, if any: hashRemove in background.c.
release_domain:
    pea 0
    pha
    jsl snesBackgroundHashFind
    pla
    pla
    lda.b tcc__r0
    cmp #$ffff
    beq release_domain_done
    ; tcc__r0 = hole, x = next entry, both as byte offsets.
    asl a
    sta.b tcc__r0
    tax
release_shift_next:
    txa
    inc a
    inc a
    and #4095
    tax
    lda.l snes_background_storage+SNES_BG_HASH_KEYS,x
    cmp #$ffff
    beq release_shift_end
    cmp #$fffe
    beq release_shift_next
    sta.b tcc__r1
    ; its home entry, as hashHome.
    asl a
    asl a
    asl a
    asl a
    asl a
    eor.b tcc__r1
    sta.b tcc__r3
    lda.b tcc__r1
    lsr a
    lsr a
    lsr a
    eor.b tcc__r3
    and #2047
    asl a
    sta.b tcc__r3
    ; an entry may fill the hole when the hole lies on its probe path:
    ; (next - home) >= (next - hole), all modulo the table.
    txa
    sec
    sbc.b tcc__r3
    and #4095
    sta.b tcc__r3
    txa
    sec
    sbc.b tcc__r0
    and #4095
    cmp.b tcc__r3
    beq release_shift_move
    bcs release_shift_next
release_shift_move:
    lda.l snes_background_storage+SNES_BG_HASH_SLOTS,x
    phx
    ldx.b tcc__r0
    sta.l snes_background_storage+SNES_BG_HASH_SLOTS,x
    lda.b tcc__r1
    sta.l snes_background_storage+SNES_BG_HASH_KEYS,x
    plx
    stx.b tcc__r0
    bra release_shift_next
release_shift_end:
    ldx.b tcc__r0
    lda #$ffff
    sta.l snes_background_storage+SNES_BG_HASH_KEYS,x
release_domain_done:
    rts

; x = slot * 2, kept. takes the slot out of its list: unlinkSlot in
; background.c. a and y are not kept.
unlink_slot:
    lda.l snes_background_slot_prev,x
    asl a
    tay
    lda.l snes_background_slot_next,x
    phx
    tyx
    sta.l snes_background_slot_next,x
    asl a
    tax
    tya
    lsr a
    sta.l snes_background_slot_prev,x
    plx
    rts

; a = list head, tcc__r5 = slot. appends the slot to the list: appendSlot in
; background.c. a, x and y are not kept.
append_slot:
    asl a
    tax
    lda.l snes_background_slot_prev,x
    tay
    lda.b tcc__r5
    sta.l snes_background_slot_prev,x
    txa
    lsr a
    pha
    lda.b tcc__r5
    asl a
    tax
    pla
    sta.l snes_background_slot_next,x
    tya
    sta.l snes_background_slot_prev,x
    asl a
    tax
    lda.b tcc__r5
    sta.l snes_background_slot_next,x
    rts

; queues the upload of slot tcc__r5 unless it is pending: queueUpload in
; background.c. a is not kept.
queue_upload:
    ldx.b tcc__r5
    sep #$20
    lda.l snes_background_storage+SNES_BG_PENDING,x
    bne queue_upload_done
    lda #1
    sta.l snes_background_storage+SNES_BG_PENDING,x
    rep #$20
    lda.l snes_background_storage+SNES_BG_UPLOAD_COUNT
    asl a
    tax
    lda.b tcc__r5
    sta.l snes_background_storage+SNES_BG_UPLOADS,x
    lda.l snes_background_storage+SNES_BG_UPLOAD_COUNT
    inc a
    sta.l snes_background_storage+SNES_BG_UPLOAD_COUNT
    lda.l snes_background_storage+SNES_BG_DMA_BYTES
    clc
    adc #32
    sta.l snes_background_storage+SNES_BG_DMA_BYTES
queue_upload_done:
    rep #$20
    rts

; early bail-outs of the load path branch here; load_slow is out of 8-bit reach.
load_slow_near:
    jmp load_slow

; void snesBackgroundPlaceCellFast(DeceptusU16 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU16 dirty,
;                                  DeceptusU16 pattern, DeceptusU16 attributes)
; loadCell for a cell whose source words the caller read; the load path's
; fallback reads the same words again through cellSource.
snesBackgroundPlaceCellFast:
    php
    rep #$30
    phd
    phx
    phy
    lda #0
    tcd
    lda 21,s
    and #$dc00
    sta.b tcc__r3
    lda 19,s
    beq place_blank
    jmp load_pattern
place_blank:
    jmp load_tile

; void snesBackgroundLoadCellFast(DeceptusU16 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU16 dirty)
snesBackgroundLoadCellFast:
    php
    rep #$30
    phd
    phx
    phy
    lda #0
    tcd
    ; return address 3 bytes, saved state 7 bytes: plane 11,s, x 13,s, y 15,s, dirty 17,s.
    ; unsigned compares also send negative coordinates to the c path.
    lda 13,s
    cmp.l snes_background_cell_view+VIEW_COLUMNS
    bcs load_slow_near
    lda 15,s
    cmp.l snes_background_cell_view+VIEW_ROWS
    bcs load_slow_near
    cmp #1024
    bcs load_slow_near
    lda 11,s
    asl a
    tax
    lda.l snes_background_cell_view+VIEW_CLIP_RIGHT,x
    beq load_outside_clips
    lda 13,s
    cmp.l snes_background_cell_view+VIEW_CLIP_LEFT,x
    bcc load_outside_clips
    cmp.l snes_background_cell_view+VIEW_CLIP_RIGHT,x
    bcs load_outside_clips
    lda 15,s
    cmp.l snes_background_cell_view+VIEW_CLIP_TOP,x
    bcc load_outside_clips
    cmp.l snes_background_cell_view+VIEW_CLIP_BOTTOM,x
    bcc load_slow_near
load_outside_clips:
    lda 15,s
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_ROW_OFFSETS,x
    clc
    adc 13,s
    cmp.l snes_background_storage+SNES_BG_ROOM_CELLS
    bcs load_slow_near
    sta.b tcc__r2
    ; chunk table entry offset >> 13, four bytes per far pointer.
    xba
    and #$00e0
    lsr a
    lsr a
    lsr a
    tay
    lda 11,s
    asl a
    asl a
    tax
    lda.l snes_background_cell_view+VIEW_CHUNKS,x
    sta.b tcc__r0
    lda.l snes_background_cell_view+VIEW_CHUNKS+2,x
    sta.b tcc__r0h
    lda [tcc__r0],y
    tax
    iny
    iny
    lda [tcc__r0],y
    sta.b tcc__r1h
    stx.b tcc__r1
    ; two words per cell: pattern, attributes.
    lda.b tcc__r2
    and #8191
    asl a
    asl a
    tay
    iny
    iny
    lda [tcc__r1],y
    and #$dc00
    sta.b tcc__r3
    dey
    dey
    lda [tcc__r1],y
    bmi load_static
    bne load_pattern
    jmp load_tile
load_static:
    jmp load_static_cell
load_pattern:
    cmp.l snes_background_cell_view+VIEW_PATTERNS
    bcs load_slow
    sta.b tcc__r2
    lda 11,s
    beq load_domain
    lda.b tcc__r2
    ora #$4000
    sta.b tcc__r2
load_domain:
    pea 1
    lda.b tcc__r2
    pha
    jsl snesBackgroundHashFind
    pla
    pla
    lda.b tcc__r0
    cmp #$ffff
    beq load_slow
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_HASH_KEYS,x
    cmp.b tcc__r2
    bne load_miss
    lda.l snes_background_storage+SNES_BG_HASH_SLOTS,x
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_REFERENCES,x
    bne load_hit_counted
    ; an unreferenced slot that kept the pattern leaves its list.
    jsr unlink_slot
    lda #0
load_hit_counted:
    inc a
    sta.l snes_background_storage+SNES_BG_REFERENCES,x
    txa
    lsr a
    jmp load_tile

load_slow:
    ; each push moves the next argument to 17,s.
    lda 17,s
    pha
    lda 17,s
    pha
    lda 17,s
    pha
    lda 17,s
    pha
    jsl snesBackgroundLoadCell
    pla
    pla
    pla
    pla
    jmp load_return

load_miss:
    ; x = key * 2 of the insert position, tcc__r2 = domain key. the other
    ; plane's entry for the pattern may share its slot, when cells of both
    ; planes show the pattern.
    stx.b tcc__r4
    lda.b tcc__r2
    and #7
    asl a
    tax
    lda.l cell_bits,x
    sta.b tcc__r0
    lda.l snes_background_cell_view+VIEW_SHARED_PATTERNS
    sta.b tcc__r1
    lda.l snes_background_cell_view+VIEW_SHARED_PATTERNS+2
    sta.b tcc__r1h
    lda.b tcc__r2
    and #$3fff
    lsr a
    lsr a
    lsr a
    tay
    lda [tcc__r1],y
    and.b tcc__r0
    bne load_miss_other
    jmp load_free
load_miss_other:
    pea 0
    lda.b tcc__r2
    eor #$4000
    pha
    jsl snesBackgroundHashFind
    pla
    pla
    lda.b tcc__r0
    cmp #$ffff
    beq load_free
    asl a
    tax
    lda.b tcc__r2
    eor #$4000
    cmp.l snes_background_storage+SNES_BG_HASH_KEYS,x
    bne load_free
    lda.l snes_background_storage+SNES_BG_HASH_SLOTS,x
    jsr slot_addressable
    bcs load_free
    sta.b tcc__r5
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_REFERENCES,x
    bne load_other_counted
    jsr unlink_slot
load_other_counted:
    lda.b tcc__r5
    jmp load_insert
load_free:
    ; a pattern that follows the last claimed one takes the slot after the last
    ; claimed slot when that is free and the plane can address it (takeNextSlot).
    lda.b tcc__r2
    dec a
    cmp.l snes_background_last_claim_key
    bne load_free_oldest
    lda.l snes_background_last_claim_slot
    inc a
    cmp.l snes_background_cell_view+VIEW_POOL_END
    bcs load_free_oldest
    sta.b tcc__r5
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_REFERENCES,x
    bne load_free_oldest
    lda.l snes_background_slot_freed,x
    cmp.l snes_background_preparation
    beq load_free_oldest
    lda.b tcc__r5
    jsr slot_addressable
    bcs load_free_oldest
    jmp load_free_take
load_free_oldest:
    ; the oldest free slot only this plane addresses, else the oldest one both
    ; planes address: takeSlot in background.c.
    lda 11,s
    clc
    adc #SNES_BG_FREE_LIST+1
    sta.b tcc__r0
    asl a
    tax
    lda.l snes_background_slot_next,x
    cmp.b tcc__r0
    bne load_free_take
    ldx #SNES_BG_FREE_LIST*2
    lda.l snes_background_slot_next,x
    cmp #SNES_BG_FREE_LIST
    bne load_free_take
    ; no free slot: the c path takes a cooling one or reports the full cache.
    jmp load_slow
load_free_take:
    sta.b tcc__r5
    asl a
    tax
    jsr unlink_slot
    ; forget the pattern the slot kept: drop its hash entries (forgetPattern).
    ; tcc__r4 holds the slot's planes from here on, so the insert position is
    ; found again below. the hash deletion uses tcc__r3, the cell's attributes.
    lda.b tcc__r3
    pha
    ldx.b tcc__r5
    sep #$20
    lda.l snes_background_storage+SNES_BG_DOMAINS,x
    sta.b tcc__r4
    lda #0
    sta.l snes_background_storage+SNES_BG_DOMAINS,x
    rep #$20
    lda.b tcc__r4
    and #1
    beq load_free_domain_one
    lda.b tcc__r5
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_RESIDENT,x
    jsr release_domain
load_free_domain_one:
    lda.b tcc__r4
    and #2
    beq load_free_rehash
    lda.b tcc__r5
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_RESIDENT,x
    ora #$4000
    jsr release_domain
load_free_rehash:
    ; dropping entries may have moved others: find the insert position again. the
    ; table holds at most one entry per pool slot and shared pattern, so it has room.
    pea 1
    lda.b tcc__r2
    pha
    jsl snesBackgroundHashFind
    pla
    pla
    lda.b tcc__r0
    asl a
    sta.b tcc__r4
    pla
    sta.b tcc__r3
    lda.b tcc__r5
    asl a
    tax
    lda.b tcc__r2
    and #$3fff
    sta.l snes_background_storage+SNES_BG_RESIDENT,x
    lda.b tcc__r2
    sta.l snes_background_last_claim_key
    lda.b tcc__r5
    sta.l snes_background_last_claim_slot
    jsr queue_upload
    lda.b tcc__r5
load_insert:
    ; a = slot. claim the hash entry and count the reference.
    sta.b tcc__r5
    ldx.b tcc__r4
    lda.l snes_background_storage+SNES_BG_HASH_KEYS,x
    cmp #$fffe
    bne load_insert_key
    lda.l snes_background_storage+SNES_BG_HASH_TOMBSTONES
    dec a
    sta.l snes_background_storage+SNES_BG_HASH_TOMBSTONES
load_insert_key:
    lda.b tcc__r2
    sta.l snes_background_storage+SNES_BG_HASH_KEYS,x
    lda.b tcc__r5
    sta.l snes_background_storage+SNES_BG_HASH_SLOTS,x
    tax
    lda 11,s
    inc a
    sep #$20
    ora.l snes_background_storage+SNES_BG_DOMAINS,x
    sta.l snes_background_storage+SNES_BG_DOMAINS,x
    rep #$20
    lda.b tcc__r5
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_REFERENCES,x
    inc a
    sta.l snes_background_storage+SNES_BG_REFERENCES,x
    lda.b tcc__r5

load_tile:
    ; a = slot. slotTile(plane, slot) with the plane's priority bit.
    tay
    lda 11,s
    beq load_plane_zero
    tya
    cmp #768
    bcs load_high_slot
    adc #256
    bra load_plane_one
load_high_slot:
    ; carry set: slot - 1024 + OVERFLOW_TILE.
    sbc #1024-OVERFLOW_TILE
load_plane_one:
    ora #$2000
    bra load_word
load_plane_zero:
    tya
load_word:
    ora.b tcc__r3
    sta.b tcc__r2
    jsr cell_map_offset
    tax
    lda.b tcc__r2
    sta.l snes_background_storage+SNES_BG_MAPS,x
    lda 17,s
    cmp #1
    beq load_dirty_column
    cmp #2
    beq load_dirty_row
    jmp load_return
load_dirty_row:
    ; dirty row: dirty_rows[plane][(y & 31) >> 4] bit (y & 15).
    lda 15,s
    and #15
    asl a
    tax
    lda.l cell_bits,x
    sta.b tcc__r1
    lda 15,s
    and #16
    lsr a
    lsr a
    lsr a
    sta.b tcc__r2
    lda 11,s
    asl a
    asl a
    ora.b tcc__r2
    tax
    lda.l snes_background_storage+SNES_BG_DIRTY_ROWS,x
    bit.b tcc__r1
    bne load_return
    ora.b tcc__r1
    sta.l snes_background_storage+SNES_BG_DIRTY_ROWS,x
    lda.l snes_background_storage+SNES_BG_DMA_BYTES
    clc
    adc #128
    sta.l snes_background_storage+SNES_BG_DMA_BYTES
    bra load_return
load_dirty_column:
    ; markColumnDirty: dirty_columns[plane] holds a count, then the columns.
    lda 13,s
    and #63
    sta.b tcc__r1
    lda 11,s
    asl a
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_DIRTY_COLUMNS,x
    and #$00ff
    sta.b tcc__r2
    tay
    beq load_column_append
load_column_scan:
    inx
    lda.l snes_background_storage+SNES_BG_DIRTY_COLUMNS,x
    and #$00ff
    cmp.b tcc__r1
    beq load_column_done
    dey
    bne load_column_scan
load_column_append:
    ; x = plane * 4 + count: the new column goes after the last one.
    lda.b tcc__r2
    cmp #SCROLL_CELLS
    bcs load_column_overflow
    inx
    sep #$20
    lda.b tcc__r1
    sta.l snes_background_storage+SNES_BG_DIRTY_COLUMNS,x
    rep #$20
    lda 11,s
    asl a
    asl a
    tax
    sep #$20
    lda.b tcc__r2
    inc a
    sta.l snes_background_storage+SNES_BG_DIRTY_COLUMNS,x
    rep #$20
    lda.l snes_background_storage+SNES_BG_DMA_BYTES
    clc
    adc #64
    sta.l snes_background_storage+SNES_BG_DMA_BYTES
    bra load_column_done
load_column_overflow:
    sep #$20
    lda #1
    sta.l snes_background_storage+SNES_BG_STATUS_ERROR
load_column_done:
    rep #$20
load_return:
    ply
    plx
    pld
    plp
    rtl

; static cell: pattern in a with its flag, [tcc__r1],y at the pattern word,
; whose attribute word holds the tile. the slot the tile names must lie outside
; the cache pool and be one the plane addresses.
load_static_cell:
    and #$3fff
    cmp.l snes_background_cell_view+VIEW_PATTERNS
    bcs load_static_slow
    sta.b tcc__r2
    iny
    iny
    lda [tcc__r1],y
    and #1023
    tay
    lda 11,s
    beq load_static_plane_zero
    tya
    cmp #256
    bcs load_static_shared
    ; foreground overflow tiles name slots 1024 and up; lower tiles are none.
    cmp #OVERFLOW_TILE
    bcc load_static_slow
    ; carry set.
    adc #1024-OVERFLOW_TILE-1
    bra load_static_slot
load_static_shared:
    ; carry set.
    sbc #256
    bra load_static_slot
load_static_plane_zero:
    tya
load_static_slot:
    cmp.l snes_background_cell_view+VIEW_POOL_FIRST
    bcc load_static_owned
    cmp.l snes_background_cell_view+VIEW_POOL_END
    bcc load_static_slow
load_static_owned:
    sta.b tcc__r5
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_RESIDENT,x
    cmp.b tcc__r2
    beq load_static_resident
    lda.b tcc__r2
    sta.l snes_background_storage+SNES_BG_RESIDENT,x
    jsr queue_upload
load_static_resident:
    lda.b tcc__r5
    jmp load_tile
load_static_slow:
    jmp load_slow

; void snesBackgroundReleaseCellFast(DeceptusU16 plane, DeceptusI16 x, DeceptusI16 y)
snesBackgroundReleaseCellFast:
    php
    rep #$30
    phd
    phx
    phy
    lda #0
    tcd
    ; plane 11,s, x 13,s, y 15,s.
    jsr cell_map_offset
    sta.b tcc__r2
    tax
    lda.l snes_background_storage+SNES_BG_MAPS,x
    and #1023
    tay
    lda 11,s
    beq release_plane_zero
    tya
    cmp #256
    bcc release_low_tile
    sbc #256
    bra release_slot
release_low_tile:
    ; carry clear: tile - OVERFLOW_TILE + 1024.
    adc #1024-OVERFLOW_TILE
    bra release_slot
release_plane_zero:
    tya
release_slot:
    beq release_clear
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_REFERENCES,x
    beq release_clear
    dec a
    sta.l snes_background_storage+SNES_BG_REFERENCES,x
    bne release_clear
    ; last reference: the slot joins the cooling list of its kind and keeps its
    ; pattern (releaseCell).
    txa
    lsr a
    sta.b tcc__r5
    cmp #768
    bcc release_kind_both
    cmp #1024
    bcc release_kind_low
    lda #SNES_BG_COOLING_LIST+2
    bra release_append
release_kind_low:
    lda #SNES_BG_COOLING_LIST+1
    bra release_append
release_kind_both:
    lda #SNES_BG_COOLING_LIST
release_append:
    jsr append_slot
    lda.b tcc__r5
    asl a
    tax
    lda.l snes_background_preparation
    sta.l snes_background_slot_freed,x
release_clear:
    ldx.b tcc__r2
    lda 11,s
    beq release_blank
    lda #256
release_blank:
    sta.l snes_background_storage+SNES_BG_MAPS,x
release_return:
    ply
    plx
    pld
    plp
    rtl
; source words of the clip cell at offset a: pattern into a, attributes
; masked to $dc00 into tcc__r3.
clip_source:
    pha
    xba
    and #$00e0
    lsr a
    lsr a
    lsr a
    tay
    lda.l snes_background_clip_refresh+REFRESH_CHUNKS
    sta.b tcc__r0
    lda.l snes_background_clip_refresh+REFRESH_CHUNKS+2
    sta.b tcc__r0h
    lda [tcc__r0],y
    tax
    iny
    iny
    lda [tcc__r0],y
    sta.b tcc__r1h
    stx.b tcc__r1
    pla
    and #8191
    asl a
    asl a
    tay
    iny
    iny
    lda [tcc__r1],y
    and #$dc00
    sta.b tcc__r3
    dey
    dey
    lda [tcc__r1],y
    rts

; void snesBackgroundRefreshClipFast(void)
; both passes over snes_background_clip_refresh: mark the cells whose resident
; pattern or attributes differ from the clip frame and release them, then load
; the marked cells in row order.
; locals: x 1,s, y 3,s, cell offset 5,s, row offset 7,s, mark index 9,s,
; pattern 11,s, attributes 13,s.
snesBackgroundRefreshClipFast:
    php
    rep #$30
    phd
    phx
    phy
    lda #0
    tcd
    tsc
    sec
    sbc #14
    tcs
    lda #0
    sta 9,s
    lda.l snes_background_clip_refresh+REFRESH_OFFSET
    sta 7,s
    lda.l snes_background_clip_refresh+REFRESH_TOP
    sta 3,s
refresh_mark_row:
    lda 3,s
    cmp.l snes_background_clip_refresh+REFRESH_BOTTOM
    bcc refresh_mark_columns
    jmp refresh_load_start
refresh_mark_columns:
    lda 7,s
    sta 5,s
    lda.l snes_background_clip_refresh+REFRESH_LEFT
    sta 1,s
refresh_mark_cell:
    lda 1,s
    cmp.l snes_background_clip_refresh+REFRESH_RIGHT
    bcc refresh_mark_test
    jmp refresh_mark_next_row
refresh_mark_test:
    lda 5,s
    jsr clip_source
    sta 11,s
    lda.l snes_background_clip_refresh+REFRESH_PLANE
    beq refresh_mark_expected
    lda #$2000
    tsb.b tcc__r3
refresh_mark_expected:
    ; map offset of (x, y) in the plane's map, as cell_map_offset.
    lda 3,s
    and #31
    asl a
    asl a
    asl a
    asl a
    asl a
    sta.b tcc__r1
    lda 1,s
    and #63
    cmp #32
    bcc refresh_mark_low
    adc #1024-32-1
refresh_mark_low:
    ora.b tcc__r1
    asl a
    sta.b tcc__r1
    lda.l snes_background_clip_refresh+REFRESH_PLANE
    xba
    asl a
    asl a
    asl a
    asl a
    ora.b tcc__r1
    tax
    lda.l snes_background_storage+SNES_BG_MAPS,x
    sta.b tcc__r1
    ; the attribute bits must match.
    and #$fc00
    cmp.b tcc__r3
    bne refresh_mark_changed
    ; tileSlot, then the resident pattern must match.
    lda.b tcc__r1
    and #1023
    tay
    lda.l snes_background_clip_refresh+REFRESH_PLANE
    beq refresh_mark_slot_zero
    tya
    cmp #256
    bcc refresh_mark_low_tile
    sbc #256
    bra refresh_mark_slot
refresh_mark_low_tile:
    ; carry clear: tile - OVERFLOW_TILE + 1024.
    adc #1024-OVERFLOW_TILE
    bra refresh_mark_slot
refresh_mark_slot_zero:
    tya
refresh_mark_slot:
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_RESIDENT,x
    cmp 11,s
    bne refresh_mark_changed
    lda 9,s
    tax
    sep #$20
    lda #0
    sta.l snes_background_storage+SNES_BG_REFRESH_CHANGED,x
    rep #$20
    bra refresh_mark_advance
refresh_mark_changed:
    lda 9,s
    tax
    sep #$20
    lda #1
    sta.l snes_background_storage+SNES_BG_REFRESH_CHANGED,x
    rep #$20
    ; releaseCell(plane, x, y): y pushed first.
    lda 3,s
    pha
    lda 3,s
    pha
    lda.l snes_background_clip_refresh+REFRESH_PLANE
    pha
    jsl snesBackgroundReleaseCellFast
    pla
    pla
    pla
refresh_mark_advance:
    lda 1,s
    inc a
    sta 1,s
    lda 5,s
    inc a
    sta 5,s
    lda 9,s
    inc a
    sta 9,s
    jmp refresh_mark_cell
refresh_mark_next_row:
    lda 7,s
    clc
    adc.l snes_background_clip_refresh+REFRESH_COLUMNS
    sta 7,s
    lda 3,s
    inc a
    sta 3,s
    jmp refresh_mark_row

refresh_load_start:
    lda #0
    sta 9,s
    lda.l snes_background_clip_refresh+REFRESH_OFFSET
    sta 7,s
    lda.l snes_background_clip_refresh+REFRESH_TOP
    sta 3,s
refresh_load_row:
    lda 3,s
    cmp.l snes_background_clip_refresh+REFRESH_BOTTOM
    bcc refresh_load_columns
    jmp refresh_done
refresh_load_columns:
    lda 7,s
    sta 5,s
    lda.l snes_background_clip_refresh+REFRESH_LEFT
    sta 1,s
refresh_load_cell:
    lda 1,s
    cmp.l snes_background_clip_refresh+REFRESH_RIGHT
    bcs refresh_load_next_row
    lda 9,s
    tax
    lda.l snes_background_storage+SNES_BG_REFRESH_CHANGED,x
    and #$00ff
    beq refresh_load_advance
    lda 5,s
    jsr clip_source
    sta 11,s
    ; the place entry masks the attributes itself.
    lda.b tcc__r3
    sta 13,s
    ; snesBackgroundPlaceCellFast(plane, x, y, 2, pattern, attributes).
    lda 13,s
    pha
    lda 13,s
    pha
    pea 2
    lda 9,s
    pha
    lda 9,s
    pha
    lda.l snes_background_clip_refresh+REFRESH_PLANE
    pha
    jsl snesBackgroundPlaceCellFast
    tsc
    clc
    adc #12
    tcs
refresh_load_advance:
    lda 1,s
    inc a
    sta 1,s
    lda 5,s
    inc a
    sta 5,s
    lda 9,s
    inc a
    sta 9,s
    bra refresh_load_cell
refresh_load_next_row:
    lda 7,s
    clc
    adc.l snes_background_clip_refresh+REFRESH_COLUMNS
    sta 7,s
    lda 3,s
    inc a
    sta 3,s
    jmp refresh_load_row
refresh_done:
    tsc
    clc
    adc #14
    tcs
    ply
    plx
    pld
    plp
    rtl
; void snesBackgroundStageUploads(void): stageUploads in background.c. one 32-byte
; command per queued slot that still holds a pattern, from the room's pattern chunks
; (snes_background_pattern_chunks) to the slot's video address; a full list becomes
; SNES_BG_EMPTY, as stageDma makes it.
snesBackgroundStageUploads:
    php
    rep #$30
    phd
    phx
    phy
    lda #0
    tcd
    lda.l snes_background_pattern_chunks
    sta.b tcc__r0
    lda.l snes_background_pattern_chunks+2
    sta.b tcc__r0h
    stz.b tcc__r3
    ; the previous upload's slot and pattern, for runs that extend its transfer.
    lda #$ffff
    sta.b tcc__r9
    sta.b tcc__r10
stage_uploads_next:
    ; tcc__r3 = index * 2 into the upload list.
    lda.b tcc__r3
    lsr a
    cmp.l snes_background_storage+SNES_BG_UPLOAD_COUNT
    bcc stage_uploads_slot
    jmp stage_uploads_done
stage_uploads_slot:
    ldx.b tcc__r3
    inx
    inx
    stx.b tcc__r3
    dex
    dex
    lda.l snes_background_storage+SNES_BG_UPLOADS,x
    sta.b tcc__r4
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_RESIDENT,x
    cmp #$ffff
    beq stage_uploads_next
    sta.b tcc__r5
    ; slot and pattern both one past the previous upload's, in the same pattern
    ; chunk and address range: the previous transfer takes 32 more bytes.
    dec a
    cmp.b tcc__r10
    bne stage_uploads_command
    lda.b tcc__r4
    dec a
    cmp.b tcc__r9
    bne stage_uploads_command
    lda.b tcc__r5
    and #$03ff
    beq stage_uploads_command
    lda.b tcc__r4
    cmp #1024
    beq stage_uploads_command
    lda.l snes_background_storage+SNES_BG_DMA_COUNT
    dec a
    asl a
    asl a
    asl a
    tax
    lda.l snes_background_storage+SNES_BG_DMA+6,x
    clc
    adc #32
    sta.l snes_background_storage+SNES_BG_DMA+6,x
    bra stage_uploads_remember
stage_uploads_command:
    lda.l snes_background_storage+SNES_BG_DMA_COUNT
    cmp #SNES_BG_DMA_COMMANDS
    bcc stage_uploads_room
    lda #$ffff
    sta.l snes_background_storage+SNES_BG_DMA_COUNT
    jmp stage_uploads_done
stage_uploads_room:
    tax
    inc a
    sta.l snes_background_storage+SNES_BG_DMA_COUNT
    txa
    asl a
    asl a
    asl a
    tax
    ; the chunk of 1024 patterns: (pattern >> 10) * 4 bytes into the chunk table.
    lda.b tcc__r5
    and #$fc00
    xba
    tay
    lda [tcc__r0],y
    sta.b tcc__r1
    iny
    iny
    lda [tcc__r0],y
    sta.b tcc__r1h
    lda.b tcc__r5
    and #$03ff
    asl a
    asl a
    asl a
    asl a
    asl a
    clc
    adc.b tcc__r1
    sta.l snes_background_storage+SNES_BG_DMA,x
    sep #$20
    lda.b tcc__r1h
    adc #0
    sta.l snes_background_storage+SNES_BG_DMA+2,x
    lda #$80
    sta.l snes_background_storage+SNES_BG_DMA+3,x
    rep #$20
    ; SNES_BG_SLOT_ADDRESS: the shared cache, then the foreground overflow.
    lda.b tcc__r4
    cmp #1024
    bcs stage_uploads_overflow
    asl a
    asl a
    asl a
    asl a
    clc
    adc #$2000
    bra stage_uploads_target
stage_uploads_overflow:
    sbc #1024
    asl a
    asl a
    asl a
    asl a
    clc
    adc #OVERFLOW_ADDRESS
stage_uploads_target:
    sta.l snes_background_storage+SNES_BG_DMA+4,x
    lda #32
    sta.l snes_background_storage+SNES_BG_DMA+6,x
stage_uploads_remember:
    lda.b tcc__r4
    sta.b tcc__r9
    lda.b tcc__r5
    sta.b tcc__r10
    jmp stage_uploads_next
stage_uploads_done:
    ply
    plx
    pld
    plp
    rtl
; DeceptusU8 snesBackgroundBatchDma(void): batchDma in background.c. the last batch
; takes the commands from the end that fit dma_last_budget (at least one), the ones
; before it end a batch before the command that would take it past the budget; when
; that needs more than DMA_BATCHES batches, the whole list is batched by the budget.
; 0 in tcc__r0 when even that needs more.
snesBackgroundBatchDma:
    php
    rep #$30
    phd
    phx
    phy
    lda #0
    tcd
    ; tcc__r0h = first command of the last batch, tcc__r1h = its cost, x = index * 8.
    lda.l snes_background_storage+SNES_BG_DMA_COUNT
    sta.b tcc__r0h
    stz.b tcc__r1h
    asl a
    asl a
    asl a
    tax
batch_last_next:
    lda.b tcc__r0h
    beq batch_last_found
    txa
    sec
    sbc #8
    tax
    jsr batch_cost
    lda.b tcc__r0h
    cmp.l snes_background_storage+SNES_BG_DMA_COUNT
    beq batch_last_take
    lda.b tcc__r1h
    clc
    adc.b tcc__r3
    bcs batch_last_found
    cmp.l snes_background_storage+SNES_BG_DMA_LAST_BUDGET
    beq batch_last_take
    bcs batch_last_found
batch_last_take:
    lda.b tcc__r1h
    clc
    adc.b tcc__r3
    sta.b tcc__r1h
    dec.b tcc__r0h
    bra batch_last_next
batch_last_found:
    lda.b tcc__r0h
    sta.b tcc__r4
    lda #DMA_BATCHES-2
    sta.b tcc__r5
    jsr batch_greedy
    bcs batch_whole
    lda.b tcc__r0h
    beq batch_final
    sta.b tcc__r2
    jsr batch_end
    bra batch_final
batch_whole:
    lda.l snes_background_storage+SNES_BG_DMA_COUNT
    sta.b tcc__r4
    lda #DMA_BATCHES-1
    sta.b tcc__r5
    jsr batch_greedy
    bcs batch_fail
batch_final:
    lda.l snes_background_storage+SNES_BG_DMA_COUNT
    sta.b tcc__r2
    jsr batch_end
    lda #1
    bra batch_return
batch_fail:
    lda #0
batch_return:
    sta.b tcc__r0
    ply
    plx
    pld
    plp
    rtl

; tcc__r3 = the cost of the command at x.
batch_cost:
    lda.l snes_background_storage+SNES_BG_DMA+6,x
    asl a
    asl a
    asl a
    clc
    adc #DMA_COMMAND_COST
    sta.b tcc__r3
    rts

; batches the commands before tcc__r4 by the budget: carry clear, or set when a batch
; end would go beyond tcc__r5 ends.
batch_greedy:
    sep #$20
    lda #0
    sta.l snes_background_storage+SNES_BG_DMA_BATCH_COUNT
    rep #$20
    ; tcc__r1 = cost of the open batch, tcc__r2 = index, x = index * 8.
    stz.b tcc__r1
    stz.b tcc__r2
    ldx #0
batch_greedy_next:
    lda.b tcc__r2
    cmp.b tcc__r4
    bcs batch_greedy_done
    jsr batch_cost
    lda.b tcc__r1
    beq batch_greedy_add
    clc
    adc.b tcc__r3
    cmp #DMA_BUDGET+1
    bcc batch_greedy_add
    lda.l snes_background_storage+SNES_BG_DMA_BATCH_COUNT
    and #$00ff
    cmp.b tcc__r5
    beq batch_greedy_fail
    jsr batch_end
    stz.b tcc__r1
batch_greedy_add:
    lda.b tcc__r1
    clc
    adc.b tcc__r3
    sta.b tcc__r1
    inc.b tcc__r2
    txa
    clc
    adc #8
    tax
    bra batch_greedy_next
batch_greedy_done:
    clc
    rts
batch_greedy_fail:
    sec
    rts

; ends[count++] = tcc__r2; keeps x.
batch_end:
    phx
    lda.l snes_background_storage+SNES_BG_DMA_BATCH_COUNT
    and #$00ff
    tay
    inc a
    sep #$20
    sta.l snes_background_storage+SNES_BG_DMA_BATCH_COUNT
    rep #$20
    tya
    asl a
    tax
    lda.b tcc__r2
    sta.l snes_background_storage+SNES_BG_DMA_BATCH_ENDS,x
    plx
    rts

; void snesBackgroundClearUploads(void): the queued slots are no longer pending,
; and the queue is empty.
snesBackgroundClearUploads:
    php
    rep #$30
    phx
    phy
    lda.l snes_background_storage+SNES_BG_UPLOAD_COUNT
    asl a
    tay
    beq clear_uploads_done
clear_uploads_next:
    dey
    dey
    tyx
    lda.l snes_background_storage+SNES_BG_UPLOADS,x
    tax
    sep #$20
    lda #0
    sta.l snes_background_storage+SNES_BG_PENDING,x
    rep #$20
    cpy #0
    bne clear_uploads_next
    lda #0
    sta.l snes_background_storage+SNES_BG_UPLOAD_COUNT
clear_uploads_done:
    ply
    plx
    plp
    rtl
; void snesBackgroundLoadCellsFast(DeceptusU16 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU16 count,
;                                 DeceptusU16 down)
; loads count cells from (x, y), down a column when down is nonzero, otherwise
; along a row, marking none of them dirty: the cell routine's arguments are
; pushed once and stepped in place.
snesBackgroundLoadCellsFast:
    php
    rep #$30
    ; return address 3 bytes, saved state 1 byte: plane 5,s, x 7,s, y 9,s,
    ; count 11,s, down 13,s.
    lda 11,s
    beq load_cells_done
    pea 0
    lda 11,s
    pha
    lda 11,s
    pha
    lda 11,s
    pha
    ; plane 1,s, x 3,s, y 5,s, dirty 7,s; count 19,s, down 21,s.
load_cells_next:
    jsl snesBackgroundLoadCellFast
    lda 21,s
    bne load_cells_down
    lda 3,s
    inc a
    sta 3,s
    bra load_cells_count
load_cells_down:
    lda 5,s
    inc a
    sta 5,s
load_cells_count:
    lda 19,s
    dec a
    sta 19,s
    bne load_cells_next
    pla
    pla
    pla
    pla
load_cells_done:
    plp
    rtl

; void snesBackgroundReleaseCellsFast(DeceptusU16 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU16 count,
;                                    DeceptusU16 down)
; releases count cells from (x, y) as snesBackgroundLoadCellsFast loads them.
snesBackgroundReleaseCellsFast:
    php
    rep #$30
    lda 11,s
    beq release_cells_done
    lda 9,s
    pha
    lda 9,s
    pha
    lda 9,s
    pha
    ; plane 1,s, x 3,s, y 5,s; count 17,s, down 19,s.
release_cells_next:
    jsl snesBackgroundReleaseCellFast
    lda 19,s
    bne release_cells_down
    lda 3,s
    inc a
    sta 3,s
    bra release_cells_count
release_cells_down:
    lda 5,s
    inc a
    sta 5,s
release_cells_count:
    lda 17,s
    dec a
    sta 17,s
    bne release_cells_next
    pla
    pla
    pla
release_cells_done:
    plp
    rtl
.ends
