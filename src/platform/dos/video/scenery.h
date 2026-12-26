#ifndef DOS_SCENERY_H
#define DOS_SCENERY_H
#include "deceptus/adventure.h"
#include "roomgfx.h"

/* the room's scenery behind and in front of the sprites. background and foreground cells are put
 * together once into a window a little larger than the screen, which wraps round in both
 * directions: when the camera moves, only the cells that come into view are put together, and when
 * an animation changes frame, only its cells. a picture starts as a copy of that window. */

void sceneryRoom(const RoomGraphics* graphics);
/* each animation's frame and whether the game's state shows it, at the game's tick. */
void sceneryAnimate(const DeceptusAdventure* game);
/* the scenery at the camera into picture (width x height). */
void sceneryDraw(DeceptusU8* picture, DeceptusU16 width, DeceptusU16 height, DeceptusI16 camera_x, DeceptusI16 camera_y);
/* the foreground cells again over a screen rectangle where sprites were drawn. */
void sceneryForeground(DeceptusU8* picture, DeceptusI16 x, DeceptusI16 y, DeceptusI16 width, DeceptusI16 height);
#endif
