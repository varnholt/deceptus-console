#include "roomgfx.h"
#include <stdio.h>
#include <string.h>
#include "dos_limits.h"

#define HEADER_BYTES 64

/* one buffer for every room, the size of the largest: DJGPP's allocator rounds a block up to a power of
   two and does not merge freed blocks, so loading rooms of changing size would use up a 4 MB machine. */
static DeceptusU8 buffer[DOS_ROOM_GRAPHICS_BYTES];

typedef struct __attribute__((packed)) FileHeader
{
   char magic[4];
   DeceptusU16 width, height, columns, rows, tile_count, resource_count, clip_count, storm_count;
   DeceptusU32 palette, storm, light, tiles, opaque, background, foreground, clips, sprites, sprite_pixels, size;
} FileHeader;

typedef char header_layout[(sizeof(FileHeader) == HEADER_BYTES && sizeof(RoomClip) == 28 && sizeof(RoomSprite) == 16) ? 1 : -1];

static DeceptusU8 inside(const FileHeader* header, DeceptusU32 offset, DeceptusU32 bytes)
{
   return offset <= header->size && bytes <= header->size - offset;
}

static DeceptusU8 validate(const FileHeader* header, DeceptusU32 size)
{
   DeceptusU32 cells;
   cells = (DeceptusU32)header->columns * header->rows;
   return memcmp(header->magic, "DG01", 4) == 0 && header->size == size && header->columns * 8U == header->width &&
          header->rows * 8U == header->height && header->tile_count && inside(header, header->palette, 768) &&
          inside(header, header->storm, header->storm_count) && inside(header, header->light, 256UL * ROOMGFX_LIGHT_LEVELS) &&
          inside(header, header->tiles, (DeceptusU32)header->tile_count * ROOMGFX_TILE_BYTES) &&
          inside(header, header->opaque, header->tile_count) && inside(header, header->background, cells * 2) &&
          inside(header, header->foreground, cells * 2) &&
          inside(header, header->clips, (DeceptusU32)header->clip_count * sizeof(RoomClip)) &&
          inside(header, header->sprites, (DeceptusU32)header->resource_count * sizeof(RoomSprite)) &&
          inside(header, header->sprite_pixels, 0);
}

/* every map entry names an existing tile, every clip and sprite lies inside the file. */
static DeceptusU8 validateContent(const RoomGraphics* graphics)
{
   DeceptusU32 index, cells, frame_cells;
   const RoomClip* clip;
   const RoomSprite* sprite;
   const DeceptusU16* map;
   cells = (DeceptusU32)graphics->columns * graphics->rows;
   for (index = 0; index < cells; ++index)
   {
      if (graphics->background[index] >= graphics->tile_count || graphics->foreground[index] >= graphics->tile_count)
      {
         return 0;
      }
   }
   for (index = 0; index < graphics->clip_count; ++index)
   {
      clip = &graphics->clips[index];
      if ((clip->x & 7) || (clip->y & 7) || (clip->width & 7) || (clip->height & 7) || clip->x < 0 || clip->y < 0 ||
          clip->x + clip->width > graphics->width || clip->y + clip->height > graphics->height || !clip->frame_count ||
          (!clip->durations && !clip->frame_ticks))
      {
         return 0;
      }
      frame_cells = (DeceptusU32)(clip->width / 8) * (clip->height / 8);
      if (clip->map > graphics->size || frame_cells * clip->frame_count * 2 > graphics->size - clip->map ||
          (clip->durations && (clip->durations > graphics->size || clip->frame_count * 2UL > graphics->size - clip->durations)))
      {
         return 0;
      }
      map = (const DeceptusU16*)(graphics->data + clip->map);
      for (cells = 0; cells < frame_cells * clip->frame_count; ++cells)
      {
         if (map[cells] >= graphics->tile_count)
         {
            return 0;
         }
      }
   }
   for (index = 0; index < graphics->resource_count; ++index)
   {
      sprite = &graphics->sprites[index];
      if (sprite->width && (graphics->sprite_pixels + sprite->pixels > graphics->data + graphics->size ||
                            (DeceptusU32)sprite->width * sprite->height >
                               (DeceptusU32)(graphics->data + graphics->size - graphics->sprite_pixels) - sprite->pixels))
      {
         return 0;
      }
   }
   return 1;
}

void roomGraphicsRelease(RoomGraphics* graphics)
{
   memset(graphics, 0, sizeof(*graphics));
}

DeceptusU8 roomGraphicsLoad(RoomGraphics* graphics, DeceptusU8 room)
{
   char path[32];
   FILE* file;
   long size;
   const FileHeader* header;
   roomGraphicsRelease(graphics);
   sprintf(path, "GFX\\ROOM%02u.GFX", (unsigned)room);
   file = fopen(path, "rb");
   if (!file)
   {
      return 0;
   }
   if (fseek(file, 0, SEEK_END) || (size = ftell(file)) < HEADER_BYTES || (unsigned long)size > sizeof(buffer) || fseek(file, 0, SEEK_SET))
   {
      fclose(file);
      return 0;
   }
   graphics->data = buffer;
   if (fread(graphics->data, 1, (size_t)size, file) != (size_t)size)
   {
      fclose(file);
      roomGraphicsRelease(graphics);
      return 0;
   }
   fclose(file);
   header = (const FileHeader*)graphics->data;
   if (!validate(header, (DeceptusU32)size))
   {
      roomGraphicsRelease(graphics);
      return 0;
   }
   graphics->size = (DeceptusU32)size;
   graphics->width = header->width;
   graphics->height = header->height;
   graphics->columns = header->columns;
   graphics->rows = header->rows;
   graphics->tile_count = header->tile_count;
   graphics->resource_count = header->resource_count;
   graphics->clip_count = header->clip_count;
   graphics->storm_count = header->storm_count;
   graphics->palette = graphics->data + header->palette;
   graphics->storm = graphics->data + header->storm;
   graphics->light = graphics->data + header->light;
   graphics->tiles = graphics->data + header->tiles;
   graphics->opaque = graphics->data + header->opaque;
   graphics->background = (const DeceptusU16*)(graphics->data + header->background);
   graphics->foreground = (const DeceptusU16*)(graphics->data + header->foreground);
   graphics->clips = (const RoomClip*)(graphics->data + header->clips);
   graphics->sprites = (const RoomSprite*)(graphics->data + header->sprites);
   graphics->sprite_pixels = graphics->data + header->sprite_pixels;
   if (!validateContent(graphics))
   {
      roomGraphicsRelease(graphics);
      return 0;
   }
   return 1;
}

const RoomSprite* roomGraphicsSprite(const RoomGraphics* graphics, DeceptusU16 resource)
{
   const RoomSprite* sprite;
   if (resource >= graphics->resource_count)
   {
      return 0;
   }
   sprite = &graphics->sprites[resource];
   return sprite->width ? sprite : 0;
}
