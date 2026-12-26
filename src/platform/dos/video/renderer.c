#include "renderer.h"
#include <string.h>
#include "../route.h"
#include "deceptus/appearance.h"
#include "deceptus/thunderstorm.h"
#include "dos_content.h"
#include "scenery.h"
#include "ui.h"

#define SPRITE_CAPACITY 96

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
static DeceptusU8 palette[768];
static DeceptusU8 palette_changed;
static DeceptusU8 lit_level;
static DeceptusPlayerAnimation animation = DECEPTUS_PLAYER_ANIMATION_INITIALIZER;
static SpriteList sprites;

void rendererRoom(const RoomGraphics* room)
{
   graphics = room;
   memcpy(palette, graphics->palette, sizeof(palette));
   palette_changed = 1;
   lit_level = 0;
   sceneryRoom(room);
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
   bottom =
      (DeceptusI16)(sprite->y + (DeceptusI16)frame->height > RENDERER_HEIGHT ? RENDERER_HEIGHT - sprite->y : (DeceptusI16)frame->height);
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
   DeceptusI16 index;
   if (!graphics || !graphics->data)
   {
      return 0;
   }
   updateStorm(game);
   sceneryAnimate(game);
   sceneryDraw(picture, RENDERER_WIDTH, RENDERER_HEIGHT, frame->camera_x, frame->camera_y);
   routeMark(ROUTE_PART_BACKGROUND);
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
   routeMark(ROUTE_PART_SPRITES);
   /* the foreground is in front of every sprite. */
   for (index = 0; index < (DeceptusI16)sprites.count; ++index)
   {
      sceneryForeground(
         picture,
         sprites.sprites[index].x,
         sprites.sprites[index].y,
         (DeceptusI16)sprites.sprites[index].frame->width,
         (DeceptusI16)sprites.sprites[index].frame->height
      );
   }
   routeMark(ROUTE_PART_FOREGROUND);
   uiDraw(game, picture, RENDERER_WIDTH, RENDERER_HEIGHT);
   if (sprites.item_used)
   {
      drawSprite(&sprites.item);
   }
   routeMark(ROUTE_PART_INTERFACE);
   return 1;
}
