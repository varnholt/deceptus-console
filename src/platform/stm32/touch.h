#ifndef STM32_TOUCH_H
#define STM32_TOUCH_H
#include "deceptus/types.h"

/* the board has no pad: invisible zones on the touch panel stand in for it. the left part of the
 * panel moves (up and down above, left and right below), the right part acts (pause and jump/back
 * above, sword and jump/confirm below), a touch at the top centre opens the inventory. */

/* the buttons a touch at x, y holds on a panel of width x height. */
DeceptusU16 touchButtons(DeceptusU16 x, DeceptusU16 y, DeceptusU16 width, DeceptusU16 height);
#endif
