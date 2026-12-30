/* the route check's replay (route.h); built only with DOS_ROUTE. the STM32 simulator builds it too
 * (src/platform/stm32/sim/); only the memory figures are DOS's own. */
#include "route.h"
#ifdef __DJGPP__
#include <dpmi.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include "dos_content.h"
#include "system/clock.h"
#include "video/renderer.h"

#define ROOMS 32
/* a picture later than two display frames of the 70 Hz VGA mode breaks the even 35 pictures a second. */
#define LATE_MICROSECONDS 28536UL

typedef struct RoomTiming
{
   DeceptusU32 pictures, late, total, longest;
} RoomTiming;

static DeceptusU16* steps;
static DeceptusU32 step_count, step, consumed;
static DeceptusU8* checkpoint;
static FILE* log_file;
static DeceptusU32 picture_started, part_started;
static DeceptusU32 part_totals[ROUTE_PARTS];
static RoomTiming timings[ROOMS];
static DeceptusU16 shots;
static DeceptusU8 last_room = 0xff;
#ifdef __DJGPP__
/* the least free memory seen, read after every room load. */
static unsigned long least_free = 0xffffffffUL;
#endif

static DeceptusU32 readLong(FILE* file)
{
   DeceptusU8 bytes[4];
   if (fread(bytes, 1, 4, file) != 4)
   {
      return 0xffffffffUL;
   }
   return bytes[0] | ((DeceptusU32)bytes[1] << 8) | ((DeceptusU32)bytes[2] << 16) | ((DeceptusU32)bytes[3] << 24);
}

DeceptusU8 routeOpen(void)
{
   FILE* file;
   DeceptusU32 count, index, value;
   file = fopen("ROUTE.BIN", "rb");
   if (!file)
   {
      return 0;
   }
   step_count = readLong(file);
   if (step_count == 0 || step_count > 100000UL)
   {
      fclose(file);
      return 0;
   }
   steps = (DeceptusU16*)malloc(step_count * 4);
   checkpoint = (DeceptusU8*)calloc(step_count, 1);
   if (!steps || !checkpoint || fread(steps, 4, step_count, file) != step_count)
   {
      fclose(file);
      return 0;
   }
   count = readLong(file);
   for (index = 0; index < count && index < step_count; ++index)
   {
      value = readLong(file);
      if (value < step_count)
      {
         checkpoint[value] = 1;
      }
   }
   fclose(file);
   log_file = fopen("ROUTE.LOG", "w");
   step = consumed = 0;
   return log_file != 0;
}

void routePictureStart(void)
{
   picture_started = part_started = clockMicroseconds();
}

void routeMark(DeceptusU8 part)
{
   DeceptusU32 now;
   now = clockMicroseconds();
   part_totals[part] += now - part_started;
   part_started = now;
}

DeceptusU16 routeButtons(void)
{
   return step < step_count ? steps[step * 2 + 1] : 0;
}

/* an 8-bit BMP of the picture with the room's palette. */
static void screenshot(const DeceptusU8* picture, const DeceptusU8* palette)
{
   char path[16];
   FILE* file;
   DeceptusU8 header[54], entry[4];
   DeceptusU32 size;
   DeceptusI16 row;
   DeceptusU16 index;
   sprintf(path, "SHOT%03u.BMP", (unsigned)shots++);
   file = fopen(path, "wb");
   if (!file)
   {
      return;
   }
   size = 54 + 1024 + RENDERER_WIDTH * RENDERER_HEIGHT;
   for (index = 0; index < 54; ++index)
   {
      header[index] = 0;
   }
   header[0] = 'B';
   header[1] = 'M';
   header[2] = (DeceptusU8)size;
   header[3] = (DeceptusU8)(size >> 8);
   header[4] = (DeceptusU8)(size >> 16);
   header[10] = (DeceptusU8)(54 + 1024);
   header[11] = (DeceptusU8)((54 + 1024) >> 8);
   header[14] = 40;
   header[18] = (DeceptusU8)RENDERER_WIDTH;
   header[19] = (DeceptusU8)(RENDERER_WIDTH >> 8);
   header[22] = (DeceptusU8)RENDERER_HEIGHT;
   header[26] = 1;
   header[28] = 8;
   fwrite(header, 1, 54, file);
   for (index = 0; index < 256; ++index)
   {
      entry[0] = (DeceptusU8)(palette[index * 3 + 2] * 255 / 63);
      entry[1] = (DeceptusU8)(palette[index * 3 + 1] * 255 / 63);
      entry[2] = (DeceptusU8)(palette[index * 3] * 255 / 63);
      entry[3] = 0;
      fwrite(entry, 1, 4, file);
   }
   for (row = RENDERER_HEIGHT - 1; row >= 0; --row)
   {
      fwrite(picture + (DeceptusI32)row * RENDERER_WIDTH, 1, RENDERER_WIDTH, file);
   }
   fclose(file);
}

static void writeState(const DeceptusAdventure* game, DeceptusU32 index)
{
   const DeceptusEngine* engine;
   DeceptusU8 item;
   engine = &game->campaign.engine;
   fprintf(
      log_file,
      "%lu %u %d %d %u %u %u %u %u %u %lu %u",
      (unsigned long)index,
      (unsigned)game->campaign.room_index,
      (int)deceptusFloor(engine->entities[0].x),
      (int)deceptusFloor(engine->entities[0].y),
      (unsigned)game->campaign.mode,
      (unsigned)game->flags,
      (unsigned)engine->health,
      (unsigned)game->campaign.deaths,
      (unsigned)engine->content_error,
      (unsigned)game->has_sword,
      (unsigned long)engine->ticks,
      (unsigned)game->page
   );
   for (item = 0; item < 7; ++item)
   {
      fprintf(log_file, " %u", (unsigned)game->inventory.counts[item]);
   }
   fprintf(log_file, "\n");
   fflush(log_file);
}

DeceptusU8 routePictureEnd(const DeceptusAdventure* game, const DeceptusU8* picture, const DeceptusU8* palette)
{
   DeceptusU32 spent;
   RoomTiming* timing;
   spent = clockMicroseconds() - picture_started;
   /* a picture that loaded a room read files: room loads are timed apart from drawing. */
   if (game->campaign.room_index == last_room)
   {
      timing = &timings[game->campaign.room_index % ROOMS];
      ++timing->pictures;
      timing->total += spent;
      timing->late += spent > LATE_MICROSECONDS;
      timing->longest = spent > timing->longest ? spent : timing->longest;
   }
#ifdef __DJGPP__
   else
   {
      least_free = _go32_dpmi_remaining_physical_memory() < least_free ? _go32_dpmi_remaining_physical_memory() : least_free;
   }
#endif
   last_room = game->campaign.room_index;
   if (step >= step_count)
   {
      return 0;
   }
   ++consumed;
   /* steps without ticks change nothing: their checkpoints see the same state. */
   while (step < step_count && consumed >= steps[step * 2])
   {
      if (checkpoint[step])
      {
         writeState(game, step);
         screenshot(picture, palette);
      }
      ++step;
      consumed = 0;
   }
   return step < step_count;
}

void routeClose(const char* failure)
{
   FILE* file;
   DeceptusU8 room;
#ifdef __DJGPP__
   __dpmi_free_mem_info memory;
#endif
   if (!log_file)
   {
      return;
   }
   fprintf(log_file, "%s %lu\n", failure ? "FAILED" : (step >= step_count ? "DONE" : "STOPPED"), (unsigned long)step);
   fclose(log_file);
   file = fopen("TIMING.LOG", "w");
   if (!file)
   {
      return;
   }
#ifdef __DJGPP__
   __dpmi_get_free_memory_information(&memory);
   fprintf(file, "memory %lu %lu\n", memory.total_number_of_physical_pages * 4096UL, least_free);
#endif
   fprintf(file, "parts");
   for (room = 0; room < ROUTE_PARTS; ++room)
   {
      fprintf(file, " %lu", (unsigned long)part_totals[room]);
   }
   fprintf(file, "\n");
   for (room = 0; room < ROOMS; ++room)
   {
      if (timings[room].pictures)
      {
         fprintf(
            file,
            "%u %lu %lu %lu %lu\n",
            (unsigned)room,
            (unsigned long)timings[room].pictures,
            (unsigned long)timings[room].late,
            (unsigned long)timings[room].total,
            (unsigned long)timings[room].longest
         );
      }
   }
   fclose(file);
}
