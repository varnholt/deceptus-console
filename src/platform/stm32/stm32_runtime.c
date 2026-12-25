#include "deceptus/game.h"
#include "stm32_renderer.h"
#include "stm32_runtime.h"

#define DECEPTUS_STM32_TICK_MS 16
#define DECEPTUS_STM32_MAX_CATCH_UP 4

extern const DeceptusRoom deceptus_scene;

static DeceptusEngine engine;
static DeceptusFrame frame;
static DeceptusStm32View view;
static const DeceptusStm32Board *active_board;
static const DeceptusStm32Assets *active_assets;

const DeceptusEngine *deceptusStm32Engine(void)
{
   return &engine;
}

const DeceptusFrame *deceptusStm32Frame(void)
{
   return &frame;
}

void deceptusStm32Init(const DeceptusStm32Board *board, const DeceptusStm32Assets *assets)
{
   DeceptusVideoCaps video;

   active_board = board;
   active_assets = assets;
   board->init();
   video.width = assets->view_width;
   video.height = assets->view_height;
   video.max_draws = DECEPTUS_DRAW_CAPACITY;
   deceptusInit(&engine, &deceptus_scene, &video);
   deceptusStm32ViewFit(&view, assets->view_width, assets->view_height, board->width(), board->height());
   deceptusRender(&engine, &frame);
   deceptusStm32Render(&frame, assets, &view, board->framebuffer());
   if (board->present != 0)
   {
      board->present();
   }
}

void deceptusStm32Update(DeceptusU16 buttons, DeceptusU32 elapsed_ms)
{
   DeceptusU32 ticks;

   ticks = elapsed_ms / DECEPTUS_STM32_TICK_MS;
   if (ticks > DECEPTUS_STM32_MAX_CATCH_UP)
   {
      ticks = DECEPTUS_STM32_MAX_CATCH_UP;
   }
   while (ticks)
   {
      deceptusTick(&engine, buttons);
      --ticks;
   }
   deceptusRender(&engine, &frame);
   deceptusStm32Render(&frame, active_assets, &view, active_board->framebuffer());
   if (active_board->present != 0)
   {
      active_board->present();
   }
}

void deceptusStm32Run(const DeceptusStm32Board *board, const DeceptusStm32Assets *assets)
{
   DeceptusU32 previous_ms;
   DeceptusU32 accumulated_ms;

   deceptusStm32Init(board, assets);
   previous_ms = board->milliseconds();
   accumulated_ms = 0;
   for (;;)
   {
      DeceptusU32 now_ms;
      DeceptusU32 elapsed_ms;

      now_ms = board->milliseconds();
      elapsed_ms = now_ms - previous_ms;
      previous_ms = now_ms;
      accumulated_ms += elapsed_ms;
      if (accumulated_ms > DECEPTUS_STM32_TICK_MS * DECEPTUS_STM32_MAX_CATCH_UP)
      {
         accumulated_ms = DECEPTUS_STM32_TICK_MS * DECEPTUS_STM32_MAX_CATCH_UP;
      }
      if (accumulated_ms >= DECEPTUS_STM32_TICK_MS)
      {
         DeceptusU32 steps;

         steps = accumulated_ms / DECEPTUS_STM32_TICK_MS;
         accumulated_ms -= steps * DECEPTUS_STM32_TICK_MS;
         deceptusStm32Update(board->buttons(), steps * DECEPTUS_STM32_TICK_MS);
      }
   }
}
