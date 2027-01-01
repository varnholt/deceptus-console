/* the MS-DOS opening: a 486 with VGA, in 32-bit protected mode (DJGPP). the game runs its 60 Hz ticks
 * in real time; pictures come every second display frame of the 70 Hz VGA mode, each drawn between
 * ticks for the moment it shows (include/deceptus/renderblend.h). */
#include <crt0.h>
#include <stdio.h>
#include "deceptus/game.h"
#include "deceptus/pacing.h"
#include "deceptus/renderblend.h"
#include "deceptus/speedreport.h"
#include "dos_content.h"
#include "rooms.h"
#include "route.h"
#include "sound.h"
#include "system/clock.h"
#include "system/keyboard.h"
#include "system/vga.h"
#include "video/renderer.h"

/* interrupt handlers and the memory they touch must never be paged out. */
int _crt0_startup_flags = _CRT0_FLAG_LOCK_MEMORY;

/* an even 35 pictures a second on the 70 Hz display. */
#define FRAMES_PER_PICTURE 2
#define DISPLAY_HZ 70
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

static void closeAll(void)
{
   soundClose();
   keyboardClose();
   vgaClose();
   roomsRelease();
}

static void present(DeceptusU8 wait)
{
   const DeceptusU8* palette;
   if (wait)
   {
      vgaWaitBlank();
   }
   palette = rendererPaletteChange();
   if (palette)
   {
      vgaSetPalette(palette);
   }
   vgaPresent(rendererPicture());
}

int main(void)
{
   DeceptusRoomProvider provider;
   DeceptusU32 shown, previous_shown, elapsed;
   DeceptusU16 shown_loads, buttons;
   DeceptusU8 ticks, room_loaded, replaying;
   const char* failure;
   failure = 0;
   if (!vgaOpen())
   {
      printf("Deceptus needs a VGA card.\n");
      return 1;
   }
   if (!keyboardOpen())
   {
      vgaClose();
      printf("Deceptus could not take the keyboard.\n");
      return 1;
   }
   soundOpen();
   clockOpen();
   replaying = routeOpen();
   provider.load = roomsLoad;
   provider.context = &adventure;
   deceptusAdventureInitWithRoomProvider(&adventure, &dos_tutorial_definition, &video, &provider);
   if (adventure.campaign.engine.content_error || !roomsGraphics()->data)
   {
      closeAll();
      printf("Deceptus could not read its room files (GFX, ROOMS).\n");
      return 1;
   }
   shown_loads = 0;
   showPicture(&shown_loads);
   deceptusRender(&adventure.campaign.engine, &frame);
   if (!rendererDraw(&adventure, &frame))
   {
      closeAll();
      printf("Deceptus could not draw the first room.\n");
      return 1;
   }
   present(1);
   deceptusPacingInit(&pacing, DISPLAY_HZ, PACING_MAX_TICKS);
   renderBlendCapture(&blend, &adventure.campaign.engine);
   previous_shown = clockFrames();
   room_loaded = 0;
   while (!keyboardQuit() && !speedReportFinished())
   {
      if (replaying)
      {
         /* a route replay runs one tick per picture as fast as the machine draws. */
         ticks = 1;
      }
      else
      {
         /* hold the even rhythm: the next picture shows FRAMES_PER_PICTURE frames after the last. */
         do
         {
            shown = clockFrames();
            elapsed = shown - previous_shown;
         } while (elapsed < FRAMES_PER_PICTURE);
         previous_shown = shown;
         /* a room load reads from disk and is not made up for. */
         ticks = deceptusPacingTicks(&pacing, room_loaded ? 1 : (DeceptusU16)(elapsed > 255 ? 255 : elapsed));
         speedReportPicture(
            adventure.campaign.room_index, room_loaded ? 1 : (DeceptusU16)(elapsed > 255 ? 255 : elapsed), pacing.dropped_ticks
         );
      }
      room_loaded = 0;
      routePictureStart();
      while (ticks)
      {
         --ticks;
         buttons = replaying ? routeButtons() : speedReportTick(&adventure, keyboardButtons());
         renderBlendCapture(&blend, &adventure.campaign.engine);
         if (deceptusAdventureTick(&adventure, buttons))
         {
            deceptusPacingReset(&pacing);
            renderBlendCapture(&blend, &adventure.campaign.engine);
            keyboardReset();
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
      soundUpdate(&adventure);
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
      present(!replaying);
      routeMark(ROUTE_PART_PRESENT);
      if (replaying && !routePictureEnd(&adventure, rendererPicture(), roomsGraphics()->palette))
      {
         break;
      }
   }
   routeClose(failure);
#ifdef SPEED_REPORT
   {
      FILE* report;
      report = fopen("SPEED.BIN", "wb");
      if (report)
      {
         fwrite(&speed_report, sizeof(speed_report), 1, report);
         fclose(report);
      }
   }
#endif
   closeAll();
   if (failure)
   {
      printf("Deceptus stopped: %s (room %u).\n", failure, (unsigned)adventure.campaign.room_index);
      return 1;
   }
   return 0;
}
