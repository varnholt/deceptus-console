#include "amiga_opening_assets.h"
#include "audio/audio.h"
#include "deceptus/game.h"
#include "deceptus/pacing.h"
#include "deceptus/renderblend.h"
#include "songs.h"
#include "system/input.h"
#include "system/keyboard.h"
#include "system/system.h"
#include "video/opening_video.h"
#include "video/rooms.h"

static DeceptusAdventure adventure;
static DeceptusFrame frame;
static const DeceptusVideoCaps video = {320, 224, DECEPTUS_DRAW_CAPACITY};
/* up to 1/20 s of game time per presentation, rounded up to whole ticks (two at 25 Hz): the scroll surface
   keeps up with that much camera travel, so the game runs at full speed down to 12.5 pictures per second. */
#ifndef AMIGA_PACING_MAX_TICKS
#define AMIGA_PACING_MAX_TICKS ((DECEPTUS_TICK_HZ + 19) / 20)
#endif
/* display frames per picture: an even 25 pictures per second on a PAL display, one tick each at the
   Amiga's 25 Hz tick rate (tools/amiga_opening_assets.py), 30 on an NTSC one. each picture is drawn
   for the frame it will show from and, where ticks and frames differ, placed between ticks for that
   moment (include/deceptus/renderblend.h). on a PAL display every picture falls on a tick boundary
   and is drawn at its tick without blending, which would only show the previous tick. a picture that
   misses its frame restarts the rhythm. */
#ifndef AMIGA_FRAMES_PER_PICTURE
#define AMIGA_FRAMES_PER_PICTURE 2
#endif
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
   while (!amigaInputQuit())
   {
      /* the previous picture was drawn for previous_show; if its drawing ran past that frame it shows
         later, and the rhythm continues from there. */
      show = amigaOpeningVideoShownFrame() + AMIGA_FRAMES_PER_PICTURE;
      elapsed = (DeceptusI32)(show - previous_show);
      /* a room load reads from disk and is not made up for. */
      ticks = deceptusPacingTicks(&pacing, room_loaded ? 1 : (DeceptusU16)(elapsed < 0 ? 0 : (elapsed > 255 ? 255 : elapsed)));
      previous_show = show;
      room_loaded = 0;
      amiga_debug[11] = pacing.dropped_ticks;
      while (ticks)
      {
         --ticks;
         buttons = amigaInputRead() | amigaKeyboardRead();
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
   return amiga_debug[21] ? 20 : 0;
}
