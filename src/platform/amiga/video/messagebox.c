#include <hardware/blit.h>
#include <stddef.h>
#include <string.h>
#include "../system/lz4.h"
#include "messagebox.h"
#include "rooms.h"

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
DeceptusU16* box_palette_moves[PAGE_COUNT];
static DeceptusU8 box_template = 255;
static const DeceptusU16* box_palette;
DeceptusU16 box_page = BOX_NO_PAGE;
DeceptusU8 box_visible;
/* the page being prepared (BOX_NO_PAGE: none), the step it reached and the template decoded in the
   staging copy (255: none). a page is prepared over several pictures, one step each, so no picture
   carries a whole page's decoding and copying: the game is paused while a box shows. */
static DeceptusU16 box_target = BOX_NO_PAGE;
static DeceptusU8 box_step, staged_template = 255;
/* the page being prepared needs a template decode first. */
static DeceptusU8 box_new_template;
/* set when the composed text rows wait for the vertical blank to be copied into the shown region. */
volatile DeceptusU8 box_commit;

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
BOX_CODE void boxCopper(DeceptusU16** cursor, const DeceptusU16* start, DeceptusU16* wraps, DeceptusU16 delay)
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

/* the open dialogue's page in the room's box file, or BOX_NO_PAGE when no box shows. the file's
   actions follow the room's interactions; a count that disagrees with the shared content means a
   stale file, and the plain surface box shows instead. */
BOX_CODE DeceptusU16 messageBoxPage(const DeceptusAdventure* game)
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
void commitBoxText(void)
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
BOX_CODE void lendBoxMemoryAhead(const DeceptusAdventure* game)
{
   if (messageBoxPage(game) != BOX_NO_PAGE)
   {
      (void)lendBoxMemory();
   }
}

/* while the previous page waits to be shown: the template decode of the page's first step, which
   touches no page. the steps themselves still advance one per picture in prepareMessageBox, so the
   box shows in the same picture. */
BOX_CODE void prepareMessageBoxAhead(const DeceptusAdventure* game)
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
BOX_CODE DeceptusU8 prepareMessageBox(const DeceptusAdventure* game)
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
DeceptusU8 messageBoxWanted(void)
{
   return box_visible || (box_target != BOX_NO_PAGE);
}

/* a new room starts without a box; its file came with the room. */
ROOM_CODE void resetMessageBox(void)
{
   box_lent_from = 0;
   box_page = BOX_NO_PAGE;
   box_template = 255;
   box_target = BOX_NO_PAGE;
   box_commit = 0;
   memset(box_palette_moves, 0, sizeof(box_palette_moves));
   box_file = amigaRoomMessageBoxes(&box_file_bytes);
}
