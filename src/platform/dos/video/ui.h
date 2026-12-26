#ifndef DOS_UI_H
#define DOS_UI_H
#include "deceptus/adventure.h"

/* the interface over the room: the title menu, pause and other menus, dialogue pages, the room name
 * and the interaction prompt, as black boxes with the original's pixel font in white. the layout is
 * the Amiga's (src/platform/amiga/video/opening_ui.c), moved up to fit 200 rows. */
#define UI_LABEL_ROWS 24

void uiDraw(const DeceptusAdventure* game, DeceptusU8* picture, DeceptusU16 width, DeceptusU16 height);
#endif
