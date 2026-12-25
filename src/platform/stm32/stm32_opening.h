#ifndef DECEPTUS_STM32_OPENING_H
#define DECEPTUS_STM32_OPENING_H

#include "deceptus/adventure.h"
#include "deceptus/types.h"
#include "stm32_board.h"

/* SDRAM scratch reserved for the opening runtime.  It holds a copy of the
 * shared graphics tables (about 4.7 MiB), one room's tiles/cells (about
 * 0.4 MiB) and the composed room background and foreground layers (up to
 * about 2.1 MiB).  The board must provide this much writable memory. */
#define DECEPTUS_STM32_SCRATCH_BYTES (8 * 1024 * 1024)

/* `data` is the opening.bin image, memory mapped on the board or loaded into
 * host memory by the simulator.  `scratch` is DECEPTUS_STM32_SCRATCH_BYTES of
 * writable memory, for example external SDRAM. */
void deceptusStm32OpeningInit(const DeceptusStm32Board* board, const DeceptusU8* data, DeceptusU8* scratch);
void deceptusStm32OpeningUpdate(DeceptusU16 buttons, DeceptusU32 elapsed_ms);
void deceptusStm32OpeningRun(const DeceptusStm32Board* board, const DeceptusU8* data, DeceptusU8* scratch);

/* read-only state for diagnostics and the Windows simulator. */
const DeceptusAdventure* deceptusStm32OpeningGame(void);

#ifdef DECEPTUS_STM32_SIMULATION
/* simulator only: restart the opening at one room with the player spawned. */
void deceptusStm32OpeningSimRoom(DeceptusU8 room);
#endif

#endif
