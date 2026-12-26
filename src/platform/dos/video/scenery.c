#include "scenery.h"
#include <string.h>
#include "dos_limits.h"

/* the window: one cell more than the screen needs in each direction (320 x 200 at any offset within a
   cell needs 41 x 26 cells). */
#define WINDOW_COLUMNS 42
#define WINDOW_ROWS 27
#define WINDOW_WIDTH (WINDOW_COLUMNS * 8)
#define WINDOW_HEIGHT (WINDOW_ROWS * 8)
#define CLIP_CAPACITY 128
#define NO_FRAME 0xffffU

static const RoomGraphics* graphics;
static DeceptusU8 window[WINDOW_WIDTH * WINDOW_HEIGHT];
/* the room's cells as shown now: the maps with the shown animation frames in place. */
static DeceptusU16 background[DOS_ROOM_CELLS];
static DeceptusU16 foreground[DOS_ROOM_CELLS];
static DeceptusU32 clip_totals[CLIP_CAPACITY];
static DeceptusU16 clip_frames[CLIP_CAPACITY];
static DeceptusU8 clip_shown[CLIP_CAPACITY];
/* the cells in the window: columns first_column.., rows first_row..; none until window_valid. */
static DeceptusI16 first_column, first_row;
static DeceptusU8 window_valid;
static DeceptusI16 camera_x, camera_y, picture_width, picture_height;
/* foreground cells already drawn again over this picture's sprites. */
static DeceptusU8 redrawn[WINDOW_ROWS][WINDOW_COLUMNS];
static DeceptusU8 redrawn_stamp;

static DeceptusI16 floorCell(DeceptusI16 value)
{
   return (DeceptusI16)(value >= 0 ? value / 8 : -((7 - value) / 8));
}

static DeceptusI16 wrap(DeceptusI16 value, DeceptusI16 size)
{
   value = (DeceptusI16)(value % size);
   return (DeceptusI16)(value < 0 ? value + size : value);
}

static void copyTile(DeceptusU8* destination, DeceptusU16 stride, DeceptusU16 number)
{
   const DeceptusU32* source;
   DeceptusU8 row;
   source = (const DeceptusU32*)(graphics->tiles + (DeceptusU32)number * ROOMGFX_TILE_BYTES);
   for (row = 0; row < 8; ++row)
   {
      ((DeceptusU32*)destination)[0] = source[0];
      ((DeceptusU32*)destination)[1] = source[1];
      source += 2;
      destination += stride;
   }
}

static void maskTile(DeceptusU8* destination, DeceptusU16 stride, DeceptusU16 number)
{
   const DeceptusU8* source;
   DeceptusU8 row, column;
   if (graphics->opaque[number])
   {
      copyTile(destination, stride, number);
      return;
   }
   source = graphics->tiles + (DeceptusU32)number * ROOMGFX_TILE_BYTES;
   for (row = 0; row < 8; ++row)
   {
      for (column = 0; column < 8; ++column)
      {
         if (source[column])
         {
            destination[column] = source[column];
         }
      }
      source += 8;
      destination += stride;
   }
}

/* puts the room cell (column, row) together in its place in the window; cells outside the room are
   empty. */
static void composeCell(DeceptusI16 column, DeceptusI16 row)
{
   DeceptusU8* destination;
   DeceptusU32 cell;
   destination = window + (DeceptusU32)wrap(row, WINDOW_ROWS) * 8 * WINDOW_WIDTH + wrap(column, WINDOW_COLUMNS) * 8;
   if (column < 0 || row < 0 || column >= (DeceptusI16)graphics->columns || row >= (DeceptusI16)graphics->rows)
   {
      copyTile(destination, WINDOW_WIDTH, 0);
      return;
   }
   cell = (DeceptusU32)row * graphics->columns + (DeceptusU32)column;
   copyTile(destination, WINDOW_WIDTH, background[cell]);
   if (foreground[cell])
   {
      maskTile(destination, WINDOW_WIDTH, foreground[cell]);
   }
}

static DeceptusU8 inWindow(DeceptusI16 column, DeceptusI16 row)
{
   return window_valid && column >= first_column && column < first_column + WINDOW_COLUMNS - 1 && row >= first_row &&
          row < first_row + WINDOW_ROWS - 1;
}

void sceneryRoom(const RoomGraphics* room)
{
   DeceptusU16 index, frame;
   const DeceptusU16* durations;
   DeceptusU32 cells;
   graphics = room;
   cells = (DeceptusU32)graphics->columns * graphics->rows;
   memcpy(background, graphics->background, cells * 2);
   memcpy(foreground, graphics->foreground, cells * 2);
   for (index = 0; index < graphics->clip_count && index < CLIP_CAPACITY; ++index)
   {
      clip_frames[index] = NO_FRAME;
      clip_shown[index] = 0;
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
   window_valid = 0;
}

static DeceptusU8 overlaps(const RoomClip* a, const RoomClip* b)
{
   return a->x < b->x + b->width && b->x < a->x + a->width && a->y < b->y + b->height && b->y < a->y + a->height;
}

/* writes a shown animation's frame into the room's cells, within the area of another animation. */
static void applyClip(DeceptusU16 index, const RoomClip* area)
{
   const RoomClip* clip;
   const DeceptusU16* map;
   DeceptusU16* cells;
   DeceptusI16 column, row, clip_columns, left, right, top, bottom;
   clip = &graphics->clips[index];
   clip_columns = (DeceptusI16)(clip->width / 8);
   map = (const DeceptusU16*)(graphics->data + clip->map) + (DeceptusU32)clip_frames[index] * clip_columns * (clip->height / 8);
   cells = clip->plane ? foreground : background;
   left = (DeceptusI16)((clip->x > area->x ? clip->x : area->x) / 8);
   right = (DeceptusI16)((clip->x + clip->width < area->x + area->width ? clip->x + clip->width : area->x + area->width) / 8);
   top = (DeceptusI16)((clip->y > area->y ? clip->y : area->y) / 8);
   bottom = (DeceptusI16)((clip->y + clip->height < area->y + area->height ? clip->y + clip->height : area->y + area->height) / 8);
   for (row = top; row < bottom; ++row)
   {
      for (column = left; column < right; ++column)
      {
         cells[(DeceptusU32)row * graphics->columns + column] = map[(row - clip->y / 8) * clip_columns + (column - clip->x / 8)];
      }
   }
}

/* the area of a changed animation: the maps, then every shown animation over it in order, so
   overlapping animations keep their order. */
static void refreshArea(const RoomClip* area)
{
   DeceptusI16 column, row;
   DeceptusU16 index;
   DeceptusU32 cell;
   for (row = (DeceptusI16)(area->y / 8); row < (area->y + area->height) / 8; ++row)
   {
      for (column = (DeceptusI16)(area->x / 8); column < (area->x + area->width) / 8; ++column)
      {
         cell = (DeceptusU32)row * graphics->columns + column;
         background[cell] = graphics->background[cell];
         foreground[cell] = graphics->foreground[cell];
      }
   }
   for (index = 0; index < graphics->clip_count && index < CLIP_CAPACITY; ++index)
   {
      if (clip_shown[index] && overlaps(&graphics->clips[index], area))
      {
         applyClip(index, area);
      }
   }
   for (row = (DeceptusI16)(area->y / 8); row < (area->y + area->height) / 8; ++row)
   {
      for (column = (DeceptusI16)(area->x / 8); column < (area->x + area->width) / 8; ++column)
      {
         if (inWindow(column, row))
         {
            composeCell(column, row);
         }
      }
   }
}

static DeceptusU16 clipFrame(DeceptusU16 index, DeceptusU32 ticks)
{
   const RoomClip* clip;
   const DeceptusU16* durations;
   DeceptusU32 phase;
   DeceptusU16 frame;
   clip = &graphics->clips[index];
   if (!clip->durations)
   {
      return (DeceptusU16)((ticks / clip->frame_ticks) % clip->frame_count);
   }
   durations = (const DeceptusU16*)(graphics->data + clip->durations);
   phase = clip_totals[index] ? ticks % clip_totals[index] : 0;
   for (frame = 0; frame + 1 < clip->frame_count && phase >= durations[frame]; ++frame)
   {
      phase -= durations[frame];
   }
   return frame;
}

void sceneryAnimate(const DeceptusAdventure* game)
{
   const RoomClip* clip;
   DeceptusU16 index, flags, frame;
   DeceptusU8 shown;
   flags = deceptusAdventurePresentationFlags(game);
   for (index = 0; index < graphics->clip_count && index < CLIP_CAPACITY; ++index)
   {
      clip = &graphics->clips[index];
      shown = (DeceptusU8)((flags & clip->required_flags) == clip->required_flags && !(flags & clip->forbidden_flags));
      frame = clipFrame(index, game->campaign.engine.ticks);
      if (shown == clip_shown[index] && (frame == clip_frames[index] || !shown))
      {
         continue;
      }
      clip_shown[index] = shown;
      clip_frames[index] = frame;
      refreshArea(clip);
   }
}

/* puts together the cells that came into view since the last picture. */
static void scroll(DeceptusI16 column, DeceptusI16 row)
{
   DeceptusI16 c, r, visible_columns, visible_rows;
   DeceptusU8 all;
   visible_columns = WINDOW_COLUMNS - 1;
   visible_rows = WINDOW_ROWS - 1;
   all = !window_valid || column - first_column >= visible_columns || first_column - column >= visible_columns ||
         row - first_row >= visible_rows || first_row - row >= visible_rows;
   for (r = row; r < row + visible_rows; ++r)
   {
      for (c = column; c < column + visible_columns; ++c)
      {
         if (all || !inWindow(c, r))
         {
            composeCell(c, r);
         }
         else if (c == column && column >= first_column)
         {
            /* this row's cells from here on were in view: skip to the new columns on the right. */
            c = (DeceptusI16)(first_column + visible_columns - 1);
         }
      }
   }
   first_column = column;
   first_row = row;
   window_valid = 1;
}

void sceneryDraw(DeceptusU8* picture, DeceptusU16 width, DeceptusU16 height, DeceptusI16 x, DeceptusI16 y)
{
   DeceptusI16 row, source_x, source_y, first_part;
   const DeceptusU8* source;
   scroll(floorCell(x), floorCell(y));
   camera_x = x;
   camera_y = y;
   picture_width = (DeceptusI16)width;
   picture_height = (DeceptusI16)height;
   ++redrawn_stamp;
   if (!redrawn_stamp)
   {
      memset(redrawn, 0, sizeof(redrawn));
      redrawn_stamp = 1;
   }
   source_x = wrap(x, WINDOW_WIDTH);
   source_y = wrap(y, WINDOW_HEIGHT);
   first_part = (DeceptusI16)(WINDOW_WIDTH - source_x < (DeceptusI16)width ? WINDOW_WIDTH - source_x : (DeceptusI16)width);
   for (row = 0; row < (DeceptusI16)height; ++row)
   {
      source = window + (DeceptusU32)source_y * WINDOW_WIDTH;
      memcpy(picture, source + source_x, (size_t)first_part);
      if (first_part < (DeceptusI16)width)
      {
         memcpy(picture + first_part, source, (size_t)((DeceptusI16)width - first_part));
      }
      picture += width;
      if (++source_y == WINDOW_HEIGHT)
      {
         source_y = 0;
      }
   }
}

/* one foreground cell at a screen position, clipped to the picture. */
static void drawForegroundCell(DeceptusU8* picture, DeceptusU16 number, DeceptusI16 x, DeceptusI16 y)
{
   const DeceptusU8 *tile, *source;
   DeceptusU8* destination;
   DeceptusI16 left, right, top, bottom, row, column;
   tile = graphics->tiles + (DeceptusU32)number * ROOMGFX_TILE_BYTES;
   left = (DeceptusI16)(x < 0 ? -x : 0);
   right = (DeceptusI16)(x + 8 > picture_width ? picture_width - x : 8);
   top = (DeceptusI16)(y < 0 ? -y : 0);
   bottom = (DeceptusI16)(y + 8 > picture_height ? picture_height - y : 8);
   for (row = top; row < bottom; ++row)
   {
      source = tile + row * 8;
      destination = picture + (DeceptusI32)(y + row) * picture_width + x;
      for (column = left; column < right; ++column)
      {
         if (source[column])
         {
            destination[column] = source[column];
         }
      }
   }
}

void sceneryForeground(DeceptusU8* picture, DeceptusI16 x, DeceptusI16 y, DeceptusI16 width, DeceptusI16 height)
{
   DeceptusI16 left, right, top, bottom, column, row;
   DeceptusU16 number;
   left = floorCell((DeceptusI16)(camera_x + (x < 0 ? 0 : x)));
   top = floorCell((DeceptusI16)(camera_y + (y < 0 ? 0 : y)));
   right = floorCell((DeceptusI16)(camera_x + (x + width > picture_width ? picture_width : x + width) - 1));
   bottom = floorCell((DeceptusI16)(camera_y + (y + height > picture_height ? picture_height : y + height) - 1));
   if (left < 0)
   {
      left = 0;
   }
   if (top < 0)
   {
      top = 0;
   }
   if (right >= (DeceptusI16)graphics->columns)
   {
      right = (DeceptusI16)(graphics->columns - 1);
   }
   if (bottom >= (DeceptusI16)graphics->rows)
   {
      bottom = (DeceptusI16)(graphics->rows - 1);
   }
   for (row = top; row <= bottom; ++row)
   {
      for (column = left; column <= right; ++column)
      {
         number = foreground[(DeceptusU32)row * graphics->columns + column];
         if (!number || redrawn[wrap(row, WINDOW_ROWS)][wrap(column, WINDOW_COLUMNS)] == redrawn_stamp)
         {
            continue;
         }
         redrawn[wrap(row, WINDOW_ROWS)][wrap(column, WINDOW_COLUMNS)] = redrawn_stamp;
         drawForegroundCell(picture, number, (DeceptusI16)(column * 8 - camera_x), (DeceptusI16)(row * 8 - camera_y));
      }
   }
}
