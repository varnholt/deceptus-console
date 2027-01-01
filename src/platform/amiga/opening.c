#include "amiga_opening_assets.h"
#include "audio/audio.h"
#include "deceptus/game.h"
#include "deceptus/pacing.h"
#include "deceptus/renderblend.h"
#include "deceptus/speedreport.h"
#include "songs.h"
#include "system/input.h"
#include "system/keyboard.h"
#include "system/system.h"
#include "video/opening_video.h"
#include "video/rooms.h"

static DeceptusAdventure adventure;
static DeceptusFrame frame;
static const DeceptusVideoCaps video = {320, 224, DECEPTUS_DRAW_CAPACITY};
/* game time per presentation, rounded up to whole ticks. the scroll surface repaints whatever the
   camera uncovers, however far it moved, so a long picture only costs painting, never a broken frame.
   the A500 holds a picture for 80 ms or more about once in 50 (busy rooms); 1/20 s (two ticks) slowed
   those rooms down to 92% speed, 4/25 s (four ticks) keeps the game in real time down to 6.25
   pictures per second. the A1200 keeps 1/20 s: it holds no picture that long. */
#ifndef AMIGA_PACING_MAX_TICKS
#ifdef AMIGA_A500
#define AMIGA_PACING_MAX_TICKS ((DECEPTUS_TICK_HZ * 4 + 24) / 25)
#else
#define AMIGA_PACING_MAX_TICKS ((DECEPTUS_TICK_HZ + 19) / 20)
#endif
#endif
/* pictures keep an even rhythm of AMIGA_FRAMES_PER_PICTURE display frames (video/opening_video.h).
   each picture is drawn for the frame it will show from and, where ticks and frames differ, placed
   between ticks for that moment (include/deceptus/renderblend.h). on a PAL display every picture
   falls on a tick boundary and is drawn at its tick without blending, which would only show the
   previous tick. a picture that misses its frame restarts the rhythm. */
static DeceptusPacing pacing;
static RenderBlend blend;
volatile DeceptusU32 amiga_debug[32];

static void debugWrite(void)
{
   const DeceptusEngine* engine;
   const AmigaGraphics* graphics;
   engine = &adventure.campaign.engine;
   graphics = amigaRoomGraphics();
   amiga_debug[0] = 0xd3ce500;
   amiga_debug[1] = engine->ticks;
   amiga_debug[2] = amigaOpeningVideoFrames();
   amiga_debug[3] = deceptusFloor(engine->entities[0].x);
   amiga_debug[4] = deceptusFloor(engine->entities[0].y);
   amiga_debug[5] = engine->health;
   amiga_debug[6] = engine->content_error;
   amiga_debug[7] = engine->camera_x;
   amiga_debug[8] = frame.count;
   amiga_debug[9] = sizeof(adventure);
   amiga_debug[12] = adventure.campaign.room_index;
   amiga_debug[13] = adventure.campaign.mode;
   amiga_debug[14] = adventure.flags;
   amiga_debug[15] = adventure.inventory.counts[3];
   amiga_debug[16] = adventure.has_sword;
   amiga_debug[17] = adventure.campaign.elapsed_ticks;
   amiga_debug[18] = graphics->world_size;
   amiga_debug[19] = graphics->sprite_size;
   amiga_debug[20] = amigaRoomLoads();
}

/* the track Paula plays (include/deceptus/music.h numbering); it follows the game's. */
static DeceptusU8 music_track;

static void followMusic(const DeceptusMusic* music)
{
   if (music->track != music_track)
   {
      music_track = music->track;
      audioPlaySong(music_songs[music_track]);
   }
}

/* the loop only sequences per-picture work, so it is compiled for size: the slow RAM it takes
   is what the room data bank needs (tools/build_amiga_opening.py checks the startup margin). */
__attribute__((optimize("Os"))) int main(void)
{
   DeceptusRoomProvider provider;
   DeceptusU16 buttons;
   DeceptusU32 previous_show, show;
   DeceptusI32 elapsed;
   DeceptusU8 ticks, room_loaded, drawn, blending;
   if (!amigaSystemOpen())
   {
      return 20;
   }
   /* display pages first, then the room banks take what remains. */
   if (!amigaOpeningVideoAllocate() || !amigaRoomsAllocate())
   {
      amigaOpeningVideoRelease();
      amigaSystemClose();
      return 20;
   }
   provider.load = amigaRoomLoad;
   provider.context = &adventure;
   deceptusAdventureInitWithRoomProvider(&adventure, &amiga_tutorial_definition, &video, &provider);
   audioStart(0);
   if (adventure.campaign.engine.content_error)
   {
      debugWrite();
      amigaSystemClose();
      amigaRoomsRelease();
      amigaOpeningVideoRelease();
      return 20;
   }
   deceptusRender(&adventure.campaign.engine, &frame);
   if (!amigaOpeningVideoDraw(&adventure, &frame))
   {
      amigaOpeningVideoClose();
      amigaRoomsRelease();
      amigaOpeningVideoRelease();
      return 20;
   }
   deceptusPacingInit(&pacing, amigaSystemIsPal() ? 50 : 60, AMIGA_PACING_MAX_TICKS);
   blending = !amigaSystemIsPal();
   previous_show = amigaOpeningVideoShownFrame();
   room_loaded = 0;
   renderBlendCapture(&blend, &adventure.campaign.engine);
   while (!amigaInputQuit() && !speedReportFinished())
   {
      /* the previous picture was drawn for previous_show; if its drawing ran past that frame it shows
         later, and the rhythm continues from there. */
      show = amigaOpeningVideoShownFrame() + AMIGA_FRAMES_PER_PICTURE;
      elapsed = (DeceptusI32)(show - previous_show);
      /* a room load reads from disk and is not made up for. */
      ticks = deceptusPacingTicks(&pacing, room_loaded ? 1 : (DeceptusU16)(elapsed < 0 ? 0 : (elapsed > 255 ? 255 : elapsed)));
      speedReportPicture(
         adventure.campaign.room_index,
         room_loaded ? 1 : (DeceptusU16)(elapsed < 0 ? 0 : (elapsed > 255 ? 255 : elapsed)),
         pacing.dropped_ticks
      );
      previous_show = show;
      room_loaded = 0;
      amiga_debug[11] = pacing.dropped_ticks;
      while (ticks)
      {
         --ticks;
         buttons = speedReportTick(&adventure, amigaInputRead() | amigaKeyboardRead());
         amiga_debug[22] = buttons;
         if (blending)
         {
            renderBlendCapture(&blend, &adventure.campaign.engine);
         }
         if (deceptusAdventureTick(&adventure, buttons))
         {
            deceptusPacingReset(&pacing);
            renderBlendCapture(&blend, &adventure.campaign.engine);
            room_loaded = 1;
            break;
         }
      }
      if (adventure.has_sword != amigaRoomSwordGraphics() && !amigaRoomLoadGraphics(adventure.campaign.room_index, adventure.has_sword))
      {
         amiga_debug[21] = 2;
         break;
      }
      audioPlayCues(&adventure.sounds);
      followMusic(&adventure.music);
      if (blending)
      {
         renderBlendBegin(&blend, &adventure.campaign.engine, pacingTickFraction(&pacing));
      }
      deceptusRender(&adventure.campaign.engine, &frame);
      amigaOpeningVideoShowAt(show);
      drawn = !adventure.campaign.engine.content_error && amigaOpeningVideoDraw(&adventure, &frame);
      renderBlendEnd(&blend, &adventure.campaign.engine);
      debugWrite();
      if (!drawn)
      {
         amiga_debug[21] = 1;
         break;
      }
      ++amiga_debug[10];
   }
   audioStop();
   amigaOpeningVideoClose();
   amigaRoomsRelease();
   amigaOpeningVideoRelease();
#ifdef SPEED_REPORT
   amigaSystemWriteFile("Build:speed-report.bin", &speed_report, sizeof(speed_report));
#endif
   return amiga_debug[21] ? 20 : 0;
}
