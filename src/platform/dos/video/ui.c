#include "ui.h"
#include "dos_content.h"

#define BLACK 0
#define WHITE 255
/* the Amiga's boxes sit in a 224-row view; the dialogue box and the prompt keep their distance to
   the bottom, the menus their centre. */
#define BOTTOM_SHIFT 24
#define MENU_SHIFT 12

typedef struct Canvas
{
   DeceptusU8* pixels;
   DeceptusI16 width, height;
} Canvas;

static void blackBox(const Canvas* canvas, DeceptusI16 x, DeceptusI16 y, DeceptusI16 width, DeceptusI16 height)
{
   DeceptusI16 row, column, left, right, top, bottom;
   DeceptusU8* line;
   left = x < 0 ? 0 : x;
   top = y < 0 ? 0 : y;
   right = (DeceptusI16)(x + width > canvas->width ? canvas->width : x + width);
   bottom = (DeceptusI16)(y + height > canvas->height ? canvas->height : y + height);
   for (row = top; row < bottom; ++row)
   {
      line = canvas->pixels + (DeceptusI32)row * canvas->width;
      for (column = left; column < right; ++column)
      {
         line[column] = BLACK;
      }
   }
}

/* wraps at width and stops after lines lines, as the Amiga's text does. */
static void text(const Canvas* canvas, DeceptusI16 x, DeceptusI16 y, const char* value, DeceptusI16 width, DeceptusU8 lines)
{
   DeceptusI16 cursor, row, column, pixel_x, pixel_y;
   DeceptusU8 character, advance;
   DeceptusU16 bits;
   const DeceptusU16* glyph;
   cursor = x;
   while (*value && lines)
   {
      character = (DeceptusU8)*value++;
      if (character == '\n')
      {
         cursor = x;
         y = (DeceptusI16)(y + DOS_FONT_ROWS);
         --lines;
         continue;
      }
      if (character < 32 || character > 126)
      {
         character = '?';
      }
      advance = dos_font_advances[character - 32];
      if (cursor + advance > x + width)
      {
         cursor = x;
         y = (DeceptusI16)(y + DOS_FONT_ROWS);
         if (!--lines)
         {
            break;
         }
      }
      glyph = dos_font[character - 32];
      for (row = 0; row < DOS_FONT_ROWS; ++row)
      {
         pixel_y = (DeceptusI16)(y + row);
         bits = glyph[row];
         if (!bits || pixel_y < 0 || pixel_y >= canvas->height)
         {
            continue;
         }
         for (column = 0; column < 16; ++column)
         {
            pixel_x = (DeceptusI16)(cursor + column);
            if ((bits & (0x8000U >> column)) && pixel_x >= 0 && pixel_x < canvas->width)
            {
               canvas->pixels[(DeceptusI32)pixel_y * canvas->width + pixel_x] = WHITE;
            }
         }
      }
      cursor = (DeceptusI16)(cursor + advance);
   }
}

static void option(const Canvas* canvas, DeceptusI16 y, const char* label, DeceptusU8 selected)
{
   text(canvas, 72, y, selected ? ">" : " ", 16, 1);
   text(canvas, 92, y, label, 180, 1);
}

static void menu(const Canvas* canvas, const DeceptusAdventure* game, DeceptusU8 mode)
{
   const DeceptusI16 s = -MENU_SHIFT;
   blackBox(canvas, 32, (DeceptusI16)(32 + s), 256, 176);
   if (mode == DECEPTUS_CAMPAIGN_TITLE)
   {
      text(canvas, 104, (DeceptusI16)(48 + s), "DECEPTUS", 160, 1);
      option(canvas, (DeceptusI16)(88 + s), "NEW GAME", game->selection == 0);
      option(canvas, (DeceptusI16)(116 + s), "OPTIONS", game->selection == 1);
      option(canvas, (DeceptusI16)(144 + s), "EXIT", game->selection == 2);
   }
   else if (mode == DECEPTUS_MENU_PAUSE)
   {
      text(canvas, 112, (DeceptusI16)(48 + s), "PAUSED", 160, 1);
      option(canvas, (DeceptusI16)(88 + s), "RESUME", game->selection == 0);
      option(canvas, (DeceptusI16)(116 + s), "OPTIONS", game->selection == 1);
      option(canvas, (DeceptusI16)(144 + s), "TITLE", game->selection == 2);
   }
   else if (mode == DECEPTUS_MENU_INVENTORY)
   {
      text(canvas, 88, (DeceptusI16)(48 + s), "INVENTORY", 200, 1);
      text(
         canvas,
         48,
         (DeceptusI16)(90 + s),
         game->selection && game->selection <= game->definition->item_count ? game->definition->item_names[game->selection] : "EMPTY",
         224,
         3
      );
      text(canvas, 48, (DeceptusI16)(174 + s), "UP/DOWN  RETURN: BACK", 224, 1);
   }
   else if (mode == DECEPTUS_MENU_OPTIONS)
   {
      text(canvas, 104, (DeceptusI16)(48 + s), "OPTIONS", 160, 1);
      option(canvas, (DeceptusI16)(100 + s), "CONTROLS", game->selection == 0);
      option(canvas, (DeceptusI16)(132 + s), "BACK", game->selection == 1);
   }
   else if (mode == DECEPTUS_MENU_CONTROLS)
   {
      text(canvas, 48, (DeceptusI16)(44 + s), "CURSOR KEYS: MOVE", 224, 1);
      text(canvas, 48, (DeceptusI16)(68 + s), "CTRL / Z: JUMP", 224, 1);
      text(canvas, 48, (DeceptusI16)(92 + s), "UP: INTERACT", 224, 1);
      text(canvas, 48, (DeceptusI16)(116 + s), "SPACE: SWORD", 224, 1);
      text(canvas, 48, (DeceptusI16)(140 + s), "TAB: INVENTORY", 224, 1);
      text(canvas, 48, (DeceptusI16)(164 + s), "ESC: PAUSE / BACK", 224, 1);
   }
   else if (mode == DECEPTUS_MENU_CONFIRM)
   {
      text(canvas, 64, (DeceptusI16)(64 + s), "RETURN TO TITLE?", 224, 1);
      option(canvas, (DeceptusI16)(112 + s), "NO", game->selection == 0);
      option(canvas, (DeceptusI16)(144 + s), "YES", game->selection == 1);
   }
   else
   {
      text(canvas, 48, (DeceptusI16)(76 + s), "PRESS F10", 224, 2);
      text(canvas, 48, (DeceptusI16)(120 + s), "TO EXIT.", 224, 1);
      text(canvas, 48, (DeceptusI16)(170 + s), "RETURN: BACK", 224, 1);
   }
}

void uiDraw(const DeceptusAdventure* game, DeceptusU8* picture, DeceptusU16 width, DeceptusU16 height)
{
   Canvas canvas;
   DeceptusU8 mode;
   canvas.pixels = picture;
   canvas.width = (DeceptusI16)width;
   canvas.height = (DeceptusI16)height;
   mode = game->campaign.mode;
   if (mode == DECEPTUS_DIALOGUE || mode == DECEPTUS_NOTIFICATION)
   {
      blackBox(&canvas, 8, 136 - BOTTOM_SHIFT, 304, 80);
      if (game->dialogue && game->page < game->dialogue->page_count)
      {
         text(&canvas, 16, 140 - BOTTOM_SHIFT, game->dialogue->pages[game->page], 288, 3);
      }
      if (mode == DECEPTUS_DIALOGUE)
      {
         text(&canvas, 16, 196 - BOTTOM_SHIFT, "CTRL / RETURN", 288, 1);
      }
   }
   else if (mode == DECEPTUS_CAMPAIGN_TITLE || mode >= DECEPTUS_MENU_PAUSE)
   {
      menu(&canvas, game, mode);
   }
   else
   {
      if (game->room_label_ticks)
      {
         blackBox(&canvas, 0, 0, 320, UI_LABEL_ROWS);
         text(&canvas, 8, 2, dos_room_titles[game->campaign.room_index], 304, 1);
      }
      if (game->prompt < game->definition->rooms[game->campaign.room_index].interaction_count)
      {
         blackBox(&canvas, 88, 200 - BOTTOM_SHIFT, 144, 24);
         text(&canvas, 96, 202 - BOTTOM_SHIFT, "UP: INTERACT", 128, 1);
      }
   }
}
