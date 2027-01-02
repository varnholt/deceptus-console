#include <genesis.h>
#include "audio/audio.h"
#include "deceptus/adventure.h"
#include "deceptus/game.h"
#include "deceptus/pacing.h"
#include "deceptus/speedreport.h"
#include "songs.h"
#include "video/opening_video.h"

static DeceptusAdventure adventure;
static DeceptusFrame frame;
static const DeceptusVideoCaps video = {320, 224, DECEPTUS_DRAW_CAPACITY};
static DeceptusU16 sequence;
/* the simulation runs at 60 ticks per second; a presentation that takes longer than a display frame
 * catches up with up to three ticks, as on the SNES and the Amiga, so the game keeps its speed down
 * to 20 presentations per second. */
#ifndef SMD_PACING_MAX_TICKS
#define SMD_PACING_MAX_TICKS 3
#endif
static DeceptusPacing pacing;
/* ticks of the next picture already run while this one waited for the vertical blank (runAheadTicks),
   the longest a recent tick took in scan lines, a room change one of them started, which waits
   until this picture has been sent, and the new room's first picture after such a change, which
   runs no ticks. */
static DeceptusU8 ticks_ahead, load_pending, loaded_ahead;
static DeceptusU16 tick_lines;
/* a tick starts ahead only with this many scan lines to spare after the longest recent tick: one
   that runs into the vertical blank makes the picture wait a whole display frame longer. */
#define TICK_LINES_SPARE 24
#define TICK_LINES_FIRST 160
volatile DeceptusU16 smd_opening_packets[2][56];
static volatile DeceptusU16* smd_opening_debug = smd_opening_packets[0];
static DeceptusU8 packet_slot;
/* the heap is only allocated from while a room loads, so its free size is sampled there instead
   of walking the block list for every published packet. */
static DeceptusU16 smd_free_memory;

#include "mechanisms/opening_storm.h"
#include "video/opening_sprites.h"
#include "video/opening_ui.h"

/* the track the Z80 plays (include/deceptus/music.h numbering); it follows the game's. */
static DeceptusU8 music_track;

static void followMusic(const DeceptusMusic* music)
{
   if (music->track != music_track)
   {
      music_track = music->track;
      audioPlaySong(music_songs[music_track]);
   }
}

/* direct, bounded transfers own presentation; the sdk queue is not needed. */
void __wrap_DMA_init(void)
{
   DMA_setAutoFlush(FALSE);
   DMA_clearQueue();
}

/* the interface draws its own font. the sdk's default font is unpacked through a temporary heap
 * buffer of about 3 KB at start-up and again when the plane addresses change; with the little heap
 * the static data leaves, start-up failed as soon as the static data grew by a few bytes. */
u16 __wrap_VDP_loadFont(const TileSet* font, TransferMethod method)
{
   (void)font;
   (void)method;
   return TRUE;
}

static DeceptusU16 inputRead(void)
{
   DeceptusU16 pad, buttons;
   pad = JOY_readJoypad(JOY_1);
   buttons = 0;
   if (pad & BUTTON_LEFT)
   {
      buttons |= DECEPTUS_LEFT;
   }
   if (pad & BUTTON_RIGHT)
   {
      buttons |= DECEPTUS_RIGHT;
   }
   if (pad & BUTTON_DOWN)
   {
      buttons |= DECEPTUS_DOWN;
   }
   if (pad & BUTTON_UP)
   {
      buttons |= DECEPTUS_UP;
   }
   if (pad & BUTTON_B)
   {
      buttons |= DECEPTUS_JUMP;
   }
   if (pad & BUTTON_C)
   {
      buttons |= DECEPTUS_JUMP | DECEPTUS_BACK;
   }
   if (pad & BUTTON_START)
   {
      buttons |= DECEPTUS_PAUSE;
   }
   if (pad & BUTTON_MODE)
   {
      buttons |= DECEPTUS_RESTART;
   }
   if (pad & BUTTON_X)
   {
      buttons |= DECEPTUS_ACCEPT;
   }
   if (pad & BUTTON_Z)
   {
      buttons |= DECEPTUS_BACK;
   }
   if (pad & BUTTON_A)
   {
      buttons |= DECEPTUS_ATTACK;
   }
   return buttons;
}

static void videoLoad(void)
{
   VDP_setEnable(FALSE);
   smdBackgroundLoad(adventure.campaign.room_index);
   smdSpritesInit();
   smdUiInit();
   smdStormReset();
   smd_free_memory = MEM_getFree();
}

static void debugWrite(DeceptusU16 buttons, DeceptusU8 blank)
{
   const DeceptusEngine* engine;
   engine = &adventure.campaign.engine;
   packet_slot ^= 1;
   smd_opening_debug = smd_opening_packets[packet_slot];
   smd_opening_debug[0] = 0xd3ce;
   smd_opening_debug[1] = 0x4d4f;
   smd_opening_debug[2] = ++sequence;
   smd_opening_debug[3] = engine->ticks;
   smd_opening_debug[4] = deceptusFloor(engine->entities[0].x);
   smd_opening_debug[5] = deceptusFloor(engine->entities[0].y);
   smd_opening_debug[6] = engine->camera_x;
   smd_opening_debug[7] = engine->camera_y;
   smd_opening_debug[8] = adventure.campaign.room_index;
   smd_opening_debug[9] = adventure.campaign.mode;
   smd_opening_debug[10] = adventure.flags;
   smd_opening_debug[11] = engine->health;
   smd_opening_debug[12] = adventure.campaign.deaths;
   smd_opening_debug[13] = engine->content_error;
   smd_opening_debug[14] = smd_background_error;
   smd_opening_debug[15] = smd_graphics_error;
   smd_opening_debug[16] = smd_sprite_overflow;
   smd_opening_debug[17] = smd_ui_overflow;
   smd_opening_debug[18] = adventure.has_sword;
   smd_opening_debug[19] = adventure.page;
   smd_opening_debug[20] = buttons;
   smd_opening_debug[21] = adventure.campaign.previous_buttons;
   smd_opening_debug[22] = smd_obj_count;
   smd_opening_debug[23] = smd_background_dma_bytes;
   smd_opening_debug[24] = smd_sprite_upload_bytes;
   smd_opening_debug[25] = smd_background_uploads;
   smd_opening_debug[26] = (DeceptusU16)vtimer;
   smd_opening_debug[27] = SYS_getCPULoad();
   smd_opening_debug[28] = engine->player_rope.attached;
   smd_opening_debug[29] = engine->entities[0].grounded;
   smd_opening_debug[30] = engine->projectiles_fired;
   smd_opening_debug[31] = engine->entities[0].velocity_x;
   smd_opening_debug[32] = engine->entities[0].velocity_y;
   smd_opening_debug[33] = engine->entities[0].x;
   smd_opening_debug[34] = engine->entities[0].y;
   smd_opening_debug[35] = adventure.pending_ticks;
   smd_opening_debug[36] = adventure.automatic_ticks;
   smd_opening_debug[37] = smd_free_memory;
   smd_opening_debug[38] = blank;
   smd_opening_debug[39] = smd_sprite_blank;
   smd_opening_debug[47] = smd_ui_dirty;
   smd_opening_debug[48] = smd_background_full;
   smd_opening_debug[40] = adventure.inventory.counts[0];
   smd_opening_debug[41] = adventure.inventory.counts[1];
   smd_opening_debug[42] = adventure.inventory.counts[2];
   smd_opening_debug[43] = adventure.inventory.counts[3];
   smd_opening_debug[44] = adventure.inventory.counts[4];
   smd_opening_debug[45] = adventure.inventory.counts[5];
   smd_opening_debug[46] = adventure.inventory.counts[6];
   smd_opening_debug[55] = ++sequence;
   smd_opening_debug[2] = sequence;
}

#ifndef DECEPTUS_PACING_LOCKED
/* scan lines left before the vertical blank the picture waits for: the next one, or after a whole
   display frame when the blank has already begun. */
static DeceptusU16 linesBeforeBlank(void)
{
   DeceptusU16 line;
   line = GET_VCOUNTER;
   if (GET_VDP_STATUS(VDP_VBLANK_FLAG) || (line >= 224))
   {
      return 224;
   }
   return 224 - line;
}

/* the 68000 would sit idle until the vertical blank, so the next picture's first ticks run now, as
   many as the pacing gives that picture for certain (one more display frame than this picture has
   taken so far) and as fit before the blank. the ticks do not touch video memory, and the next
   picture shows the same state as if they ran after this one was sent. a room change waits. */
static void runAheadTicks(DeceptusU32 previous_vblank)
{
   DeceptusU32 start;
   DeceptusU16 owed, before, after;
   start = vtimer;
   owed = (DeceptusU16)(start - previous_vblank) + 1;
   if (owed > SMD_PACING_MAX_TICKS)
   {
      owed = SMD_PACING_MAX_TICKS;
   }
   while ((ticks_ahead < owed) && !load_pending)
   {
      before = linesBeforeBlank();
      if ((vtimer != start) || (before < tick_lines + TICK_LINES_SPARE))
      {
         return;
      }
      load_pending = deceptusAdventureTick(&adventure, speedReportTick(&adventure, inputRead()));
      ++ticks_ahead;
      after = linesBeforeBlank();
      if ((vtimer == start) && (after < before))
      {
         /* the longest recent tick, forgotten slowly. */
         tick_lines -= tick_lines >> 3;
         if (before - after > tick_lines)
         {
            tick_lines = before - after;
         }
      }
   }
}
#endif

int main(bool hard_reset)
{
   DeceptusU32 previous_vblank;
   DeceptusU16 buttons, flags;
#ifdef SPEED_REPORT
   DeceptusU16 elapsed;
#endif
   DeceptusU8 blank, ticks, room_loaded;
   (void)hard_reset;
   VDP_setEnable(FALSE);
   VDP_setScreenWidth320();
   VDP_setPlaneSize(64, 32, TRUE);
   VDP_setBGAAddress(0xc000);
   VDP_setBGBAddress(0xe000);
   VDP_setWindowAddress(0xb000);
   VDP_setSpriteListAddress(0xf000);
   VDP_setHScrollTableAddress(0xf400);
   PAL_setColors(32, smd_sprite_palette2, 16, CPU);
   PAL_setColors(48, smd_sprite_palette3, 16, CPU);
   JOY_setSupport(PORT_1, JOY_SUPPORT_6BTN);
   deceptusAdventureInit(&adventure, &smd_tutorial_definition, &video);
   videoLoad();
   deceptusPacingInit(&pacing, IS_PAL_SYSTEM ? 50 : 60, SMD_PACING_MAX_TICKS);
   audioStart(0);
   previous_vblank = vtimer - 1;
   room_loaded = 0;
   tick_lines = TICK_LINES_FIRST;
   while (1)
   {
      /* a room load is not made up for. */
#ifdef SPEED_REPORT
      /* vtimer once, so the measurement sees the frames the pacing saw. */
      elapsed = room_loaded ? 1 : (DeceptusU16)(vtimer - previous_vblank);
      ticks = deceptusPacingTicks(&pacing, elapsed);
      speedReportPicture(adventure.campaign.room_index, elapsed, pacing.dropped_ticks);
#else
      ticks = deceptusPacingTicks(&pacing, room_loaded ? 1 : (DeceptusU16)(vtimer - previous_vblank));
#endif
      previous_vblank = vtimer;
      room_loaded = 0;
      buttons = inputRead();
      if (loaded_ahead)
      {
         loaded_ahead = 0;
         ticks = 0;
         room_loaded = 1;
      }
      if (ticks_ahead >= ticks)
      {
         ticks_ahead -= ticks;
         ticks = 0;
      }
      else
      {
         ticks -= ticks_ahead;
         ticks_ahead = 0;
      }
      while (ticks)
      {
         --ticks;
         if (deceptusAdventureTick(&adventure, speedReportTick(&adventure, buttons)))
         {
            videoLoad();
            deceptusPacingReset(&pacing);
            tick_lines = TICK_LINES_FIRST;
            room_loaded = 1;
            break;
         }
      }
      audioPlayCues(&adventure.sounds);
      followMusic(&adventure.music);
      grabRopesMeasureOwed(&adventure.campaign.engine);
      deceptusRender(&adventure.campaign.engine, &frame);
      flags = deceptusAdventurePresentationFlags(&adventure);
      smdBackgroundSetFlags(flags);
      smdBackgroundPrepare(frame.camera_x, frame.camera_y);
      smdSpritesPrepare(&adventure, &frame);
      smdSpritesMeasure();
      smdUiPrepare(&adventure);
      smdStormPrepare(&adventure);
      blank =
         smd_background_full || smd_sprite_blank || smd_background_dma_bytes + smd_sprite_upload_bytes + (smd_ui_dirty ? 4096 : 0) > 5500;
      debugWrite(buttons, blank);
#ifndef DECEPTUS_PACING_LOCKED
      /* tick-locked builds keep one tick per picture: their route replay changes the buttons
         between the ticks. */
      if (!room_loaded && !blank)
      {
         runAheadTicks(previous_vblank);
      }
#endif
      audioTransfersBegin();
      SYS_doVBlankProcess();
      if (blank)
      {
         VDP_setEnable(FALSE);
      }
      smdSpritesPreload();
      smdBackgroundCommit();
      smdSpritesCommit();
      smdUiCommit();
      smdStormCommit();
      if (blank)
      {
         SYS_doVBlankProcess();
      }
      audioTransfersEnd();
      VDP_setEnable(TRUE);
      if (load_pending)
      {
         /* the room change a tick ahead started: the new room's first picture comes next, with no
            further ticks, as when a tick in the loop above changes the room. */
         load_pending = 0;
         videoLoad();
         deceptusPacingReset(&pacing);
         tick_lines = TICK_LINES_FIRST;
         ticks_ahead = 0;
         loaded_ahead = 1;
         room_loaded = 1;
      }
   }
   return 0;
}
