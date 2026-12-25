#include "stm32_renderer.h"

void deceptusStm32ViewFit(DeceptusStm32View *view, DeceptusU16 view_width, DeceptusU16 view_height,
                          DeceptusU16 display_width, DeceptusU16 display_height)
{
   DeceptusU32 fit_width_height;

   view->width = view_width;
   view->height = view_height;
   view->display_width = display_width;
   view->display_height = display_height;
   view->x = 0;
   view->y = 0;
   view->scaled_width = 0;
   view->scaled_height = 0;
   if (view_width == 0 || view_height == 0 || display_width == 0 || display_height == 0)
   {
      return;
   }
   /* Height that results from filling the display width. */
   fit_width_height = (DeceptusU32)view_height * display_width / view_width;
   if (fit_width_height <= display_height)
   {
      view->scaled_width = display_width;
      view->scaled_height = (DeceptusU16)fit_width_height;
   }
   else
   {
      view->scaled_height = display_height;
      view->scaled_width = (DeceptusU16)((DeceptusU32)view_width * display_height / view_height);
   }
   if (view->scaled_width == 0)
   {
      view->scaled_width = 1;
   }
   if (view->scaled_height == 0)
   {
      view->scaled_height = 1;
   }
   if (view->scaled_width > display_width)
   {
      view->scaled_width = display_width;
   }
   if (view->scaled_height > display_height)
   {
      view->scaled_height = display_height;
   }
   view->x = (DeceptusU16)((display_width - view->scaled_width) / 2);
   view->y = (DeceptusU16)((display_height - view->scaled_height) / 2);
}

static DeceptusU16 roundUpDivide(DeceptusU32 value, DeceptusU32 divisor)
{
   return (DeceptusU16)((value + divisor - 1) / divisor);
}

static void clearFrame(DeceptusU16 *framebuffer, DeceptusU32 pixels)
{
   while (pixels)
   {
      *framebuffer++ = 0;
      --pixels;
   }
}

static void drawBackground(const DeceptusFrame *frame, const DeceptusStm32Scene *scene,
                           const DeceptusStm32View *view, DeceptusU16 *framebuffer)
{
   DeceptusU32 step_whole_x;
   DeceptusU32 step_remainder_x;
   DeceptusU32 step_whole_y;
   DeceptusU32 step_remainder_y;
   DeceptusU32 row_whole;
   DeceptusU32 row_remainder;
   DeceptusU16 dy;

   step_whole_x = view->width / view->scaled_width;
   step_remainder_x = view->width % view->scaled_width;
   step_whole_y = view->height / view->scaled_height;
   step_remainder_y = view->height % view->scaled_height;
   row_whole = 0;
   row_remainder = 0;
   for (dy = 0; dy < view->scaled_height; ++dy)
   {
      DeceptusI16 scene_y;
      DeceptusU32 column_whole;
      DeceptusU32 column_remainder;
      DeceptusU16 dx;
      DeceptusU16 *destination;

      scene_y = (DeceptusI16)(frame->camera_y + (DeceptusI16)row_whole);
      column_whole = 0;
      column_remainder = 0;
      destination = &framebuffer[(DeceptusU32)(view->y + dy) * view->display_width + view->x];
      for (dx = 0; dx < view->scaled_width; ++dx)
      {
         DeceptusI16 scene_x;

         scene_x = (DeceptusI16)(frame->camera_x + (DeceptusI16)column_whole);
         column_whole += step_whole_x;
         column_remainder += step_remainder_x;
         if (column_remainder >= view->scaled_width)
         {
            column_remainder -= view->scaled_width;
            ++column_whole;
         }
         if (scene_x >= 0 && scene_x < (DeceptusI16)scene->width && scene_y >= 0 &&
             scene_y < (DeceptusI16)scene->height)
         {
            destination[dx] = scene->pixels[(DeceptusU32)scene_y * scene->width + (DeceptusU16)scene_x];
         }
         else
         {
            destination[dx] = 0;
         }
      }
      row_whole += step_whole_y;
      row_remainder += step_remainder_y;
      if (row_remainder >= view->scaled_height)
      {
         row_remainder -= view->scaled_height;
         ++row_whole;
      }
   }
}

typedef struct DeceptusStm32Sample
{
   DeceptusU32 whole;
   DeceptusU32 remainder;
   DeceptusU32 step_whole;
   DeceptusU32 step_remainder;
   DeceptusU32 divisor;
} DeceptusStm32Sample;

/* Build an incremental nearest-neighbour source coordinate iterator. */
static void sampleInit(DeceptusStm32Sample *sample, DeceptusU32 start, DeceptusU32 source,
                       DeceptusU32 destination)
{
   DeceptusU32 position;

   position = start * source;
   sample->whole = position / destination;
   sample->remainder = position % destination;
   sample->step_whole = source / destination;
   sample->step_remainder = source % destination;
   sample->divisor = destination;
}

static void sampleStep(DeceptusStm32Sample *sample)
{
   sample->whole += sample->step_whole;
   sample->remainder += sample->step_remainder;
   if (sample->remainder >= sample->divisor)
   {
      sample->remainder -= sample->divisor;
      ++sample->whole;
   }
}

static void drawActors(const DeceptusFrame *frame, const DeceptusStm32Actors *actors,
                       const DeceptusStm32View *view, DeceptusU16 *framebuffer)
{
   DeceptusU16 sheet_width;
   DeceptusU16 frame_count;
   DeceptusU8 index;

   sheet_width = (DeceptusU16)(actors->columns * actors->frame_width);
   frame_count = (DeceptusU16)(actors->columns * actors->rows);
   for (index = 0; index < frame->count; ++index)
   {
      const DeceptusDraw *draw;
      const DeceptusU16 *sheet;
      DeceptusU16 frame_index;
      DeceptusU16 origin_x;
      DeceptusU16 origin_y;
      DeceptusI16 left, right, top, bottom;
      DeceptusU16 first_x, last_x, first_y, last_y;
      DeceptusStm32Sample columns;
      DeceptusU16 dy;

      draw = &frame->draws[index];
      sheet = actors->palettes[draw->palette ? 1 : 0];
      if (sheet == 0)
      {
         continue;
      }
      frame_index = draw->frame;
      if (frame_index >= frame_count)
      {
         continue;
      }
      origin_x = (DeceptusU16)((frame_index % actors->columns) * actors->frame_width);
      origin_y = (DeceptusU16)((frame_index / actors->columns) * actors->frame_height);

      left = draw->x;
      right = (DeceptusI16)(draw->x + actors->frame_width);
      top = draw->y;
      bottom = (DeceptusI16)(draw->y + actors->frame_height);
      if (left < 0)
      {
         left = 0;
      }
      if (top < 0)
      {
         top = 0;
      }
      if (right > (DeceptusI16)view->width)
      {
         right = (DeceptusI16)view->width;
      }
      if (bottom > (DeceptusI16)view->height)
      {
         bottom = (DeceptusI16)view->height;
      }
      if (left >= right || top >= bottom)
      {
         continue;
      }

      /* Destination pixels whose nearest logical sample lies in [left, right). */
      first_x = (DeceptusU16)(view->x + roundUpDivide((DeceptusU32)left * view->scaled_width, view->width));
      last_x = (DeceptusU16)(view->x + roundUpDivide((DeceptusU32)right * view->scaled_width, view->width));
      first_y = (DeceptusU16)(view->y + roundUpDivide((DeceptusU32)top * view->scaled_height, view->height));
      last_y = (DeceptusU16)(view->y + roundUpDivide((DeceptusU32)bottom * view->scaled_height, view->height));
      if (first_y < view->y)
      {
         first_y = view->y;
      }
      if (first_x < view->x)
      {
         first_x = view->x;
      }
      if (last_x > (DeceptusU16)(view->x + view->scaled_width))
      {
         last_x = (DeceptusU16)(view->x + view->scaled_width);
      }
      if (last_y > (DeceptusU16)(view->y + view->scaled_height))
      {
         last_y = (DeceptusU16)(view->y + view->scaled_height);
      }

      sampleInit(&columns, (DeceptusU32)(first_x - view->x), view->width, view->scaled_width);
      for (dy = first_y; dy < last_y; ++dy)
      {
         DeceptusU16 logical_y;
         DeceptusU16 source_y;
         DeceptusStm32Sample rows;
         DeceptusU16 dx;
         DeceptusU16 *destination;

         logical_y = (DeceptusU16)(((DeceptusU32)(dy - view->y) * view->height) / view->scaled_height);
         if (logical_y < (DeceptusU16)top || logical_y >= (DeceptusU16)bottom)
         {
            continue;
         }
         source_y = (DeceptusU16)(origin_y + logical_y - draw->y);
         rows = columns;
         destination = &framebuffer[(DeceptusU32)dy * view->display_width];
         for (dx = first_x; dx < last_x; ++dx)
         {
            DeceptusU16 logical_x;
            DeceptusU16 offset;
            DeceptusU16 pixel;

            logical_x = (DeceptusU16)rows.whole;
            sampleStep(&rows);
            if (logical_x < (DeceptusU16)left || logical_x >= (DeceptusU16)right)
            {
               continue;
            }
            offset = (DeceptusU16)(logical_x - draw->x);
            if (draw->flip_x)
            {
               offset = (DeceptusU16)(actors->frame_width - 1 - offset);
            }
            pixel = sheet[(DeceptusU32)source_y * sheet_width + origin_x + offset];
            if (pixel != actors->transparent)
            {
               destination[dx] = pixel;
            }
         }
      }
   }
}

void deceptusStm32Render(const DeceptusFrame *frame, const DeceptusStm32Assets *assets,
                         const DeceptusStm32View *view, DeceptusU16 *framebuffer)
{
   clearFrame(framebuffer, (DeceptusU32)view->display_width * view->display_height);
   if (view->scaled_width == 0 || view->scaled_height == 0 || assets == 0 || frame == 0)
   {
      return;
   }
   if (assets->scene != 0)
   {
      drawBackground(frame, assets->scene, view, framebuffer);
   }
   if (assets->actors != 0)
   {
      drawActors(frame, assets->actors, view, framebuffer);
   }
}
