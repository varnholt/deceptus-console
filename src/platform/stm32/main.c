/* the STM32 opening. the game runs its 60 Hz ticks in real time and draws the MS-DOS port's 320 x 200
 * picture (src/platform/dos/video/) once per display frame; the board shows it at twice the size. a
 * picture is drawn between ticks for the moment it shows (include/deceptus/renderblend.h). the
 * simulator (sim/board.c) runs this same loop on Windows. */
#include "board.h"
#include "deceptus/game.h"
#include "deceptus/pacing.h"
#include "deceptus/renderblend.h"
#include "dos_content.h"
#include "rooms.h"
#include "route.h"
#include "video/renderer.h"

/* a picture that comes late runs up to this many ticks, so the game keeps its speed down to 15
   pictures a second. */
#define PACING_MAX_TICKS 4

static DeceptusAdventure adventure;
static DeceptusFrame frame;
static const DeceptusVideoCaps video = {RENDERER_WIDTH, RENDERER_HEIGHT, DECEPTUS_DRAW_CAPACITY};
static DeceptusPacing pacing;
static RenderBlend blend;

/* a new room's graphics go to the renderer before its first picture. */
static void showPicture(DeceptusU16* shown_loads)
{
   if (*shown_loads != roomsLoadCount())
   {
      *shown_loads = roomsLoadCount();
      rendererRoom(roomsGraphics());
   }
}

int main(void)
{
   DeceptusRoomProvider provider;
   DeceptusU32 now, previous, elapsed;
   DeceptusU16 shown_loads, buttons;
   DeceptusU8 ticks, room_loaded, replaying;
   const char* failure;
   if (!boardOpen() || !roomsOpen(boardRoomImage(), boardRoomImageSize()))
   {
      return 1;
   }
   failure = 0;
   replaying = routeOpen();
   provider.load = roomsLoad;
   provider.context = &adventure;
   deceptusAdventureInitWithRoomProvider(&adventure, &dos_tutorial_definition, &video, &provider);
   if (adventure.campaign.engine.content_error || !roomsGraphics()->data)
   {
      return 1;
   }
   shown_loads = 0;
   showPicture(&shown_loads);
   deceptusRender(&adventure.campaign.engine, &frame);
   if (!rendererDraw(&adventure, &frame))
   {
      return 1;
   }
   boardPresent(rendererPicture(), rendererPaletteChange());
   deceptusPacingInit(&pacing, BOARD_CLOCK_HZ, PACING_MAX_TICKS);
   renderBlendCapture(&blend, &adventure.campaign.engine);
   previous = boardClock();
   room_loaded = 0;
   while (!boardQuit())
   {
      if (replaying)
      {
         /* a route replay runs one tick per picture as fast as the machine draws. */
         ticks = 1;
      }
      else
      {
         now = boardClock();
         elapsed = now - previous;
         previous = now;
         /* a room load is not made up for. */
         ticks = deceptusPacingTicks(&pacing, room_loaded ? 1 : (DeceptusU16)(elapsed > 65535UL ? 65535UL : elapsed));
      }
      room_loaded = 0;
      routePictureStart();
      while (ticks)
      {
         --ticks;
         buttons = replaying ? routeButtons() : boardButtons();
         renderBlendCapture(&blend, &adventure.campaign.engine);
         if (deceptusAdventureTick(&adventure, buttons))
         {
            deceptusPacingReset(&pacing);
            renderBlendCapture(&blend, &adventure.campaign.engine);
            room_loaded = 1;
            break;
         }
      }
      if (adventure.campaign.engine.content_error)
      {
         failure = "content error";
         break;
      }
      showPicture(&shown_loads);
      routeMark(ROUTE_PART_TICKS);
      if (!replaying)
      {
         renderBlendBegin(&blend, &adventure.campaign.engine, pacingTickFraction(&pacing));
      }
      deceptusRender(&adventure.campaign.engine, &frame);
      if (!rendererDraw(&adventure, &frame))
      {
         renderBlendEnd(&blend, &adventure.campaign.engine);
         failure = "drawing failed";
         break;
      }
      if (!replaying)
      {
         renderBlendEnd(&blend, &adventure.campaign.engine);
      }
      boardPresent(rendererPicture(), rendererPaletteChange());
      routeMark(ROUTE_PART_PRESENT);
      if (replaying && !routePictureEnd(&adventure, rendererPicture(), roomsGraphics()->palette))
      {
         break;
      }
   }
   routeClose(failure);
   return failure ? 1 : 0;
}
