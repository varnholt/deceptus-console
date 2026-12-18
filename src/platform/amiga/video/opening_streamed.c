#include <hardware/blit.h>
#include <hardware/custom.h>
#include <hardware/dmabits.h>
#include <hardware/intbits.h>
#include <stddef.h>
#include <string.h>
#include "../audio/audio.h"
#include "../system/lz4.h"
#include "../system/perfcount.h"
#include "../system/system.h"
#include "arith.h"
#include "amiga_message_box.h"
#include "amiga_native_assets.h"
#include "amiga_opening_assets.h"
#include "bobrequest.h"
#include "deceptus/appearance.h"
#include "opening_ui.h"
#include "roomlabel.h"
#include "opening_video.h"
#include "rooms.h"
#include "scrollsurface.h"
#ifndef AMIGA_A500
#include "roomimage.h"
/* the A1200 keeps the open room's whole scenery in Chip RAM (roomimage.h). */
#define ROOM_IMAGE
#endif

#define SURFACE_COLUMNS 23
/* the 224-line view plus one tile row of scroll margin; every line here costs both pages chip RAM. */
#define SURFACE_HEIGHT 240
#define PLANES AMIGA_NATIVE_PLANES
#define SURFACE_WORDS (SURFACE_COLUMNS * SURFACE_HEIGHT * PLANES)
#define FETCH_WORDS 21
#define TILE_ROWS (SURFACE_HEIGHT / 16)
#define TILE_CELLS (SURFACE_COLUMNS * TILE_ROWS)
#define BOB_CAPACITY 96
#define MAX_SAVED_BYTES (16UL * 1024)
#define BANK_SLOTS_MAX 200U
#define BANK_INDEX_MAX 512
#define MASK_SLOTS_MAX 32U
#define COLOR_SLOTS_FIRST 40U
#define SPRITE_ENTRIES 96
/* gameplay ui text (room title, prompt) is rendered once into one-plane bands and blitted each frame. */
#define UI_BANDS 2
#define UI_BAND_ROWS 24
/* a band row: the 20 screen words and a clear word the shifter reads past a box at the screen's
   right edge. */
#define UI_BAND_WORDS 21
#define UI_MASK_BYTES (UI_BANDS * UI_BAND_ROWS * UI_BAND_WORDS * 2)
#define SPRITE_ARENA_MAX (72UL * 1024)
/* one blit's size register: ten bits of rows (0 would mean 1024), six bits of words. */
#define BLIT_MAX_ROWS 1023
#define BLIT_MAX_WORDS 63
#define NATIVE_SPRITE_BYTES (AMIGA_SPRITE_SCRATCH_BYTES / 6 * 10 / 5 * PLANES)
#define CHIP __attribute__((section(".MEMF_CHIP")))

typedef struct AmigaTileClip
{
   AmigaGraphicsClip clip;
   const DeceptusU8* cells;
   DeceptusI16 column, row;
   DeceptusU16 columns, rows, frame;
   /* clips with per-frame durations: their sum, and the frame the last picture's phase fell in with
      the phase it starts at, from where the next picture's frame is found. */
   DeceptusU32 total, cursor_start;
   DeceptusU16 cursor_frame;
   DeceptusU8 enabled;
} AmigaTileClip;

typedef struct AmigaNativeBob
{
   AmigaGraphicsSprite graphic;
   DeceptusI16 x, y;
   DeceptusU16 resource;
   /* left in place on the page: one more than the index of its entry in the page's drawn list, 0 when drawn. */
   DeceptusU8 kept;
} AmigaNativeBob;

/* flags of a page's drawn-list entry. SAVED_WHOLE: the bob lay wholly inside the page's window.
   SAVED_IN_PLACE: the bob was left in place, so no background is saved and removing it repaints its cells.
   SAVED_MATCHED: while the page is drawn, a bob of this picture stays on the page in this entry's place. */
#define SAVED_FLIP 1
#define SAVED_WHOLE 2
#define SAVED_IN_PLACE 4
#define SAVED_MATCHED 8
/* while the page is drawn: the entry lies wholly inside this picture's window too. */
#define SAVED_RESIDENT 16

typedef struct AmigaSavedBob
{
   DeceptusU16 offset, width, rows, pixels;
   DeceptusRect bounds;
   DeceptusU16 resource;
   /* bob: for an entry left in place, the index of its bob in this picture's list. */
   DeceptusU8 flags, bob;
} AmigaSavedBob;

static volatile struct Custom* const hardware = (struct Custom*)0xdff000;
/* two separate Chip RAM blocks, allocated at startup; one static array would need ~110 KiB contiguous at load. */
#define PAGE_BYTES ((DeceptusU32)(SURFACE_WORDS + FETCH_WORDS) * 2)
/* display pages. the A500 has Chip RAM for two; the A1200 keeps a third, so a picture is drawn while
   the two before it still wait for their frames, and one slow picture no longer delays the next. */
#ifdef AMIGA_A500
#define PAGE_COUNT 2
#else
#define PAGE_COUNT 3
#endif
static DeceptusU16* pages[PAGE_COUNT];
/* words, at most: 130 for the moves every list has (window, scroll, priority, sprites, modulos,
   planes, palette), 24 for four plane-wrap events (a wait and a pointer pair each), 2 for the line
   255 wait and 2 for the end: 158. a list with the box adds three waits (6) and its splits (54, 30
   and 24 moves): 272. */
static DeceptusU16 copper[PAGE_COUNT][272] CHIP;
#if AMIGA_BOX_PLANES != PLANES
#error message box region and playfield need the same plane count
#endif
/* the dialogue box: a separate bitplane region the copper shows on its rows, so the scroll
   surface, the dirty cells and the bobs never touch it; written once per page, not per frame. */
#define BOX_REGION_BYTES ((DeceptusU32)AMIGA_BOX_ROWS * AMIGA_BOX_PLANES * AMIGA_BOX_ROW_BYTES)
static DeceptusU16* box_region;
#define BOX_TEXT_MASK_BYTES ((DeceptusU32)AMIGA_BOX_TEXT_ROWS * AMIGA_BOX_TEXT_WORDS * 2)
static DeceptusU16* box_text;
/* the decoded frame template without text: a page turn copies back only its text
   rows, a template change copies all of it, both fast enough to finish before the beam reaches the
   box, so no shown frame has a half-written box. */
#define BOX_TEXT_OFFSET ((DeceptusU32)AMIGA_BOX_TEXT_TOP * AMIGA_BOX_PLANES * (AMIGA_BOX_ROW_BYTES / 2))
#define BOX_TEXT_BYTES ((DeceptusU32)AMIGA_BOX_TEXT_ROWS * AMIGA_BOX_PLANES * AMIGA_BOX_ROW_BYTES)
static DeceptusU16* box_staging;
/* the next page's text rows, composed before the vertical blank. */
static DeceptusU16* box_compose;
/* the region, the template copy, the composed rows and the text mask exist only while a box shows:
   they are lent by the end of the decoded sprite arena (Chip RAM, 58-72K in every room), so the
   boxes cost no memory at startup and none while the game plays. the world stands still during a
   dialogue, so the smaller arena re-decodes almost nothing. */
#define BOX_BLOCK_BYTES (BOX_REGION_BYTES * 2 + BOX_TEXT_BYTES + BOX_TEXT_MASK_BYTES)
static DeceptusU32 box_lent_from;
/* the open room's message box file (rooms.c reads it with the room), 0 when it has none. */
static const DeceptusU8* box_file;
static DeceptusU32 box_file_bytes;
/* per list: the value word of its COLOR01 move in the box palette, 0 when the list shows no box;
   a template change patches the shown list so the new frame never shows in the old colours. */
static DeceptusU16* box_palette_moves[PAGE_COUNT];
/* the room name banner picture a page's display list shows over its top rows (0: none). */
static const DeceptusU16* label_pictures[PAGE_COUNT];
static DeceptusU8 box_template = 255;
static const DeceptusU16* box_palette;
/* the room's page in box_region (BOX_NO_PAGE: none) and whether the list being built shows it. */
#define BOX_NO_PAGE 0xffff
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
static DeceptusU16 box_page = BOX_NO_PAGE;
static DeceptusU8 box_visible;
/* the page being prepared (BOX_NO_PAGE: none), the step it reached and the template decoded in the
   staging copy (255: none). a page is prepared over several pictures, one step each, so no picture
   carries a whole page's decoding and copying: the game is paused while a box shows. */
static DeceptusU16 box_target = BOX_NO_PAGE;
static DeceptusU8 box_step, staged_template = 255;
/* the page being prepared needs a template decode first. */
static DeceptusU8 box_new_template;
/* set when the composed text rows wait for the vertical blank to be copied into the shown region. */
static volatile DeceptusU8 box_commit;
static void commitBoxText(void);
/* per list: its constant moves are in place for the current room (cleared at reset). */
static DeceptusU8 copper_built[PAGE_COUNT];
/* hardware sprites: three attached pairs (48 pixels, 15 colours in registers 17-31) per page.
   sprite 7 has no DMA slot with the scroll fetch, and unused channels show an empty sprite. */
#define SPRITE_PAIRS 3
#define SPRITE_LINES 96
static DeceptusU16 sprite_dma[PAGE_COUNT][SPRITE_PAIRS * 2][(SPRITE_LINES + 2) * 2] CHIP;
static DeceptusU16 null_sprite[2] CHIP;
static AmigaNativeBob hardware_bob, hardware_overlay;
static DeceptusU8 overlay_used;
static DeceptusU8 hardware_used, hardware_shown[PAGE_COUNT];
static DeceptusU16 blank_copper[6] CHIP = {0x0100, 0, 0x0180, 0, 0xffff, 0xfffe};
static const DeceptusU8 blank_quarter[AMIGA_NATIVE_TILE_BYTES] __attribute__((aligned(4)));
static AmigaScrollSurface surface;
static AmigaScrollWindow windows[PAGE_COUNT];
static AmigaTileClip clips[AMIGA_OPENING_CLIPS];
static DeceptusU16 previous_frames[PAGE_COUNT][AMIGA_OPENING_CLIPS];
static DeceptusU8 previous_enabled[PAGE_COUNT][AMIGA_OPENING_CLIPS];
static AmigaNativeBob bobs[BOB_CAPACITY];
static AmigaSavedBob saved_bobs[PAGE_COUNT][BOB_CAPACITY];
static DeceptusU16 bob_count, saved_counts[PAGE_COUNT], saved_used[PAGE_COUNT], saved_capacity;
/* the bobs requested before the player's hardware sprite: they are drawn in front of him. */
static DeceptusU16 front_bob_count;
/* the inventory's item picture, drawn after the menu so the menu does not cover it. */
static AmigaNativeBob item_bob;
static DeceptusU8 item_bob_used;
typedef struct AmigaBankCache
{
   DeceptusU16* pixels;
   DeceptusU16 count;
   DeceptusU16 banks[BANK_SLOTS_MAX], ages[BANK_SLOTS_MAX];
   /* slot + 1 for each resident bank, 0 when absent: o(1) hits for a large cache. */
   DeceptusU8 slot_of[BANK_INDEX_MAX];
} AmigaBankCache;

static DeceptusU16 *saved_pixels[PAGE_COUNT], *sprite_pixels;
/* banks the archive stores raw are read in place and never enter the decode caches. */
static const DeceptusU8 *raw_colors[BANK_INDEX_MAX], *raw_masks[BANK_INDEX_MAX];
static AmigaBankCache color_cache, mask_cache;
static DeceptusU16 bank_clock;
/* 0 when the blitter's constant registers are unknown, else 1 + the cell blit kind they hold. */
static DeceptusU8 blit_setup;
#ifdef AMIGA_PERFCOUNT
volatile DeceptusU32 amiga_phase_debug[16];
static DeceptusU32 phase_mark;

static DeceptusU32 beamStamp(void);

/* the ui module times its own parts through this one (slots 9 and 10). */
void amigaPerfPhase(DeceptusU8 phase)
{
   DeceptusU32 now;
   now = beamStamp();
   amiga_phase_debug[phase] += now - phase_mark;
   phase_mark = now;
}

static void phaseEnd(DeceptusU8 phase)
{
   DeceptusU32 now;
   now = beamStamp();
   amiga_phase_debug[phase] += now - phase_mark;
   phase_mark = now;
}
#endif
/* the debugger's view of the run: slots 23-28 count (see perfcount.h), 29 and 31 describe the room's
   caches, 30 names the site of the first failure. */
extern volatile DeceptusU32 amiga_debug[32];

/* decoded, already mirrored bob frames; the arena is flushed whole when full, which keeps
   ownership trivial while animation frames are decoded once instead of every presentation. */
typedef struct AmigaSpriteEntry
{
   DeceptusU32 offset, start, size;
   DeceptusU16* pixels;
   DeceptusU8 flip;
} AmigaSpriteEntry;

/* a box's text, rendered once: a box keeps its text while its room stays, so a prompt that comes
   back finds its band still rendered. */
typedef struct AmigaUiBand
{
   DeceptusRect screen;
   DeceptusU16* mask;
   /* the room whose text the band holds; UI_BAND_EMPTY when it holds none. */
   DeceptusU16 room;
} AmigaUiBand;
#define UI_BAND_EMPTY 65535U

static DeceptusU16* ui_mask;
static AmigaUiBand ui_bands[UI_BANDS];
/* the bands of the boxes the ui shows now. */
static AmigaUiBand* ui_shown[UI_BANDS];
static DeceptusU8 ui_band_count, ui_mask_valid;
static DeceptusU16 ui_mask_signature, ui_mask_room;

static AmigaSpriteEntry sprite_entries[SPRITE_ENTRIES];
static DeceptusU16 sprite_entry_count;
/* per hash of a frame's offset and facing: the entry that last held it, checked before use. a scan
   of every entry per bob cost several lines with the arena full. */
#define SPRITE_HINTS 64
static DeceptusU8 sprite_hints[SPRITE_HINTS];
static DeceptusU32 sprite_arena_bytes, sprite_arena_used;
/* padded to whole longs and long-aligned: scans skip four unmarked cells per read. */
#define MARK_BYTES ((TILE_CELLS + 3) & ~3)
static DeceptusU8 dirty[MARK_BYTES], foreground_dirty[MARK_BYTES];
/* marked cells are also listed: painting visits and clearing resets only those, not the window. */
static DeceptusU16 dirty_list[TILE_CELLS], foreground_list[TILE_CELLS];
static DeceptusU16 dirty_count, foreground_count;

static void markDirty(DeceptusU16 index)
{
   if (!dirty[index])
   {
      dirty[index] = 1;
      dirty_list[dirty_count++] = index;
   }
}

/* foreground marks: 1 redraws foreground animations only, 2 also restores the static foreground. */
static void markForeground(DeceptusU16 index, DeceptusU8 value)
{
   if (foreground_dirty[index] < value)
   {
      if (!foreground_dirty[index])
      {
         foreground_list[foreground_count++] = index;
      }
      foreground_dirty[index] = value;
   }
}
static DeceptusRect previous_ui[PAGE_COUNT][2];
static DeceptusU16 ui_signature[PAGE_COUNT];
static DeceptusI16 ui_camera_x[PAGE_COUNT], ui_camera_y[PAGE_COUNT];
static DeceptusU8 ui_counts[PAGE_COUNT], active, loading, error, draw_buffer;
static const AmigaGraphics* graphics;
static const AmigaTileArchive* tiles;
static DeceptusPlayerAnimation animation = DECEPTUS_PLAYER_ANIMATION_INITIALIZER;
static volatile DeceptusI16 pending_buffer = -1;
/* the display frame the page being drawn may show from (amigaOpeningVideoShowAt), and the one the
   pending page may show from. */
static DeceptusU32 requested_show;
static volatile DeceptusU32 show_at;
#if PAGE_COUNT > 2
/* a second finished page waiting behind the pending one, and its frame. */
static volatile DeceptusI16 queued_buffer = -1;
static volatile DeceptusU32 queued_show_at;
#endif
/* the display frame the latest page went up at. */
static volatile DeceptusU32 shown_frame;
static volatile DeceptusU32 video_frames;
static DeceptusU16 palette[32], last_ticks, last_flags;
/* the room palette with its thunderstorm-lit sky colours (storm_entries) at lit_level, and the level
   each copper list's colour moves show. */
static DeceptusU16 lit_palette[32];
static DeceptusU8 storm_entries[32], storm_count, lit_level, copper_level[PAGE_COUNT];
static DeceptusU8 last_mode, last_selection, last_page, last_prompt, last_label;
static const DeceptusInteraction* last_dialogue;
static DeceptusI16 camera_x, camera_y;
#ifndef ROOM_IMAGE
/* the camera's move since the previous picture, which the next picture likely repeats. */
static DeceptusI16 camera_step_x, camera_step_y;
#endif
/* the camera's tile column and row, set once per draw. */
static DeceptusI16 camera_column, camera_row;

static DeceptusU16 readWord(const DeceptusU8* bytes)
{
   return ((DeceptusU16)bytes[0] << 8) | bytes[1];
}

static DeceptusU32 readLong(const DeceptusU8* bytes)
{
   return ((DeceptusU32)readWord(bytes) << 16) | readWord(bytes + 2);
}

/* the picture's first display line: the 224 rows sit in the middle of a PAL frame's 312 lines and as
   high as the 262 of an NTSC frame allow. */
#define DISPLAY_TOP_PAL 0x3c
#define DISPLAY_TOP_NTSC 0x1c

static DeceptusU16 displayTop(void)
{
   return amigaSystemIsPal() ? DISPLAY_TOP_PAL : DISPLAY_TOP_NTSC;
}

/* gcc defines >> of a negative value as an arithmetic shift, which is that floor. */
static DeceptusI16 tileFloor(DeceptusI16 value)
{
   return (DeceptusI16)(value >> 4);
}

/* the 16-pixel columns a frame covers: one attached sprite pair each. */
static DeceptusU16 spritePairs(const AmigaGraphicsSprite* graphic)
{
   return (DeceptusU16)((graphic->width + 15) / 16);
}

static void waitBlitter(void)
{
   (void)hardware->dmaconr;
   while (hardware->dmaconr & DMAF_BLTDONE)
   {
   }
}

static void __attribute__((interrupt)) verticalBlank(void)
{
#if PAGE_COUNT > 2
   if ((pending_buffer < 0) && (queued_buffer >= 0))
   {
      /* queued while the pending page went up. */
      show_at = queued_show_at;
      pending_buffer = queued_buffer;
      queued_buffer = -1;
   }
#endif
   if ((pending_buffer >= 0) && ((DeceptusI32)(video_frames + 1 - show_at) >= 0))
   {
      hardware->cop1lc = (ULONG)copper[pending_buffer];
      hardware->copjmp1 = 0;
      pending_buffer = -1;
      shown_frame = video_frames + 1;
#if PAGE_COUNT > 2
      if (queued_buffer >= 0)
      {
         show_at = queued_show_at;
         pending_buffer = queued_buffer;
         queued_buffer = -1;
      }
#endif
   }
   if (!loading)
   {
      ++video_frames;
   }
   if (box_commit)
   {
      commitBoxText();
   }
   audioVerticalBlank();
   hardware->intreq = INTF_VERTB;
   hardware->intreq = INTF_VERTB;
}

ROOM_CODE DeceptusU8 amigaOpeningVideoAllocate(void)
{
   DeceptusU8 page;
   for (page = 0; page < PAGE_COUNT; ++page)
   {
      pages[page] = (DeceptusU16*)amigaSystemAllocate(PAGE_BYTES, 1);
      if (!pages[page])
      {
         amigaSystemReportMemory("Deceptus display", PAGE_BYTES, 1);
         amigaOpeningVideoRelease();
         return 0;
      }
   }
#ifdef ROOM_IMAGE
   /* optional: without it scrolling composes cells as on the A500. */
   (void)amigaRoomImageAllocate();
#endif
   return 1;
}

ROOM_CODE void amigaOpeningVideoRelease(void)
{
   DeceptusU8 page;
   for (page = 0; page < PAGE_COUNT; ++page)
   {
      amigaSystemFree(pages[page], pages[page] ? PAGE_BYTES : 0);
      pages[page] = 0;
   }
#ifdef ROOM_IMAGE
   amigaRoomImageRelease();
#endif
}

DeceptusU32 amigaOpeningVideoMessageBoxBytes(DeceptusU8 room)
{
   return room < AMIGA_BOX_ROOMS ? amiga_box_room_bytes[room] : 0;
}

DeceptusU32 amigaOpeningVideoFrames(void)
{
   return video_frames;
}

void amigaOpeningVideoShowAt(DeceptusU32 frame)
{
   requested_show = frame;
}

DeceptusU32 amigaOpeningVideoShownFrame(void)
{
   DeceptusU32 frames;
#if PAGE_COUNT > 2
   DeceptusU32 before;
   /* a vertical blank in between may move the queue: read it again. */
   do
   {
      before = video_frames;
      if (pending_buffer < 0)
      {
         frames = shown_frame;
      }
      else
      {
         frames = video_frames + 1;
         frames = (DeceptusI32)(frames - show_at) > 0 ? frames : show_at;
         /* the queued page follows one frame later at the earliest. */
         if (queued_buffer >= 0)
         {
            frames = (DeceptusI32)(frames + 1 - queued_show_at) > 0 ? frames + 1 : queued_show_at;
         }
      }
   } while (before != video_frames);
   return frames;
#else
   if (pending_buffer < 0)
   {
      return shown_frame;
   }
   /* still waiting: it goes up at its frame, or at the next one if drawing ran past that. */
   frames = video_frames + 1;
   return (DeceptusI32)(frames - show_at) > 0 ? frames : show_at;
#endif
}

/* the next page in turn; with two pages, the other one. */
static DeceptusU8 nextPage(DeceptusU8 page)
{
   return (DeceptusU8)(page + 1 == PAGE_COUNT ? 0 : page + 1);
}

/* the page drawn next is still shown or waits to be: with two pages while one waits, with three
   while two do. */
static DeceptusU8 nextPageBusy(void)
{
#if PAGE_COUNT > 2
   return queued_buffer >= 0;
#else
   return pending_buffer >= 0;
#endif
}

#ifdef AMIGA_PERFCOUNT
/* the beam position as a running scanline count (313 lines a PAL frame, 263 an NTSC one); re-read if a
   vertical blank lands in between. */
static DeceptusU32 beamStamp(void)
{
   DeceptusU32 frames;
   DeceptusU16 line;
   do
   {
      frames = video_frames;
      line = (DeceptusU16)(((hardware->vposr & 1) << 8) | (hardware->vhposr >> 8));
   } while (frames != video_frames);
   return frames * (amigaSystemIsPal() ? 313 : 263) + line;
}
#endif

static void waitFrame(void)
{
   DeceptusU32 before;
   before = video_frames;
   while (before == video_frames)
   {
   }
}

/* an unchanged picture still takes its turn in the rhythm, so the game time per picture holds. */
static void waitShowFrame(void)
{
#if PAGE_COUNT > 2
   /* the frame counts from the last queued page. */
   while (queued_buffer >= 0)
   {
   }
#endif
   waitFrame();
   while ((DeceptusI32)(video_frames - requested_show) < 0)
   {
   }
   shown_frame = video_frames;
}

ROOM_CODE void amigaOpeningVideoSuspend(void)
{
   if (active)
   {
      while (pending_buffer >= 0)
      {
      }
#if PAGE_COUNT > 2
      while ((queued_buffer >= 0) || (pending_buffer >= 0))
      {
      }
#endif
      waitBlitter();
      amigaSystemReleaseDisplay();
      /* the music plays on while a room loads. */
      amigaSystemAddVerticalBlankServer(audioVerticalBlank);
      /* while a room loads the screen stays black: no bitplane or sprite output, and the blank copper
         list instead of the system's, which would show its own colours. */
      hardware->dmacon = DMAF_RASTER | DMAF_SPRITE;
      hardware->color[0] = 0;
      amigaSystemShowCopper(blank_copper);
      active = 0;
   }
}

ROOM_CODE void amigaOpeningVideoClose(void)
{
   amigaOpeningVideoSuspend();
   hardware->dmacon = DMAF_SETCLR | DMAF_RASTER | DMAF_SPRITE;
   amigaSystemClose();
}

/* a fetched row may cross the physical end; mirror its short prefix guard. */
static void repairGuard(DeceptusU16 last_row, DeceptusU16 width)
{
   DeceptusU16 index;
   waitBlitter();
   if ((DeceptusU32)last_row + width > SURFACE_WORDS)
   {
      for (index = 0; index < last_row + width - SURFACE_WORDS; ++index)
      {
         pages[draw_buffer][index] = pages[draw_buffer][SURFACE_WORDS + index];
      }
   }
   for (index = 0; index < FETCH_WORDS; ++index)
   {
      pages[draw_buffer][SURFACE_WORDS + index] = pages[draw_buffer][index];
   }
}

/* only blits touching the ring start or crossing its end need the guard repaired; skipping the
   others lets the cpu prepare the next blit while the blitter runs. */
static void repairGuardAfter(DeceptusU16 offset, DeceptusU16 last_row, DeceptusU16 width)
{
   if (offset < FETCH_WORDS || (DeceptusU32)last_row + width > SURFACE_WORDS)
   {
      repairGuard(last_row, width);
   }
}

static DeceptusU16 ringAdvance(DeceptusU16 offset, DeceptusU16 rows)
{
   DeceptusU32 next;
   next = (DeceptusU32)offset + (DeceptusU32)rows * SURFACE_COLUMNS;
   while (next >= SURFACE_WORDS)
   {
      next -= SURFACE_WORDS;
   }
   return (DeceptusU16)next;
}

static void copyRows(DeceptusU16 offset, DeceptusU16* linear, DeceptusU16 width, DeceptusU16 rows, DeceptusU8 restore)
{
   DeceptusU16 count, last;
   while (rows)
   {
      count = amigaScrollSurfaceRows(&surface, offset, rows);
      if (count > BLIT_MAX_ROWS)
      {
         count = BLIT_MAX_ROWS;
      }
      waitBlitter();
      blit_setup = 0;
      hardware->bltcon0 = SRCA | DEST | A_TO_D;
      hardware->bltcon1 = 0;
      hardware->bltafwm = hardware->bltalwm = 65535U;
      hardware->bltamod = restore ? 0 : (SURFACE_COLUMNS - width) * 2;
      hardware->bltdmod = restore ? (SURFACE_COLUMNS - width) * 2 : 0;
      hardware->bltapt = restore ? (APTR)linear : (APTR)(pages[draw_buffer] + offset);
      hardware->bltdpt = restore ? pages[draw_buffer] + offset : linear;
      hardware->bltsize = (count << 6) | width;
      last = offset + (count - 1) * SURFACE_COLUMNS;
      if (restore)
      {
         repairGuardAfter(offset, last, width);
      }
      rows -= count;
      if (!rows)
      {
         break;
      }
      linear += arithMulU16(count, width);
      offset = ringAdvance(offset, count);
   }
   /* a restore is followed by cpu painting; a save only by blits, which wait for it. */
   if (restore)
   {
      waitBlitter();
   }
}

static void blitPixels(
   DeceptusU16 offset,
   const DeceptusU16* pixels,
   const DeceptusU16* mask,
   DeceptusU16 words,
   DeceptusU16 rows,
   DeceptusU16 shift,
   DeceptusU8 guard_word
)
{
   DeceptusU16 count, last;
   while (rows)
   {
      count = amigaScrollSurfaceRows(&surface, offset, rows);
      if (count > BLIT_MAX_ROWS)
      {
         count = BLIT_MAX_ROWS;
      }
      waitBlitter();
      blit_setup = 0;
      hardware->bltcon0 = shift | (mask ? SRCA | SRCB | SRCC | DEST | 0xca : SRCA | DEST | A_TO_D);
      hardware->bltcon1 = mask ? shift : 0;
      hardware->bltafwm = 65535U;
      hardware->bltalwm = guard_word ? 0 : 65535U;
      /* frames hold no shift word: each row reads one word past its end, which the last-word mask
         clears; where the mask is clear the background stays, whatever the pixel word holds. */
      hardware->bltamod = hardware->bltbmod = guard_word ? (DeceptusU16)-2 : 0;
      hardware->bltcmod = hardware->bltdmod = (SURFACE_COLUMNS - words) * 2;
      hardware->bltapt = (APTR)(mask ? mask : pixels);
      hardware->bltbpt = (APTR)pixels;
      hardware->bltcpt = pages[draw_buffer] + offset;
      hardware->bltdpt = pages[draw_buffer] + offset;
      hardware->bltsize = (count << 6) | words;
      last = offset + (count - 1) * SURFACE_COLUMNS;
      repairGuardAfter(offset, last, words);
      rows -= count;
      if (!rows)
      {
         break;
      }
      /* a 16-bit product: as a 32-bit one gcc calls its library multiply, once per blit. */
      pixels += arithMulU16(count, (DeceptusU16)(words - guard_word));
      if (mask)
      {
         mask += arithMulU16(count, (DeceptusU16)(words - guard_word));
      }
      offset = ringAdvance(offset, count);
   }
}

/* returns the decoded bank's slot, decoding into the least recently used slot on a miss. neighbouring
   view tiles come from many banks, so a single decoded bank re-ran lz4 for nearly every tile. */
static DeceptusU16* bankSlot(AmigaBankCache* cache, DeceptusU8 mask_bank, DeceptusU16 bank, DeceptusU16 bank_words)
{
   DeceptusU16 slot, oldest;
   ++bank_clock;
   if (bank >= BANK_INDEX_MAX)
   {
      error = 1;
      amiga_debug[30] = 1; /* failure site */
      return 0;
   }
   slot = cache->slot_of[bank];
   if (slot)
   {
      cache->ages[slot - 1] = bank_clock;
      return cache->pixels + (DeceptusU32)(slot - 1) * bank_words;
   }
   oldest = 0;
   for (slot = 1; slot < cache->count; ++slot)
   {
      if ((DeceptusU16)(bank_clock - cache->ages[slot]) > (DeceptusU16)(bank_clock - cache->ages[oldest]))
      {
         oldest = slot;
      }
   }
   AMIGA_PERF(++amiga_debug[mask_bank ? 26 : 25];) /* bank decodes */
   if (cache->banks[oldest] < BANK_INDEX_MAX)
   {
      cache->slot_of[cache->banks[oldest]] = 0;
   }
   cache->banks[oldest] = 65535U;
   if (!amigaTileArchiveDecode(
          tiles, mask_bank, bank, (DeceptusU8*)(cache->pixels + (DeceptusU32)oldest * bank_words), (DeceptusU32)bank_words * 2
       ))
   {
      error = 1;
      amiga_debug[30] = 2; /* failure site */
      return 0;
   }
   cache->banks[oldest] = bank;
   cache->ages[oldest] = bank_clock;
   cache->slot_of[bank] = (DeceptusU8)(oldest + 1);
   return cache->pixels + (DeceptusU32)oldest * bank_words;
}

/* clears a world rectangle to colour 0 in every plane with one masked blit per ring segment,
   keeping the cpu out of large ui boxes. */
static void clearRectangle(const DeceptusRect* rectangle)
{
   DeceptusU16 offset, rows, count, words, last;
   DeceptusI16 first, right;
   if (rectangle->width <= 0 || rectangle->height <= 0 || rectangle->x < 0)
   {
      return;
   }
   first = rectangle->x >> 4;
   right = rectangle->x + rectangle->width - 1;
   words = (DeceptusU16)((right >> 4) - first + 1);
   offset = amigaScrollSurfaceOffset(&surface, first, rectangle->y, 0);
   rows = (DeceptusU16)rectangle->height * PLANES;
   while (rows)
   {
      count = amigaScrollSurfaceRows(&surface, offset, rows);
      if (count > BLIT_MAX_ROWS)
      {
         count = BLIT_MAX_ROWS;
      }
      waitBlitter();
      /* d = c and not a; a is the constant all-ones word clipped by the edge masks. */
      blit_setup = 0;
      hardware->bltcon0 = SRCC | DEST | 0x0a;
      hardware->bltcon1 = 0;
      hardware->bltafwm = (DeceptusU16)(65535U >> (rectangle->x & 15));
      hardware->bltalwm = (DeceptusU16)(65535U << (15 - (right & 15)));
      hardware->bltadat = 65535U;
      hardware->bltcmod = hardware->bltdmod = (SURFACE_COLUMNS - words) * 2;
      hardware->bltcpt = pages[draw_buffer] + offset;
      hardware->bltdpt = pages[draw_buffer] + offset;
      hardware->bltsize = (count << 6) | words;
      last = offset + (count - 1) * SURFACE_COLUMNS;
      repairGuardAfter(offset, last, words);
      offset = ringAdvance(offset, count);
      rows -= count;
   }
   /* ui text is drawn by the cpu over this box next. */
   waitBlitter();
}

/* the bytes of colour quarter id; a failed decode paints colour 0. */
static const DeceptusU8* colorQuarter(DeceptusU16 id)
{
   const DeceptusU8* raw;
   if (id >= tiles->colors)
   {
      return blank_quarter;
   }
   /* 16-bit offsets: ids stay below 65536, so the bank's pointer lies below 8192 bytes into the
      table and the tile below 1024 bytes into its bank. */
   raw =
      *(const DeceptusU8* const*)((const DeceptusU8*)raw_colors + (DeceptusI16)(id / AMIGA_NATIVE_TILES_PER_BANK * sizeof(raw_colors[0])));
   if (!raw)
   {
      raw = (const DeceptusU8*)bankSlot(&color_cache, 0, id / AMIGA_NATIVE_TILES_PER_BANK, AMIGA_NATIVE_BANK_BYTES / 2);
   }
   return raw ? raw + (DeceptusI16)(id % AMIGA_NATIVE_TILES_PER_BANK * AMIGA_NATIVE_TILE_BYTES) : blank_quarter;
}

/* the bytes of colour quarter id when its bank is stored raw, else 0: the common case of a
   composition in a few instructions. ids come from the archive's tables, checked below the
   dictionary's size, and the reset checks that size against raw_colors. */
static __inline__ const DeceptusU8* rawColorQuarter(DeceptusU16 id)
{
   const DeceptusU8* raw;
#if defined(__mc68000__) && AMIGA_NATIVE_TILES_PER_BANK == 32 && AMIGA_NATIVE_TILE_BYTES == 32
   DeceptusU32 offset;
   /* word arithmetic throughout (the compiler widened every step to longs); the upper word of
      offset is cleared by moveq, so it adds to the bank's address as a long. */
   __asm__(
      "moveq #31,%[offset]\n\t"
      "and.w %[id],%[offset]\n\t"
      "lsr.w #3,%[id]\n\t"
      "and.w #-4,%[id]\n\t"
      "move.l (%[table],%[id].w),%[raw]\n\t"
      "beq.s 1f\n\t"
      "lsl.w #5,%[offset]\n\t"
      "add.l %[offset],%[raw]\n"
      "1:"
      : [raw] "=&d"(raw), [offset] "=&d"(offset), [id] "+d"(id)
      : [table] "a"(raw_colors)
      : "cc"
   );
#else
   raw = *(const DeceptusU8* const*)((const DeceptusU8*)raw_colors + (DeceptusI16)((id >> 3) & ~3U));
   raw = raw ? raw + (DeceptusI16)((id & (AMIGA_NATIVE_TILES_PER_BANK - 1)) * AMIGA_NATIVE_TILE_BYTES) : 0;
#endif
   return raw;
}

/* returns 0 when all four quarters use the empty mask (id 0), so the cell needs no work. */
static DeceptusU8 quarterMasks(const DeceptusU16* ids, const DeceptusU8** quarters)
{
   DeceptusU8 quarter, visible;
   const DeceptusU8* raw;
   visible = 0;
   for (quarter = 0; quarter < 4; ++quarter)
   {
      quarters[quarter] = blank_quarter;
      if (!ids[quarter])
      {
         continue;
      }
      raw = raw_masks[ids[quarter] / AMIGA_NATIVE_TILES_PER_BANK];
      if (!raw)
      {
         raw = (const DeceptusU8*)bankSlot(
            &mask_cache, 1, ids[quarter] / AMIGA_NATIVE_TILES_PER_BANK, AMIGA_NATIVE_TILES_PER_BANK * AMIGA_NATIVE_MASK_BYTES / 2
         );
      }
      if (raw)
      {
         quarters[quarter] = raw + (ids[quarter] % AMIGA_NATIVE_TILES_PER_BANK) * AMIGA_NATIVE_MASK_BYTES;
         visible = 1;
      }
   }
   return visible;
}

/* composed 16x16 cells, interleaved (16 scanlines x PLANES planes, one word each), cached in Chip RAM so
   a repaint is one blit; the cpu only composes a cell the first time it is needed. masked cells keep a
   mask repeated per plane ahead of the colours for a cookie-cut blit. both kinds are cached by the
   number the converter gives each distinct cell: a lookup is one table read, with no hashing and no
   key compares. slots are replaced in turn, oldest first; slot 0 always holds the blank plain cell
   painted outside the map, and is never used for masked cells (masked cell 0 draws nothing). */
#define CELL_WORDS (16 * PLANES)
#define PLAIN_SLOTS_MAX 2048U
#define PLAIN_SLOTS_MIN 32U
#define PLAIN_CELL_BYTES (CELL_WORDS * 2)
#define MASKED_SLOTS_MAX 1024U
#define MASKED_SLOTS_MIN 32U
#define MASKED_CELL_BYTES (CELL_WORDS * 4)
#define NO_CELL 65535U

typedef struct AmigaCellCache
{
   DeceptusU16* pixels;
   /* per cell number, the slot holding its cell (0: not cached). */
   DeceptusU16* slot_of;
   /* per slot, the cell number it holds (NO_CELL: none). */
   DeceptusU16* owner;
   DeceptusU16 slots, next, slot_words;
} AmigaCellCache;

/* pixels are carved from the room's Chip scratch at reset: slow RAM holds the room data, and
   animated rooms need far more masked cells than static ones. */
static AmigaCellCache plain_cells = {0, 0, 0, 0, 0, CELL_WORDS};
static AmigaCellCache masked_cells = {0, 0, 0, 0, 0, CELL_WORDS * 2};
/* the cell the last started cell blit reads: the only blit that may still be running. */
static const DeceptusU16* cell_blit_source;
#ifdef ROOM_IMAGE
/* the room image holds this room's scenery (filled at its first draw). */
static DeceptusU8 room_image_ready;
#endif

static ROOM_CODE void resetCache(AmigaCellCache* cache, DeceptusU16 numbers)
{
   DeceptusU16 slot;
   memset(cache->slot_of, 0, (DeceptusU32)numbers * 2);
   for (slot = 0; slot < cache->slots; ++slot)
   {
      cache->owner[slot] = NO_CELL;
   }
   cache->next = 1;
}

static ROOM_CODE void resetCells(void)
{
   resetCache(&plain_cells, tiles->cells);
   resetCache(&masked_cells, tiles->masked);
   memset(plain_cells.pixels, 0, PLAIN_CELL_BYTES);
   cell_blit_source = 0;
}

/* gives the oldest slot of cache to cell number, which it does not hold yet; returns the slot's pixels. */
static DeceptusU16* claimSlot(AmigaCellCache* cache, DeceptusU16 number)
{
   DeceptusU16 slot, *pixels;
   slot = cache->next;
   cache->next = (DeceptusU16)((slot + 1 == cache->slots) ? 1 : (slot + 1));
   if (cache->owner[slot] != NO_CELL)
   {
      cache->slot_of[cache->owner[slot]] = 0;
   }
   cache->owner[slot] = number;
   cache->slot_of[number] = slot;
   pixels = cache->pixels + (DeceptusU32)slot * cache->slot_words;
   AMIGA_PERF(++amiga_debug[25];) /* cell compositions */
   if (pixels == cell_blit_source)
   {
      waitBlitter();
   }
   return pixels;
}

static __inline__ __attribute__((always_inline)) void composeColors(DeceptusU16* slot, const DeceptusU16* ids);
static void composeMask(DeceptusU16* slot, const DeceptusU8** masks);

/* a plain cell miss: claims a slot and composes the cell with the composition inlined (a call less
   per composed cell). out of line, so the lookup inlined into every caller stays small. */
static __attribute__((noinline)) DeceptusU16* composePlainCell(DeceptusU16 cell)
{
   DeceptusU16* pixels;
   pixels = claimSlot(&plain_cells, cell);
   composeColors(pixels, amigaTileArchiveQuadColors(tiles, cell));
   return pixels;
}

/* a masked cell miss, inlined where masked cells are drawn: measured fewer late A500 pictures than
   a call, for about 200 bytes. */
static __inline__ __attribute__((always_inline)) DeceptusU16* composeMaskedCell(DeceptusU16 masked)
{
   DeceptusU16 colors[4], masks[4], *pixels;
   const DeceptusU8* mask_quarters[4];
   pixels = claimSlot(&masked_cells, masked);
   amigaTileArchiveMaskedQuarters(tiles, masked, colors, masks);
   quarterMasks(masks, mask_quarters);
   composeMask(pixels, mask_quarters);
   composeColors(pixels + CELL_WORDS, colors);
   return pixels;
}

/* the composed cell of colour quad number cell. */
static const DeceptusU16* plainCell(DeceptusU16 cell)
{
   DeceptusU16 slot;
   slot = plain_cells.slot_of[cell];
   if (slot)
   {
      return plain_cells.pixels + (DeceptusU32)slot * CELL_WORDS;
   }
   return composePlainCell(cell);
}

/* the composed mask and colours of masked cell number masked (1 and up). */
static const DeceptusU16* maskedCell(DeceptusU16 masked)
{
   DeceptusU16 slot;
   slot = masked_cells.slot_of[masked];
   if (slot)
   {
      return masked_cells.pixels + (DeceptusU32)slot * (CELL_WORDS * 2);
   }
   return composeMaskedCell(masked);
}

/* dictionary rows are already scanline-major with one byte per plane, the slot's own word order:
   the left quarter of each half gives the high bytes, the right one the low bytes. */
static __inline__ __attribute__((always_inline)) void composeColors(DeceptusU16* slot, const DeceptusU16* ids)
{
   const DeceptusU8 *left, *right;
   DeceptusU8 half, count;
   for (half = 0; half < 4; half += 2)
   {
      left = rawColorQuarter(ids[half]);
      right = rawColorQuarter(ids[half + 1]);
      if (!left)
      {
         left = colorQuarter(ids[half]);
      }
      if (!right)
      {
         right = colorQuarter(ids[half + 1]);
      }
#if defined(__mc68000__) && PLANES == 4
      /* movep scatters a long's four bytes to every other address: left bytes land in the even
         (high) bytes of four slot words, right bytes in the odd ones. unrolled, the eight rows of a
         half cost no loop counting; quarters at odd addresses keep the byte loop. */
      if (!(((ULONG)left | (ULONG)right) & 1))
      {
         __asm__ volatile(
            ".set composeRow,0\n\t"
            ".rept 8\n\t"
            "move.l (%1)+,%%d0\n\t"
            "movep.l %%d0,composeRow(%0)\n\t"
            "move.l (%2)+,%%d0\n\t"
            "movep.l %%d0,composeRow+1(%0)\n\t"
            ".set composeRow,composeRow+8\n\t"
            ".endr\n\t"
            "lea 64(%0),%0"
            : "+a"(slot), "+a"(left), "+a"(right)
            :
            : "d0", "memory", "cc"
         );
         continue;
      }
#endif
      for (count = 0; count < 8 * PLANES; ++count)
      {
         *slot++ = ((DeceptusU16)*left++ << 8) | *right++;
      }
   }
}

static void composeMask(DeceptusU16* slot, const DeceptusU8** masks)
{
   DeceptusU16 bits;
   DeceptusU8 half, scanline, plane;
   for (half = 0; half < 4; half += 2)
   {
      for (scanline = 0; scanline < 8; ++scanline)
      {
         bits = ((DeceptusU16)masks[half][scanline] << 8) | masks[half + 1][scanline];
         for (plane = 0; plane < PLANES; ++plane)
         {
            *slot++ = bits;
         }
      }
   }
}

/* runs of cell blits share every register but the pointers and size: they set the constant ones
   once, and any other blit marks them stale. */
static void blitCell(DeceptusI16 column, DeceptusI16 row, const DeceptusU16* slot, DeceptusU8 masked)
{
   DeceptusU16 offset;
   DeceptusU16* destination;
   offset = amigaScrollSurfaceOffset(&surface, column, row * 16, 0);
   if ((DeceptusU32)offset + (CELL_WORDS - 1) * SURFACE_COLUMNS >= SURFACE_WORDS)
   {
      cell_blit_source = slot;
      blitPixels(offset, masked ? slot + CELL_WORDS : slot, masked ? slot : 0, 1, CELL_WORDS, 0, 0);
      return;
   }
   destination = pages[draw_buffer] + offset;
   waitBlitter();
   cell_blit_source = slot;
   if (blit_setup != masked + 1)
   {
      hardware->bltcon0 = masked ? SRCA | SRCB | SRCC | DEST | 0xca : SRCA | DEST | A_TO_D;
      hardware->bltcon1 = 0;
      hardware->bltafwm = hardware->bltalwm = 65535U;
      hardware->bltamod = hardware->bltbmod = 0;
      hardware->bltcmod = hardware->bltdmod = (SURFACE_COLUMNS - 1) * 2;
      blit_setup = masked + 1;
   }
   if (masked)
   {
      hardware->bltapt = (APTR)slot;
      hardware->bltbpt = (APTR)(slot + CELL_WORDS);
      hardware->bltcpt = destination;
   }
   else
   {
      hardware->bltapt = (APTR)slot;
   }
   hardware->bltdpt = destination;
   hardware->bltsize = (CELL_WORDS << 6) | 1;
   if (offset < FETCH_WORDS)
   {
      repairGuard(0, 0);
   }
}

/* a foreground or animation cell: opaque ones are plain cells (one blit source), masked cell 0 draws nothing. */
static void numberedTile(DeceptusI16 column, DeceptusI16 row, DeceptusU16 number)
{
   if (number & AMIGA_TILE_OPAQUE)
   {
      blitCell(column, row, plainCell((DeceptusU16)(number & ~AMIGA_TILE_OPAQUE)), 0);
   }
   else if (number)
   {
      blitCell(column, row, maskedCell(number), 1);
   }
}

/* animation records hold one masked cell number per cell and frame. */
#define CLIP_CELL_BYTES 2

static const DeceptusU8* clipCell(const AmigaTileClip* clip, DeceptusI16 x, DeceptusI16 y, DeceptusU16 frame)
{
   DeceptusU16 column, row;
   /* one unsigned compare per axis also rejects cells before the clip. */
   column = (DeceptusU16)(x - clip->column);
   row = (DeceptusU16)(y - clip->row);
   if ((column >= clip->columns) || (row >= clip->rows))
   {
      return 0;
   }
   /* frames x rows x columns of one clip stay below 65536 cells (checked at reset): two
      16x16 multiplies instead of 32-bit library calls on every painted cell. */
   return clip->cells + ((DeceptusU32)(DeceptusU16)(frame * clip->rows + row) * clip->columns + column) * CLIP_CELL_BYTES;
}

static void clipTile(DeceptusI16 x, DeceptusI16 y, const DeceptusU8* cell)
{
   numberedTile(x, y, readWord(cell));
}

static DeceptusU8 sameClipCell(const DeceptusU8* before, const DeceptusU8* after)
{
   return *(const DeceptusU16*)before == *(const DeceptusU16*)after;
}

/* per clip plane (0 background, 1 foreground), the map cell rectangle all its clips can touch,
   right and bottom exclusive (empty when left == right): a painted cell outside it needs no clip
   lookups, and outside the foreground one no foreground mark either. */
static DeceptusI16 cover_left[2], cover_top[2], cover_right[2], cover_bottom[2];

static DeceptusU8 clipCovered(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y)
{
   return x >= cover_left[plane] && x < cover_right[plane] && y >= cover_top[plane] && y < cover_bottom[plane];
}

/* a foreground clip may cover the painted cell: mark it so the foreground pass repaints the clip
   (the painted tile holds the static foreground already). */
static DeceptusU8 markForegroundClip(DeceptusI16 x, DeceptusI16 y)
{
   if (clipCovered(1, x, y))
   {
      x -= camera_column - 1;
      y -= camera_row;
      if ((x >= 0) && (x < SURFACE_COLUMNS) && (y >= 0) && (y < TILE_ROWS))
      {
         markForeground((DeceptusU16)(y * SURFACE_COLUMNS + x), 1);
      }
   }
   return !error;
}

/* the background clip cells over map cell x, y in clip order, from the last opaque one on: an opaque
   clip cell hides the static cell (hidden is set) and every clip cell before it. returns how many. */
static DeceptusU16 backgroundClipCells(DeceptusI16 x, DeceptusI16 y, const DeceptusU8** cells, DeceptusU8* hidden)
{
   const AmigaTileClip *clip, *end;
   const DeceptusU8* cell;
   DeceptusU16 count;
   count = 0;
   *hidden = 0;
   if (!clipCovered(0, x, y))
   {
      return 0;
   }
   /* walked by pointer: indexing the clip array cost a multiply per clip and cell. */
   end = clips + graphics->clip_count;
   for (clip = clips; clip != end; ++clip)
   {
      if (clip->enabled && !clip->clip.plane)
      {
         cell = clipCell(clip, x, y, clip->frame);
         if (cell && (readWord(cell) & AMIGA_TILE_OPAQUE))
         {
            count = 0;
            *hidden = 1;
         }
         if (cell)
         {
            cells[count++] = cell;
         }
      }
   }
   return count;
}

/* the static cell at x, y with the background clip cells over it. */
static DeceptusU8 paintTile(void* context, DeceptusI16 x, DeceptusI16 y)
{
   const DeceptusU8* cells[AMIGA_OPENING_CLIPS];
   DeceptusU16 index, count;
   DeceptusU8 hidden;
   (void)context;
   AMIGA_PERF(++amiga_debug[23];)
   count = backgroundClipCells(x, y, cells, &hidden);
   if ((x < 0) || (y < 0) || (x >= (DeceptusI16)tiles->columns) || (y >= (DeceptusI16)tiles->rows))
   {
      blitCell(x, y, plain_cells.pixels, 0);
   }
   else if (!hidden)
   {
      blitCell(x, y, plainCell(amigaTileArchiveCellId(tiles, (DeceptusU16)x, (DeceptusU16)y)), 0);
   }
   for (index = 0; index < count; ++index)
   {
      clipTile(x, y, cells[index]);
   }
   return markForegroundClip(x, y);
}

#ifdef ROOM_IMAGE
/* copies cells first up to last (exclusive) of map row y from the room image to the page at offset:
   one blit for the whole stretch. */
static void copyImageCells(DeceptusI16 first, DeceptusI16 last, DeceptusI16 y, DeceptusU16 offset)
{
   DeceptusU16 width;
   width = (DeceptusU16)(last - first);
   waitBlitter();
   hardware->bltcon0 = SRCA | DEST | A_TO_D;
   hardware->bltcon1 = 0;
   hardware->bltafwm = hardware->bltalwm = 65535U;
   hardware->bltamod = (DeceptusU16)((tiles->columns - width) * 2);
   hardware->bltdmod = (DeceptusU16)((SURFACE_COLUMNS - width) * 2);
   hardware->bltapt = (APTR)amigaRoomImageCell((DeceptusU16)first, (DeceptusU16)y);
   hardware->bltdpt = pages[draw_buffer] + offset;
   hardware->bltsize = (CELL_WORDS << 6) | width;
   blit_setup = 0;
   cell_blit_source = 0;
}

/* paintRun for a run inside the map once the room image is filled: the static scenery is copied
   in stretches that neither touch the fetch guard nor cross the ring's end (those cells blit one by
   one), then the clips over covered cells are drawn as paintTile draws them. */
static DeceptusU8 paintImageRun(DeceptusI16 left, DeceptusI16 right, DeceptusI16 y, DeceptusU8 covered)
{
   const DeceptusU8* cells[AMIGA_OPENING_CLIPS];
   DeceptusU16 offset, start_offset, index, count;
   DeceptusI16 x, start;
   DeceptusU8 edge, hidden;
   AMIGA_PERF(amiga_debug[23] += (DeceptusU16)(right - left);)
   offset = start_offset = amigaScrollSurfaceOffset(&surface, left, y * 16, 0);
   start = left;
   for (x = left; x < right; ++x)
   {
      edge = (offset < FETCH_WORDS) || (offset >= SURFACE_WORDS - (CELL_WORDS - 1) * SURFACE_COLUMNS);
      if (edge)
      {
         if (x > start)
         {
            copyImageCells(start, x, y, start_offset);
         }
         blitCell(x, y, plainCell(amigaTileArchiveCellId(tiles, (DeceptusU16)x, (DeceptusU16)y)), 0);
         start = x + 1;
      }
      if (++offset == SURFACE_WORDS)
      {
         offset = 0;
      }
      if (edge)
      {
         start_offset = offset;
      }
   }
   if (right > start)
   {
      copyImageCells(start, right, y, start_offset);
   }
   for (x = left; covered && (x < right); ++x)
   {
      count = backgroundClipCells(x, y, cells, &hidden);
      for (index = 0; index < count; ++index)
      {
         clipTile(x, y, cells[index]);
      }
      if (!markForegroundClip(x, y))
      {
         return 0;
      }
   }
   return !error;
}

/* the room's whole scenery into the room image, cell by cell through the cell cache; at the room's
   first draw, while the screen is still black. */
static LOADING_CODE void fillRoomImage(void)
{
   const DeceptusU16* pixels;
   DeceptusU16 x, y;
   room_image_ready = 0;
   if (!amigaRoomImageBegin(tiles->columns, tiles->rows))
   {
      return;
   }
   for (y = 0; y < tiles->rows; ++y)
   {
      for (x = 0; x < tiles->columns; ++x)
      {
         pixels = plainCell(amigaTileArchiveCellId(tiles, x, y));
         waitBlitter();
         hardware->bltcon0 = SRCA | DEST | A_TO_D;
         hardware->bltcon1 = 0;
         hardware->bltafwm = hardware->bltalwm = 65535U;
         hardware->bltamod = 0;
         hardware->bltdmod = (DeceptusU16)((tiles->columns - 1) * 2);
         hardware->bltapt = (APTR)pixels;
         hardware->bltdpt = amigaRoomImageCell(x, y);
         hardware->bltsize = (CELL_WORDS << 6) | 1;
         cell_blit_source = pixels;
      }
   }
   waitBlitter();
   blit_setup = 0;
   cell_blit_source = 0;
   room_image_ready = !error;
}
#endif

/* bit n set: a clip's rectangle covers the cell n steps from x, y along the row (down 0) or the
   column (down 1); count at most 32. the union of all clip rectangles is far larger than the clips
   in rooms whose clips lie apart. */
static LINE_CODE DeceptusU32 clippedCells(DeceptusI16 x, DeceptusI16 y, DeceptusI16 count, DeceptusU8 down)
{
   const AmigaTileClip *clip, *end;
   DeceptusI16 start, first, last;
   DeceptusU32 cells;
   cells = 0;
   start = down ? y : x;
   end = clips + graphics->clip_count;
   for (clip = clips; clip != end; ++clip)
   {
      if (down ? (DeceptusU16)(x - clip->column) >= clip->columns : (DeceptusU16)(y - clip->row) >= clip->rows)
      {
         continue;
      }
      first = down ? clip->row : clip->column;
      last = (DeceptusI16)(first + (DeceptusI16)(down ? clip->rows : clip->columns));
      first = first > start ? first : start;
      last = last < start + count ? last : start + count;
      if (first < last)
      {
         cells |= ((((DeceptusU32)2 << (last - first - 1)) - 1) << (first - start));
      }
   }
   return cells;
}

/* bit n set: first + n lies outside 0 up to size (count at most 32). */
static LINE_CODE DeceptusU32 outsideCells(DeceptusI16 first, DeceptusI16 count, DeceptusI16 size)
{
   DeceptusU32 cells;
   cells = 0;
   if (first < 0)
   {
      cells = first <= -32 ? ~(DeceptusU32)0 : ((DeceptusU32)1 << -first) - 1;
   }
   if (first + count > size)
   {
      cells |= first >= size ? ~(DeceptusU32)0 : ~(((DeceptusU32)1 << (size - first)) - 1);
   }
   return cells;
}

/* the cached static cell id to the page at destination: one blit whose constant registers stay set
   for runs of them. */
static void blitPlainCell(DeceptusU16* destination, DeceptusU16 id)
{
   const DeceptusU16* pixels;
   DeceptusU16 slot;
   slot = plain_cells.slot_of[id];
   pixels = slot ? plain_cells.pixels + (DeceptusU32)slot * CELL_WORDS : plainCell(id);
   waitBlitter();
   if (blit_setup != 1)
   {
      hardware->bltcon0 = SRCA | DEST | A_TO_D;
      hardware->bltcon1 = 0;
      hardware->bltafwm = hardware->bltalwm = 65535U;
      hardware->bltamod = hardware->bltbmod = 0;
      hardware->bltcmod = hardware->bltdmod = (SURFACE_COLUMNS - 1) * 2;
      blit_setup = 1;
   }
   hardware->bltapt = (APTR)pixels;
   hardware->bltdpt = destination;
   hardware->bltsize = (CELL_WORDS << 6) | 1;
   cell_blit_source = pixels;
}

/* count cells from map cell x, y along its row (down 0) or its column (down 1); at most 32, a line
   never exceeds the surface. each is one blit whose constant registers stay set for the whole line,
   with the ring offset stepped instead of recomputed. cells a clip covers, cells outside the map and
   cells across the ring's end go through paintTile. painted as one-cell runs, a column paid a run's
   setup per cell: several times the blit. */
static __attribute__((noinline, noclone)) DeceptusU8
paintCells(void* context, DeceptusI16 x, DeceptusI16 y, DeceptusI16 count, DeceptusU8 down)
{
   DeceptusU32 slow;
   DeceptusU16 offset, offset_step, id_step, *page;
   const DeceptusU16* ids;
   DeceptusI16 right, bottom;
   right = down ? x + 1 : x + count;
   bottom = down ? y + count : y + 1;
   slow = 0;
   if (((y < cover_bottom[0]) && (bottom > cover_top[0]) && (x < cover_right[0]) && (right > cover_left[0])) ||
       ((y < cover_bottom[1]) && (bottom > cover_top[1]) && (x < cover_right[1]) && (right > cover_left[1])))
   {
      slow = clippedCells(x, y, count, down);
   }
   if ((DeceptusU16)(down ? x : y) >= (down ? tiles->columns : tiles->rows))
   {
      slow = ~(DeceptusU32)0;
   }
   slow |= down ? outsideCells(y, count, (DeceptusI16)tiles->rows) : outsideCells(x, count, (DeceptusI16)tiles->columns);
   AMIGA_PERF(amiga_debug[23] += (DeceptusU16)count;)
   offset = amigaScrollSurfaceOffset(&surface, x, y * 16, 0);
   offset_step = down ? SURFACE_COLUMNS * CELL_WORDS : 1;
   id_step = down ? tiles->columns : 1;
   ids = (const DeceptusU16*)(tiles->bytes + tiles->color_map) + arithMulS16(y, (DeceptusI16)tiles->columns) + x;
   page = pages[draw_buffer];
   for (; count; --count, ids += id_step, slow >>= 1)
   {
      if ((slow & 1) || (offset < FETCH_WORDS) || (offset >= SURFACE_WORDS - (CELL_WORDS - 1) * SURFACE_COLUMNS))
      {
         AMIGA_PERF(--amiga_debug[23];) /* paintTile counts itself */
         if (!paintTile(context, x, y))
         {
            return 0;
         }
      }
      else
      {
         blitPlainCell(page + offset, *ids);
      }
      offset += offset_step;
      if (offset >= SURFACE_WORDS)
      {
         offset -= SURFACE_WORDS;
      }
      if (down)
      {
         ++y;
      }
      else
      {
         ++x;
      }
   }
   return 1;
}

/* cells left up to right (exclusive) of map row y. */
static DeceptusU8 paintRun(void* context, DeceptusI16 left, DeceptusI16 right, DeceptusI16 y)
{
#ifdef ROOM_IMAGE
   DeceptusI16 x;
   DeceptusU8 covered;
   if (room_image_ready && (y >= 0) && (y < (DeceptusI16)tiles->rows))
   {
      covered = ((y >= cover_top[0]) && (y < cover_bottom[0]) && (left < cover_right[0]) && (right > cover_left[0])) ||
                ((y >= cover_top[1]) && (y < cover_bottom[1]) && (left < cover_right[1]) && (right > cover_left[1]));
      /* cells beside the map (blank) go through paintTile, the rest comes from the image. */
      for (x = left; (x < right) && (x < 0); ++x)
      {
         if (!paintTile(context, x, y))
         {
            return 0;
         }
      }
      for (x = right; (x > left) && (x > (DeceptusI16)tiles->columns); --x)
      {
         if (!paintTile(context, x - 1, y))
         {
            return 0;
         }
      }
      left = left < 0 ? 0 : left;
      right = right > (DeceptusI16)tiles->columns ? (DeceptusI16)tiles->columns : right;
      return (left >= right) || paintImageRun(left, right, y, covered);
   }
#endif
   return paintCells(context, left, y, right - left, 0);
}

/* the scroll strips: wide blocks row by row, narrow ones (the exposed columns) column by column. the
   room image copies whole rows, so with it columns go cell by cell. */
static LINE_CODE DeceptusU8 paintBlock(void* context, DeceptusI16 left, DeceptusI16 right, DeceptusI16 top, DeceptusI16 bottom)
{
   DeceptusI16 x, y;
   DeceptusU8 by_column;
   by_column = right - left < bottom - top;
#ifdef ROOM_IMAGE
   by_column = by_column && !room_image_ready;
#endif
   for (x = left; by_column && (x < right); ++x)
   {
      if (!paintCells(context, x, top, bottom - top, 1))
      {
         return 0;
      }
   }
   for (y = top; !by_column && (y < bottom); ++y)
   {
      if (!paintRun(context, left, right, y))
      {
         return 0;
      }
   }
   return 1;
}

/* while the previous page still waits for its vertical blank, composes the cells the coming
   scroll paint will need, so that paint finds them cached; stops at the swap. */
static DeceptusU8 warmTile(void* context, DeceptusI16 x, DeceptusI16 y)
{
   (void)context;
   if (!nextPageBusy())
   {
      return 0;
   }
   if ((x >= 0) && (y >= 0) && (x < (DeceptusI16)tiles->columns) && (y < (DeceptusI16)tiles->rows))
   {
      plainCell(amigaTileArchiveCellId(tiles, (DeceptusU16)x, (DeceptusU16)y));
   }
   return !error;
}

#ifndef ROOM_IMAGE
/* a larger camera step is a jump (a room entry, a teleport) that the next pictures do not repeat. */
#define PREDICTED_STEP_MAX 32
/* how many pictures ahead the cells are composed: after a late picture the catch-up ticks move the
   camera further, and that picture has no time to wait. */
#define PREDICTED_PICTURES 2

static DeceptusU8 isPredictableStep(DeceptusI16 step)
{
   return (step >= -PREDICTED_STEP_MAX) && (step <= PREDICTED_STEP_MAX);
}

/* after the coming page's cells (window holds its window): the cells the windows of the next pictures
   add if the camera moves on as it just did, so a burst of new cells finds them cached. stops at the
   swap. */
static void warmPredictedCells(AmigaScrollWindow* window)
{
   DeceptusI16 x, y;
   DeceptusU8 picture;
   if (((camera_step_x == 0) && (camera_step_y == 0)) || !isPredictableStep(camera_step_x) || !isPredictableStep(camera_step_y))
   {
      return;
   }
   x = camera_x;
   y = camera_y;
   for (picture = 0; picture < PREDICTED_PICTURES; ++picture)
   {
      x = (DeceptusI16)(x + camera_step_x);
      y = (DeceptusI16)(y + camera_step_y);
      if (!amigaScrollSurfaceVisit(&surface, window, x, y, warmTile, 0))
      {
         return;
      }
   }
}

/* while the previous page still waits to be shown: the cells the coming scroll paint needs, then the
   predicted ones. out of line: inlined into the draw it took about a kilobyte more of the memory the
   room data needs. */
static __attribute__((noinline)) void warmScrollCells(void)
{
   AmigaScrollWindow window;
   window = windows[nextPage(draw_buffer)];
   /* on success the window is the coming one, from which the next pictures' cells follow. */
   if (amigaScrollSurfaceVisit(&surface, &window, camera_x, camera_y, warmTile, 0))
   {
      warmPredictedCells(&window);
   }
}
#endif

/* foreground marks: 1 redraws foreground animations only (painted tiles already hold the static
   composite), 2 also restores the static foreground over a bob. */
static void markRectangle(const DeceptusRect* rectangle, DeceptusU8 foreground, DeceptusU8 value)
{
   DeceptusI16 x, y, left, top, right, bottom;
   DeceptusU16 index;
   AmigaScrollWindow resident;
   AmigaScrollWindow* window;
   resident.column = tileFloor(camera_x) - 1;
   resident.row = tileFloor(camera_y);
   window = &resident;
   left = tileFloor(rectangle->x);
   top = tileFloor(rectangle->y);
   right = tileFloor(rectangle->x + rectangle->width - 1);
   bottom = tileFloor(rectangle->y + rectangle->height - 1);
   if (left < window->column)
   {
      left = window->column;
   }
   if (top < window->row)
   {
      top = window->row;
   }
   if (right >= window->column + SURFACE_COLUMNS)
   {
      right = window->column + SURFACE_COLUMNS - 1;
   }
   if (bottom >= window->row + TILE_ROWS)
   {
      bottom = window->row + TILE_ROWS - 1;
   }
   for (y = top; y <= bottom; ++y)
   {
      for (x = left; x <= right; ++x)
      {
         index = (DeceptusU16)((y - window->row) * SURFACE_COLUMNS + x - window->column);
         if (foreground)
         {
            markForeground(index, value);
         }
         else
         {
            markDirty(index);
         }
      }
   }
}

static void markStrip(DeceptusI16 x, DeceptusI16 y, DeceptusI16 right, DeceptusI16 bottom)
{
   DeceptusRect strip;
   if (x < right && y < bottom)
   {
      strip.x = x;
      strip.y = y;
      strip.width = right - x;
      strip.height = bottom - y;
      markRectangle(&strip, 0, 1);
   }
}

/* repaint only the pixels an opaque box covered before and no longer covers (before minus after);
   a box that stayed put needs no tiles, even over partly covered cells. */
static void markUncovered(const DeceptusRect* before, const DeceptusRect* after)
{
   DeceptusI16 right, bottom, after_right, after_bottom, top, low;
   right = before->x + before->width;
   bottom = before->y + before->height;
   after_right = after->x + after->width;
   after_bottom = after->y + after->height;
   markStrip(before->x, before->y, right, after->y < bottom ? after->y : bottom);
   markStrip(before->x, after_bottom > before->y ? after_bottom : before->y, right, bottom);
   top = before->y > after->y ? before->y : after->y;
   low = bottom < after_bottom ? bottom : after_bottom;
   markStrip(before->x, top, after->x < right ? after->x : right, low);
   markStrip(after_right > before->x ? after_right : before->x, top, right, low);
}

/* value / divisor with the remainder, from two 32/16 divu steps instead of the library's bit loop. */
static DeceptusU32 divideLong(DeceptusU32 value, DeceptusU16 divisor, DeceptusU16* remainder)
{
#if defined(__mc68000__)
   DeceptusU32 high, low;
   high = value >> 16;
   __asm__("divu.w %1,%0" : "+d"(high) : "d"(divisor) : "cc");
   low = (high & 0xffff0000UL) | (value & 0xffffUL);
   __asm__("divu.w %1,%0" : "+d"(low) : "d"(divisor) : "cc");
   *remainder = (DeceptusU16)(low >> 16);
   return (high << 16) | (low & 0xffffUL);
#else
   *remainder = (DeceptusU16)(value % divisor);
   return value / divisor;
#endif
}

static void updateClips(const DeceptusAdventure* game)
{
   DeceptusU16 index, frame, duration, flags;
   DeceptusU32 phase;
   const DeceptusU8* bytes;
   AmigaTileClip* state;
   flags = deceptusAdventurePresentationFlags(game);
   cover_left[0] = cover_left[1] = cover_right[0] = cover_right[1] = 0;
   for (index = 0; index < graphics->clip_count; ++index)
   {
      DeceptusU8 plane;
      state = &clips[index];
      plane = state->clip.plane ? 1 : 0;
      if (cover_left[plane] == cover_right[plane])
      {
         cover_left[plane] = state->column;
         cover_top[plane] = state->row;
         cover_right[plane] = (DeceptusI16)(state->column + (DeceptusI16)state->columns);
         cover_bottom[plane] = (DeceptusI16)(state->row + (DeceptusI16)state->rows);
      }
      else
      {
         cover_left[plane] = state->column < cover_left[plane] ? state->column : cover_left[plane];
         cover_top[plane] = state->row < cover_top[plane] ? state->row : cover_top[plane];
         cover_right[plane] = (DeceptusI16)(state->column + (DeceptusI16)state->columns) > cover_right[plane]
                                 ? (DeceptusI16)(state->column + (DeceptusI16)state->columns)
                                 : cover_right[plane];
         cover_bottom[plane] = (DeceptusI16)(state->row + (DeceptusI16)state->rows) > cover_bottom[plane]
                                  ? (DeceptusI16)(state->row + (DeceptusI16)state->rows)
                                  : cover_bottom[plane];
      }
      state->enabled = (flags & state->clip.required_flags) == state->clip.required_flags && !(flags & state->clip.forbidden_flags);
      if (!state->clip.durations)
      {
         (void)divideLong(divideLong(game->campaign.engine.ticks, state->clip.frame_ticks, &duration), state->clip.frames, &frame);
         state->frame = frame;
         continue;
      }
      bytes = graphics->world + state->clip.durations;
      if (state->total <= 65535UL)
      {
         (void)divideLong(game->campaign.engine.ticks, (DeceptusU16)state->total, &duration);
         phase = duration;
      }
      else
      {
         phase = game->campaign.engine.ticks % state->total;
      }
      /* the phase grows by a few ticks per picture: walk on from the last frame, or from the first
         after the cycle wrapped. */
      if (phase < state->cursor_start)
      {
         state->cursor_frame = 0;
         state->cursor_start = 0;
      }
      for (;;)
      {
         duration = readWord(bytes + state->cursor_frame * 2);
         if (phase < state->cursor_start + duration)
         {
            break;
         }
         state->cursor_start += duration;
         ++state->cursor_frame;
      }
      state->frame = state->cursor_frame;
   }
}

/* animated cells repainted per draw at most (the first clip in the rotation always advances): a
   long animation cycle misses every cache, and unbounded it made frames spike past 1000 lines.
   The A500 repaints fewer, so its background animations advance more slowly in busy rooms. */
#ifdef AMIGA_A500
#define ANIMATION_CELL_BUDGET 12
/* animations covering more cells stay on one frame; ones with at least this many frames show every fourth. */
#define A500_STILL_CELLS 64
#define A500_THINNED_FRAMES 16
#else
/* per display frame, so 50 pictures a second paint as many cells a second as 25. */
#define ANIMATION_CELL_BUDGET (16 * AMIGA_FRAMES_PER_PICTURE)
#endif
static DeceptusU16 animation_cells[TILE_CELLS];
static DeceptusU8 animation_rotation;

static void markAnimatedCells(void)
{
   DeceptusU16 index, turn, count, used, cell, row_cell, stride;
   DeceptusI16 x, y, left, top, right, bottom;
   const DeceptusU8 *before, *after, *before_row, *after_row;
   AmigaTileClip* clip;
   AmigaScrollWindow* window;
   window = &windows[draw_buffer];
   used = 0;
   if (graphics->clip_count)
   {
      animation_rotation = (DeceptusU8)((animation_rotation + 1) % graphics->clip_count);
   }
   for (turn = 0; turn < graphics->clip_count; ++turn)
   {
      /* the rotation and the turn are both below the clip count. */
      index = (DeceptusU16)(animation_rotation + turn);
      if (index >= graphics->clip_count)
      {
         index = (DeceptusU16)(index - graphics->clip_count);
      }
      clip = &clips[index];
#ifdef AMIGA_A500
      /* the A500 shows less: large animations hold their frame, long ones (the shrine's light ring)
         show every fourth frame. */
      if (previous_enabled[draw_buffer][index] && clip->enabled && clip->columns * clip->rows > A500_STILL_CELLS)
      {
         clip->frame = previous_frames[draw_buffer][index];
      }
      else if (clip->clip.frames >= A500_THINNED_FRAMES)
      {
         clip->frame = (DeceptusU16)(clip->frame & ~3u);
      }
#endif
      if (previous_enabled[draw_buffer][index] == clip->enabled && previous_frames[draw_buffer][index] == clip->frame)
      {
         continue;
      }
      /* only cells the clip covers can change; scanning the whole window per clip cost ~10% of a frame. */
      left = clip->column > window->column ? clip->column : window->column;
      top = clip->row > window->row ? clip->row : window->row;
      right = clip->column + (DeceptusI16)clip->columns < window->column + SURFACE_COLUMNS ? clip->column + (DeceptusI16)clip->columns
                                                                                           : window->column + SURFACE_COLUMNS;
      bottom =
         clip->row + (DeceptusI16)clip->rows < window->row + TILE_ROWS ? clip->row + (DeceptusI16)clip->rows : window->row + TILE_ROWS;
      count = 0;
      /* records of one clip row are consecutive, and its rows follow each other: both frames are
         stepped through by pointer. */
      before_row = previous_enabled[draw_buffer][index] && left < right && top < bottom
                      ? clipCell(clip, left, top, previous_frames[draw_buffer][index])
                      : 0;
      after_row = clip->enabled && left < right && top < bottom ? clipCell(clip, left, top, clip->frame) : 0;
      stride = (DeceptusU16)(clip->columns * CLIP_CELL_BYTES);
      row_cell = (DeceptusU16)((top - window->row) * SURFACE_COLUMNS + left - window->column);
      for (y = top; y < bottom; ++y, row_cell += SURFACE_COLUMNS)
      {
         before = before_row;
         after = after_row;
         cell = row_cell;
         if (before && after)
         {
            for (x = left; x < right; ++x, ++cell, before += CLIP_CELL_BYTES, after += CLIP_CELL_BYTES)
            {
               if (!sameClipCell(before, after))
               {
                  animation_cells[count++] = cell;
               }
            }
            before_row += stride;
            after_row += stride;
         }
         else if (before || after)
         {
            /* the clip shows or hides here: every cell changes. */
            for (x = left; x < right; ++x)
            {
               animation_cells[count++] = cell++;
            }
            before_row = before ? before_row + stride : 0;
            after_row = after ? after_row + stride : 0;
         }
      }
      if (turn && used + count > ANIMATION_CELL_BUDGET)
      {
         /* this page keeps showing the clip's previous frame; a later draw advances it. */
         clip->frame = previous_frames[draw_buffer][index];
         clip->enabled = previous_enabled[draw_buffer][index];
         continue;
      }
      used += count;
      /* in scan order: neighbours in a clip row follow each other in the dirty list and paint as one run. */
      for (cell = 0; cell < count; ++cell)
      {
         markDirty(animation_cells[cell]);
      }
      previous_frames[draw_buffer][index] = clip->frame;
      previous_enabled[draw_buffer][index] = clip->enabled;
   }
}

/* the room's widest reach of any sprite frame from its anchor: an anchor outside the screen by more
   than this cannot show any frame, so a request skips the metadata read for it. */
static DeceptusI16 reach_left, reach_right, reach_top, reach_bottom;

/* the assembler reads these structures by offset. */
typedef char BobRequestLayout[(offsetof(AmigaBobRequests, next) == BOB_REQUEST_NEXT && offsetof(AmigaBobRequests, end) == BOB_REQUEST_END &&
                               offsetof(AmigaBobRequests, full) == BOB_REQUEST_FULL && offsetof(AmigaBobRequests, x_min) == BOB_REQUEST_X_MIN &&
                               offsetof(AmigaBobRequests, x_max) == BOB_REQUEST_X_MAX && offsetof(AmigaBobRequests, y_min) == BOB_REQUEST_Y_MIN &&
                               offsetof(AmigaBobRequests, y_max) == BOB_REQUEST_Y_MAX &&
                               offsetof(AmigaBobRequests, camera_x) == BOB_REQUEST_CAMERA_X &&
                               offsetof(AmigaBobRequests, camera_y) == BOB_REQUEST_CAMERA_Y &&
                               offsetof(AmigaBobRequests, indices) == BOB_REQUEST_INDICES &&
                               offsetof(AmigaBobRequests, records) == BOB_REQUEST_RECORDS &&
                               offsetof(AmigaBobRequests, hardware) == BOB_REQUEST_HARDWARE &&
                               offsetof(AmigaBobRequests, front) == BOB_REQUEST_FRONT &&
                               offsetof(AmigaBobRequests, hardware_used) == BOB_REQUEST_HARDWARE_USED &&
                               offsetof(AmigaBobRequests, families) == BOB_REQUEST_FAMILIES &&
                               AMIGA_GRAPHICS_RECORD_BYTES == BOB_REQUEST_RECORD_BYTES)
                                 ? 1
                                 : -1];
typedef char BobLayout[(offsetof(AmigaNativeBob, graphic.trim_x) == BOB_TRIM_X && offsetof(AmigaNativeBob, graphic.flip_trim_x) == BOB_FLIP_TRIM_X &&
                        offsetof(AmigaNativeBob, graphic.trim_y) == BOB_TRIM_Y && offsetof(AmigaNativeBob, graphic.width) == BOB_WIDTH &&
                        offsetof(AmigaNativeBob, graphic.height) == BOB_HEIGHT && offsetof(AmigaNativeBob, graphic.flip) == BOB_FLIP &&
                        offsetof(AmigaNativeBob, graphic.hardware) == BOB_HARDWARE &&
                        offsetof(AmigaNativeBob, graphic.empty) == BOB_EMPTY && offsetof(AmigaNativeBob, x) == BOB_X &&
                        offsetof(AmigaNativeBob, y) == BOB_Y && offsetof(AmigaNativeBob, resource) == BOB_RESOURCE &&
                        offsetof(AmigaNativeBob, kept) == BOB_KEPT && sizeof(AmigaNativeBob) == BOB_BYTES)
                          ? 1
                          : -1];
typedef char AppearanceLayout[(offsetof(DeceptusSpriteAppearance, x) == APPEARANCE_X && offsetof(DeceptusSpriteAppearance, y) == APPEARANCE_Y &&
                               offsetof(DeceptusSpriteAppearance, frame) == APPEARANCE_FRAME &&
                               offsetof(DeceptusSpriteAppearance, family) == APPEARANCE_FAMILY &&
                               offsetof(DeceptusSpriteAppearance, flip_x) == APPEARANCE_FLIP && DECEPTUS_SPRITE_FAMILY_COUNT == BOB_REQUEST_FAMILY_COUNT &&
                               DECEPTUS_SPRITE_HEADTORCH == BOB_REQUEST_HEADTORCH && SPRITE_ITEM_ICON == BOB_REQUEST_ITEM_ICON &&
                               AMIGA_GRAPHICS_RESOURCES == BOB_REQUEST_RESOURCES)
                                 ? 1
                                 : -1];

static DeceptusU8 requestBob(void* context, const DeceptusSpriteAppearance* appearance);
static DeceptusU8 requestBobFrame(const DeceptusSpriteAppearance* appearance);
/* the per-sprite requests' table (bobrequest.h): the anchor bounds, frame records and families per
   room; the camera, the next bob slot and the player's sprite object per picture. */
static AmigaBobRequests bob_requests = {bobs, &bobs[BOB_CAPACITY], requestBob, 0, 320, 0, 224, 0, 0, 0, 0, &hardware_bob, bobs, 0, {0}};

static ROOM_CODE void measureReach(void)
{
   AmigaGraphicsSprite sprite;
   DeceptusU16 resource;
   DeceptusI16 left, right;
   reach_left = reach_top = 32767;
   reach_right = reach_bottom = -32767;
   for (resource = 0; resource < AMIGA_GRAPHICS_RESOURCES; ++resource)
   {
      if (!amigaGraphicsSpriteInfo(graphics, resource, 0, &sprite))
      {
         continue;
      }
      left = sprite.trim_x < sprite.flip_trim_x ? sprite.trim_x : sprite.flip_trim_x;
      right = (DeceptusI16)((sprite.trim_x > sprite.flip_trim_x ? sprite.trim_x : sprite.flip_trim_x) + (DeceptusI16)sprite.width);
      reach_left = left < reach_left ? left : reach_left;
      reach_right = right > reach_right ? right : reach_right;
      reach_top = sprite.trim_y < reach_top ? sprite.trim_y : reach_top;
      reach_bottom = (DeceptusI16)(sprite.trim_y + (DeceptusI16)sprite.height) > reach_bottom
                        ? (DeceptusI16)(sprite.trim_y + (DeceptusI16)sprite.height)
                        : reach_bottom;
   }
   /* x + reach_left >= 320 when x >= 320 - reach_left, x + reach_right <= 0 when x <= -reach_right. */
   bob_requests.x_max = (DeceptusI16)(320 - reach_left);
   bob_requests.x_min = (DeceptusI16)-reach_right;
   bob_requests.y_max = (DeceptusI16)(224 - reach_top);
   bob_requests.y_min = (DeceptusI16)-reach_bottom;
   bob_requests.indices = graphics->resources;
   bob_requests.records = amigaGraphicsFrameRecords(graphics);
   memcpy(bob_requests.families, amiga_sprite_families, sizeof(bob_requests.families));
}

/* the full request, for what amigaRequestBob leaves to it: the table holds the bob count (its next
   slot) and the player's sprite object state while the object list is built. */
static DeceptusU8 requestBob(void* context, const DeceptusSpriteAppearance* appearance)
{
   AmigaBobRequests* requests;
   DeceptusU8 result;
   requests = (AmigaBobRequests*)context;
   bob_count = (DeceptusU16)(requests->next - bobs);
   hardware_used = requests->hardware_used;
   front_bob_count = (DeceptusU16)(requests->front - bobs);
   result = requestBobFrame(appearance);
   requests->next = &bobs[bob_count];
   requests->hardware_used = hardware_used;
   requests->front = &bobs[front_bob_count];
   return result;
}

static DeceptusU8 requestBobFrame(const DeceptusSpriteAppearance* appearance)
{
   AmigaNativeBob *bob, *target;
   AmigaGraphicsSprite graphic;
   const AmigaGraphicsSprite* frame;
   DeceptusU16 resource;
   if (appearance->family >= DECEPTUS_SPRITE_FAMILY_COUNT)
   {
      return 0;
   }
   resource = amiga_sprite_families[appearance->family] + appearance->frame;
   if (resource >= AMIGA_GRAPHICS_RESOURCES || bob_count == BOB_CAPACITY)
   {
      return 0;
   }
   /* every frame of an anchor this far out is culled below (or by prepareSprites for the player);
      the worn item keeps the full path, it can widen the player's composed sprite. */
   if (appearance->family != DECEPTUS_SPRITE_HEADTORCH && (appearance->x + reach_left >= 320 || appearance->x + reach_right <= 0 ||
                                                           appearance->y + reach_top >= 224 || appearance->y + reach_bottom <= 0))
   {
      return 1;
   }
   bob = &bobs[bob_count];
   bob->kept = 0;
   /* the player's object holds his last frame record, and each slot most often held the same frame
      last picture: their records still serve (a room start forgets them all). the player's frames
      stay out of the slots, so the bob after him keeps the record of its own. */
   target = appearance->family == DECEPTUS_SPRITE_HEADTORCH ? &hardware_overlay : &hardware_bob;
   if ((target->resource == resource) && (target->graphic.flip == appearance->flip_x))
   {
      frame = &target->graphic;
   }
   else if ((bob->resource == resource) && (bob->graphic.flip == appearance->flip_x))
   {
      frame = &bob->graphic;
   }
   else
   {
      if (!amigaGraphicsAcceptedSpriteInfo(graphics, resource, appearance->flip_x, &graphic))
      {
         return 0;
      }
      if (!graphic.hardware)
      {
         bob->graphic = graphic;
         bob->resource = resource;
      }
      frame = graphic.hardware ? &graphic : &bob->graphic;
   }
   if (frame->hardware)
   {
      /* the player is one hardware sprite object in screen coordinates (no save, blit or re-mask);
         a worn item (the headtorch) is an overlay drawn into the player's sprite, in front of him. */
      if ((target == &hardware_overlay) ? overlay_used : hardware_used)
      {
         target = 0;
      }
      if (target)
      {
         if (frame != &target->graphic)
         {
            target->graphic = *frame;
            target->resource = resource;
         }
         target->x = appearance->x + (appearance->flip_x ? frame->flip_trim_x : frame->trim_x);
         target->y = appearance->y + frame->trim_y;
         if (target == &hardware_overlay)
         {
            overlay_used = 1;
         }
         else
         {
            hardware_used = 1;
            front_bob_count = bob_count;
         }
      }
      /* hardware frames are stored in sprite channel order, which the blitter cannot draw as a bob:
         a second object of these families stays hidden. */
      return 1;
   }
   /* an empty frame (an arrow trap's muzzle between shots) would save, blit and restore nothing. */
   if (bob->graphic.empty)
   {
      return 1;
   }
   bob->x = appearance->x + (appearance->flip_x ? bob->graphic.flip_trim_x : bob->graphic.trim_x);
   bob->y = appearance->y + bob->graphic.trim_y;
   if (bob->x >= 320 || bob->y >= 224 || bob->x + bob->graphic.width <= 0 || bob->y + bob->graphic.height <= 0)
   {
      return 1;
   }
   bob->x += camera_x;
   bob->y += camera_y;
   if (appearance->family == SPRITE_ITEM_ICON)
   {
      item_bob = *bob;
      item_bob_used = 1;
      return 1;
   }
   ++bob_count;
   AMIGA_PERF(++amiga_debug[28];)
   return 1;
}

static DeceptusU8 shiftedByte(const DeceptusU8* row, DeceptusI16 column, DeceptusU8 shift)
{
   DeceptusU16 value;
   value = column < 0 ? 0 : (DeceptusU16)row[column] << 8;
   value |= row[column + 1];
   return (DeceptusU8)((DeceptusU16)(value << shift) >> 8);
}

static LOADING_CODE void clippedBob(const AmigaNativeBob* bob, const DeceptusU16* sprite, const DeceptusRect* bounds)
{
   const DeceptusU8 *pixels, *mask, *source;
   DeceptusU8* destination;
   DeceptusI16 x, y, plane, first, last, source_first, source_x, bit_x;
   DeceptusU32 row, plane_bytes;
   DeceptusU8 alpha, shift;
   /* the bob's background save may still be reading these words. */
   waitBlitter();
   pixels = (const DeceptusU8*)sprite;
   plane_bytes = (DeceptusU32)(bob->graphic.row_bytes - 2) * bob->graphic.height * PLANES;
   mask = pixels + plane_bytes;
   first = bounds->x / 8;
   last = (bounds->x + bounds->width - 1) / 8;
   bit_x = first * 8 - bob->x;
   shift = (DeceptusU8)(bit_x < 0 ? bit_x + 8 : bit_x & 7);
   source_first = bit_x < 0 ? -1 : bit_x / 8;
   for (y = bounds->y; y < bounds->y + bounds->height; ++y)
   {
      for (plane = 0; plane < PLANES; ++plane)
      {
         row = ((DeceptusU32)(y - bob->y) * PLANES + plane) * (DeceptusU16)(bob->graphic.row_bytes - 2);
         source = pixels + row;
         source_x = source_first;
         for (x = first; x <= last; ++x, ++source_x)
         {
            alpha = shiftedByte(mask + row, source_x, shift);
            if (x == first)
            {
               alpha &= (DeceptusU8)(255U >> (bounds->x & 7));
            }
            if (x == last)
            {
               alpha &= (DeceptusU8)(255U << (7 - ((bounds->x + bounds->width - 1) & 7)));
            }
            if (!alpha)
            {
               continue;
            }
            destination = (DeceptusU8*)pages[draw_buffer] + amigaScrollSurfaceOffset(&surface, x / 2, y, (DeceptusU8)plane) * 2 + (x & 1);
            *destination = (*destination & (DeceptusU8)~alpha) | (shiftedByte(source, source_x, shift) & alpha);
         }
      }
   }
   repairGuard(0, 0);
}

/* a bob cut at one side of the window, by the blitter: each destination word takes the shifted source
   word under it and the carry from its neighbour. cut on the right, an ascending blit simply stops
   early. cut on the left, a descending blit shifts left by 16 - shift and takes its carry from the
   right, so the first visible word needs no source left of the cut; it runs to the frame's last word
   (written unchanged, as the uncut blit does). a blit carries the bits shifted out of a row's last
   word into the next row, which the uncut blit avoids by ending each row on the masked last word: a
   cut blit cannot, so each row is a blit of its own. a bob cut at both sides stays on the cpu. */
static EDGE_CODE void clippedBobBlit(const AmigaNativeBob* bob, const DeceptusU16* pixels, const DeceptusU16* mask, const DeceptusRect* bounds)
{
   DeceptusU16 offset, stride, words, rows, count, shift, end, row, pixel_words, edge;
   DeceptusU16* destination;
   DeceptusI16 bob_word, first, final;
   DeceptusU8 descending;
   stride = (DeceptusU16)(bob->graphic.row_bytes / 2 - 1);
   bob_word = tileFloor(bob->x);
   first = tileFloor(bounds->x);
   final = tileFloor(bounds->x + bounds->width - 1);
   shift = (DeceptusU16)(bob->x & 15);
   if ((bounds->x != bob->x) && (bounds->x + bounds->width != bob->x + (DeceptusI16)bob->graphic.width))
   {
      clippedBob(bob, pixels - arithMulU16((DeceptusU16)((bounds->y - bob->y) * PLANES), stride), bounds);
      return;
   }
   /* the frame's last word with pixels, and those pixels: the cpu path draws no padding right of the
      frame's width, which the frame's last words may hold. */
   pixel_words = (DeceptusU16)((bob->graphic.width + 15) / 16);
   edge = (DeceptusU16)(65535U << (15 - ((bob->graphic.width - 1) & 15)));
   descending = 0;
   if (bounds->x == bob->x)
   {
      /* cut on the right: the frame's first words up to the window's last; a word past the frame's
         row (the next row's first) gives only the shifted-in carry. */
      words = (DeceptusU16)(final - bob_word + 1);
      edge = words > pixel_words ? 0 : 65535U;
   }
   else if (!shift)
   {
      /* cut on the left without a shift: the words from the cut on, unshifted. */
      pixels += first - bob_word;
      mask += first - bob_word;
      words = (DeceptusU16)(pixel_words - (first - bob_word));
   }
   else
   {
      /* the destination word after the frame's last pixel word takes that word's last pixels. */
      pixels += first - bob_word - 1;
      mask += first - bob_word - 1;
      words = (DeceptusU16)(pixel_words - (first - bob_word - 1));
      shift = 16 - shift;
      descending = 1;
   }
   /* descending blits start at a row's last word. */
   end = descending ? (DeceptusU16)(words - 1) : 0;
   pixels += end;
   mask += end;
   offset = amigaScrollSurfaceOffset(&surface, first, bounds->y, 0);
   rows = (DeceptusU16)(bounds->height * PLANES);
   waitBlitter();
   blit_setup = 0;
   hardware->bltcon0 = (DeceptusU16)((shift << 12) | SRCA | SRCB | SRCC | DEST | 0xca);
   hardware->bltcon1 = (DeceptusU16)((shift << 12) | (descending ? BLITREVERSE : 0));
   /* a descending blit reads the frame's last pixel word first, an ascending one last. */
   hardware->bltafwm = descending ? edge : 65535U;
   hardware->bltalwm = descending ? 65535U : edge;
   while (rows)
   {
      count = amigaScrollSurfaceRows(&surface, offset, rows);
      destination = pages[draw_buffer] + offset + end;
      for (row = count; row; --row)
      {
         waitBlitter();
         hardware->bltapt = (APTR)mask;
         hardware->bltbpt = (APTR)pixels;
         hardware->bltcpt = destination;
         hardware->bltdpt = destination;
         hardware->bltsize = (1 << 6) | words;
         pixels += stride;
         mask += stride;
         destination += SURFACE_COLUMNS;
      }
      repairGuardAfter(offset, offset + (count - 1) * SURFACE_COLUMNS, words);
      offset = ringAdvance(offset, count);
      rows -= count;
   }
   repairGuard(0, 0);
}

/* a frame unpacks in place: its colour rows already lie as the blits read them. its mask rows follow,
   once per line, and the blitter repeats each once per plane: first each row into its first copy, from
   the last row to the first (a descending blit), so a copy never lands on a row still to be read; then
   the other copies from the first ones. the blits are left running: drawing and the next decode wait
   for the blitter. frames too large for one blit are decoded on the cpu. */
static void spreadBobMask(const AmigaGraphicsSprite* graphic, DeceptusU16* pixels)
{
   DeceptusU16 words, copy;
   DeceptusU16* mask;
   words = (DeceptusU16)(graphic->row_bytes / 2 - 1);
   mask = pixels + arithMulU16(graphic->height * PLANES, words);
   waitBlitter();
   blit_setup = 0;
   hardware->bltcon0 = SRCA | DEST | A_TO_D;
   hardware->bltcon1 = BLITREVERSE;
   hardware->bltafwm = hardware->bltalwm = 65535U;
   hardware->bltamod = 0;
   hardware->bltdmod = (DeceptusU16)((PLANES - 1) * words * 2);
   hardware->bltapt = (APTR)(mask + arithMulU16(graphic->height, words) - 1);
   hardware->bltdpt = mask + arithMulU16((graphic->height - 1) * PLANES + 1, words) - 1;
   hardware->bltsize = (DeceptusU16)((graphic->height << 6) | words);
   for (copy = 1; copy < PLANES; ++copy)
   {
      waitBlitter();
      hardware->bltcon1 = 0;
      hardware->bltamod = (DeceptusU16)((PLANES - 1) * words * 2);
      hardware->bltapt = (APTR)mask;
      hardware->bltdpt = mask + copy * words;
      hardware->bltsize = (DeceptusU16)((graphic->height << 6) | words);
   }
}

/* unpacks a frame into its arena slot in the layout the bob blits read (see graphics.h). */
static DeceptusU8 decodeBobFrame(const AmigaGraphicsSprite* graphic, DeceptusU16* pixels, DeceptusU32 size)
{
   if ((graphic->height * PLANES > BLIT_MAX_ROWS) || (graphic->row_bytes / 2 > BLIT_MAX_WORDS))
   {
      return amigaGraphicsSpriteDecode(graphics, graphic, (DeceptusU8*)pixels, size);
   }
   if ((graphic->row_bytes & 1) ||
       !amigaGraphicsSpriteCompact(graphics, graphic, (DeceptusU8*)pixels, (DeceptusU32)(graphic->row_bytes - 2) * graphic->height * (PLANES + 1)))
   {
      return 0;
   }
   spreadBobMask(graphic, pixels);
   return 1;
}

/* folding the offset's low bits with higher ones spreads a room's frames over the hints. */
static DeceptusU8* spriteHint(const AmigaGraphicsSprite* graphic)
{
   return &sprite_hints[((DeceptusU16)(graphic->offset >> 1) ^ (DeceptusU16)(graphic->offset >> 7) ^ graphic->flip) & (SPRITE_HINTS - 1)];
}

/* the frame's decoded pixels when the arena holds them, else 0. */
static const DeceptusU16* residentBobPixels(const AmigaGraphicsSprite* graphic)
{
   DeceptusU16 index;
   DeceptusU8* hint;
   hint = spriteHint(graphic);
   index = *hint;
   if ((index < sprite_entry_count) && (sprite_entries[index].offset == graphic->offset) && (sprite_entries[index].flip == graphic->flip))
   {
      return sprite_entries[index].pixels;
   }
   for (index = 0; index < sprite_entry_count; ++index)
   {
      if (sprite_entries[index].offset == graphic->offset && sprite_entries[index].flip == graphic->flip)
      {
         *hint = (DeceptusU8)index;
         return sprite_entries[index].pixels;
      }
   }
   return 0;
}

static const DeceptusU16* bobPixels(const AmigaGraphicsSprite* graphic)
{
   DeceptusU16 index;
   DeceptusU32 size;
   DeceptusU16* pixels;
   const DeceptusU16* resident;
   resident = residentBobPixels(graphic);
   if (resident)
   {
      return resident;
   }
   size = amigaGraphicsSpriteFrameBytes(graphic);
   if (size > NATIVE_SPRITE_BYTES)
   {
      return 0;
   }
   /* the arena is a ring: new frames go after the newest one and evict only the oldest frames they
      overlap, so a room whose frames exceed the arena keeps its recent ones instead of all being
      flushed together. */
   if (sprite_arena_used + size > sprite_arena_bytes)
   {
      sprite_arena_used = 0;
   }
   /* earlier blits may still read a frame about to be overwritten. */
   waitBlitter();
   for (index = 0; index < sprite_entry_count;)
   {
      if (sprite_entries[index].start < sprite_arena_used + size &&
          sprite_arena_used < sprite_entries[index].start + sprite_entries[index].size)
      {
         sprite_entries[index] = sprite_entries[--sprite_entry_count];
      }
      else
      {
         ++index;
      }
   }
   if (sprite_entry_count == SPRITE_ENTRIES)
   {
      /* every entry is small; drop one so the table never overflows. */
      sprite_entries[0] = sprite_entries[--sprite_entry_count];
   }
   pixels = (DeceptusU16*)((DeceptusU8*)sprite_pixels + sprite_arena_used);
   AMIGA_PERF(++amiga_debug[27];)
   if (!decodeBobFrame(graphic, pixels, size))
   {
      return 0;
   }
   AMIGA_PERF(amiga_debug[24] += size;)
   sprite_entries[sprite_entry_count].offset = graphic->offset;
   sprite_entries[sprite_entry_count].flip = graphic->flip;
   sprite_entries[sprite_entry_count].pixels = pixels;
   sprite_entries[sprite_entry_count].start = sprite_arena_used;
   sprite_entries[sprite_entry_count].size = size;
   *spriteHint(graphic) = (DeceptusU8)sprite_entry_count;
   ++sprite_entry_count;
   sprite_arena_used += size;
   return pixels;
}

static void drawBob(const AmigaNativeBob* bob)
{
   DeceptusRect bounds;
   AmigaSavedBob* saved;
   DeceptusI16 right, bottom, first;
   DeceptusU16 rows, words;
   DeceptusU32 needed, plane_words, skip;
   const DeceptusU16* sprite;
   DeceptusU8 whole;
   bounds.x = bob->x;
   bounds.y = bob->y;
   right = bob->x + bob->graphic.width;
   bottom = bob->y + bob->graphic.height;
   if (bounds.x < windows[draw_buffer].column * 16)
   {
      bounds.x = windows[draw_buffer].column * 16;
   }
   if (bounds.y < windows[draw_buffer].row * 16)
   {
      bounds.y = windows[draw_buffer].row * 16;
   }
   if (right > (windows[draw_buffer].column + SURFACE_COLUMNS) * 16)
   {
      right = (windows[draw_buffer].column + SURFACE_COLUMNS) * 16;
   }
   if (bottom > (windows[draw_buffer].row + TILE_ROWS) * 16)
   {
      bottom = (windows[draw_buffer].row + TILE_ROWS) * 16;
   }
   if (bounds.x >= right || bounds.y >= bottom)
   {
      return;
   }
   bounds.width = right - bounds.x;
   bounds.height = bottom - bounds.y;
   first = tileFloor(bounds.x);
   words = tileFloor(right - 1) - first + 1;
   rows = bounds.height * PLANES;
   needed = (DeceptusU32)words * rows;
   if (needed > (DeceptusU32)(saved_capacity - saved_used[draw_buffer]) || saved_counts[draw_buffer] == BOB_CAPACITY)
   {
      error = 1;
      amiga_debug[30] = 4; /* failure site */
      return;
   }
   /* found or decoded first: the save blit then runs while the cpu sets up the draw. */
   sprite = bobPixels(&bob->graphic);
   if (!sprite)
   {
      error = 1;
      amiga_debug[30] = 5; /* failure site */
      return;
   }
   saved = &saved_bobs[draw_buffer][saved_counts[draw_buffer]++];
   saved->bounds = bounds;
   saved->offset = amigaScrollSurfaceOffset(&surface, first, bounds.y, 0);
   saved->width = words;
   saved->rows = rows;
   saved->pixels = saved_used[draw_buffer];
   saved->resource = bob->resource;
   whole = (bounds.x == bob->x) && (bounds.y == bob->y) && (bounds.width == (DeceptusI16)bob->graphic.width) &&
           (bounds.height == (DeceptusI16)bob->graphic.height);
   saved->flags = (DeceptusU8)((bob->graphic.flip ? SAVED_FLIP : 0) | (whole ? SAVED_WHOLE : 0));
   copyRows(saved->offset, saved_pixels[draw_buffer] + saved->pixels, words, rows, 0);
   saved_used[draw_buffer] += (DeceptusU16)needed;
   /* vertical clips skip whole interleaved lines of pixels and mask. */
   plane_words = arithMulU16((DeceptusU16)(bob->graphic.row_bytes / 2 - 1), (DeceptusU16)(bob->graphic.height * PLANES));
   skip = arithMulU16((DeceptusU16)((bounds.y - bob->y) * PLANES), (DeceptusU16)(bob->graphic.row_bytes / 2 - 1));
   if (bounds.x != bob->x || bounds.width != bob->graphic.width)
   {
      clippedBobBlit(bob, sprite + skip, sprite + plane_words + skip, &bounds);
   }
   else
   {
      blitPixels(
         saved->offset,
         sprite + skip,
         sprite + plane_words + skip,
         bob->graphic.row_bytes / 2,
         bounds.height * PLANES,
         (bob->x & 15) << 12,
         1
      );
   }
   markRectangle(&bounds, 1, 2);
}

/* hardware sprite frames arrive in channel words (per channel: two words per line) in Chip RAM, so a
   right-facing frame is shown from there; a left-facing one is mirrored once into a small ring
   cache. showing a frame is a copy of its visible lines plus position words. the player composed
   with a worn item is cached the same way, so the item is drawn into his lines only when that pair
   of frames first appears at that distance. the room's frames and the cache share SPRITE_FRAME_WORDS
   (tools/build_amiga_opening.py budgets the same). */
#define SPRITE_FRAME_WORDS (16UL * 1024)
#define MIN_SPRITE_CACHE_WORDS (4UL * 1024)
#define SPRITE_CACHE_ENTRIES 64
#define NO_OVERLAY 0xffffffffUL
typedef struct AmigaSpriteFrame
{
   DeceptusU32 offset, overlay_offset;
   DeceptusU16 start, words;
   /* where the item's frame lies from the player's, in pixels. */
   DeceptusI16 overlay_x, overlay_y;
   DeceptusU8 flip, overlay_flip;
} AmigaSpriteFrame;
static DeceptusU16* sprite_cache;
static AmigaSpriteFrame sprite_frames[SPRITE_CACHE_ENTRIES];
static DeceptusU16 sprite_frame_count, sprite_cache_used, sprite_cache_words;
/* the two entries found last, newest first (see spriteFrame). */
static DeceptusU16 recent_frames[2];

static void rememberFrame(DeceptusU16 index)
{
   if (recent_frames[0] != index)
   {
      recent_frames[1] = recent_frames[0];
      recent_frames[0] = index;
   }
}
static DeceptusU8 sprite_mirror[256];

static ROOM_CODE void spriteMirrorTable(void)
{
   DeceptusU16 value;
   DeceptusU8 bit, result;
   for (value = 0; value < 256; ++value)
   {
      result = 0;
      for (bit = 0; bit < 8; ++bit)
      {
         result = (DeceptusU8)((result << 1) | ((value >> bit) & 1));
      }
      sprite_mirror[value] = result;
   }
   sprite_frame_count = sprite_cache_used = 0;
}

/* the columns a cached frame's pixels start right of its sprite's left edge. a left-facing frame is
   mirrored with its row's padding, which then lies at the left; the sprite is placed further left
   by the padding instead of the pixels being shifted. */
static DeceptusI16 mirrorPadding(const AmigaGraphicsSprite* graphic)
{
   return graphic->flip ? (DeceptusI16)((graphic->row_bytes - 2) * 8 - graphic->width) : 0;
}

/* a left-facing frame's channel words from the right-facing ones: columns in reverse order, each
   word's 16 pixels reversed (the padding then lies at the left, see mirrorPadding). */
static void mirrorSpriteChannels(const DeceptusU16* frame, DeceptusU16* output, DeceptusU16 height, DeceptusU16 pairs)
{
   const DeceptusU16* source;
   DeceptusU32 high, low;
   DeceptusU16 channel, count;
   for (channel = 0; channel < pairs * 2; ++channel)
   {
      /* attached pairs keep their order: the even channel shows planes 0-1, the odd one planes 2-3. */
      source = frame + (DeceptusU32)((pairs - 1 - (channel >> 1)) * 2 + (channel & 1)) * height * 2;
      /* byte by byte, a reversed word is its reversed bytes swapped. the table indexes stay clear
         above their low byte. */
      high = low = 0;
      count = (DeceptusU16)(height * 2 - 1);
      __asm__ volatile("1:\n\t"
                       "move.b (%0)+,%2\n\t"
                       "move.b (%0)+,%3\n\t"
                       "move.b (%5,%3.w),(%1)+\n\t"
                       "move.b (%5,%2.w),(%1)+\n\t"
                       "dbra %4,1b"
                       : "+a"(source), "+a"(output), "+d"(high), "+d"(low), "+d"(count)
                       : "a"(sprite_mirror)
                       : "cc", "memory");
   }
}

static DeceptusU8 isSameSprite(const AmigaSpriteFrame* entry, const AmigaSpriteFrame* key)
{
   return (entry->offset == key->offset) && (entry->flip == key->flip) && (entry->overlay_offset == key->overlay_offset) &&
          (entry->overlay_flip == key->overlay_flip) && (entry->overlay_x == key->overlay_x) && (entry->overlay_y == key->overlay_y);
}

/* the cached channel words of key, or 0. the player and the worn item ask in turn, each mostly for
   the frame it showed last: their two entries are checked before the search. an entry moved by an
   eviction just fails the check. */
static DeceptusU16* findCachedSprite(const AmigaSpriteFrame* key)
{
   DeceptusU16 index;
   for (index = 0; index < 2; ++index)
   {
      if ((recent_frames[index] < sprite_frame_count) && isSameSprite(&sprite_frames[recent_frames[index]], key))
      {
         return sprite_cache + sprite_frames[recent_frames[index]].start;
      }
   }
   for (index = 0; index < sprite_frame_count; ++index)
   {
      if (isSameSprite(&sprite_frames[index], key))
      {
         rememberFrame(index);
         return sprite_cache + sprite_frames[index].start;
      }
   }
   return 0;
}

/* where the next words of the ring start; the entries they overwrite are evicted (oldest first, as
   the ring wraps), and one more when every entry is in use. this and the other cache-miss helpers
   are built for size: they run only when a frame is new, and code takes memory from the room data. */
__attribute__((optimize("Os"))) static DeceptusU16 reserveCachedSprite(DeceptusU16 words)
{
   DeceptusU16 index, start;
   start = sprite_cache_used + words > sprite_cache_words ? 0 : sprite_cache_used;
   for (index = 0; index < sprite_frame_count;)
   {
      if ((sprite_frames[index].start < start + words) && (start < sprite_frames[index].start + sprite_frames[index].words))
      {
         sprite_frames[index] = sprite_frames[--sprite_frame_count];
      }
      else
      {
         ++index;
      }
   }
   if (sprite_frame_count == SPRITE_CACHE_ENTRIES)
   {
      sprite_frames[0] = sprite_frames[--sprite_frame_count];
   }
   return start;
}

/* enters the words reserved at start as key's; returns them. */
__attribute__((optimize("Os"))) static DeceptusU16* recordCachedSprite(const AmigaSpriteFrame* key, DeceptusU16 start, DeceptusU16 words)
{
   sprite_frames[sprite_frame_count] = *key;
   sprite_frames[sprite_frame_count].start = start;
   sprite_frames[sprite_frame_count].words = words;
   rememberFrame(sprite_frame_count);
   ++sprite_frame_count;
   sprite_cache_used = start + words;
   return sprite_cache + start;
}

static void playerSpriteKey(AmigaSpriteFrame* key, const AmigaGraphicsSprite* graphic)
{
   key->offset = graphic->offset;
   key->flip = graphic->flip;
   key->overlay_offset = NO_OVERLAY;
   key->overlay_flip = 0;
   key->overlay_x = key->overlay_y = 0;
}

/* the channel words of a frame whose rows are exactly pairs words wide: in place when it faces
   right, else mirrored into the ring on a miss. */
static const DeceptusU16* spriteFrame(const AmigaGraphicsSprite* graphic, DeceptusU16 pairs)
{
   AmigaSpriteFrame key;
   const DeceptusU16* frame;
   DeceptusU16 *cached, words, start;
   frame = graphic->row_bytes - 2 == pairs * 2 ? amigaGraphicsHardwareFrame(graphics, graphic) : 0;
   if (!frame || !graphic->flip)
   {
      return frame;
   }
   playerSpriteKey(&key, graphic);
   cached = findCachedSprite(&key);
   if (cached)
   {
      return cached;
   }
   words = (DeceptusU16)(pairs * 4 * graphic->height);
   if (words > sprite_cache_words)
   {
      return 0;
   }
   start = reserveCachedSprite(words);
   AMIGA_PERF(++amiga_debug[27];) /* hardware frame mirrors share the bob decode counter */
   mirrorSpriteChannels(frame, sprite_cache + start, graphic->height, pairs);
   return recordCachedSprite(&key, start, words);
}

static void spriteBlit(const DeceptusU16* source, DeceptusU16* destination, DeceptusU16 lines)
{
   waitBlitter();
   blit_setup = 0;
   hardware->bltcon0 = source ? SRCA | DEST | A_TO_D : DEST;
   hardware->bltcon1 = 0;
   hardware->bltafwm = hardware->bltalwm = 65535U;
   hardware->bltamod = hardware->bltdmod = 0;
   hardware->bltadat = 0;
   if (source)
   {
      hardware->bltapt = (APTR)source;
   }
   hardware->bltdpt = destination;
   hardware->bltsize = (DeceptusU16)((lines << 6) | 2);
}

/* draws the overlay's opaque pixels over the composed player lines of this page. each overlay pair
   is two cached channels (planes 0-1, then 2-3) of height lines, two words per line; its 16 pixels
   straddle at most two sprite columns. pointers step by addition: no multiply per word. */
static void spriteOverlay(
   const AmigaNativeBob* overlay,
   const DeceptusU16* frame,
   DeceptusI16 left,
   DeceptusI16 top,
   DeceptusU16 first,
   DeceptusU16 lines,
   DeceptusU16 pairs
)
{
   DeceptusU16 overlay_pairs, height, pair, mask, bits, target, high_target, w0, w1, w2, w3;
   DeceptusI16 x, start, stop, line;
   DeceptusU8 shift, back, low, high;
   const DeceptusU16 *even, *odd;
   DeceptusU16 *low0, *low1, *high0, *high1;
   height = overlay->graphic.height;
   overlay_pairs = spritePairs(&overlay->graphic);
   /* overlay line l lands on composed row l - start; only rows 0 .. lines-1 exist. */
   start = (DeceptusI16)(top + (DeceptusI16)first - overlay->y);
   stop = (DeceptusI16)(start + (DeceptusI16)lines);
   if (start < 0)
   {
      start = 0;
   }
   if (stop > (DeceptusI16)height)
   {
      stop = (DeceptusI16)height;
   }
   if (start >= stop)
   {
      return;
   }
   even = frame;
   for (pair = 0; pair < overlay_pairs; ++pair, even += height * 4)
   {
      x = (DeceptusI16)(overlay->x - mirrorPadding(&overlay->graphic) - left + (DeceptusI16)pair * 16);
      if (x <= -16)
      {
         continue;
      }
      /* a column up to 15 pixels left of the sprite still reaches its first column. */
      shift = (DeceptusU8)(x & 15);
      back = (DeceptusU8)(16 - shift);
      if (x < 0)
      {
         target = 0;
         high_target = 0;
         low = 0;
         high = (DeceptusU8)((shift != 0) && (pairs > 0));
      }
      else
      {
         target = (DeceptusU16)(x >> 4);
         high_target = (DeceptusU16)(target + 1);
         low = target < pairs;
         high = shift && high_target < pairs;
      }
      if (!low && !high)
      {
         continue;
      }
      odd = even + height * 2;
      /* composed row r of a channel is at +2 + 2r; overlay line l is row l - (top + first - overlay->y). */
      line = (DeceptusI16)(overlay->y - top - (DeceptusI16)first + start);
      low0 = low1 = high0 = high1 = sprite_dma[draw_buffer][0]; /* unused unless the side is drawn */
      if (low)
      {
         low0 = sprite_dma[draw_buffer][target * 2] + 2 + line * 2;
         low1 = sprite_dma[draw_buffer][target * 2 + 1] + 2 + line * 2;
      }
      if (high)
      {
         high0 = sprite_dma[draw_buffer][high_target * 2] + 2 + line * 2;
         high1 = sprite_dma[draw_buffer][high_target * 2 + 1] + 2 + line * 2;
      }
      for (line = start; line < stop; ++line)
      {
         w0 = even[line * 2];
         w1 = even[line * 2 + 1];
         w2 = odd[line * 2];
         w3 = odd[line * 2 + 1];
         mask = w0 | w1 | w2 | w3;
         if (mask)
         {
            /* every plane word is inside the mask, so the shifted word needs no masking. */
            if (low)
            {
               bits = (DeceptusU16) ~(mask >> shift);
               low0[0] = (DeceptusU16)((low0[0] & bits) | (w0 >> shift));
               low0[1] = (DeceptusU16)((low0[1] & bits) | (w1 >> shift));
               low1[0] = (DeceptusU16)((low1[0] & bits) | (w2 >> shift));
               low1[1] = (DeceptusU16)((low1[1] & bits) | (w3 >> shift));
            }
            if (high)
            {
               bits = (DeceptusU16) ~(mask << back);
               high0[0] = (DeceptusU16)((high0[0] & bits) | (DeceptusU16)(w0 << back));
               high0[1] = (DeceptusU16)((high0[1] & bits) | (DeceptusU16)(w1 << back));
               high1[0] = (DeceptusU16)((high1[0] & bits) | (DeceptusU16)(w2 << back));
               high1[1] = (DeceptusU16)((high1[1] & bits) | (DeceptusU16)(w3 << back));
            }
         }
         low0 += 2;
         low1 += 2;
         high0 += 2;
         high1 += 2;
      }
   }
}

/* the static foreground mask of the 16x16 map cell at column, row, one word per scanline (set bits
   cover what is behind them); returns 0 when the cell has no foreground. */
static __attribute__((noinline)) DeceptusU8 foregroundCellMask(DeceptusI16 column, DeceptusI16 row, DeceptusU16* scanlines)
{
   DeceptusU16 color_ids[4], mask_ids[4], masked;
   const DeceptusU8* masks[4];
   DeceptusU8 half, scanline;
   if ((column < 0) || (row < 0) || (column >= (DeceptusI16)tiles->columns) || (row >= (DeceptusI16)tiles->rows))
   {
      return 0;
   }
   masked = amigaTileArchiveForegroundId(tiles, (DeceptusU16)column, (DeceptusU16)row);
   if (!masked)
   {
      return 0;
   }
   if (masked & AMIGA_TILE_OPAQUE)
   {
      for (scanline = 0; scanline < 16; ++scanline)
      {
         scanlines[scanline] = 65535U;
      }
      return 1;
   }
   amigaTileArchiveMaskedQuarters(tiles, masked, color_ids, mask_ids);
   if (!quarterMasks(mask_ids, masks))
   {
      return 0;
   }
   for (half = 0; half < 4; half += 2)
   {
      for (scanline = 0; scanline < 8; ++scanline)
      {
         *scanlines++ = (DeceptusU16)(((DeceptusU16)masks[half][scanline] << 8) | masks[half + 1][scanline]);
      }
   }
   return 1;
}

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

/* lives in room scratch beside the cell tables: static memory is short at startup. */
static AmigaForegroundCell* foreground_cells;

static void forgetForegroundCells(void)
{
   DeceptusU8 slot;
   for (slot = 0; slot < FOREGROUND_CACHE_SLOTS; ++slot)
   {
      foreground_cells[slot].row = FOREGROUND_CACHE_EMPTY;
   }
}

/* the cached foreground of the cell at column, row; its present field is 0 when it has none. */
static const AmigaForegroundCell* foregroundCell(DeceptusI16 column, DeceptusI16 row)
{
   AmigaForegroundCell* cell;
   cell = &foreground_cells[((row & (FOREGROUND_CACHE_SIDE - 1)) * FOREGROUND_CACHE_SIDE) + (column & (FOREGROUND_CACHE_SIDE - 1))];
   if ((cell->column != column) || (cell->row != row))
   {
      cell->column = column;
      cell->row = row;
      cell->present = foregroundCellMask(column, row, cell->scanlines);
   }
   return cell;
}

/* the channels of a pair lie one after the other: a line's words in the odd channel follow its words
   in the even one by a whole channel. */
#define SPRITE_CHANNEL_WORDS ((SPRITE_LINES + 2) * 2)

/* clears the pixels under mask in one line of both channels of a sprite pair, given by its words in
   the even channel. */
static void clearSpriteLine(DeceptusU16* line, DeceptusU16 mask)
{
   mask = (DeceptusU16)~mask;
   line[0] &= mask;
   line[1] &= mask;
   line[SPRITE_CHANNEL_WORDS] &= mask;
   line[SPRITE_CHANNEL_WORDS + 1] &= mask;
}

/* the words of a line of a pair of the player's sprite channels, in the even channel. */
static DeceptusU16* spritePairLine(DeceptusU16 pair, DeceptusU16 line)
{
   return sprite_dma[draw_buffer][pair * 2] + 2 + line * 2;
}

/* the player's hardware sprite is drawn in front of the whole playfield, so foreground tiles cannot
   cover him by priority: clear his pixels wherever the static foreground is set instead. lines of
   the sprite start at screen row y; its pairs of channels cover 16 columns each from screen column x. */
static __attribute__((noinline)) void hideSpriteBehindForeground(DeceptusI16 x, DeceptusI16 y, DeceptusU16 lines, DeceptusU16 pairs)
{
   const AmigaForegroundCell* cells[SPRITE_PAIRS + 1];
   const DeceptusU16 *left, *right;
   DeceptusU16* output;
   DeceptusU16 line, band, step, pair, mask, shift, back;
   DeceptusI16 world_x, world_y, column, row;
   DeceptusU8 scan, covered, waited;
   waited = 0;
   world_x = (DeceptusI16)(camera_x + x);
   world_y = (DeceptusI16)(camera_y + y);
   if ((world_x < 0) || (world_y < 0))
   {
      return;
   }
   column = (DeceptusI16)(world_x >> 4);
   shift = (DeceptusU16)(world_x & 15);
   back = (DeceptusU16)(16 - shift);
   for (line = 0; line < lines; line += band)
   {
      row = (DeceptusI16)((world_y + line) >> 4);
      scan = (DeceptusU8)((world_y + line) & 15);
      band = (DeceptusU16)(16 - scan);
      if (band > lines - line)
      {
         band = lines - line;
      }
      covered = 0;
      for (pair = 0; pair <= pairs; ++pair)
      {
         cells[pair] = foregroundCell((DeceptusI16)(column + pair), row);
         covered |= (DeceptusU8)cells[pair]->present;
      }
      if (!covered)
      {
         continue;
      }
      if (!waited)
      {
         /* the cpu changes lines the blitter may still be copying. */
         waitBlitter();
         waited = 1;
      }
      /* a sprite column takes the cell under it shifted left and the next cell's start; a cell
         without foreground reads as empty lines, and columns over two such cells are skipped. */
      for (pair = 0; pair < pairs; ++pair)
      {
         left = cells[pair]->present ? cells[pair]->scanlines + scan : (const DeceptusU16*)blank_quarter;
         right = (shift && cells[pair + 1]->present) ? cells[pair + 1]->scanlines + scan : (const DeceptusU16*)blank_quarter;
         if (left == right)
         {
            continue;
         }
         output = spritePairLine(pair, line);
         for (step = band; step; --step, output += 2)
         {
            mask = (DeceptusU16)((DeceptusU16)(*left++ << shift) | (*right++ >> back));
            if (mask)
            {
               clearSpriteLine(output, mask);
            }
         }
      }
   }
}

/* the bobs requested before the player are drawn in front of him (sprites emitted earlier are in
   front), but his hardware sprite covers every bob: clear his pixels under their masks instead. */
static __attribute__((noinline)) void hideSpriteBehindBobs(DeceptusI16 x, DeceptusI16 y, DeceptusU16 lines, DeceptusU16 pairs)
{
   const AmigaNativeBob* bob;
   const DeceptusU16 *pixels, *row;
   DeceptusU16* output;
   DeceptusU32 plane_words;
   DeceptusI16 world_x, world_y, first, last, line, words, column, word;
   DeceptusU16 index, pair, bits, shift, back, stride, low, high;
   world_x = (DeceptusI16)(camera_x + x);
   world_y = (DeceptusI16)(camera_y + y);
   for (index = 0; index < front_bob_count; ++index)
   {
      bob = &bobs[index];
      first = (DeceptusI16)(bob->y > world_y ? bob->y - world_y : 0);
      last = (DeceptusI16)(bob->y + (DeceptusI16)bob->graphic.height - world_y);
      if (last > (DeceptusI16)lines)
      {
         last = (DeceptusI16)lines;
      }
      if ((first >= last) || (bob->x >= world_x + (DeceptusI16)pairs * 16) || (bob->x + (DeceptusI16)bob->graphic.width <= world_x))
      {
         continue;
      }
      pixels = bobPixels(&bob->graphic);
      if (!pixels)
      {
         continue;
      }
      /* bobPixels may wait for the blitter, but the sprite lines need it finished in any case. */
      waitBlitter();
      words = (DeceptusI16)(bob->graphic.row_bytes / 2 - 1);
      stride = (DeceptusU16)(words * PLANES);
      plane_words = arithMulU16((DeceptusU16)words, (DeceptusU16)(bob->graphic.height * PLANES));
      for (pair = 0; pair < pairs; ++pair)
      {
         /* the pair's 16 columns from the bob's column on: the mask word there and the next one's
            start. a word outside the row is read but masked away: it lies in the frame's memory or
            just next to it. */
         column = (DeceptusI16)(world_x + (DeceptusI16)pair * 16 - bob->x);
         word = (DeceptusI16)(column >> 4);
         shift = (DeceptusU16)(column & 15);
         back = (DeceptusU16)(16 - shift);
         low = (word >= 0) && (word < words) ? 65535U : 0;
         high = shift && (word + 1 >= 0) && (word + 1 < words) ? 65535U : 0;
         if (!(low | high))
         {
            continue;
         }
         /* the mask follows the colour planes, one row per plane: its first plane row serves. */
         row = pixels + plane_words + arithMulU16((DeceptusU16)(world_y + first - bob->y), stride) + word;
         output = spritePairLine(pair, (DeceptusU16)first);
         for (line = first; line < last; ++line, row += stride, output += 2)
         {
            bits = (DeceptusU16)((DeceptusU16)((row[0] & low) << shift) | ((row[1] & high) >> back));
            if (bits)
            {
               clearSpriteLine(output, bits);
            }
         }
      }
   }
}

/* where the composed sprite lies: its columns, its lines on screen, and which of them hold the player. */
typedef struct AmigaSpriteLayout
{
   DeceptusI16 left, top, bottom;
   /* first and last: the composed lines inside the display window, counted from top. */
   DeceptusU16 pairs, player_pairs, lead, first, last, lines;
} AmigaSpriteLayout;

static DeceptusU8 fitsSpriteColumns(const AmigaGraphicsSprite* graphic)
{
   return (graphic->row_bytes - 2 == spritePairs(graphic) * 2) && (spritePairs(graphic) <= SPRITE_PAIRS);
}

/* lays the player's sprite out, widened for the worn item when there is one. */
static void layoutSprite(const AmigaNativeBob* bob, const AmigaNativeBob* overlay, AmigaSpriteLayout* layout)
{
   DeceptusI16 player_x, item_right;
   DeceptusU16 count, wanted;
   layout->pairs = layout->player_pairs = spritePairs(&bob->graphic);
   player_x = (DeceptusI16)(bob->x - mirrorPadding(&bob->graphic));
   layout->left = player_x;
   layout->lead = 0;
   layout->top = bob->y;
   layout->bottom = (DeceptusI16)(bob->y + (DeceptusI16)bob->graphic.height);
   if (overlay)
   {
      /* the item may stand out on any side of the player's own lines: facing left, the helmet starts
         a few pixels left of him, and the composed sprite then starts a column further left when
         one is free. */
      layout->top = overlay->y < layout->top ? overlay->y : layout->top;
      layout->bottom = overlay->y + (DeceptusI16)overlay->graphic.height > layout->bottom
                          ? (DeceptusI16)(overlay->y + (DeceptusI16)overlay->graphic.height)
                          : layout->bottom;
      /* the item's pixels, wherever its cached frame starts (spriteOverlay places that). */
      item_right = (DeceptusI16)(overlay->x + (DeceptusI16)overlay->graphic.width);
      if (overlay->x < player_x)
      {
         count = (DeceptusU16)((item_right - (player_x - 16) + 15) / 16);
         wanted = count > layout->player_pairs + 1 ? count : layout->player_pairs + 1;
         if (wanted <= SPRITE_PAIRS)
         {
            layout->lead = 1;
            layout->left = (DeceptusI16)(player_x - 16);
            layout->pairs = wanted;
         }
      }
      if (!layout->lead)
      {
         count = (DeceptusU16)((item_right - player_x + 15) / 16);
         layout->pairs = count > layout->pairs ? (count > SPRITE_PAIRS ? SPRITE_PAIRS : count) : layout->pairs;
      }
   }
   /* the display window clips sprites; only the top edge needs clipping here. */
   layout->first = layout->top < 0 ? (DeceptusU16)-layout->top : 0;
   layout->last = layout->bottom > 224 ? (DeceptusU16)(224 - layout->top) : (DeceptusU16)(layout->bottom - layout->top);
   if (layout->last - layout->first > SPRITE_LINES)
   {
      layout->last = layout->first + SPRITE_LINES;
   }
   layout->lines = layout->last - layout->first;
}

/* each channel's position words and the end marker after its lines. */
static void writeSpriteHeaders(const AmigaSpriteLayout* layout)
{
   DeceptusU16* data;
   DeceptusU16 channel, vstart, vstop, hstart;
   vstart = (DeceptusU16)(displayTop() + layout->top + layout->first);
   vstop = (DeceptusU16)(displayTop() + layout->top + layout->last);
   for (channel = 0; channel < layout->pairs * 2; ++channel)
   {
      hstart = (DeceptusU16)(0x80 + layout->left + (channel >> 1) * 16);
      data = sprite_dma[draw_buffer][channel];
      data[0] = (DeceptusU16)(((vstart & 255) << 8) | ((hstart >> 1) & 255));
      data[1] = (DeceptusU16)(((vstop & 255) << 8) | ((vstart & 256) ? 4 : 0) | ((vstop & 256) ? 2 : 0) | (hstart & 1) |
                              ((channel & 1) ? 0x80 : 0));
      data[2 + layout->lines * 2] = data[3 + layout->lines * 2] = 0;
   }
}

/* copies the player's visible lines (two words each) into the channels, one blit per channel;
   composed lines start empty when the item is drawn over them, and so do columns beside him. */
static void blitPlayerLines(const AmigaNativeBob* bob, const DeceptusU16* frame, const AmigaSpriteLayout* layout, DeceptusU8 composing)
{
   DeceptusU16* data;
   DeceptusU16 channel, offset, count;
   DeceptusI16 column;
   offset = (DeceptusU16)(bob->y - layout->top);
   for (channel = 0; channel < layout->pairs * 2; ++channel)
   {
      /* the player's own column in this channel; the lead column holds only the item. */
      column = (DeceptusI16)((channel >> 1) - layout->lead);
      data = sprite_dma[draw_buffer][channel] + 2;
      if (composing || (column >= (DeceptusI16)layout->player_pairs))
      {
         spriteBlit(0, data, layout->lines);
      }
      if ((column < 0) || (column >= (DeceptusI16)layout->player_pairs))
      {
         continue;
      }
      count = (DeceptusU16)(layout->first > offset ? layout->first - offset : 0);
      if (count >= bob->graphic.height)
      {
         continue;
      }
      count = (DeceptusU16)(bob->graphic.height - count < (DeceptusU16)(layout->last - (offset > layout->first ? offset : layout->first))
                               ? bob->graphic.height - count
                               : layout->last - (offset > layout->first ? offset : layout->first));
      if (count)
      {
         spriteBlit(
            frame + arithMulU16((DeceptusU16)((channel - layout->lead * 2) * 2), bob->graphic.height) +
               (layout->first > offset ? layout->first - offset : 0) * 2,
            data + (offset > layout->first ? offset - layout->first : 0) * 2,
            count
         );
      }
   }
}

static void composedSpriteKey(AmigaSpriteFrame* key, const AmigaNativeBob* bob, const AmigaNativeBob* overlay)
{
   playerSpriteKey(key, &bob->graphic);
   key->overlay_offset = overlay->graphic.offset;
   key->overlay_flip = overlay->graphic.flip;
   key->overlay_x = (DeceptusI16)(overlay->x - bob->x);
   key->overlay_y = (DeceptusI16)(overlay->y - bob->y);
}

/* the composed channels hold all bottom - top lines of each channel, one channel after another. */
static DeceptusU16 composedLines(const AmigaSpriteLayout* layout)
{
   return (DeceptusU16)(layout->bottom - layout->top);
}

static void blitComposedLines(const DeceptusU16* composed, const AmigaSpriteLayout* layout)
{
   DeceptusU16 channel;
   for (channel = 0; channel < layout->pairs * 2; ++channel)
   {
      spriteBlit(
         composed + ((DeceptusU32)channel * composedLines(layout) + layout->first) * 2,
         sprite_dma[draw_buffer][channel] + 2,
         layout->lines
      );
   }
}

/* keeps the lines just composed, when none were clipped away. */
__attribute__((optimize("Os"))) static void storeComposedLines(const AmigaSpriteFrame* key, const AmigaSpriteLayout* layout)
{
   DeceptusU16 *composed, channel, words;
   if ((layout->first != 0) || (layout->lines != composedLines(layout)))
   {
      return;
   }
   words = (DeceptusU16)(layout->pairs * 2 * composedLines(layout) * 2);
   composed = recordCachedSprite(key, reserveCachedSprite(words), words);
   for (channel = 0; channel < layout->pairs * 2; ++channel)
   {
      spriteBlit(sprite_dma[draw_buffer][channel] + 2, composed + (DeceptusU32)channel * composedLines(layout) * 2, layout->lines);
   }
   /* the foreground and front-bob passes rewrite these channel lines next: the copies must have read them. */
   waitBlitter();
}

/* composes the player and the worn item into this page's channels, from the cache when the pair
   has been composed before. */
static DeceptusU8 composeSprite(const AmigaNativeBob* bob, const AmigaNativeBob* overlay, const AmigaSpriteLayout* layout)
{
   AmigaSpriteFrame key;
   const DeceptusU16 *composed, *frame, *overlay_frame;
   composedSpriteKey(&key, bob, overlay);
   composed = findCachedSprite(&key);
   if (composed)
   {
      blitComposedLines(composed, layout);
      return 1;
   }
   frame = spriteFrame(&bob->graphic, layout->player_pairs);
   overlay_frame = spriteFrame(&overlay->graphic, spritePairs(&overlay->graphic));
   if (!frame)
   {
      return 0;
   }
   blitPlayerLines(bob, frame, layout, 1);
   if (!overlay_frame)
   {
      return 1;
   }
   waitBlitter();
   spriteOverlay(overlay, overlay_frame, layout->left, layout->top, layout->first, layout->lines, layout->pairs);
   storeComposedLines(&key, layout);
   return 1;
}

static void prepareSprites(void)
{
   const AmigaNativeBob *bob, *overlay;
   const DeceptusU16* frame;
   AmigaSpriteLayout layout;
   bob = &hardware_bob;
   overlay = overlay_used && fitsSpriteColumns(&hardware_overlay.graphic) ? &hardware_overlay : 0;
   hardware_shown[draw_buffer] = 0;
   if (!hardware_used || bob->y >= 224 || bob->y + (DeceptusI16)bob->graphic.height <= 0 || bob->x >= 320 ||
       bob->x + (DeceptusI16)bob->graphic.width <= 0)
   {
      return;
   }
   if (!fitsSpriteColumns(&bob->graphic))
   {
      return;
   }
   layoutSprite(bob, overlay, &layout);
   /* before the blits start: the cpu writes Chip RAM faster while the blitter is idle. */
   writeSpriteHeaders(&layout);
   if (overlay)
   {
      if (!composeSprite(bob, overlay, &layout))
      {
         error = 1;
         return;
      }
   }
   else
   {
      frame = spriteFrame(&bob->graphic, layout.player_pairs);
      if (!frame)
      {
         error = 1;
         return;
      }
      blitPlayerLines(bob, frame, &layout, 0);
   }
   hideSpriteBehindForeground(layout.left, (DeceptusI16)(layout.top + layout.first), layout.lines, layout.pairs);
   hideSpriteBehindBobs(layout.left, (DeceptusI16)(layout.top + layout.first), layout.lines, layout.pairs);
   hardware_shown[draw_buffer] = (DeceptusU8)(layout.pairs * 2);
}

static void copperWrite(DeceptusU16** cursor, DeceptusU16 reg, DeceptusU16 value)
{
   *(*cursor)++ = reg;
   *(*cursor)++ = value;
}

static void planePointer(DeceptusU16** cursor, DeceptusU16 plane, DeceptusU16 offset)
{
   DeceptusU32 address;
   address = (DeceptusU32)(pages[draw_buffer] + offset);
   copperWrite(cursor, offsetof(struct Custom, bplpt) + plane * 4, address >> 16);
   copperWrite(cursor, offsetof(struct Custom, bplpt) + plane * 4 + 2, address);
}

/* waits for the start of a screen row; the first row past line 255 needs the wrap wait. */
static void copperWaitRow(DeceptusU16** cursor, DeceptusU16 row, DeceptusU8* crossed)
{
   DeceptusU16 line;
   line = row + displayTop();
   if (line >= 256 && !*crossed)
   {
      copperWrite(cursor, 0xffdf, 0xfffe);
      *crossed = 1;
   }
   copperWrite(cursor, ((line & 255) << 8) | 1, 0xfffe);
}

/* the message box rows. stage 0, on two empty region rows: pointers to the region (written before
   the line's fetch starts), playfield in front of the sprites so the box hides the player while
   the sprites keep their colours in the transparent corners, then the box palette while the
   region shows only colour 0. stage 1, on the two empty rows below the frame: the room palette.
   stage 2: the room's pointers, modulos, scroll and sprite priority for the rest of the screen. */
static BOX_CODE void boxSplit(
   DeceptusU16** cursor,
   DeceptusU8 stage,
   const DeceptusU16* start,
   const DeceptusU16* room_wraps,
   DeceptusU16 delay
)
{
   DeceptusU16 plane, row;
   DeceptusU32 address;
   if (stage == 0)
   {
      for (plane = 0; plane < PLANES; ++plane)
      {
         address = (DeceptusU32)box_region + (DeceptusU32)plane * AMIGA_BOX_ROW_BYTES;
         copperWrite(cursor, offsetof(struct Custom, bplpt) + plane * 4, address >> 16);
         copperWrite(cursor, offsetof(struct Custom, bplpt) + plane * 4 + 2, address);
      }
      copperWrite(cursor, offsetof(struct Custom, bpl1mod), (PLANES - 1) * AMIGA_BOX_ROW_BYTES);
      copperWrite(cursor, offsetof(struct Custom, bpl2mod), (PLANES - 1) * AMIGA_BOX_ROW_BYTES);
      copperWrite(cursor, offsetof(struct Custom, bplcon1), 0);
      copperWrite(cursor, offsetof(struct Custom, bplcon2), 0);
   }
   if (stage < 2)
   {
      /* colour 0 stays the room's: it shows in the region's empty corners and margins. */
      if (stage == 0)
      {
         box_palette_moves[draw_buffer] = *cursor + 1;
      }
      for (plane = 1; plane < 16; ++plane)
      {
         copperWrite(cursor, offsetof(struct Custom, color) + plane * 2, stage == 0 ? box_palette[plane] : lit_palette[plane]);
      }
      return;
   }
   row = AMIGA_BOX_TOP + AMIGA_BOX_ROWS;
   for (plane = 0; plane < PLANES; ++plane)
   {
      address = (DeceptusU32)start[plane] + (DeceptusU32)row * surface.stride;
      if (row >= room_wraps[plane])
      {
         address -= SURFACE_WORDS;
      }
      planePointer(cursor, plane, (DeceptusU16)address);
   }
   copperWrite(cursor, offsetof(struct Custom, bpl1mod), surface.stride * 2 - 42);
   copperWrite(cursor, offsetof(struct Custom, bpl2mod), surface.stride * 2 - 42);
   copperWrite(cursor, offsetof(struct Custom, bplcon1), delay | (delay << 4));
   copperWrite(cursor, offsetof(struct Custom, bplcon2), 0x0024);
}

/* the plane pointer events of a list that shows the box: the room's wraps plus the box splits;
   inside the box the region's pointers run, the restore below the box accounts for the wrap. */
static BOX_CODE void boxCopper(DeceptusU16** cursor, const DeceptusU16* start, DeceptusU16* wraps, DeceptusU16 delay)
{
   static const DeceptusU16 box_rows[3] = {
      AMIGA_BOX_TOP, AMIGA_BOX_TOP + AMIGA_BOX_BUBBLE_ROW + AMIGA_BOX_BUBBLE_ROWS, AMIGA_BOX_TOP + AMIGA_BOX_ROWS
   };
   DeceptusU16 plane, room_wraps[PLANES], minimum, box_row;
   DeceptusU8 box_stage, inside, crossed;
   for (plane = 0; plane < PLANES; ++plane)
   {
      room_wraps[plane] = wraps[plane];
   }
   crossed = 0;
   box_stage = 0;
   for (;;)
   {
      minimum = 224;
      for (plane = 0; plane < PLANES; ++plane)
      {
         if (wraps[plane] < minimum)
         {
            minimum = wraps[plane];
         }
      }
      box_row = box_stage < 3 ? box_rows[box_stage] : 224;
      if (minimum == 224 && box_row == 224)
      {
         break;
      }
      if (box_row <= minimum)
      {
         copperWaitRow(cursor, box_row, &crossed);
         boxSplit(cursor, box_stage, start, room_wraps, delay);
         ++box_stage;
         continue;
      }
      inside = minimum >= AMIGA_BOX_TOP && minimum <= AMIGA_BOX_TOP + AMIGA_BOX_ROWS;
      if (!inside)
      {
         copperWaitRow(cursor, minimum, &crossed);
      }
      for (plane = 0; plane < PLANES; ++plane)
      {
         if (wraps[plane] == minimum)
         {
            if (!inside)
            {
               planePointer(
                  cursor, plane, (DeceptusU16)((DeceptusU32)start[plane] + (DeceptusU32)minimum * surface.stride - SURFACE_WORDS)
               );
            }
            wraps[plane] = 224;
         }
      }
   }
}

/* the banner rows: before the display starts every bitplane points at the banner picture (one plane
   read four times: colour 0 or 15) without scroll delay; from the banner's last row on the room's
   pointers, modulos and scroll take over. wraps inside the banner rows do not apply. */
static void labelCopper(DeceptusU16** cursor, const DeceptusU16* start, DeceptusU16* wraps, DeceptusU16 delay)
{
   DeceptusU16 plane, line;
   DeceptusU32 address;
   line = displayTop() - 1;
   copperWrite(cursor, (line << 8) | 1, 0xfffe);
   address = (DeceptusU32)label_pictures[draw_buffer];
   for (plane = 0; plane < PLANES; ++plane)
   {
      copperWrite(cursor, offsetof(struct Custom, bplpt) + plane * 4, address >> 16);
      copperWrite(cursor, offsetof(struct Custom, bplpt) + plane * 4 + 2, address);
   }
   copperWrite(cursor, offsetof(struct Custom, bpl1mod), 0);
   copperWrite(cursor, offsetof(struct Custom, bpl2mod), 0);
   copperWrite(cursor, offsetof(struct Custom, bplcon1), 0);
   line = displayTop() + AMIGA_UI_LABEL_ROWS;
   copperWrite(cursor, (line << 8) | 1, 0xfffe);
   for (plane = 0; plane < PLANES; ++plane)
   {
      address = (DeceptusU32)start[plane] + (DeceptusU32)AMIGA_UI_LABEL_ROWS * surface.stride;
      if (AMIGA_UI_LABEL_ROWS >= wraps[plane])
      {
         address -= SURFACE_WORDS;
         wraps[plane] = 224;
      }
      planePointer(cursor, plane, (DeceptusU16)address);
   }
   copperWrite(cursor, offsetof(struct Custom, bpl1mod), surface.stride * 2 - 42);
   copperWrite(cursor, offsetof(struct Custom, bpl2mod), surface.stride * 2 - 42);
   copperWrite(cursor, offsetof(struct Custom, bplcon1), delay | (delay << 4));
}

/* one RGB444 colour at a flash level. */
static DeceptusU16 stormColour(DeceptusU16 colour, DeceptusU8 level)
{
   return (DeceptusU16)(((DeceptusU16)thunderstormChannel((DeceptusU8)((colour >> 8) & 15), 15, level) << 8) |
                        ((DeceptusU16)thunderstormChannel((DeceptusU8)((colour >> 4) & 15), 15, level) << 4) |
                        thunderstormChannel((DeceptusU8)(colour & 15), 15, level));
}

/* thunderstormoverlay.cpp lights only the sky and far forest: their colours follow the flash. */
static void prepareStorm(const DeceptusAdventure* game)
{
   DeceptusU8 level, index, entry;
   level = thunderstormLevel(&game->thunderstorm);
   if (level == lit_level)
   {
      return;
   }
   lit_level = level;
   for (index = 0; index < storm_count; ++index)
   {
      entry = storm_entries[index];
      lit_palette[entry] = stormColour(palette[entry], level);
   }
}

static void prepareCopper(void)
{
   DeceptusU16* cursor;
   DeceptusU16 plane, delay, start[PLANES], wraps[PLANES], event, line, minimum;
   DeceptusI16 column;
   DeceptusU32 address;
   DeceptusU8 crossed;
   /* a list keeps its constant moves (display window, modulos, the room palette) from its first
      build in a room; later builds rewrite only the moves that follow the camera and the sprites. */
   cursor = copper[draw_buffer];
   box_palette_moves[draw_buffer] = 0;
   if (!copper_built[draw_buffer])
   {
      /* the window's bottom line is stored without its top bit, which the chip takes as the inverse of
         bit 7 (above 255 for 0x00..0x7f). */
      copperWrite(&cursor, offsetof(struct Custom, diwstrt), (DeceptusU16)((displayTop() << 8) | 0x81));
      copperWrite(&cursor, offsetof(struct Custom, diwstop), (DeceptusU16)((((displayTop() + 224) & 255) << 8) | 0xc1));
      copperWrite(&cursor, offsetof(struct Custom, ddfstrt), 0x0030);
      copperWrite(&cursor, offsetof(struct Custom, ddfstop), 0x00d0);
      copperWrite(&cursor, offsetof(struct Custom, bplcon0), (PLANES << 12) | 0x0200);
   }
   else
   {
      cursor += 5 * 2;
   }
   delay = (16 - (camera_x & 15)) & 15;
   copperWrite(&cursor, offsetof(struct Custom, bplcon1), delay | (delay << 4));
   /* sprites in front of the playfield. */
   if (!copper_built[draw_buffer])
   {
      copperWrite(&cursor, offsetof(struct Custom, bplcon2), 0x0024);
   }
   else
   {
      cursor += 2;
   }
   for (plane = 0; plane < 8; ++plane)
   {
      address = plane < hardware_shown[draw_buffer] ? (DeceptusU32)sprite_dma[draw_buffer][plane] : (DeceptusU32)null_sprite;
      copperWrite(&cursor, offsetof(struct Custom, sprpt) + plane * 4, address >> 16);
      copperWrite(&cursor, offsetof(struct Custom, sprpt) + plane * 4 + 2, address);
   }
   if (!copper_built[draw_buffer])
   {
      copperWrite(&cursor, offsetof(struct Custom, bpl1mod), surface.stride * 2 - 42);
      copperWrite(&cursor, offsetof(struct Custom, bpl2mod), surface.stride * 2 - 42);
   }
   else
   {
      cursor += 2 * 2;
   }
   column = tileFloor(camera_x) - ((camera_x & 15) == 0 ? 1 : 0);
   for (plane = 0; plane < PLANES; ++plane)
   {
      start[plane] = amigaScrollSurfaceOffset(&surface, column, camera_y, (DeceptusU8)plane);
      wraps[plane] = amigaScrollSurfaceWrap(&surface, start[plane]);
      planePointer(&cursor, plane, start[plane]);
   }
   if (!copper_built[draw_buffer] || (copper_level[draw_buffer] != lit_level))
   {
      for (plane = 0; plane < 32; ++plane)
      {
         copperWrite(&cursor, offsetof(struct Custom, color) + plane * 2, lit_palette[plane]);
      }
      copper_built[draw_buffer] = 1;
      copper_level[draw_buffer] = lit_level;
   }
   else
   {
      cursor += 32 * 2;
   }
   if (box_visible)
   {
      boxCopper(&cursor, start, wraps, delay);
   }
   else
   {
      if (label_pictures[draw_buffer])
      {
         labelCopper(&cursor, start, wraps, delay);
      }
      crossed = 0;
      for (event = 0; event < PLANES; ++event)
      {
         minimum = 224;
         for (plane = 0; plane < PLANES; ++plane)
         {
            if (wraps[plane] < minimum)
            {
               minimum = wraps[plane];
            }
         }
         if (minimum == 224)
         {
            break;
         }
         line = minimum + displayTop();
         if (line >= 256 && !crossed)
         {
            copperWrite(&cursor, 0xffdf, 0xfffe);
            crossed = 1;
         }
         copperWrite(&cursor, ((line & 255) << 8) | 1, 0xfffe);
         for (plane = 0; plane < PLANES; ++plane)
         {
            if (wraps[plane] == minimum)
            {
               planePointer(
                  &cursor, plane, (DeceptusU16)((DeceptusU32)start[plane] + (DeceptusU32)minimum * surface.stride - SURFACE_WORDS)
               );
               wraps[plane] = 224;
            }
         }
      }
   }
   copperWrite(&cursor, 0xffff, 0xfffe);
}

ROOM_CODE void amigaOpeningVideoReset(void)
{
   DeceptusU8* memory;
   const DeceptusU8 *data, *record;
   DeceptusU32 size, start, end, index, cells, fixed, saved, mask_bytes, spare, extra, cache_size, minimum, resident_words, tables;
   DeceptusU8* cache_memory;
   DeceptusU16 clip;
   amigaOpeningVideoSuspend();
   graphics = amigaRoomGraphics();
   tiles = amigaRoomTiles();
   error = 0;
   if (!amigaScrollSurfaceInit(&surface, SURFACE_COLUMNS, SURFACE_HEIGHT, PLANES) || !tiles->bytes ||
       !amigaGraphicsPalette(graphics, palette) || !amigaGraphicsStormEntries(graphics, storm_entries, &storm_count))
   {
      error = 1;
      amiga_debug[30] = 6; /* failure site */
      return;
   }
   memcpy(lit_palette, palette, sizeof(lit_palette));
   lit_level = 0;
   memory = amigaRoomChipScratch(&size);
   cache_memory = amigaRoomScratch(&cache_size);
   amiga_debug[31] = size;
   mask_bytes = AMIGA_NATIVE_TILES_PER_BANK * AMIGA_NATIVE_MASK_BYTES;
   /* dictionary banks are cpu-read and prefer non-chip scratch; one cell can name four banks of each. */
   minimum = 4 * (AMIGA_NATIVE_BANK_BYTES + mask_bytes);
   /* the room's hardware frames already hold part of the sprite frame memory. */
   resident_words = ((graphics->hardware_size + 3) & ~3UL) / 2;
   sprite_cache_words =
      (DeceptusU16)(resident_words + MIN_SPRITE_CACHE_WORDS < SPRITE_FRAME_WORDS ? SPRITE_FRAME_WORDS - resident_words : MIN_SPRITE_CACHE_WORDS);
   fixed = NATIVE_SPRITE_BYTES + UI_MASK_BYTES + (DeceptusU32)sprite_cache_words * 2 + PLAIN_SLOTS_MIN * PLAIN_CELL_BYTES +
           MASKED_SLOTS_MIN * MASKED_CELL_BYTES +
           (cache_size < minimum ? minimum : 0);
   if (size < fixed + 8192)
   {
      amigaSystemReportMemory("Deceptus renderer scratch", fixed + 8192, 1);
      error = 1;
      amiga_debug[30] = 13; /* failure site */
      return;
   }
   saved = size - fixed;
   if (saved > MAX_SAVED_BYTES * PAGE_COUNT)
   {
      saved = MAX_SAVED_BYTES * PAGE_COUNT;
   }
   saved &= ~3UL;
   spare = size - fixed - saved;
   /* decoded bob frames: a flushed arena unpacks every visible frame again, so it takes a third of
      the spare Chip RAM before the cell caches. */
   extra = spare / 3 < SPRITE_ARENA_MAX - NATIVE_SPRITE_BYTES ? spare / 3 : SPRITE_ARENA_MAX - NATIVE_SPRITE_BYTES;
   extra &= ~3UL;
   spare -= extra;
   sprite_arena_bytes = NATIVE_SPRITE_BYTES + extra;
   sprite_entry_count = 0;
   measureReach();
   /* the bob slots' frame records belonged to the last room's frame table. */
   for (index = 0; index < BOB_CAPACITY; ++index)
   {
      bobs[index].resource = AMIGA_GRAPHICS_RESOURCES;
   }
   hardware_bob.resource = hardware_overlay.resource = AMIGA_GRAPHICS_RESOURCES;
   sprite_arena_used = 0;
   /* a new room starts without a box; its file came with the room. */
   box_lent_from = 0;
   box_page = BOX_NO_PAGE;
   box_template = 255;
   box_target = BOX_NO_PAGE;
   box_commit = 0;
   memset(box_palette_moves, 0, sizeof(box_palette_moves));
   memset(label_pictures, 0, sizeof(label_pictures));
   box_file = amigaRoomMessageBoxes(&box_file_bytes);
   /* blitter sources: ui text mask, decoded sprite frames and saved backgrounds stay in Chip RAM. */
   ui_mask = (DeceptusU16*)memory;
   memory += UI_MASK_BYTES;
   /* mirrored and composed hardware sprite frames: blitter sources. */
   sprite_cache = (DeceptusU16*)memory;
   memory += (DeceptusU32)sprite_cache_words * 2;
   ui_mask_valid = 0;
   for (index = 0; index < UI_BANDS; ++index)
   {
      ui_bands[index].mask = ui_mask + (DeceptusU32)index * UI_BAND_ROWS * UI_BAND_WORDS;
      ui_bands[index].room = UI_BAND_EMPTY;
   }
   sprite_pixels = (DeceptusU16*)memory;
   memory += sprite_arena_bytes;
   saved_capacity = (DeceptusU16)(saved / (2 * PAGE_COUNT));
   for (index = 0; index < PAGE_COUNT; ++index)
   {
      saved_pixels[index] = (DeceptusU16*)memory + (DeceptusU32)index * saved_capacity;
   }
   memory += (DeceptusU32)saved_capacity * 2 * PAGE_COUNT;
   /* composed cells turn repaints into blits and take most of the remaining Chip RAM; the dictionary
      banks only feed cell misses. one plain cell costs 128 bytes, one masked cell 256. */
   /* three fifths of the spare Chip RAM: two thirds plain cells, one third masked cells. */
   index = spare / 5 * 3 / 3 * 2 / PLAIN_CELL_BYTES;
   plain_cells.slots =
      (DeceptusU16)(PLAIN_SLOTS_MIN + (index < PLAIN_SLOTS_MAX - PLAIN_SLOTS_MIN ? index : PLAIN_SLOTS_MAX - PLAIN_SLOTS_MIN));
   index = spare / 5 * 3 / 3 / MASKED_CELL_BYTES;
   masked_cells.slots =
      (DeceptusU16)(MASKED_SLOTS_MIN + (index < MASKED_SLOTS_MAX - MASKED_SLOTS_MIN ? index : MASKED_SLOTS_MAX - MASKED_SLOTS_MIN));
   spare -= ((DeceptusU32)plain_cells.slots - PLAIN_SLOTS_MIN) * PLAIN_CELL_BYTES +
            ((DeceptusU32)masked_cells.slots - MASKED_SLOTS_MIN) * MASKED_CELL_BYTES;
   plain_cells.pixels = (DeceptusU16*)memory;
   memory += (DeceptusU32)plain_cells.slots * PLAIN_CELL_BYTES;
   masked_cells.pixels = (DeceptusU16*)memory;
   memory += (DeceptusU32)masked_cells.slots * MASKED_CELL_BYTES;
   /* the cell tables and the foreground cells around the player are cpu-only: non-chip scratch when
      it has room beside the minimum banks. */
   tables = sizeof(AmigaForegroundCell) * FOREGROUND_CACHE_SLOTS +
            ((DeceptusU32)tiles->cells + plain_cells.slots + tiles->masked + masked_cells.slots) * 2;
   if (cache_size >= minimum + tables)
   {
      foreground_cells = (AmigaForegroundCell*)cache_memory;
      cache_memory += tables;
      cache_size -= tables;
   }
   else if (spare >= tables)
   {
      foreground_cells = (AmigaForegroundCell*)memory;
      memory += tables;
      spare -= tables;
   }
   else
   {
      amigaSystemReportMemory("Deceptus cell tables", tables, 1);
      error = 1;
      amiga_debug[30] = 14; /* failure site */
      return;
   }
   plain_cells.slot_of = (DeceptusU16*)(foreground_cells + FOREGROUND_CACHE_SLOTS);
   plain_cells.owner = plain_cells.slot_of + tiles->cells;
   masked_cells.slot_of = plain_cells.owner + plain_cells.slots;
   masked_cells.owner = masked_cells.slot_of + tiles->masked;
   resetCells();
   forgetForegroundCells();
   /* the decoded-bank cache takes whichever scratch is larger; a minimal non-chip remainder must not
      strand the Chip RAM left over after the blitter buffers. */
   if (cache_size < minimum)
   {
      /* the Chip layout above reserved the minimum banks. */
      cache_memory = memory;
      cache_size = minimum + spare;
   }
   else if (spare > cache_size)
   {
      cache_memory = memory;
      cache_size = spare;
   }
   /* colour banks dominate scrolling cost: fill them first, then masks, then more colour banks. */
   index = (cache_size - minimum) / AMIGA_NATIVE_BANK_BYTES;
   color_cache.count = 4 + (DeceptusU16)(index < COLOR_SLOTS_FIRST - 4 ? index : COLOR_SLOTS_FIRST - 4);
   cache_size -= (DeceptusU32)color_cache.count * AMIGA_NATIVE_BANK_BYTES;
   index = (cache_size - 4 * mask_bytes) / mask_bytes;
   mask_cache.count = 4 + (DeceptusU16)(index < MASK_SLOTS_MAX - 4 ? index : MASK_SLOTS_MAX - 4);
   cache_size -= (DeceptusU32)mask_cache.count * mask_bytes;
   index = cache_size / AMIGA_NATIVE_BANK_BYTES;
   color_cache.count +=
      (DeceptusU16)(index < (DeceptusU32)(BANK_SLOTS_MAX - color_cache.count) ? index : BANK_SLOTS_MAX - color_cache.count);
   mask_cache.pixels = (DeceptusU16*)cache_memory;
   cache_memory += (DeceptusU32)mask_cache.count * mask_bytes;
   color_cache.pixels = (DeceptusU16*)cache_memory;
   for (index = 0; index < BANK_SLOTS_MAX; ++index)
   {
      color_cache.banks[index] = mask_cache.banks[index] = 65535U;
      color_cache.ages[index] = mask_cache.ages[index] = 0;
   }
   /* rawColorQuarter reads raw_colors by colour id unchecked. */
   if (tiles->colors > BANK_INDEX_MAX * AMIGA_NATIVE_TILES_PER_BANK)
   {
      error = 1;
      amiga_debug[30] = 15; /* failure site */
      return;
   }
   for (index = 0; index < BANK_INDEX_MAX; ++index)
   {
      raw_colors[index] = amigaTileArchiveRawBank(tiles, 0, (DeceptusU16)index);
      raw_masks[index] = amigaTileArchiveRawBank(tiles, 1, (DeceptusU16)index);
   }
   memset(color_cache.slot_of, 0, sizeof(color_cache.slot_of));
   memset(mask_cache.slot_of, 0, sizeof(mask_cache.slot_of));
   amiga_debug[31] = ((DeceptusU32)plain_cells.slots << 16) | masked_cells.slots; /* plain and masked cells */
   amiga_debug[29] = ((DeceptusU32)color_cache.count << 16) | ((DeceptusU32)mask_cache.count << 8) | (sprite_arena_bytes >> 10);
   memset(windows, 0, sizeof(windows));
   memset(copper_built, 0, sizeof(copper_built));
   memset(saved_counts, 0, sizeof(saved_counts));
   memset(saved_used, 0, sizeof(saved_used));
   memset(ui_counts, 0, sizeof(ui_counts));
   memset(previous_enabled, 0, sizeof(previous_enabled));
   memset(previous_frames, 0, sizeof(previous_frames));
   data = amigaRoomTileAnimations(&size);
   start = 8 + ((DeceptusU32)graphics->clip_count + 1) * 4;
   if (!data || size < start || data[0] != 'A' || data[1] != 'A' || data[2] != '0' || data[3] != '3' ||
       readWord(data + 4) != graphics->clip_count || graphics->clip_count > AMIGA_OPENING_CLIPS || readLong(data + 8))
   {
      error = 1;
      amiga_debug[30] = 8; /* failure site */
      return;
   }
   for (clip = 0; clip < graphics->clip_count; ++clip)
   {
      index = readLong(data + 8 + (DeceptusU32)clip * 4);
      end = readLong(data + 12 + (DeceptusU32)clip * 4);
      if (index > end || end > size - start || end - index < 10 || !amigaGraphicsClip(graphics, clip, &clips[clip].clip))
      {
         error = 1;
         amiga_debug[30] = 9; /* failure site */
         return;
      }
      record = data + start + index;
      clips[clip].column = (DeceptusI16)readWord(record);
      clips[clip].row = (DeceptusI16)readWord(record + 2);
      clips[clip].columns = readWord(record + 4);
      clips[clip].rows = readWord(record + 6);
      clips[clip].cells = record + 10;
      cells = (DeceptusU32)clips[clip].columns * clips[clip].rows;
      if (!cells || cells * clips[clip].clip.frames > 65535UL || readWord(record + 8) != clips[clip].clip.frames ||
          cells > (end - index - 10) / CLIP_CELL_BYTES / clips[clip].clip.frames ||
          cells * clips[clip].clip.frames * CLIP_CELL_BYTES != end - index - 10)
      {
         error = 1;
         amiga_debug[30] = 10; /* failure site */
         return;
      }
      for (index = 0; index < cells * clips[clip].clip.frames; ++index)
      {
         record = clips[clip].cells + index * CLIP_CELL_BYTES;
         if (!amigaTileArchiveValidNumber(tiles, readWord(record)))
         {
            error = 1;
            amiga_debug[30] = 11; /* failure site */
            return;
         }
      }
      clips[clip].total = clips[clip].cursor_start = 0;
      clips[clip].cursor_frame = 0;
      if (clips[clip].clip.durations)
      {
         record = graphics->world + clips[clip].clip.durations;
         for (index = 0; index < clips[clip].clip.frames; ++index)
         {
            if (!readWord(record + index * 2))
            {
               error = 1;
               amiga_debug[30] = 3; /* failure site */
               return;
            }
            clips[clip].total += readWord(record + index * 2);
         }
      }
   }
   if (readLong(data + 8 + (DeceptusU32)graphics->clip_count * 4) != size - start)
   {
      error = 1;
      amiga_debug[30] = 12; /* failure site */
      return;
   }
   pending_buffer = -1;
#if PAGE_COUNT > 2
   queued_buffer = -1;
#endif
#ifdef ROOM_IMAGE
   room_image_ready = 0;
#endif
   draw_buffer = 0;
   last_ticks = 65535U;
   spriteMirrorTable();
}

/* whether a band's text leaves clear what the box blit's shifter carries into the box: the screen
   pixels from the box's left edge to the next whole word, and those right of the box. */
static DeceptusU8 uiBandEdgesClear(const DeceptusRect* box, const DeceptusU16* rows)
{
   DeceptusU16 left_bits, right_bits, word, row;
   DeceptusI16 right;
   right = box->x + box->width - 1;
   left_bits = (box->x & 15) ? (DeceptusU16)(65535U >> (box->x & 15)) : 0;
   right_bits = (DeceptusU16)(65535U >> ((right & 15) + 1));
   word = (DeceptusU16)(right >> 4);
   for (row = 0; row < (DeceptusU16)box->height; ++row, rows += UI_BAND_WORDS)
   {
      if ((rows[box->x >> 4] & left_bits) || (rows[word] & right_bits) || rows[word + 1])
      {
         return 0;
      }
   }
   return 1;
}

/* the band holding a box's text: one rendered before for the same box in the same room, else a
   band no other shown box uses, rendered now. 0 if the text does not suit the box blit. */
static AmigaUiBand* uiBand(const DeceptusAdventure* game, DeceptusRect* rectangles, DeceptusU8 index, DeceptusU8 count)
{
   const DeceptusRect* box;
   AmigaUiBand* band;
   DeceptusU8 slot, other;
   box = &rectangles[index];
   for (slot = 0; slot < UI_BANDS; ++slot)
   {
      band = &ui_bands[slot];
      if (band->room == game->campaign.room_index && band->screen.x == box->x && band->screen.y == box->y &&
          band->screen.width == box->width && band->screen.height == box->height)
      {
         return band;
      }
   }
   for (slot = 0; slot < UI_BANDS; ++slot)
   {
      band = &ui_bands[slot];
      for (other = 0; other < count; ++other)
      {
         if ((other != index) && (band->room == game->campaign.room_index) && (band->screen.x == rectangles[other].x) &&
             (band->screen.y == rectangles[other].y) && (band->screen.width == rectangles[other].width) &&
             (band->screen.height == rectangles[other].height))
         {
            break;
         }
      }
      if (other == count)
      {
         break;
      }
   }
   if (slot == UI_BANDS)
   {
      return 0;
   }
   band = &ui_bands[slot];
   waitBlitter();
   memset(band->mask, 0, UI_BAND_ROWS * UI_BAND_WORDS * 2);
   amigaOpeningUiDrawMask(game, (DeceptusU8*)band->mask, UI_BAND_WORDS * 2, box->y, box->y + box->height, rectangles);
   band->screen = *box;
   band->room = uiBandEdgesClear(box, band->mask) ? game->campaign.room_index : UI_BAND_EMPTY;
   return band->room == UI_BAND_EMPTY ? 0 : band;
}

/* finds the bands of the gameplay ui's boxes when they change; 0 if the boxes do not suit them. */
static DeceptusU8 prepareUiMask(const DeceptusAdventure* game, DeceptusU16 signature)
{
   DeceptusRect rectangles[2];
   DeceptusU8 count, index;
   if (game->campaign.mode != DECEPTUS_CAMPAIGN_PLAYING)
   {
      return 0;
   }
   if (ui_mask_valid && ui_mask_signature == signature && ui_mask_room == game->campaign.room_index)
   {
      return 1;
   }
   ui_mask_valid = 0;
   count = amigaOpeningUiDrawMask(game, 0, UI_BAND_WORDS * 2, 0, 0, rectangles);
   if (count > UI_BANDS)
   {
      return 0;
   }
   for (index = 0; index < count; ++index)
   {
      if (rectangles[index].height > UI_BAND_ROWS || rectangles[index].x < 0 || rectangles[index].x + rectangles[index].width > 320)
      {
         return 0;
      }
   }
   for (index = 0; index < count; ++index)
   {
      ui_shown[index] = uiBand(game, rectangles, index, count);
      if (!ui_shown[index])
      {
         return 0;
      }
   }
   ui_band_count = count;
   ui_mask_signature = signature;
   ui_mask_room = game->campaign.room_index;
   ui_mask_valid = 1;
   return 1;
}

/* draws a ui box with its cached text in all five planes: one blit per plane clears the box and
   puts the text in, d = (box and text) or (c and not box). the box is the constant all-ones a word
   clipped by the edge masks; the barrel shifter moves the text by the camera's sub-word scroll. only
   the box's words are touched, and text bits shifted in from outside the box are masked away. */
static void blitUiBand(const AmigaUiBand* band)
{
   DeceptusU16 plane, offset, rows, count, available, last, words, shift;
   DeceptusI16 left, right, world_y;
   const DeceptusU16 *mask, *source;
   mask = band->mask;
   shift = (DeceptusU16)(camera_x & 15);
   left = camera_x + band->screen.x;
   right = left + band->screen.width - 1;
   words = (DeceptusU16)((right >> 4) - (left >> 4) + 1);
   world_y = camera_y + band->screen.y;
   /* a source-only read of a row's clear last word leaves zero in the shifter for the first line;
      every later line takes the bits right of the box, which are clear as well. */
   waitBlitter();
   blit_setup = 0;
   hardware->bltcon0 = SRCB;
   hardware->bltcon1 = 0;
   hardware->bltbpt = (APTR)(mask + UI_BAND_WORDS - 1);
   hardware->bltsize = (1 << 6) | 1;
   /* the mask word whose shifted pixels end in the box's first surface word. */
   mask += (left >> 4) - (camera_x >> 4);
   waitBlitter();
   hardware->bltcon0 = SRCB | SRCC | DEST | 0xca;
   hardware->bltcon1 = (DeceptusU16)(shift << 12);
   hardware->bltafwm = (DeceptusU16)(65535U >> (left & 15));
   hardware->bltalwm = (DeceptusU16)(65535U << (15 - (right & 15)));
   hardware->bltadat = 65535U;
   hardware->bltbmod = (DeceptusU16)((UI_BAND_WORDS - words) * 2);
   hardware->bltcmod = hardware->bltdmod = (DeceptusU16)((SURFACE_COLUMNS * PLANES - words) * 2);
   for (plane = 0; plane < PLANES; ++plane)
   {
      offset = amigaScrollSurfaceOffset(&surface, left >> 4, world_y, (DeceptusU8)plane);
      source = mask;
      rows = (DeceptusU16)band->screen.height;
      while (rows)
      {
         available = (DeceptusU16)((SURFACE_WORDS - 1 - offset) / (SURFACE_COLUMNS * PLANES) + 1);
         count = rows < available ? rows : available;
         waitBlitter();
         hardware->bltbpt = (APTR)source;
         hardware->bltcpt = pages[draw_buffer] + offset;
         hardware->bltdpt = pages[draw_buffer] + offset;
         hardware->bltsize = (count << 6) | words;
         last = offset + (count - 1) * SURFACE_COLUMNS * PLANES;
         repairGuardAfter(offset, last, words);
         source += (DeceptusU32)count * UI_BAND_WORDS;
         /* count never passes the ring end by more than one row: one subtraction wraps it. */
         last = (DeceptusU16)(offset + count * (SURFACE_COLUMNS * PLANES));
         offset = last >= SURFACE_WORDS ? (DeceptusU16)(last - SURFACE_WORDS) : last;
         rows -= count;
      }
   }
}

/* the open dialogue's page in the room's box file, or BOX_NO_PAGE when no box shows. the file's
   actions follow the room's interactions; a count that disagrees with the shared content means a
   stale file, and the plain surface box shows instead. */
static BOX_CODE DeceptusU16 messageBoxPage(const DeceptusAdventure* game)
{
   const DeceptusAdventureRoom* room;
   const AmigaBoxHeader* header;
   const DeceptusU16* actions;
   DeceptusU16 action, first;
   if ((game->campaign.mode != DECEPTUS_DIALOGUE && game->campaign.mode != DECEPTUS_NOTIFICATION) || !game->dialogue ||
       game->page >= game->dialogue->page_count || !box_file)
   {
      return BOX_NO_PAGE;
   }
   room = &game->definition->rooms[game->campaign.room_index];
   if (game->dialogue < room->interactions || game->dialogue >= room->interactions + room->interaction_count)
   {
      return BOX_NO_PAGE;
   }
   header = (const AmigaBoxHeader*)box_file;
   action = (DeceptusU16)(game->dialogue - room->interactions);
   if (action >= header->actions)
   {
      return BOX_NO_PAGE;
   }
   actions = (const DeceptusU16*)(box_file + sizeof(AmigaBoxHeader) + (DeceptusU32)header->templates * sizeof(AmigaBoxTemplate));
   first = actions[action];
   if (actions[action + 1] - first != game->dialogue->page_count || actions[action + 1] > header->pages)
   {
      return BOX_NO_PAGE;
   }
   return (DeceptusU16)(first + game->page);
}

/* lends the end of the sprite arena to the box: decoded frames there are dropped (the arena is a
   cache) and the arena keeps at least one frame's worth. */
static BOX_CODE DeceptusU8 lendBoxMemory(void)
{
   DeceptusU32 keep;
   DeceptusU16 index;
   if (box_lent_from)
   {
      return 1;
   }
   if (sprite_arena_bytes < NATIVE_SPRITE_BYTES + BOX_BLOCK_BYTES + 4)
   {
      return 0;
   }
   keep = (sprite_arena_bytes - BOX_BLOCK_BYTES) & ~3UL;
   /* blits may still read frames from the lent end. */
   waitBlitter();
   for (index = 0; index < sprite_entry_count;)
   {
      if (sprite_entries[index].start + sprite_entries[index].size > keep)
      {
         sprite_entries[index] = sprite_entries[--sprite_entry_count];
      }
      else
      {
         ++index;
      }
   }
   if (sprite_arena_used > keep)
   {
      sprite_arena_used = 0;
   }
   box_lent_from = sprite_arena_bytes;
   sprite_arena_bytes = keep;
   box_region = (DeceptusU16*)((DeceptusU8*)sprite_pixels + keep);
   box_staging = box_region + BOX_REGION_BYTES / 2;
   box_compose = box_staging + BOX_REGION_BYTES / 2;
   box_text = box_compose + BOX_TEXT_BYTES / 2;
   box_page = BOX_NO_PAGE;
   box_template = 255;
   staged_template = 255;
   return 1;
}

/* whether a list other than the one being built shows the box: it is on screen or waits to be. */
static BOX_CODE DeceptusU8 otherListShowsBox(void)
{
   DeceptusU8 page;
   for (page = nextPage(draw_buffer); page != draw_buffer; page = nextPage(page))
   {
      if (box_palette_moves[page])
      {
         return 1;
      }
   }
   return 0;
}

/* whether a list other than the one being built shows the banner picture. */
static DeceptusU8 otherListShowsLabel(void)
{
   DeceptusU8 page;
   for (page = nextPage(draw_buffer); page != draw_buffer; page = nextPage(page))
   {
      if (label_pictures[page])
      {
         return 1;
      }
   }
   return 0;
}

/* gives the memory back once no list that can still be on screen shows the box: the list being
   built does not, and neither does any other. */
static BOX_CODE void returnBoxMemory(void)
{
   if (box_lent_from && !otherListShowsBox())
   {
      sprite_arena_bytes = box_lent_from;
      box_lent_from = 0;
      box_page = BOX_NO_PAGE;
      box_template = 255;
   }
}

/* in the vertical blank: the composed text rows go into the region ahead of the beam, so no shown
   frame has a half-written box and the renderer never waits for the blank. */
static void commitBoxText(void)
{
   DeceptusU32* target;
   const DeceptusU32* source;
   DeceptusU16 count;
   target = (DeceptusU32*)(box_region + BOX_TEXT_OFFSET);
   source = (const DeceptusU32*)box_compose;
   for (count = BOX_TEXT_BYTES / 4; count; --count)
   {
      *target++ = *source++;
   }
   box_commit = 0;
}

/* the page's entry and its template in the box file, 0 when the file is broken. */
static ROOM_CODE const AmigaBoxPage* boxFilePage(DeceptusU16 page_id, const AmigaBoxTemplate** frame)
{
   const AmigaBoxHeader* header;
   const AmigaBoxPage* page;
   header = (const AmigaBoxHeader*)box_file;
   page = (const AmigaBoxPage*)(box_file + sizeof(AmigaBoxHeader) + (DeceptusU32)header->templates * sizeof(AmigaBoxTemplate) +
                                (((DeceptusU32)header->actions * 2 + 2 + 3) & ~3UL)) +
          page_id;
   if (page->template_id >= header->templates || page->offset + page->size > box_file_bytes)
   {
      return 0;
   }
   *frame = (const AmigaBoxTemplate*)(box_file + sizeof(AmigaBoxHeader)) + page->template_id;
   if ((*frame)->offset + (*frame)->size > box_file_bytes)
   {
      return 0;
   }
   return page;
}

#if AMIGA_BOX_TEXT_WORD != 1 || AMIGA_BOX_TEXT_WORDS + 1 != AMIGA_BOX_ROW_BYTES / 2
#error the text blits take a row's first word plus the mask's words
#endif
/* the text blit's minterms: a is the text mask, c the template. */
#define BOX_TEXT_SET (0xf0 | 0xaa)
#define BOX_TEXT_CLEAR (0xaa & ~0xf0)
/* copies whole region rows with the blitter: the rows of all planes are one blit of 21-word lines. */
static BOX_CODE void blitBoxRows(DeceptusU16* target, const DeceptusU16* source, DeceptusU16 rows)
{
   waitBlitter();
   blit_setup = 0;
   hardware->bltcon0 = SRCA | DEST | A_TO_D;
   hardware->bltcon1 = 0;
   hardware->bltafwm = hardware->bltalwm = 65535U;
   hardware->bltamod = hardware->bltdmod = 0;
   hardware->bltapt = (APTR)source;
   hardware->bltdpt = (APTR)target;
   hardware->bltsize = (DeceptusU16)(((rows * AMIGA_BOX_PLANES) << 6) | (AMIGA_BOX_ROW_BYTES / 2));
}

/* the text mask over the template's text rows in the staging copy, in the template's white, into
   target: one blit per plane, d = a or c where the white has the plane, else c and not a. a line is a
   row's 21 words; the mask's 20 words go to the last 20, the first word takes no mask bits. */
static BOX_CODE void composeBoxText(const AmigaBoxTemplate* frame, DeceptusU16* target)
{
   DeceptusU16 plane;
   waitBlitter();
   blit_setup = 0;
   hardware->bltcon1 = 0;
   hardware->bltafwm = 0;
   hardware->bltalwm = 65535U;
   /* each line reads the mask row's 20 words after the masked first word: back one word per row. */
   hardware->bltamod = (DeceptusU16)-2;
   hardware->bltcmod = hardware->bltdmod = (AMIGA_BOX_PLANES - 1) * AMIGA_BOX_ROW_BYTES;
   for (plane = 0; plane < AMIGA_BOX_PLANES; ++plane)
   {
      waitBlitter();
      hardware->bltcon0 = SRCA | SRCC | DEST | (((frame->text >> plane) & 1) ? BOX_TEXT_SET : BOX_TEXT_CLEAR);
      hardware->bltapt = (APTR)(box_text - 1);
      hardware->bltcpt = (APTR)(box_staging + BOX_TEXT_OFFSET + plane * (AMIGA_BOX_ROW_BYTES / 2));
      hardware->bltdpt = (APTR)(target + plane * (AMIGA_BOX_ROW_BYTES / 2));
      hardware->bltsize = (DeceptusU16)((AMIGA_BOX_TEXT_ROWS << 6) | (AMIGA_BOX_ROW_BYTES / 2));
   }
}

/* puts the composed page into the region. a first box is composed in the region itself: no list
   shows the region yet. a page with the shown template changes only its text rows, in the next
   vertical blank; a new template while a box shows is copied right after a blank, ahead of the beam,
   with the other lists' colours. */
static BOX_CODE void placeBoxPage(const AmigaBoxTemplate* frame, DeceptusU8 template_id)
{
   DeceptusU8 other, plane;
   if (box_page == BOX_NO_PAGE)
   {
      composeBoxText(frame, box_region + BOX_TEXT_OFFSET);
      box_template = template_id;
      return;
   }
   if (template_id == box_template)
   {
      /* the vertical blank copies the composed rows with the cpu. */
      waitBlitter();
      box_commit = 1;
      return;
   }
   waitFrame();
   for (other = nextPage(draw_buffer); other != draw_buffer; other = nextPage(other))
   {
      if (box_palette_moves[other])
      {
         for (plane = 1; plane < 16; ++plane)
         {
            box_palette_moves[other][(plane - 1) * 2] = frame->palette[plane];
         }
      }
   }
   blitBoxRows(box_region, box_staging, AMIGA_BOX_ROWS);
   blitBoxRows(box_region + BOX_TEXT_OFFSET, box_compose, AMIGA_BOX_TEXT_ROWS);
   box_template = template_id;
}

/* the open page's entry in the box file; a page other than the one being prepared starts its steps
   over, with a template decode first when the staging copy holds another template. */
static BOX_CODE const AmigaBoxPage* boxTargetPage(DeceptusU16 page_id, const AmigaBoxTemplate** frame)
{
   const AmigaBoxPage* page;
   page = boxFilePage(page_id, frame);
   if (page && (page_id != box_target))
   {
      box_target = page_id;
      box_step = 0;
      box_new_template = page->template_id != staged_template;
   }
   return page;
}

/* the page's frame template into the staging copy, unless it is there already. */
static BOX_CODE DeceptusU8 stageBoxTemplate(const AmigaBoxPage* page, const AmigaBoxTemplate* frame)
{
   if (page->template_id == staged_template)
   {
      return 1;
   }
   /* the shown region keeps its own copy, so the staging copy can change under a shown box; a
      blit may still read it. */
   waitBlitter();
   staged_template = 255;
   if (!amigaLz4Decode(box_file + frame->offset, frame->size, (DeceptusU8*)box_staging, BOX_REGION_BYTES))
   {
      return 0;
   }
   staged_template = page->template_id;
   return 1;
}

/* lends the box its memory before the picture's bobs take frames from the arena. */
static BOX_CODE void lendBoxMemoryAhead(const DeceptusAdventure* game)
{
   if (messageBoxPage(game) != BOX_NO_PAGE)
   {
      (void)lendBoxMemory();
   }
}

/* while the previous page waits to be shown: the template decode of the page's first step, which
   touches no page. the steps themselves still advance one per picture in prepareMessageBox, so the
   box shows in the same picture. */
static BOX_CODE void prepareMessageBoxAhead(const DeceptusAdventure* game)
{
   const AmigaBoxPage* page;
   const AmigaBoxTemplate* frame;
   DeceptusU16 page_id;
   page_id = messageBoxPage(game);
   if ((page_id == BOX_NO_PAGE) || !box_lent_from || (page_id == box_page) || box_commit)
   {
      return;
   }
   page = boxTargetPage(page_id, &frame);
   if (page && (box_step == 0) && box_new_template)
   {
      (void)stageBoxTemplate(page, frame);
   }
}

/* prepares the open page, one step per picture: a new template's frame is decoded, then the text is
   decoded and composed, then the page goes into the region. until then the region
   keeps the previous page, or no box shows while the first one is prepared. returns whether the
   region holds a page to show. */
static BOX_CODE DeceptusU8 prepareMessageBox(const DeceptusAdventure* game)
{
   const AmigaBoxPage* page;
   const AmigaBoxTemplate* frame;
   DeceptusU16 page_id;
   page_id = messageBoxPage(game);
   if (page_id == BOX_NO_PAGE)
   {
      box_target = BOX_NO_PAGE;
      /* the region stays lent until the vertical blank has copied the last text into it. */
      if (!box_commit)
      {
         returnBoxMemory();
      }
      return 0;
   }
   if (!lendBoxMemory())
   {
      return 0;
   }
   if ((page_id == box_page) || box_commit)
   {
      return box_page != BOX_NO_PAGE;
   }
   page = boxTargetPage(page_id, &frame);
   if (!page)
   {
      goto failed;
   }
   if ((box_step == 0) && box_new_template)
   {
      if (!stageBoxTemplate(page, frame))
      {
         goto failed;
      }
      box_step = 1;
   }
   else if (box_step < 2)
   {
      if (!stageBoxTemplate(page, frame))
      {
         goto failed;
      }
      /* a first box: the template goes into the region while the cpu decodes the text; the text
         follows in the next step, when the copy is done. */
      if (box_page == BOX_NO_PAGE)
      {
         blitBoxRows(box_region, box_staging, AMIGA_BOX_ROWS);
      }
      if (!amigaLz4Decode(box_file + page->offset, page->size, (DeceptusU8*)box_text, BOX_TEXT_MASK_BYTES))
      {
         goto failed;
      }
      if (box_page != BOX_NO_PAGE)
      {
         composeBoxText(frame, box_compose);
      }
      box_step = 2;
   }
   else
   {
      placeBoxPage(frame, page->template_id);
      box_palette = frame->palette;
      box_page = page_id;
      box_target = BOX_NO_PAGE;
   }
   return box_page != BOX_NO_PAGE;
failed:
   box_target = BOX_NO_PAGE;
   return box_page != BOX_NO_PAGE;
}

/* whether a box is wanted: shown, or being prepared (then the surface draws no box of its own). */
static DeceptusU8 messageBoxWanted(void)
{
   return box_visible || (box_target != BOX_NO_PAGE);
}

/* mirrors which boxes amigaOpeningUiDrawSurface places; equal signatures mean equal box layout. */
static DeceptusU16 uiSignature(const DeceptusAdventure* game)
{
   DeceptusU16 signature;
   signature = game->campaign.mode;
   if (game->room_label_ticks)
   {
      signature |= label_pictures[draw_buffer] ? 0x400 : 0x100;
   }
   if (game->prompt < game->definition->rooms[game->campaign.room_index].interaction_count)
   {
      signature |= 0x200;
   }
   return signature;
}

/* bobs left in place: a bob drawn on this page last time with the same frame at the same spot, wholly
   inside the page's window then and now, is still on the page, with the static foreground over it. it
   stays unless something else changes under or over it: a bob that is removed, moved or drawn anew
   overlapping it (they would be drawn out of order), or a repainted cell under it. that saves its
   background save, blit, foreground repair and restore - most room mechanisms stand still. */
static void bobBounds(const AmigaNativeBob* bob, DeceptusRect* bounds)
{
   bounds->x = bob->x;
   bounds->y = bob->y;
   bounds->width = (DeceptusI16)bob->graphic.width;
   bounds->height = (DeceptusI16)bob->graphic.height;
}

/* in whole 16-pixel columns: a bob's background is saved and restored a word wide. */
static DeceptusU8 rectanglesOverlap(const DeceptusRect* first, const DeceptusRect* second)
{
   return (first->y < second->y + second->height) && (second->y < first->y + first->height) &&
          (tileFloor(first->x) <= tileFloor(second->x + second->width - 1)) &&
          (tileFloor(second->x) <= tileFloor(first->x + first->width - 1));
}

/* inside the window this picture paints: the one markRectangle uses. */
static DeceptusU8 isWhollyResident(const DeceptusRect* bounds)
{
   DeceptusI16 left, top;
   left = (DeceptusI16)((tileFloor(camera_x) - 1) * 16);
   top = (DeceptusI16)(tileFloor(camera_y) * 16);
   return (bounds->x >= left) && (bounds->y >= top) && (bounds->x + bounds->width <= left + SURFACE_COLUMNS * 16) &&
          (bounds->y + bounds->height <= top + TILE_ROWS * 16);
}

static DeceptusU8 isSameBob(const AmigaSavedBob* saved, const AmigaNativeBob* bob)
{
   return (saved->resource == bob->resource) && (saved->bounds.x == bob->x) && (saved->bounds.y == bob->y) &&
          (((saved->flags & SAVED_FLIP) != 0) == (bob->graphic.flip != 0));
}

static void keepBob(DeceptusU8 page, DeceptusU16 entry, DeceptusU16 index)
{
   saved_bobs[page][entry].flags |= SAVED_MATCHED;
   bobs[index].kept = (DeceptusU8)(entry + 1);
}

static void releaseBob(DeceptusU8 page, AmigaNativeBob* bob)
{
   saved_bobs[page][bob->kept - 1].flags &= (DeceptusU8)~SAVED_MATCHED;
   bob->kept = 0;
}

/* what changes on the page this picture: its entries no bob stays in (removed, moved or drawn anew) and
   the bobs drawn anew. a kept bob found to overlap one is drawn after all and joins both lists. */
typedef struct AmigaBobChanges
{
   DeceptusU8 gone[BOB_CAPACITY], drawn[BOB_CAPACITY];
   DeceptusU16 gone_count, drawn_count;
   /* where the kept bobs still have to be checked from: a pass checks them against every change before
      it, so the next one only against those added meanwhile. the item bob never changes. */
   DeceptusU16 gone_from, drawn_from;
   DeceptusU8 check_item;
} AmigaBobChanges;

/* rectanglesOverlap with bounds' columns worked out once; other's x, y, width and height. */
static DeceptusU8 overlapsColumns(
   const DeceptusRect* bounds, DeceptusI16 left, DeceptusI16 right, DeceptusI16 x, DeceptusI16 y, DeceptusI16 width, DeceptusI16 height
)
{
   return (bounds->y < y + height) && (y < bounds->y + bounds->height) && (left <= tileFloor(x + width - 1)) && (tileFloor(x) <= right);
}

/* a kept bob must not overlap anything drawn or removed this picture: releasing one can expose another. */
static KEPT_BOB_CODE DeceptusU8 overlapsChange(DeceptusU8 page, const DeceptusRect* bounds, const AmigaBobChanges* changes)
{
   const DeceptusRect* other;
   const AmigaNativeBob* bob;
   DeceptusU16 index;
   DeceptusI16 left, right;
   left = tileFloor(bounds->x);
   right = tileFloor(bounds->x + bounds->width - 1);
   for (index = changes->gone_from; index < changes->gone_count; ++index)
   {
      other = &saved_bobs[page][changes->gone[index]].bounds;
      if (overlapsColumns(bounds, left, right, other->x, other->y, other->width, other->height))
      {
         return 1;
      }
   }
   for (index = changes->drawn_from; index < changes->drawn_count; ++index)
   {
      bob = &bobs[changes->drawn[index]];
      if (overlapsColumns(bounds, left, right, bob->x, bob->y, (DeceptusI16)bob->graphic.width, (DeceptusI16)bob->graphic.height))
      {
         return 1;
      }
   }
   return changes->check_item &&
          overlapsColumns(bounds, left, right, item_bob.x, item_bob.y, (DeceptusI16)item_bob.graphic.width, (DeceptusI16)item_bob.graphic.height);
}

/* a page's list holds the bobs left in place, then the drawn ones, each run in the order of this picture's
   list from its end: a scene that changed little lists them alike, so each bob is looked for just past the
   last match in each run. a bob found nowhere near is drawn, which is always right. */
#define MATCH_REACH 4

static KEPT_BOB_CODE DeceptusU8 matchInRun(DeceptusU8 page, DeceptusU16* cursor, DeceptusU16 end, DeceptusU16 index)
{
   const AmigaSavedBob* saved;
   DeceptusU16 entry, last;
   last = (DeceptusU16)(*cursor + MATCH_REACH < end ? *cursor + MATCH_REACH : end);
   for (entry = *cursor; entry < last; ++entry)
   {
      saved = &saved_bobs[page][entry];
      if ((saved->flags & SAVED_RESIDENT) && isSameBob(saved, &bobs[index]))
      {
         keepBob(page, entry, index);
         *cursor = (DeceptusU16)(entry + 1);
         return 1;
      }
   }
   return 0;
}

/* for page, the page drawn next. */
static KEPT_BOB_CODE void findKeptBobs(DeceptusU8 page)
{
   AmigaBobChanges changes;
   AmigaSavedBob* saved;
   DeceptusRect bounds;
   DeceptusU16 entry, index, count, in_place, in_place_cursor, drawn_cursor, gone_start, drawn_start;
   DeceptusU8 released;
   count = saved_counts[page];
   in_place = 0;
   for (entry = 0; entry < count; ++entry)
   {
      saved = &saved_bobs[page][entry];
      saved->flags &= (DeceptusU8)~(SAVED_MATCHED | SAVED_RESIDENT);
      if (saved->flags & SAVED_IN_PLACE)
      {
         in_place = (DeceptusU16)(entry + 1);
      }
      if (windows[page].valid && (saved->flags & SAVED_WHOLE) && isWhollyResident(&saved->bounds))
      {
         saved->flags |= SAVED_RESIDENT;
      }
   }
   in_place_cursor = 0;
   drawn_cursor = in_place;
   for (index = bob_count; index; --index)
   {
      if (!matchInRun(page, &in_place_cursor, in_place, (DeceptusU16)(index - 1)))
      {
         (void)matchInRun(page, &drawn_cursor, count, (DeceptusU16)(index - 1));
      }
   }
   changes.gone_count = changes.drawn_count = 0;
   for (entry = 0; entry < count; ++entry)
   {
      if (!(saved_bobs[page][entry].flags & SAVED_MATCHED))
      {
         changes.gone[changes.gone_count++] = (DeceptusU8)entry;
      }
   }
   for (index = 0; index < bob_count; ++index)
   {
      if (!bobs[index].kept)
      {
         changes.drawn[changes.drawn_count++] = (DeceptusU8)index;
      }
   }
   changes.gone_from = changes.drawn_from = 0;
   changes.check_item = item_bob_used;
   do
   {
      released = 0;
      gone_start = changes.gone_count;
      drawn_start = changes.drawn_count;
      for (index = 0; index < bob_count; ++index)
      {
         if (!bobs[index].kept)
         {
            continue;
         }
         bobBounds(&bobs[index], &bounds);
         if (overlapsChange(page, &bounds, &changes))
         {
            changes.gone[changes.gone_count++] = (DeceptusU8)(bobs[index].kept - 1);
            changes.drawn[changes.drawn_count++] = (DeceptusU8)index;
            releaseBob(page, &bobs[index]);
            released = 1;
         }
      }
      changes.gone_from = gone_start;
      changes.drawn_from = drawn_start;
      changes.check_item = 0;
   } while (released);
}

static DeceptusU8 isRectangleDirty(const DeceptusRect* rectangle)
{
   DeceptusI16 x, y, left, top, right, bottom, column, row;
   column = (DeceptusI16)(tileFloor(camera_x) - 1);
   row = tileFloor(camera_y);
   left = (DeceptusI16)(tileFloor(rectangle->x) - column);
   top = (DeceptusI16)(tileFloor(rectangle->y) - row);
   right = (DeceptusI16)(tileFloor(rectangle->x + rectangle->width - 1) - column);
   bottom = (DeceptusI16)(tileFloor(rectangle->y + rectangle->height - 1) - row);
   for (y = top; y <= bottom; ++y)
   {
      for (x = left; x <= right; ++x)
      {
         if (dirty[y * SURFACE_COLUMNS + x])
         {
            return 1;
         }
      }
   }
   return 0;
}

/* the page's drawn list after the restore: the kept bobs first, with no saved background. */
static KEPT_BOB_CODE void listKeptBobs(void)
{
   AmigaSavedBob* saved;
   DeceptusU16 index;
   for (index = bob_count; index--;)
   {
      if (!bobs[index].kept)
      {
         continue;
      }
      saved = &saved_bobs[draw_buffer][saved_counts[draw_buffer]];
      bobBounds(&bobs[index], &saved->bounds);
      saved->resource = bobs[index].resource;
      saved->flags = (DeceptusU8)(SAVED_WHOLE | SAVED_IN_PLACE | (bobs[index].graphic.flip ? SAVED_FLIP : 0));
      saved->bob = (DeceptusU8)index;
      bobs[index].kept = (DeceptusU8)(++saved_counts[draw_buffer]);
   }
}

/* once every cell to repaint is marked: a kept bob over one is drawn after all, its whole area repainted
   first; drawing it can in turn overlap another kept bob. */
static KEPT_BOB_CODE void releaseDirtyKeptBobs(void)
{
   AmigaSavedBob *saved, *other;
   DeceptusU16 entry, test;
   DeceptusU8 released;
   do
   {
      released = 0;
      for (entry = 0; entry < saved_counts[draw_buffer]; ++entry)
      {
         saved = &saved_bobs[draw_buffer][entry];
         if (!isRectangleDirty(&saved->bounds))
         {
            continue;
         }
         markRectangle(&saved->bounds, 0, 1);
         bobs[saved->bob].kept = 0;
         for (test = 0; test < saved_counts[draw_buffer]; ++test)
         {
            other = &saved_bobs[draw_buffer][test];
            if ((test != entry) && rectanglesOverlap(&saved->bounds, &other->bounds))
            {
               markRectangle(&other->bounds, 0, 1);
            }
         }
         /* the last entry takes its place. */
         *saved = saved_bobs[draw_buffer][--saved_counts[draw_buffer]];
         if (entry < saved_counts[draw_buffer])
         {
            bobs[saved->bob].kept = (DeceptusU8)(entry + 1);
         }
         released = 1;
         break;
      }
   } while (released);
}

/* the static foreground and the foreground clips over the cells the picture listed. */
static void paintForegroundList(void)
{
   DeceptusU16 count, index;
   DeceptusI16 x, y, column, row;
   const AmigaTileClip *clip, *end;
   const DeceptusU8* cell;
   column = windows[draw_buffer].column;
   row = windows[draw_buffer].row;
   end = clips + graphics->clip_count;
   for (count = 0; count < foreground_count; ++count)
   {
      index = foreground_list[count];
      y = (DeceptusI16)(index / SURFACE_COLUMNS);
      x = (DeceptusI16)(index - y * SURFACE_COLUMNS);
      x += column;
      y += row;
      if ((foreground_dirty[index] == 2) && (x >= 0) && (y >= 0) && (x < (DeceptusI16)tiles->columns) && (y < (DeceptusI16)tiles->rows))
      {
         numberedTile(x, y, amigaTileArchiveForegroundId(tiles, (DeceptusU16)x, (DeceptusU16)y));
      }
      if (!clipCovered(1, x, y))
      {
         continue;
      }
      /* walked by pointer: indexing the clip array cost a multiply per clip and cell. */
      for (clip = clips; clip != end; ++clip)
      {
         if (clip->enabled && clip->clip.plane)
         {
            cell = clipCell(clip, x, y, clip->frame);
            if (cell)
            {
               clipTile(x, y, cell);
            }
         }
      }
   }
}

static DeceptusU16 familyEnd(DeceptusU16 family)
{
   return family + 1 < DECEPTUS_SPRITE_FAMILY_COUNT ? amiga_sprite_families[family + 1] : AMIGA_GRAPHICS_RESOURCES;
}

/* while a room loads the screen stays black: the room's bob frames are decoded now, as far as the
   arena holds them without evicting one. decoding a frame on first sight cost a shown picture up to
   3000 lines (unpacking, widening and mirroring a large frame). a room's frames often fill the arena several
   times over, so every family's first frames are chosen before any family's later ones (an animation's
   resting loop comes first; in resource order one family could fill the arena alone), unmirrored
   before mirrored. they are decoded in reverse, so the ring, which evicts from its start, gives up
   the later choices first. */
static LOADING_CODE void decodeRoomFramesWhileLoading(void)
{
   AmigaGraphicsSprite graphic;
   DeceptusU16 chosen[SPRITE_ENTRIES];
   DeceptusU32 size, used;
   DeceptusU16 count, entries, step, steps, family, resource;
   DeceptusU8 flip;
   steps = 0;
   for (family = 0; family < DECEPTUS_SPRITE_FAMILY_COUNT; ++family)
   {
      if (familyEnd(family) - amiga_sprite_families[family] > steps)
      {
         steps = familyEnd(family) - amiga_sprite_families[family];
      }
   }
   used = sprite_arena_used;
   entries = sprite_entry_count;
   count = 0;
   for (flip = 0; flip < 2; ++flip)
   {
      for (step = 0; step < steps; ++step)
      {
         for (family = 0; family < DECEPTUS_SPRITE_FAMILY_COUNT; ++family)
         {
            resource = amiga_sprite_families[family] + step;
            if ((resource >= familyEnd(family)) || !amigaGraphicsAcceptedSpriteInfo(graphics, resource, flip, &graphic) ||
                graphic.hardware)
            {
               continue;
            }
            size = amigaGraphicsSpriteFrameBytes(&graphic);
            if ((size > NATIVE_SPRITE_BYTES) || (entries + 1 >= SPRITE_ENTRIES) || (used + size > sprite_arena_bytes) ||
                residentBobPixels(&graphic))
            {
               continue;
            }
            chosen[count++] = (DeceptusU16)(resource | (flip ? 0x8000U : 0));
            used += size;
            ++entries;
         }
      }
   }
   while (count)
   {
      resource = chosen[--count];
      if (amigaGraphicsAcceptedSpriteInfo(graphics, resource & 0x7fffU, (DeceptusU8)(resource >> 15), &graphic))
      {
         (void)bobPixels(&graphic);
      }
   }
}

/* while a room loads the screen stays black: the other page gets the same background and foreground
   now, so the room's first shown picture does not paint every cell again (up to 8 frames). bobs and
   the ui are left to that page's first draw, which finds nothing of them to restore. */
static LOADING_CODE void paintOtherPageWhileLoading(void)
{
   DeceptusU16 index;
   DeceptusU8 drawn;
   drawn = draw_buffer;
   for (draw_buffer = nextPage(drawn); draw_buffer != drawn; draw_buffer = nextPage(draw_buffer))
   {
      windows[draw_buffer].valid = 0;
      if (amigaScrollSurfaceVisitBlocks(&surface, &windows[draw_buffer], camera_x, camera_y, paintBlock, 0))
      {
         /* the same window as the drawn page: its foreground list holds every cell to repaint, and
            repainting a masked cell over the same base gives the same pixels. */
         paintForegroundList();
         for (index = 0; index < graphics->clip_count; ++index)
         {
            previous_frames[draw_buffer][index] = clips[index].frame;
            previous_enabled[draw_buffer][index] = clips[index].enabled;
         }
      }
      repairGuard(0, 0);
   }
}

DeceptusU8 amigaOpeningVideoDraw(const DeceptusAdventure* game, const DeceptusFrame* frame)
{
   DeceptusU16 index, count, signature, run_end;
#ifdef AMIGA_PERFCOUNT
   DeceptusU32 draw_started;
#endif
   DeceptusRect kept;
   DeceptusI16 x, y;
   AmigaSavedBob* saved;
   if (error)
   {
      return 0;
   }
   if (!active)
   {
      loading = 1;
      amigaSystemRemoveVerticalBlankServer();
      amigaSystemTakeDisplay(verticalBlank, blank_copper);
      active = 1;
      blit_setup = 0;
#ifdef ROOM_IMAGE
      if (!room_image_ready)
      {
         fillRoomImage();
      }
#endif
   }
   if (windows[draw_buffer].valid && game->campaign.mode != DECEPTUS_CAMPAIGN_PLAYING && last_ticks == game->campaign.engine.ticks &&
       last_mode == game->campaign.mode && last_selection == game->selection && last_page == game->page && last_flags == game->flags &&
       last_dialogue == game->dialogue && last_prompt == game->prompt && last_label == (game->room_label_ticks != 0) &&
       (messageBoxPage(game) == box_page))
   {
      waitShowFrame();
      return 1;
   }
   AMIGA_PERF(phase_mark = draw_started = beamStamp();)
   /* work that touches no page runs before waiting for the previous page to be shown: the
      camera, the animation clocks and the object list. */
#ifndef ROOM_IMAGE
   camera_step_x = (DeceptusI16)(frame->camera_x - camera_x);
   camera_step_y = (DeceptusI16)(frame->camera_y - camera_y);
#endif
   camera_x = frame->camera_x;
   camera_y = frame->camera_y;
   camera_column = tileFloor(camera_x);
   camera_row = tileFloor(camera_y);
   updateClips(game);
   lendBoxMemoryAhead(game);
   item_bob_used = 0;
   overlay_used = 0;
   bob_requests.next = bob_requests.front = bobs;
   bob_requests.hardware_used = 0;
   bob_requests.camera_x = camera_x;
   bob_requests.camera_y = camera_y;
   if (!deceptusAppearanceVisit(game, frame, &amiga_appearance_definition, &animation, amigaRequestBob, &bob_requests))
   {
      return 0;
   }
   bob_count = (DeceptusU16)(bob_requests.next - bobs);
   front_bob_count = (DeceptusU16)(bob_requests.front - bobs);
   hardware_used = bob_requests.hardware_used;
   AMIGA_PERF(amigaPerfPhase(11);)
   /* touches no page: while the previous page still waits to be shown. */
   findKeptBobs(nextPage(draw_buffer));
   if (nextPageBusy())
   {
      prepareMessageBoxAhead(game);
   }
#ifdef ROOM_IMAGE
   /* with the room image nothing needs composing ahead. */
   if (!room_image_ready && nextPageBusy())
   {
      AmigaScrollWindow ahead;
      ahead = windows[nextPage(draw_buffer)];
      (void)amigaScrollSurfaceVisit(&surface, &ahead, camera_x, camera_y, warmTile, 0);
   }
#else
   if (nextPageBusy())
   {
      warmScrollCells();
   }
#endif
   while (nextPageBusy())
   {
   }
   __asm__ volatile("" ::: "memory");
   AMIGA_PERF(phaseEnd(0);)
   draw_buffer = nextPage(draw_buffer);
   while (dirty_count)
   {
      dirty[dirty_list[--dirty_count]] = 0;
   }
   while (foreground_count)
   {
      foreground_dirty[foreground_list[--foreground_count]] = 0;
   }
   while (saved_counts[draw_buffer])
   {
      saved = &saved_bobs[draw_buffer][--saved_counts[draw_buffer]];
      if (saved->flags & SAVED_MATCHED)
      {
         continue;
      }
      if (saved->flags & SAVED_IN_PLACE)
      {
         markRectangle(&saved->bounds, 0, 1);
         continue;
      }
      /* saved pixels already contain the foreground. */
      copyRows(saved->offset, saved_pixels[draw_buffer] + saved->pixels, saved->width, saved->rows, 1);
   }
   saved_used[draw_buffer] = 0;
   listKeptBobs();
   AMIGA_PERF(amigaPerfPhase(13);) /* bob restore */
   if (!amigaScrollSurfaceVisitBlocks(&surface, &windows[draw_buffer], camera_x, camera_y, paintBlock, 0))
   {
      return 0;
   }
   AMIGA_PERF(phaseEnd(1);)
   /* the banner shows from its own picture; while another list still shows another room's banner
      it is drawn into the page instead. */
   label_pictures[draw_buffer] =
      amigaOpeningUiRoomLabelShown(game) ? amigaRoomLabelPicture(game, (DeceptusU8)!otherListShowsLabel()) : 0;
   amigaOpeningUiSetRoomLabelOverlay(label_pictures[draw_buffer] != 0);
   signature = uiSignature(game);
   for (index = 0; index < ui_counts[draw_buffer]; ++index)
   {
      /* the same ui layout moves with the camera; only what it uncovered needs tiles again. */
      kept = previous_ui[draw_buffer][index];
      kept.x += camera_x - ui_camera_x[draw_buffer];
      kept.y += camera_y - ui_camera_y[draw_buffer];
      if (signature == ui_signature[draw_buffer])
      {
         markUncovered(&previous_ui[draw_buffer][index], &kept);
      }
      else
      {
         markRectangle(&previous_ui[draw_buffer][index], 0, 1);
      }
   }
   markAnimatedCells();
   releaseDirtyKeptBobs();
   for (count = 0; count < dirty_count; count = run_end)
   {
      /* marks come from rectangles: neighbours later in the list paint as one run. */
      index = dirty_list[count];
      y = (DeceptusI16)(index / SURFACE_COLUMNS);
      x = (DeceptusI16)(index - y * SURFACE_COLUMNS);
      for (run_end = count + 1; run_end < dirty_count && dirty_list[run_end] == index + (run_end - count) &&
                                x + (DeceptusI16)(run_end - count) < SURFACE_COLUMNS;
           ++run_end)
      {
      }
      /* paintRun marks the cells a foreground clip covers itself. */
      paintRun(
         0, windows[draw_buffer].column + x, windows[draw_buffer].column + x + (DeceptusI16)(run_end - count), windows[draw_buffer].row + y
      );
   }
   /* cpu-painted cells may touch the ring start; bob saves can read across the guard. */
   repairGuard(0, 0);
   AMIGA_PERF(phaseEnd(2);)
   AMIGA_PERF(amigaPerfPhase(11);)
   for (index = bob_count; index; --index)
   {
      if (!bobs[index - 1].kept)
      {
         drawBob(&bobs[index - 1]);
      }
   }
   AMIGA_PERF(amigaPerfPhase(12);)
   /* the cpu restores foreground over cells the last bob blit may still be writing. */
   waitBlitter();
   AMIGA_PERF(phaseEnd(3);)
   paintForegroundList();
   waitBlitter();
   AMIGA_PERF(phaseEnd(4);)
   ui_signature[draw_buffer] = signature;
   ui_camera_x[draw_buffer] = camera_x;
   ui_camera_y[draw_buffer] = camera_y;
   box_visible = prepareMessageBox(game);
   amigaOpeningUiSetDialogueOverlay(messageBoxWanted());
   if (prepareUiMask(game, signature))
   {
      /* the bands are the boxes: each blit clears its box and draws the text. */
      for (index = 0; index < ui_band_count; ++index)
      {
         blitUiBand(ui_shown[index]);
         previous_ui[draw_buffer][index] = ui_shown[index]->screen;
         previous_ui[draw_buffer][index].x += camera_x;
         previous_ui[draw_buffer][index].y += camera_y;
      }
      ui_counts[draw_buffer] = ui_band_count;
   }
   else
   {
      ui_counts[draw_buffer] = amigaOpeningUiDrawSurface(
         game, (DeceptusU8*)pages[draw_buffer], &surface, camera_x, camera_y, clearRectangle, previous_ui[draw_buffer]
      );
   }
   if (item_bob_used)
   {
      drawBob(&item_bob);
   }
   AMIGA_PERF(phaseEnd(5);)
   repairGuard(0, 0);
   if (error)
   {
      return 0;
   }
   AMIGA_PERF(amigaPerfPhase(14);) /* guard repair (waits for the blitter) */
   prepareSprites();
   AMIGA_PERF(amigaPerfPhase(15);) /* hardware sprites */
   prepareStorm(game);
   prepareCopper();
   AMIGA_PERF(phaseEnd(6);)
   AMIGA_PERF(amiga_phase_debug[7] += phase_mark - draw_started;)
   AMIGA_PERF(++amiga_phase_debug[8];)
   if (loading)
   {
      paintOtherPageWhileLoading();
      decodeRoomFramesWhileLoading();
   }
   loading = 0;
   /* the page's sprite lines are blitted; they must be complete before the page shows. */
   waitBlitter();
   __asm__ volatile("" ::: "memory");
#if PAGE_COUNT > 2
   if (pending_buffer >= 0)
   {
      /* the vertical blank moves it up once the pending page shows. */
      queued_show_at = requested_show;
      __asm__ volatile("" ::: "memory");
      queued_buffer = draw_buffer;
   }
   else
   {
      show_at = requested_show;
      __asm__ volatile("" ::: "memory");
      pending_buffer = draw_buffer;
   }
#else
   show_at = requested_show;
   pending_buffer = draw_buffer;
#endif
   last_ticks = game->campaign.engine.ticks;
   last_flags = game->flags;
   last_mode = game->campaign.mode;
   last_selection = game->selection;
   last_page = game->page;
   last_prompt = game->prompt;
   last_dialogue = game->dialogue;
   last_label = game->room_label_ticks != 0;
   return 1;
}
