#ifndef DOS_ROUTE_H
#define DOS_ROUTE_H
#include "deceptus/adventure.h"

/* the route check's replay (tools/verify_dos.py), built in only with DOS_ROUTE: the program reads the
 * opening route's inputs from ROUTE.BIN instead of the keyboard, one tick per picture, writes the game's
 * state at each checkpoint to ROUTE.LOG with a screenshot, and the drawing time of every room to
 * TIMING.LOG. a normal build has none of it. */
#define ROUTE_PART_TICKS 0
#define ROUTE_PART_BACKGROUND 1
#define ROUTE_PART_SPRITES 2
#define ROUTE_PART_FOREGROUND 3
#define ROUTE_PART_INTERFACE 4
#define ROUTE_PART_PRESENT 5
#define ROUTE_PARTS 6

#ifdef DOS_ROUTE
DeceptusU8 routeOpen(void);
void routePictureStart(void);
DeceptusU16 routeButtons(void);
/* the time since the previous mark goes to one part of the picture's work (ROUTE_PART_...). */
void routeMark(DeceptusU8 part);
/* after a picture: 0 when the route has ended. */
DeceptusU8 routePictureEnd(const DeceptusAdventure* game, const DeceptusU8* picture, const DeceptusU8* palette);
void routeClose(const char* failure);
#else
#define routeOpen() 0
#define routePictureStart()
#define routeButtons() 0
#define routeMark(part)
#define routePictureEnd(game, picture, palette) 1
#define routeClose(failure) ((void)(failure))
#endif
#endif
