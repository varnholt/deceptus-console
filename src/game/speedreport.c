/* game speed per room over the opening route (include/deceptus/speedreport.h); built only with
 * SPEED_REPORT. no multiplication or division: on the SNES the S-CPU calls in here too, and this
 * object is built with the SA-1's arithmetic. */
#include "deceptus/speedreport.h"

SpeedReport speed_report;

static DeceptusU8 checkpointMatches(const DeceptusAdventure* game, const SpeedReportCheckpoint* expected)
{
   DeceptusU8 index;
   if ((game->campaign.room_index != expected->room) || (game->flags != expected->flags) ||
       (game->campaign.engine.health != expected->health) || (game->campaign.deaths != expected->deaths) ||
       (game->has_sword != expected->has_sword))
   {
      return 0;
   }
   for (index = 0; index < 7; ++index)
   {
      if (game->inventory.counts[index] != expected->inventory[index])
      {
         return 0;
      }
   }
   return 1;
}

/* the state after the last tick of the current step, before the next step's first tick. */
static void finishStep(const DeceptusAdventure* game)
{
   const SpeedReportCheckpoint* checkpoint;
   if (speed_report.checkpoints < speed_route_checkpoint_count)
   {
      checkpoint = &speed_route_checkpoints[speed_report.checkpoints];
      if (checkpoint->step == speed_report.step)
      {
         if (!checkpointMatches(game, checkpoint) && !speed_report.failed_checkpoint)
         {
            speed_report.failed_checkpoint = speed_report.checkpoints + 1;
         }
         ++speed_report.checkpoints;
      }
   }
   ++speed_report.step;
   speed_report.step_ticks = 0;
}

DeceptusU16 speedReportTick(const DeceptusAdventure* game, DeceptusU16 buttons)
{
   (void)buttons;
   if (speed_report.marker[0] != SPEED_REPORT_MARKER_0)
   {
      speed_report.marker[0] = SPEED_REPORT_MARKER_0;
      speed_report.marker[1] = SPEED_REPORT_MARKER_1;
      speed_report.picture_room = 0xffff;
   }
   if (speed_report.finished)
   {
      return 0;
   }
   while ((speed_report.step < speed_route_step_count) &&
          (speed_report.step_ticks >= speed_route_steps[speed_report.step << 1]))
   {
      finishStep(game);
   }
   if (speed_report.step >= speed_route_step_count)
   {
      speed_report.final_room = game->campaign.room_index;
      speed_report.finished = 1;
      return 0;
   }
   ++speed_report.step_ticks;
   if (game->campaign.room_index < SPEED_REPORT_ROOMS)
   {
      ++speed_report.rooms[game->campaign.room_index].ticks;
   }
   return speed_route_steps[(speed_report.step << 1) + 1];
}

void speedReportPicture(DeceptusU8 room, DeceptusU16 elapsed_frames, const DeceptusPacing* pacing)
{
   SpeedReportRoom* counters;
   DeceptusU16 dropped;
   dropped = (DeceptusU16)(pacing->dropped_ticks - speed_report.dropped_total);
   speed_report.dropped_total = pacing->dropped_ticks;
   if (speed_report.finished || (speed_report.marker[0] != SPEED_REPORT_MARKER_0) || (room >= SPEED_REPORT_ROOMS))
   {
      return;
   }
   if (room != speed_report.picture_room)
   {
      speed_report.picture_room = room;
      return;
   }
   counters = &speed_report.rooms[room];
   counters->dropped += dropped;
   ++counters->pictures;
   counters->frames += elapsed_frames;
   if (elapsed_frames > counters->worst)
   {
      counters->worst = elapsed_frames;
   }
}

DeceptusU8 speedReportFinished(void)
{
   return (DeceptusU8)speed_report.finished;
}
