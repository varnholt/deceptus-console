#include "renderer.h"
#include <string.h>
#include "deceptus/appearance.h"
#include "deceptus/thunderstorm.h"
#include "dos_content.h"
#include "ui.h"

#define COLUMNS (RENDERER_WIDTH / 8 + 1)
#define ROWS (RENDERER_HEIGHT / 8 + 1)
#define CLIP_CAPACITY 128
#define SPRITE_CAPACITY 96
#define WHITE 255

typedef struct Sprite
{
   const RoomSprite* frame;
   DeceptusI16 x, y;
   DeceptusU8 flip;
} Sprite;

typedef struct SpriteList
{
   Sprite sprites[SPRITE_CAPACITY];
   DeceptusU16 count;
   Sprite item;
   DeceptusU8 item_used, overflow;
} SpriteList;

static DeceptusU8 picture[RENDERER_WIDTH * RENDERER_HEIGHT];
static const RoomGraphics* graphics;
static DeceptusU32 clip_totals[CLIP_CAPACITY];
static DeceptusU16 clip_frames[CLIP_CAPACITY];
static DeceptusU8 clip_enabled[CLIP_CAPACITY];
/* the cells of the visible window, after the animations replaced theirs. */
static DeceptusU16 background_cells[ROWS][COLUMNS];
static DeceptusU16 foreground_cells[ROWS][COLUMNS];
static DeceptusU8 palette[768];
static DeceptusU8 palette_changed;
static DeceptusU8 lit_level;
static DeceptusPlayerAnimation animation = DECEPTUS_PLAYER_ANIMATION_INITIALIZER;
static SpriteList sprites;

void rendererRoom(const RoomGraphics* room)
{
   DeceptusU16 index, frame;
   const DeceptusU16* durations;
   graphics = room;
   memcpy(palette, graphics->palette, sizeof(palette));
   palette_changed = 1;
   lit_level = 0;
   for (index = 0; index < graphics->clip_count && index < CLIP_CAPACITY; ++index)
   {
      clip_totals[index] = 0;
      if (graphics->clips[index].durations)
      {
         durations = (const DeceptusU16*)(graphics->data + graphics->clips[index].durations);
         for (frame = 0; frame < graphics->clips[index].frame_count; ++frame)
         {
            clip_totals[index] += durations[frame];
         }
      }
   }
}

const DeceptusU8* rendererPicture(void)
{
   return picture;
}

/* thunderstormoverlay.cpp lights only the sky: the converter gave the sky its own entries. */
static void updateStorm(const DeceptusAdventure* game)
{
   DeceptusU8 level, index, entry, channel;
   if (!graphics->storm_count)
   {
      return;
   }
   level = thunderstormLevel(&game->thunderstorm);
   if (level == lit_level)
   {
      return;
   }
   lit_level = level;
   for (index = 0; index < graphics->storm_count; ++index)
   {
      entry = graphics->storm[index];
      for (channel = 0; channel < 3; ++channel)
      {
         palette[entry * 3 + channel] = thunderstormChannel(graphics->palette[entry * 3 + channel], 63, level);
      }
   }
   palette_changed = 1;
}

const DeceptusU8* rendererPaletteChange(void)
{
   if (!palette_changed)
   {
      return 0;
   }
   palette_changed = 0;
   return palette;
}

/* each animation's frame at the game's tick, and whether the game's state shows it. */
static void updateClips(const DeceptusAdventure* game)
{
   const RoomClip* clip;
   const DeceptusU16* durations;
   DeceptusU32 phase;
   DeceptusU16 index, frame, flags;
   flags = deceptusAdventurePresentationFlags(game);
   for (index = 0; index < graphics->clip_count && index < CLIP_CAPACITY; ++index)
   {
      clip = &graphics->clips[index];
      clip_enabled[index] = (flags & clip->required_flags) == clip->required_flags && !(flags & clip->forbidden_flags);
      if (!clip->durations)
      {
         clip_frames[index] = (DeceptusU16)((game->campaign.engine.ticks / clip->frame_ticks) % clip->frame_count);
         continue;
      }
      durations = (const DeceptusU16*)(graphics->data + clip->durations);
      phase = clip_totals[index] ? game->campaign.engine.ticks % clip_totals[index] : 0;
      for (frame = 0; frame + 1 < clip->frame_count && phase >= durations[frame]; ++frame)
      {
         phase -= durations[frame];
      }
      clip_frames[index] = frame;
   }
}

static DeceptusI16 floorCell(DeceptusI16 value)
{
   return (DeceptusI16)(value >= 0 ? value / 8 : -((7 - value) / 8));
}

/* the window's cells from the maps, then each shown animation's cells in place of theirs. */
static void collectCells(DeceptusI16 first_column, DeceptusI16 first_row)
{
   DeceptusI16 row, column, world_row, world_column, clip_column, clip_row, clip_columns, clip_rows;
   DeceptusU16 index;
   DeceptusU32 cell;
   const RoomClip* clip;
   const DeceptusU16* map;
   for (row = 0; row < ROWS; ++row)
   {
      world_row = (DeceptusI16)(first_row + row);
      for (column = 0; column < COLUMNS; ++column)
      {
         world_column = (DeceptusI16)(first_column + column);
         if (world_row < 0 || world_column < 0 || world_row >= (DeceptusI16)graphics->rows || world_column >= (DeceptusI16)graphics->columns)
         {
            background_cells[row][column] = 0;
            foreground_cells[row][column] = 0;
            continue;
         }
         cell = (DeceptusU32)world_row * graphics->columns + (DeceptusU32)world_column;
         background_cells[row][column] = graphics->background[cell];
         foreground_cells[row][column] = graphics->foreground[cell];
      }
   }
   for (index = 0; index < graphics->clip_count && index < CLIP_CAPACITY; ++index)
   {
      if (!clip_enabled[index])
      {
         continue;
      }
      clip = &graphics->clips[index];
      clip_columns = (DeceptusI16)(clip->width / 8);
      clip_rows = (DeceptusI16)(clip->height / 8);
      map = (const DeceptusU16*)(graphics->data + clip->map) + (DeceptusU32)clip_frames[index] * clip_columns * clip_rows;
      for (clip_row = 0; clip_row < clip_rows; ++clip_row)
      {
         row = (DeceptusI16)(clip->y / 8 + clip_row - first_row);
         if (row < 0 || row >= ROWS)
         {
            continue;
         }
         for (clip_column = 0; clip_column < clip_columns; ++clip_column)
         {
            column = (DeceptusI16)(clip->x / 8 + clip_column - first_column);
            if (column < 0 || column >= COLUMNS)
            {
               continue;
            }
            if (clip->plane)
            {
               foreground_cells[row][column] = map[clip_row * clip_columns + clip_column];
            }
            else
            {
               background_cells[row][column] = map[clip_row * clip_columns + clip_column];
            }
         }
      }
   }
}

static void drawTile(DeceptusU16 number, DeceptusI16 x, DeceptusI16 y, DeceptusU8 masked)
{
   const DeceptusU8 *tile, *source;
   DeceptusU8* destination;
   DeceptusI16 left, right, top, bottom, row, column;
   tile = graphics->tiles + (DeceptusU32)number * ROOMGFX_TILE_BYTES;
   left = (DeceptusI16)(x < 0 ? -x : 0);
   right = (DeceptusI16)(x + 8 > RENDERER_WIDTH ? RENDERER_WIDTH - x : 8);
   top = (DeceptusI16)(y < 0 ? -y : 0);
   bottom = (DeceptusI16)(y + 8 > RENDERER_HEIGHT ? RENDERER_HEIGHT - y : 8);
   if (left >= right || top >= bottom)
   {
      return;
   }
   masked = (DeceptusU8)(masked && !graphics->opaque[number]);
   for (row = top; row < bottom; ++row)
   {
      source = tile + row * 8;
      destination = picture + (DeceptusI32)(y + row) * RENDERER_WIDTH + x;
      if (masked)
      {
         for (column = left; column < right; ++column)
         {
            if (source[column])
            {
               destination[column] = source[column];
            }
         }
      }
      else if (left == 0 && right == 8)
      {
         ((DeceptusU32*)destination)[0] = ((const DeceptusU32*)source)[0];
         ((DeceptusU32*)destination)[1] = ((const DeceptusU32*)source)[1];
      }
      else
      {
         memcpy(destination + left, source + left, (size_t)(right - left));
      }
   }
}

static void drawLayer(DeceptusU16 (*cells)[COLUMNS], DeceptusI16 offset_x, DeceptusI16 offset_y, DeceptusU8 masked)
{
   DeceptusI16 row, column;
   for (row = 0; row < ROWS; ++row)
   {
      for (column = 0; column < COLUMNS; ++column)
      {
         if (masked && !cells[row][column])
         {
            continue;
         }
         drawTile(cells[row][column], (DeceptusI16)(column * 8 - offset_x), (DeceptusI16)(row * 8 - offset_y), masked);
      }
   }
}

static DeceptusU8 collectSprite(void* context, const DeceptusSpriteAppearance* appearance)
{
   SpriteList* list;
   const RoomSprite* frame;
   Sprite* sprite;
   DeceptusU16 resource;
   list = (SpriteList*)context;
   if (appearance->family >= DECEPTUS_SPRITE_FAMILY_COUNT)
   {
      return 0;
   }
   resource = (DeceptusU16)(dos_sprite_families[appearance->family] + appearance->frame);
   frame = roomGraphicsSprite(graphics, resource);
   if (!frame)
   {
      /* an empty frame (a trap's muzzle between shots) has nothing to draw. */
      return resource < graphics->resource_count;
   }
   if (appearance->family == SPRITE_ITEM_ICON)
   {
      sprite = &list->item;
      list->item_used = 1;
   }
   else if (list->count < SPRITE_CAPACITY)
   {
      sprite = &list->sprites[list->count++];
   }
   else
   {
      list->overflow = 1;
      return 1;
   }
   sprite->frame = frame;
   sprite->flip = appearance->flip_x;
   sprite->x = (DeceptusI16)(appearance->x + (appearance->flip_x ? frame->flip_trim_x : frame->trim_x));
   sprite->y = (DeceptusI16)(appearance->y + frame->trim_y);
   return 1;
}

static void drawSprite(const Sprite* sprite)
{
   const RoomSprite* frame;
   const DeceptusU8 *source, *light;
   DeceptusU8* destination;
   DeceptusI16 left, right, top, bottom, row, column, width;
   DeceptusU8 pixel;
   frame = sprite->frame;
   width = (DeceptusI16)frame->width;
   left = (DeceptusI16)(sprite->x < 0 ? -sprite->x : 0);
   right = (DeceptusI16)(sprite->x + width > RENDERER_WIDTH ? RENDERER_WIDTH - sprite->x : width);
   top = (DeceptusI16)(sprite->y < 0 ? -sprite->y : 0);
   bottom = (DeceptusI16)(sprite->y + (DeceptusI16)frame->height > RENDERER_HEIGHT ? RENDERER_HEIGHT - sprite->y : (DeceptusI16)frame->height);
   if (left >= right || top >= bottom)
   {
      return;
   }
   for (row = top; row < bottom; ++row)
   {
      source = graphics->sprite_pixels + frame->pixels + (DeceptusU32)row * frame->width;
      destination = picture + (DeceptusI32)(sprite->y + row) * RENDERER_WIDTH + sprite->x;
      if (frame->kind == ROOMGFX_SPRITE_LIGHT)
      {
         for (column = left; column < right; ++column)
         {
            pixel = source[sprite->flip ? width - 1 - column : column];
            if (pixel)
            {
               light = graphics->light + (DeceptusU32)(pixel - 1) * 256;
               destination[column] = light[destination[column]];
            }
         }
      }
      else if (sprite->flip)
      {
         for (column = left; column < right; ++column)
         {
            pixel = source[width - 1 - column];
            if (pixel)
            {
               destination[column] = pixel;
            }
         }
      }
      else
      {
         for (column = left; column < right; ++column)
         {
            pixel = source[column];
            if (pixel)
            {
               destination[column] = pixel;
            }
         }
      }
   }
}

DeceptusU8 rendererDraw(const DeceptusAdventure* game, const DeceptusFrame* frame)
{
   DeceptusI16 first_column, first_row, index;
   if (!graphics || !graphics->data)
   {
      return 0;
   }
   updateStorm(game);
   updateClips(game);
   first_column = floorCell(frame->camera_x);
   first_row = floorCell(frame->camera_y);
   collectCells(first_column, first_row);
   drawLayer(background_cells, (DeceptusI16)(frame->camera_x - first_column * 8), (DeceptusI16)(frame->camera_y - first_row * 8), 0);
   sprites.count = 0;
   sprites.item_used = 0;
   sprites.overflow = 0;
   if (!deceptusAppearanceVisit(game, frame, &dos_appearance_definition, &animation, collectSprite, &sprites))
   {
      return 0;
   }
   /* sprites listed first are in front: draw from the back. */
   for (index = (DeceptusI16)sprites.count - 1; index >= 0; --index)
   {
      drawSprite(&sprites.sprites[index]);
   }
   drawLayer(foreground_cells, (DeceptusI16)(frame->camera_x - first_column * 8), (DeceptusI16)(frame->camera_y - first_row * 8), 1);
   uiDraw(game, picture, RENDERER_WIDTH, RENDERER_HEIGHT);
   if (sprites.item_used)
   {
      drawSprite(&sprites.item);
   }
   return 1;
}
