#ifndef AMIGA_VIDEO_OPENING_RENDERER_H
#define AMIGA_VIDEO_OPENING_RENDERER_H

/* what the opening renderer's files share: opening_streamed.c draws the pictures, the files beside
   it each handle one mechanism. */

#include <hardware/custom.h>
#include <hardware/dmabits.h>
#include "amiga_native_assets.h"
#include "scrollsurface.h"

#define SURFACE_COLUMNS 23
/* the 224-line view plus one tile row of scroll margin; every line here costs both pages chip RAM. */
#define SURFACE_HEIGHT 240
#define PLANES AMIGA_NATIVE_PLANES
#define SURFACE_WORDS (SURFACE_COLUMNS * SURFACE_HEIGHT * PLANES)
#define FETCH_WORDS 21
#define TILE_ROWS (SURFACE_HEIGHT / 16)
#define TILE_CELLS (SURFACE_COLUMNS * TILE_ROWS)
#define SPRITE_ENTRIES 96
#define NATIVE_SPRITE_BYTES (AMIGA_SPRITE_SCRATCH_BYTES / 6 * 10 / 5 * PLANES)
#define CHIP __attribute__((section(".MEMF_CHIP")))

static volatile struct Custom* const hardware = (struct Custom*)0xdff000;
/* display pages. the A500 has Chip RAM for two; the A1200 keeps a third, so a picture is drawn while
   the two before it still wait for their frames, and one slow picture no longer delays the next. */
#ifdef AMIGA_A500
#define PAGE_COUNT 2
#else
#define PAGE_COUNT 3
#endif

/* code that runs once per room load: small rather than fast, every byte of code comes out of the
   memory the room data needs. */
#define ROOM_CODE __attribute__((optimize("Os")))
/* box code runs once per page turn, not per frame: kept out of line and small, because every byte
   of code comes out of the memory the room data needs. */
#define BOX_CODE __attribute__((noinline, optimize("Os")))
/* room-load work, and the rare cpu path for a bob cut at both sides: out of line and small, for
   the same reason. */
#define LOADING_CODE __attribute__((noinline, optimize("Os")))
/* bobs cut at one side of the screen: a few per picture at most; out of line so drawBob stays small. */
#define EDGE_CODE __attribute__((noinline))
/* the per-picture bookkeeping of bobs left in place: a few hundred cycles, so size wins over speed. */
#define KEPT_BOB_CODE __attribute__((noinline, optimize("Os")))
/* once per painted line or strip, not per cell: small and out of line. */
#define LINE_CODE __attribute__((noinline, optimize("Os")))

/* decoded, already mirrored bob frames; the arena is flushed whole when full, which keeps
   ownership trivial while animation frames are decoded once instead of every presentation. */
typedef struct AmigaSpriteEntry
{
   DeceptusU32 offset, start, size;
   DeceptusU16* pixels;
   DeceptusU8 flip;
} AmigaSpriteEntry;

extern DeceptusU16* pages[PAGE_COUNT];
extern AmigaScrollSurface surface;
extern DeceptusU8 blit_setup;
extern AmigaSpriteEntry sprite_entries[SPRITE_ENTRIES];
extern DeceptusU16 sprite_entry_count;
extern DeceptusU32 sprite_arena_bytes, sprite_arena_used;
extern volatile DeceptusU32 video_frames;
extern DeceptusU16 lit_palette[32];
extern DeceptusU16* sprite_pixels;
extern DeceptusU8 draw_buffer;

/* the blitter has finished. */
void waitBlitter(void);
/* copper list moves: a register write, a plane pointer into the page being drawn, a wait for a
   screen row (crossed: the line 255 wait is written). */
void copperWrite(DeceptusU16** cursor, DeceptusU16 reg, DeceptusU16 value);
void planePointer(DeceptusU16** cursor, DeceptusU16 plane, DeceptusU16 offset);
void copperWaitRow(DeceptusU16** cursor, DeceptusU16 row, DeceptusU8* crossed);

/* the next page in turn; with two pages, the other one. */
static __inline__ DeceptusU8 nextPage(DeceptusU8 page)
{
   return (DeceptusU8)(page + 1 == PAGE_COUNT ? 0 : page + 1);
}

static __inline__ void waitFrame(void)
{
   DeceptusU32 before;
   before = video_frames;
   while (before == video_frames)
   {
   }
}

#endif
