#ifndef AMIGA_VIDEO_PLAYERSPRITE_H
#define AMIGA_VIDEO_PLAYERSPRITE_H

#include "opening_renderer.h"

/* the player: hardware sprites drawn from his frames, cut out where the foreground and the bobs in
   front of him cover him (playersprite.c). */

/* hardware sprites: three attached pairs (48 pixels, 15 colours in registers 17-31) per page.
   sprite 7 has no DMA slot with the scroll fetch, and unused channels show an empty sprite. */
#define SPRITE_PAIRS 3
#define SPRITE_LINES 96

/* the room's hardware frames and the cache of mirrored and composed frames (sizes shared with the
   room reset in opening_streamed.c). */
#define SPRITE_FRAME_WORDS (16UL * 1024)
#define MIN_SPRITE_CACHE_WORDS (4UL * 1024)
/* the player spans at most SPRITE_PAIRS + 1 cell columns and moves a few pixels per picture, so the
   foreground masks of the cells around him are kept between pictures, one slot per column and row
   modulo the cache size. */
#define FOREGROUND_CACHE_SIDE 4
#define FOREGROUND_CACHE_SLOTS (FOREGROUND_CACHE_SIDE * FOREGROUND_CACHE_SIDE)
typedef char foreground_cache_spans_sprite[(SPRITE_PAIRS + 1 <= FOREGROUND_CACHE_SIDE) ? 1 : -1];
/* no map cell lies at row -1, so a slot holding it is empty. */
#define FOREGROUND_CACHE_EMPTY (-1)

typedef struct AmigaForegroundCell
{
   DeceptusI16 column, row;
   DeceptusU16 present;
   DeceptusU16 scanlines[16];
} AmigaForegroundCell;

extern DeceptusU16 sprite_dma[PAGE_COUNT][SPRITE_PAIRS * 2][(SPRITE_LINES + 2) * 2];
extern DeceptusU16 null_sprite[2];
/* the player's and his worn item's frames this picture (requested with the other bobs). */
extern AmigaNativeBob hardware_bob, hardware_overlay;
extern DeceptusU8 overlay_used;
/* hardware_shown: the sprite channels a page's list shows. */
extern DeceptusU8 hardware_used, hardware_shown[PAGE_COUNT];
/* room scratch the reset hands out. */
extern DeceptusU16* sprite_cache;
extern DeceptusU16 sprite_cache_words;
extern AmigaForegroundCell* foreground_cells;

/* a frame of the cache, or of a composed player with his item. */
/* overlay_offset of a frame without an item. */
#define NO_OVERLAY 0xffffffffUL
typedef struct AmigaSpriteFrame
{
   DeceptusU32 offset, overlay_offset;
   DeceptusU16 start, words;
   /* where the item's frame lies from the player's, in pixels. */
   DeceptusI16 overlay_x, overlay_y;
   DeceptusU8 flip, overlay_flip;
} AmigaSpriteFrame;

/* where the composed sprite lies: its columns, its lines on screen, and which of them hold the player. */
typedef struct AmigaSpriteLayout
{
   DeceptusI16 left, top, bottom;
   /* first and last: the composed lines inside the display window, counted from top. */
   DeceptusU16 pairs, player_pairs, lead, first, last, lines;
} AmigaSpriteLayout;

/* the columns a cached frame's pixels start right of its sprite's left edge. a left-facing frame is
   mirrored with its row's padding, which then lies at the left; the sprite is placed further left
   by the padding instead of the pixels being shifted. */
static __inline__ DeceptusI16 mirrorPadding(const AmigaGraphicsSprite* graphic)
{
   return graphic->flip ? (DeceptusI16)((graphic->row_bytes - 2) * 8 - graphic->width) : 0;
}

static __inline__ void playerSpriteKey(AmigaSpriteFrame* key, const AmigaGraphicsSprite* graphic)
{
   key->offset = graphic->offset;
   key->flip = graphic->flip;
   key->overlay_offset = NO_OVERLAY;
   key->overlay_flip = 0;
   key->overlay_x = key->overlay_y = 0;
}

/* the composed channels hold all bottom - top lines of each channel, one channel after another. */
static __inline__ DeceptusU16 composedLines(const AmigaSpriteLayout* layout)
{
   return (DeceptusU16)(layout->bottom - layout->top);
}

/* the cached lines of a frame, 0 when it is not cached. */
DeceptusU16* findCachedSprite(const AmigaSpriteFrame* key);
/* the player's frame in channel words, mirrored when he faces left; 0 when the cache is full. */
const DeceptusU16* spriteFrame(const AmigaGraphicsSprite* graphic, DeceptusU16 pairs);
/* copies sprite lines with the blitter. */
void spriteBlit(const DeceptusU16* source, DeceptusU16* destination, DeceptusU16 lines);
/* the player's lines into the page's sprite channels (composing: into the composed rows). */
void blitPlayerLines(const AmigaNativeBob* bob, const DeceptusU16* frame, const AmigaSpriteLayout* layout, DeceptusU8 composing);
/* keeps the composed lines of the player with his item for the next pictures. */
void storeComposedLines(const AmigaSpriteFrame* key, const AmigaSpriteLayout* layout);
/* clears the sprite where the foreground covers the player. */
void hideSpriteBehindForeground(DeceptusI16 x, DeceptusI16 y, DeceptusU16 lines, DeceptusU16 pairs);
/* clears the sprite where bobs in front of the player cover him. */
void hideSpriteBehindBobs(DeceptusI16 x, DeceptusI16 y, DeceptusU16 lines, DeceptusU16 pairs);

void spriteMirrorTable(void);
void forgetForegroundCells(void);

#endif
