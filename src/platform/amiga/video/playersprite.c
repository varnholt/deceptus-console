#include <hardware/blit.h>
#include "../system/perfcount.h"
#include "arith.h"
#include "playersprite.h"

DeceptusU16 sprite_dma[PAGE_COUNT][SPRITE_PAIRS * 2][(SPRITE_LINES + 2) * 2] CHIP;
DeceptusU16 null_sprite[2] CHIP;
AmigaNativeBob hardware_bob, hardware_overlay;
DeceptusU8 overlay_used;
DeceptusU8 hardware_used, hardware_shown[PAGE_COUNT];

/* hardware sprite frames arrive in channel words (per channel: two words per line) in Chip RAM, so a
   right-facing frame is shown from there; a left-facing one is mirrored once into a small ring
   cache. showing a frame is a copy of its visible lines plus position words. the player composed
   with a worn item is cached the same way, so the item is drawn into his lines only when that pair
   of frames first appears at that distance. the room's frames and the cache share SPRITE_FRAME_WORDS
   (tools/build_amiga_opening.py budgets the same). */
#define SPRITE_CACHE_ENTRIES 64
DeceptusU16* sprite_cache;
static AmigaSpriteFrame sprite_frames[SPRITE_CACHE_ENTRIES];
static DeceptusU16 sprite_frame_count, sprite_cache_used;
DeceptusU16 sprite_cache_words;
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

ROOM_CODE void spriteMirrorTable(void)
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
DeceptusU16* findCachedSprite(const AmigaSpriteFrame* key)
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

/* the channel words of a frame whose rows are exactly pairs words wide: in place when it faces
   right, else mirrored into the ring on a miss. */
const DeceptusU16* spriteFrame(const AmigaGraphicsSprite* graphic, DeceptusU16 pairs)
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

void spriteBlit(const DeceptusU16* source, DeceptusU16* destination, DeceptusU16 lines)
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

/* lives in room scratch beside the cell tables: static memory is short at startup. */
AmigaForegroundCell* foreground_cells;

void forgetForegroundCells(void)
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
__attribute__((noinline)) void hideSpriteBehindForeground(DeceptusI16 x, DeceptusI16 y, DeceptusU16 lines, DeceptusU16 pairs)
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
__attribute__((noinline)) void hideSpriteBehindBobs(DeceptusI16 x, DeceptusI16 y, DeceptusU16 lines, DeceptusU16 pairs)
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


/* copies the player's visible lines (two words each) into the channels, one blit per channel;
   composed lines start empty when the item is drawn over them, and so do columns beside him. */
void blitPlayerLines(const AmigaNativeBob* bob, const DeceptusU16* frame, const AmigaSpriteLayout* layout, DeceptusU8 composing)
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

/* keeps the lines just composed, when none were clipped away. */
__attribute__((optimize("Os"))) void storeComposedLines(const AmigaSpriteFrame* key, const AmigaSpriteLayout* layout)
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
