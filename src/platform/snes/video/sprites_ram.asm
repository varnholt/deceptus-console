.include "hdr.asm"

; the sa-1 copies the pieces a staging uploads into one of these buffers, in video memory order, so
; the commit moves neighbouring pieces with one transfer instead of two each (SnesSpriteStaging in
; sprites.h). above the background packets in the second BW-RAM bank.
.base 0
.ramsection "snes_sprite_tile_buffers" bank $41 slot 3 orga $a000 force
snes_sprite_tile_buffers dsb 16384
.ends
