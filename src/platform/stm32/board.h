#ifndef STM32_BOARD_H
#define STM32_BOARD_H
#include "deceptus/types.h"

/* what the main loop (main.c) needs from the machine. disco/board.c implements it on the
 * STM32F769I-DISCO, sim/board.c in a window on Windows. the picture is the MS-DOS port's: 320 x 200,
 * one palette index per pixel, drawn by src/platform/dos/video/. */

/* the clock counts in 1/BOARD_CLOCK_HZ seconds; the pacing treats each count as a display frame
   (include/deceptus/pacing.h), so the game keeps its speed whatever the panel's refresh rate is. */
#define BOARD_CLOCK_HZ 240

/* starts the machine: clocks, memory, display, input. 0 when something is missing. */
DeceptusU8 boardOpen(void);
/* the room image (tools/build_stm32.py) and its size in bytes. */
const DeceptusU8* boardRoomImage(void);
DeceptusU32 boardRoomImageSize(void);
DeceptusU32 boardClock(void);
/* the buttons held now (DECEPTUS_LEFT, DECEPTUS_JUMP, ...). */
DeceptusU16 boardButtons(void);
/* shows the picture from the next vertical blank on. palette, when not 0, is the new palette: 256
   red, green, blue triples of 0 to 63. */
void boardPresent(const DeceptusU8* picture, const DeceptusU8* palette);
/* 1 when the player closed the game (the simulator's window); the board never quits. */
DeceptusU8 boardQuit(void);
#endif
