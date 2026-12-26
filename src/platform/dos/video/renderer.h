#ifndef DOS_RENDERER_H
#define DOS_RENDERER_H
#include "deceptus/adventure.h"
#include "roomgfx.h"

/* draws a whole picture each time into a 320 x 200 picture in ordinary memory: background cells,
 * sprites, foreground cells, then the interface. vgaPresent copies it to the screen. */
#define RENDERER_WIDTH 320
#define RENDERER_HEIGHT 200

/* starts a room: the next picture sets its palette. */
void rendererRoom(const RoomGraphics* graphics);
/* 0 when the frame names something the room cannot show. */
DeceptusU8 rendererDraw(const DeceptusAdventure* game, const DeceptusFrame* frame);
const DeceptusU8* rendererPicture(void);
/* the room palette with the thunderstorm's flash applied, when it changed since the last call; 0 when
 * not. the caller writes it to the DAC during the vertical blank. */
const DeceptusU8* rendererPaletteChange(void);
#endif
