#ifndef DECEPTUS_STM32_BOARD_H
#define DECEPTUS_STM32_BOARD_H

#include "deceptus/engine.h"

/* Board port contract for the STM32 backend.
 *
 * A board port provides one static instance of this table.  The portable
 * runtime owns simulation, rendering and pacing; the table owns only the
 * hardware differences: display bring-up, a linear RGB565 framebuffer, button
 * state, a monotonic millisecond clock and an optional present hook (for
 * example an LTDC layer swap).
 *
 * Framebuffer layout: display_width * display_height uint16_t values in
 * row-major order, 5-6-5 RGB in native little-endian order.  The port may
 * return a different buffer from each framebuffer() call to double-buffer.
 *
 * buttons() returns the Deceptus button mask (DECEPTUS_LEFT, DECEPTUS_RIGHT,
 * DECEPTUS_JUMP, ...).  The runtime applies edge detection inside the shared
 * game layer, so the port only reports held buttons. */
typedef struct DeceptusStm32Board
{
   const char *name;
   /* Bring up clocks, memory, display and input.  Called once before any
    * dimension, framebuffer or input hook. */
   void (*init)(void);
   DeceptusU16 (*width)(void);
   DeceptusU16 (*height)(void);
   DeceptusU16 *(*framebuffer)(void);
   DeceptusU16 (*buttons)(void);
   /* Monotonic milliseconds; 32-bit wrap is fine. */
   DeceptusU32 (*milliseconds)(void);
   /* Optional: flush or swap after a frame; may be 0. */
   void (*present)(void);
} DeceptusStm32Board;

#endif
