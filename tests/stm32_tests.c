#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "deceptus/game.h"
#include "stm32_renderer.h"
#include "stm32_runtime.h"
#include "stm32_preview_assets.h"

/* Native check of the portable STM32 backend: rendering math and the
 * init/update loop, driven through a fake board instead of ST hardware. */

static DeceptusU16 display[800 * 472];
static DeceptusU16 small_display[256 * 224];
static DeceptusU16 fake_buttons;
static DeceptusU32 fake_milliseconds;
static DeceptusU16 *fake_framebuffer = small_display;
static DeceptusU16 fake_width = 256;
static DeceptusU16 fake_height = 224;
static int fake_init_count;

static void fakeInit(void)
{
   ++fake_init_count;
}

static DeceptusU16 fakeWidth(void)
{
   return fake_width;
}

static DeceptusU16 fakeHeight(void)
{
   return fake_height;
}

static DeceptusU16 *fakeFramebuffer(void)
{
   return fake_framebuffer;
}

static DeceptusU16 fakeReadButtons(void)
{
   return fake_buttons;
}

static DeceptusU32 fakeReadMilliseconds(void)
{
   return fake_milliseconds;
}

static const DeceptusStm32Board fakeBoard = {
   "fake",
   fakeInit,
   fakeWidth,
   fakeHeight,
   fakeFramebuffer,
   fakeReadButtons,
   fakeReadMilliseconds,
   0
};

static void referenceRender(const DeceptusFrame *frame, const DeceptusStm32Assets *assets,
                            const DeceptusStm32View *view, DeceptusU16 *framebuffer)
{
   DeceptusU16 dx;
   DeceptusU16 dy;
   DeceptusU8 index;

   for (dy = 0; dy < view->display_height; ++dy)
   {
      for (dx = 0; dx < view->display_width; ++dx)
      {
         framebuffer[(DeceptusU32)dy * view->display_width + dx] = 0;
      }
   }
   for (dy = 0; dy < view->scaled_height; ++dy)
   {
      DeceptusI16 scene_y;
      scene_y = (DeceptusI16)(frame->camera_y + (DeceptusU16)((DeceptusU32)dy * view->height / view->scaled_height));
      for (dx = 0; dx < view->scaled_width; ++dx)
      {
         DeceptusI16 scene_x;
         scene_x = (DeceptusI16)(frame->camera_x + (DeceptusU16)((DeceptusU32)dx * view->width / view->scaled_width));
         if (scene_x >= 0 && scene_x < (DeceptusI16)assets->scene->width && scene_y >= 0 &&
             scene_y < (DeceptusI16)assets->scene->height)
         {
            framebuffer[(DeceptusU32)(view->y + dy) * view->display_width + view->x + dx] =
               assets->scene->pixels[(DeceptusU32)scene_y * assets->scene->width + (DeceptusU16)scene_x];
         }
      }
   }
   for (index = 0; index < frame->count; ++index)
   {
      const DeceptusDraw *draw;
      const DeceptusU16 *sheet;
      DeceptusU16 origin_x;
      DeceptusU16 origin_y;
      DeceptusU16 frame_index;
      DeceptusU16 sheet_width;

      draw = &frame->draws[index];
      sheet = assets->actors->palettes[draw->palette ? 1 : 0];
      frame_index = draw->frame;
      if (sheet == 0 || frame_index >= (DeceptusU16)(assets->actors->columns * assets->actors->rows))
      {
         continue;
      }
      sheet_width = (DeceptusU16)(assets->actors->columns * assets->actors->frame_width);
      origin_x = (DeceptusU16)((frame_index % assets->actors->columns) * assets->actors->frame_width);
      origin_y = (DeceptusU16)((frame_index / assets->actors->columns) * assets->actors->frame_height);
      for (dy = 0; dy < view->scaled_height; ++dy)
      {
         DeceptusU16 logical_y;
         DeceptusI16 local_y;
         logical_y = (DeceptusU16)((DeceptusU32)dy * view->height / view->scaled_height);
         local_y = (DeceptusI16)logical_y - draw->y;
         if (local_y < 0 || local_y >= (DeceptusI16)assets->actors->frame_height)
         {
            continue;
         }
         for (dx = 0; dx < view->scaled_width; ++dx)
         {
            DeceptusU16 logical_x;
            DeceptusI16 local_x;
            DeceptusU16 pixel;
            logical_x = (DeceptusU16)((DeceptusU32)dx * view->width / view->scaled_width);
            local_x = (DeceptusI16)logical_x - draw->x;
            if (local_x < 0 || local_x >= (DeceptusI16)assets->actors->frame_width)
            {
               continue;
            }
            if (draw->flip_x)
            {
               local_x = (DeceptusI16)(assets->actors->frame_width - 1 - local_x);
            }
            pixel = sheet[(DeceptusU32)(origin_y + local_y) * sheet_width + origin_x + local_x];
            if (pixel != assets->actors->transparent)
            {
               framebuffer[(DeceptusU32)(view->y + dy) * view->display_width + view->x + dx] = pixel;
            }
         }
      }
   }
}

static void compareBuffer(const DeceptusU16 *actual, const DeceptusU16 *expected, DeceptusU32 pixels)
{
   DeceptusU32 index;
   for (index = 0; index < pixels; ++index)
   {
      if (actual[index] != expected[index])
      {
         printf("pixel %lu differs: %04X != %04X\n", (unsigned long)index, actual[index], expected[index]);
         assert(0);
      }
   }
}

static void testViewFit(void)
{
   DeceptusStm32View view;

   deceptusStm32ViewFit(&view, 256, 224, 800, 472);
   assert(view.x == 130 && view.y == 0);
   assert(view.scaled_width == 539 && view.scaled_height == 472);
   deceptusStm32ViewFit(&view, 256, 224, 256, 224);
   assert(view.x == 0 && view.y == 0 && view.scaled_width == 256 && view.scaled_height == 224);
   deceptusStm32ViewFit(&view, 256, 224, 320, 240);
   assert(view.x == 23 && view.y == 0 && view.scaled_width == 274 && view.scaled_height == 240);
}

static void testRendererMatchesReference(void)
{
   static DeceptusU16 expected[800 * 472];
   DeceptusFrame frame;
   DeceptusStm32View view;

   memset(&frame, 0, sizeof(frame));
   frame.camera_x = 37;
   frame.camera_y = 5;
   frame.count = 2;
   frame.draws[0].x = 20;
   frame.draws[0].y = -10;
   frame.draws[0].frame = 3;
   frame.draws[0].palette = 0;
   frame.draws[0].flip_x = 1;
   frame.draws[1].x = 110;
   frame.draws[1].y = 80;
   frame.draws[1].frame = 18;
   frame.draws[1].palette = 1;
   frame.draws[1].flip_x = 0;

   deceptusStm32ViewFit(&view, 256, 224, 256, 224);
   referenceRender(&frame, &deceptusStm32PreviewAssets, &view, expected);
   deceptusStm32Render(&frame, &deceptusStm32PreviewAssets, &view, small_display);
   compareBuffer(small_display, expected, 256 * 224);

   deceptusStm32ViewFit(&view, 256, 224, 800, 472);
   referenceRender(&frame, &deceptusStm32PreviewAssets, &view, expected);
   deceptusStm32Render(&frame, &deceptusStm32PreviewAssets, &view, display);
   compareBuffer(display, expected, 800 * 472);
}

static void testRuntimeTick(void)
{
   DeceptusStm32View view;
   static DeceptusU16 expected[256 * 224];
   DeceptusI16 start_x;
   DeceptusI16 start_camera;

   fake_width = 256;
   fake_height = 224;
   fake_framebuffer = small_display;
   fake_buttons = 0;
   fake_milliseconds = 0;
   fake_init_count = 0;

   deceptusStm32Init(&fakeBoard, &deceptusStm32PreviewAssets);
   assert(fake_init_count == 1);
   assert(deceptusStm32Engine()->ticks == 0);
   view.width = 256;
   view.height = 224;
   view.display_width = 256;
   view.display_height = 224;
   view.x = 0;
   view.y = 0;
   view.scaled_width = 256;
   view.scaled_height = 224;
   referenceRender(deceptusStm32Frame(), &deceptusStm32PreviewAssets, &view, expected);
   compareBuffer(small_display, expected, 256 * 224);

   start_x = deceptusStm32Engine()->entities[0].x;
   start_camera = deceptusStm32Engine()->camera_x;
   fake_buttons = DECEPTUS_RIGHT;
   deceptusStm32Update(DECEPTUS_RIGHT, 16);
   assert(deceptusStm32Engine()->ticks == 1);
   deceptusStm32Update(DECEPTUS_RIGHT, 16 * 4);
   assert(deceptusStm32Engine()->ticks == 5);
   /* catch-up is capped at four ticks, even for a long stall. */
   deceptusStm32Update(DECEPTUS_RIGHT, 1000);
   assert(deceptusStm32Engine()->ticks == 9);
   assert(deceptusStm32Engine()->entities[0].x > start_x || deceptusStm32Engine()->camera_x != start_camera);
   /* the framebuffer holds the latest frame after the update loop. */
   referenceRender(deceptusStm32Frame(), &deceptusStm32PreviewAssets, &view, expected);
   compareBuffer(small_display, expected, 256 * 224);
}

int main(void)
{
   testViewFit();
   testRendererMatchesReference();
   testRuntimeTick();
   puts("stm32 renderer and runtime checks passed");
   return 0;
}
