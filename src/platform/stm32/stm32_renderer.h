#ifndef DECEPTUS_STM32_RENDERER_H
#define DECEPTUS_STM32_RENDERER_H

#include "deceptus/engine.h"
#include "stm32_assets.h"

/* Fitted logical view inside a physical display.  Scaling is uniform and
 * nearest-neighbour so the source pixel grid stays intact on any panel size. */
typedef struct DeceptusStm32View
{
   DeceptusU16 width;
   DeceptusU16 height;
   DeceptusU16 display_width;
   DeceptusU16 display_height;
   DeceptusU16 x;
   DeceptusU16 y;
   DeceptusU16 scaled_width;
   DeceptusU16 scaled_height;
} DeceptusStm32View;

/* Compute the centered, aspect-preserving destination rectangle. */
void deceptusStm32ViewFit(DeceptusStm32View *view, DeceptusU16 view_width, DeceptusU16 view_height,
                          DeceptusU16 display_width, DeceptusU16 display_height);

/* Draw one logical frame into an RGB565 framebuffer without heap storage.
 * The whole framebuffer is cleared; areas outside the fitted view stay black. */
void deceptusStm32Render(const DeceptusFrame *frame, const DeceptusStm32Assets *assets,
                         const DeceptusStm32View *view, DeceptusU16 *framebuffer);

#endif
