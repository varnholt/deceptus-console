#include "graphics.h"
#include <stddef.h>
#include <string.h>
#include "../system/wordlz.h"
#include "amiga_native_assets.h"

/* a frame record (tools/amiga_native_assets.py): the resource word, then the frame as the renderer
   uses it, an AmigaGraphicsSprite facing right, read in place (the table starts at an even address),
   and an unused word. */
#define SPRITE_RECORD_BYTES AMIGA_GRAPHICS_RECORD_BYTES
#define RECORD_FRAME 2
#define RECORD_UNUSED 26

/* the records hold the structure's big-endian image. */
typedef char FrameRecordLayout[(offsetof(AmigaGraphicsSprite, trim_x) == 0 && offsetof(AmigaGraphicsSprite, flip_trim_x) == 2 &&
                                offsetof(AmigaGraphicsSprite, trim_y) == 4 && offsetof(AmigaGraphicsSprite, width) == 6 &&
                                offsetof(AmigaGraphicsSprite, height) == 8 && offsetof(AmigaGraphicsSprite, row_bytes) == 10 &&
                                offsetof(AmigaGraphicsSprite, offset) == 12 && offsetof(AmigaGraphicsSprite, bytes) == 16 &&
                                offsetof(AmigaGraphicsSprite, flip) == 20 && offsetof(AmigaGraphicsSprite, hardware) == 21 &&
                                offsetof(AmigaGraphicsSprite, empty) == 22 && sizeof(AmigaGraphicsSprite) == 24 &&
                                RECORD_FRAME + sizeof(AmigaGraphicsSprite) == RECORD_UNUSED)
                                  ? 1
                                  : -1];

static DeceptusU16 readWord(const DeceptusU8* bytes)
{
   return (DeceptusU16)((DeceptusU16)bytes[0] << 8) | bytes[1];
}

static DeceptusU32 readLong(const DeceptusU8* bytes)
{
   return ((DeceptusU32)readWord(bytes) << 16) | readWord(bytes + 2);
}

static DeceptusU8 worldRange(const AmigaGraphics* graphics, DeceptusU32 offset, DeceptusU32 size)
{
   return offset <= graphics->world_size && size <= graphics->world_size - offset;
}

DeceptusU8 amigaGraphicsInit(AmigaGraphics* graphics, const DeceptusU8* world, DeceptusU32 world_size, const AmigaGraphicsFrames* frames)
{
   DeceptusU16 index, resource;
   AmigaGraphicsSprite sprite;
   memset(graphics, 0, sizeof(*graphics));
   if (!world || !frames->sprites || (world_size < 48) || (world[0] != 'A') || (world[1] != 'N') || (world[2] != '0') ||
       (world[3] != '4') || (frames->first_size > frames->sprite_size) || ((frames->first_size < frames->sprite_size) && !frames->tail) ||
       (frames->hardware_size && !frames->hardware) || (readLong(world + 44) != frames->sprite_size))
   {
      return 0;
   }
   graphics->world = world;
   graphics->sprites = frames->sprites;
   graphics->world_size = world_size;
   graphics->sprite_size = frames->sprite_size;
   graphics->sprite_first_size = frames->first_size;
   graphics->sprite_tail = frames->tail;
   graphics->hardware_frames = frames->hardware;
   graphics->hardware_size = frames->hardware_size;
   graphics->sprite_count = readWord(world + 10);
   graphics->clip_count = readWord(world + 12);
   graphics->palette = readLong(world + 16);
   graphics->clips = readLong(world + 36);
   graphics->sprite_table = readLong(world + 40);
   if ((graphics->sprite_count > AMIGA_GRAPHICS_RESOURCES) || (((DeceptusU32)world | graphics->sprite_table) & 1) || !worldRange(graphics, graphics->palette, 64) ||
       !worldRange(graphics, graphics->sprite_table, (DeceptusU32)graphics->sprite_count * SPRITE_RECORD_BYTES) ||
       !worldRange(graphics, graphics->clips, (DeceptusU32)graphics->clip_count * 26))
   {
      return 0;
   }
   memset(graphics->resources, 255, sizeof(graphics->resources));
   for (index = 0; index < graphics->sprite_count; ++index)
   {
      resource = readWord(world + graphics->sprite_table + (DeceptusU32)index * SPRITE_RECORD_BYTES);
      if (resource >= AMIGA_GRAPHICS_RESOURCES || graphics->resources[resource] != 65535U)
      {
         return 0;
      }
      graphics->resources[resource] = index;
      if (!amigaGraphicsSpriteInfo(graphics, resource, 0, &sprite) || !amigaGraphicsSpriteInfo(graphics, resource, 1, &sprite))
      {
         return 0;
      }
   }
   return 1;
}

DeceptusU8 amigaGraphicsPalette(const AmigaGraphics* graphics, DeceptusU16* palette)
{
   DeceptusU8 index;
   if (!worldRange(graphics, graphics->palette, 64))
   {
      return 0;
   }
   for (index = 0; index < 32; ++index)
   {
      palette[index] = readWord(graphics->world + graphics->palette + index * 2);
      if (palette[index] > 4095)
      {
         return 0;
      }
   }
   return 1;
}

DeceptusU8 amigaGraphicsClip(const AmigaGraphics* graphics, DeceptusU16 index, AmigaGraphicsClip* clip)
{
   const DeceptusU8* bytes;
   if (index >= graphics->clip_count || !worldRange(graphics, graphics->clips, ((DeceptusU32)index + 1) * 26))
   {
      return 0;
   }
   bytes = graphics->world + graphics->clips + (DeceptusU32)index * 26;
   clip->bounds.x = (DeceptusI16)readWord(bytes);
   clip->bounds.y = (DeceptusI16)readWord(bytes + 2);
   clip->bounds.width = (DeceptusI16)readWord(bytes + 4);
   clip->bounds.height = (DeceptusI16)readWord(bytes + 6);
   clip->frames = readWord(bytes + 8);
   clip->frame_ticks = readWord(bytes + 10);
   clip->required_flags = readWord(bytes + 12);
   clip->forbidden_flags = readWord(bytes + 14);
   clip->plane = bytes[16];
   clip->durations = readLong(bytes + 18);
   clip->map = readLong(bytes + 22);
   return clip->bounds.width > 0 && clip->bounds.height > 0 && !(clip->bounds.x & 7) && !(clip->bounds.y & 7) &&
          !(clip->bounds.width & 7) && !(clip->bounds.height & 7) && clip->frames && clip->plane <= 1 &&
          (clip->frame_ticks || clip->durations) &&
          (!clip->durations || worldRange(graphics, clip->durations, (DeceptusU32)clip->frames * 2));
}

static const DeceptusU8* spriteRecord(const AmigaGraphics* graphics, DeceptusU16 index)
{
   return graphics->world + graphics->sprite_table + (DeceptusU32)index * SPRITE_RECORD_BYTES;
}

static void decodeSpriteRecord(const DeceptusU8* record, DeceptusU8 flip, AmigaGraphicsSprite* sprite)
{
   memcpy(sprite, record + RECORD_FRAME, sizeof(*sprite));
   sprite->flip = flip;
}

DeceptusU8 amigaGraphicsSpriteInfo(const AmigaGraphics* graphics, DeceptusU16 resource, DeceptusU8 flip, AmigaGraphicsSprite* sprite)
{
   const DeceptusU8* record;
   DeceptusU32 size;
   DeceptusU16 index;
   if (resource >= AMIGA_GRAPHICS_RESOURCES)
   {
      return 0;
   }
   index = graphics->resources[resource];
   if ((index >= graphics->sprite_count) ||
       !worldRange(graphics, graphics->sprite_table, ((DeceptusU32)index + 1) * SPRITE_RECORD_BYTES))
   {
      return 0;
   }
   record = spriteRecord(graphics, index);
   decodeSpriteRecord(record, 0, sprite);
   /* frames are stored unmirrored (facing 0) and mirrored when cached. */
   if ((readWord(record + RECORD_UNUSED) != 0) || sprite->flip || (sprite->hardware > 1) || (sprite->empty > 1) ||
       (sprite->hardware && sprite->empty) || record[RECORD_FRAME + sizeof(*sprite) - 1] ||
       (sprite->row_bytes != (DeceptusU16)(((sprite->width + 15) / 16 + 1) * 2)))
   {
      return 0;
   }
   sprite->flip = flip;
   /* hardware frames lie in their own payload. */
   size = sprite->hardware ? graphics->hardware_size : graphics->sprite_size;
   return sprite->bytes && sprite->width && sprite->height && (sprite->width <= 256) && (sprite->height <= 256) &&
          (sprite->offset <= size) && (sprite->bytes <= size - sprite->offset);
}

const DeceptusU8* amigaGraphicsFrameRecords(const AmigaGraphics* graphics)
{
   return graphics->world + graphics->sprite_table + RECORD_FRAME;
}

/* a frame record amigaGraphicsInit accepted, without repeating its checks: the per-picture path. */
DeceptusU8 amigaGraphicsAcceptedSpriteInfo(const AmigaGraphics* graphics, DeceptusU16 resource, DeceptusU8 flip, AmigaGraphicsSprite* sprite)
{
   DeceptusU16 index;
   index = graphics->resources[resource];
   if (index == 65535U)
   {
      return 0;
   }
   decodeSpriteRecord(spriteRecord(graphics, index), flip, sprite);
   return 1;
}

/* the stored bytes of a frame, which lie in either resource bank; 0 when out of range. */
static const DeceptusU8* spriteSource(const AmigaGraphics* graphics, const AmigaGraphicsSprite* sprite)
{
   if ((sprite->offset > graphics->sprite_size) || (sprite->bytes > graphics->sprite_size - sprite->offset))
   {
      return 0;
   }
   if (sprite->offset < graphics->sprite_first_size)
   {
      return sprite->bytes <= graphics->sprite_first_size - sprite->offset ? graphics->sprites + sprite->offset : 0;
   }
   return graphics->sprite_tail ? graphics->sprite_tail + (sprite->offset - graphics->sprite_first_size) : 0;
}

const DeceptusU16* amigaGraphicsHardwareFrame(const AmigaGraphics* graphics, const AmigaGraphicsSprite* sprite)
{
   DeceptusU32 bytes;
   /* two words per line in each of two channels per 16-pixel column. */
   bytes = (DeceptusU32)(sprite->row_bytes - 2) * 4 * sprite->height;
   if (!sprite->hardware || (sprite->bytes != bytes) || (sprite->offset & 1) || (sprite->offset > graphics->hardware_size) ||
       (bytes > graphics->hardware_size - sprite->offset))
   {
      return 0;
   }
   return graphics->hardware_frames + sprite->offset / 2;
}

DeceptusU8 amigaGraphicsSpriteDecode(
   const AmigaGraphics* graphics,
   const AmigaGraphicsSprite* sprite,
   DeceptusU8* destination,
   DeceptusU32 capacity
)
{
   DeceptusU32 size, compact;
   DeceptusU16 row, words, index;
   DeceptusU16 *output, *first;
   DeceptusU8* tail;
   const DeceptusU16* input;
   size = (DeceptusU32)sprite->row_bytes * sprite->height * AMIGA_NATIVE_PLANES * 2;
   compact = (DeceptusU32)(sprite->row_bytes - 2) * sprite->height * (AMIGA_NATIVE_PLANES + 1);
   tail = destination + size - compact;
   /* frames are stored without the blitter's zero shift word and with one mask plane. decode them
      into the tail of the frame, then widen rows front to back. the output never overtakes the
      unread input: the tail starts h * ((planes - 1) * words + planes + 1) words ahead, a pixel row
      closes the gap by one word and a mask row by planes * words - words + 1, which leaves at least
      (planes - 1) * words + 1 words before the last mask row's input. a mask row's later copies
      repeat its first widened copy, never the input they may overwrite. */
   if ((size > capacity) || (sprite->row_bytes & 1) || ((DeceptusU32)destination & 1) ||
       !amigaGraphicsSpriteCompact(graphics, sprite, tail, compact))
   {
      return 0;
   }
   words = sprite->row_bytes / 2;
   input = (const DeceptusU16*)tail;
   output = (DeceptusU16*)destination;
   for (row = sprite->height * AMIGA_NATIVE_PLANES; row; --row)
   {
      for (index = words - 1; index; --index)
      {
         *output++ = *input++;
      }
      *output++ = 0;
   }
   for (row = sprite->height; row; --row)
   {
      first = output;
      for (index = words - 1; index; --index)
      {
         *output++ = *input++;
      }
      *output++ = 0;
      for (index = (DeceptusU16)(words * (AMIGA_NATIVE_PLANES - 1)); index; --index)
      {
         *output++ = *first++;
      }
   }
   return 1;
}

DeceptusU32 amigaGraphicsSpriteCompact(
   const AmigaGraphics* graphics,
   const AmigaGraphicsSprite* sprite,
   DeceptusU8* destination,
   DeceptusU32 capacity
)
{
   DeceptusU32 compact;
   const DeceptusU8* source;
   compact = (DeceptusU32)(sprite->row_bytes - 2) * sprite->height * (AMIGA_NATIVE_PLANES + 1);
   source = spriteSource(graphics, sprite);
   if ((compact > capacity) || !source)
   {
      return 0;
   }
   return amigaWordLzDecode(source, sprite->bytes, destination, compact) ? compact : 0;
}

static DeceptusU8 reverseByte(DeceptusU8 value)
{
   value = (DeceptusU8)((value >> 4) | (value << 4));
   value = (DeceptusU8)(((value & 204) >> 2) | ((value & 51) << 2));
   return (DeceptusU8)(((value & 170) >> 1) | ((value & 85) << 1));
}

/* mirrored frames are flipped once when decoded; a table keeps that to one load per byte. */
static DeceptusU8 reversed[256];
static DeceptusU8 reversed_ready;

void amigaGraphicsSpriteFlip(DeceptusU8* pixels, const AmigaGraphicsSprite* sprite)
{
   DeceptusU16 row, left, right, bytes;
   DeceptusU8 first, last, shift;
   if (!reversed_ready)
   {
      for (row = 0; row < 256; ++row)
      {
         reversed[row] = reverseByte((DeceptusU8)row);
      }
      reversed_ready = 1;
   }
   bytes = (sprite->width + 7) / 8;
   shift = (DeceptusU8)(bytes * 8 - sprite->width);
   for (row = 0; row < sprite->height * AMIGA_NATIVE_PLANES * 2; ++row)
   {
      for (left = 0; left < (bytes + 1) / 2; ++left)
      {
         right = bytes - left - 1;
         first = pixels[left];
         last = pixels[right];
         pixels[left] = reversed[last];
         pixels[right] = reversed[first];
      }
      if (shift)
      {
         for (left = 0; left < bytes; ++left)
         {
            pixels[left] = (DeceptusU8)((pixels[left] << shift) | (pixels[left + 1] >> (8 - shift)));
         }
      }
      pixels += sprite->row_bytes;
   }
}

DeceptusU8 amigaGraphicsStormEntries(const AmigaGraphics* graphics, DeceptusU8* entries, DeceptusU8* count)
{
   DeceptusU32 list;
   DeceptusU16 length;
   DeceptusU8 index;
   list = graphics->palette + 64;
   if (!worldRange(graphics, list, 2))
   {
      return 0;
   }
   length = readWord(graphics->world + list);
   if ((length > 32) || !worldRange(graphics, list + 2, length))
   {
      return 0;
   }
   for (index = 0; index < length; ++index)
   {
      entries[index] = graphics->world[list + 2 + index];
      if (entries[index] > 31)
      {
         return 0;
      }
   }
   *count = (DeceptusU8)length;
   return 1;
}
