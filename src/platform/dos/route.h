#ifndef DOS_ROUTE_H
#define DOS_ROUTE_H
#include "deceptus/adventure.h"

/* the route check's replay (tools/verify_dos.py), built in only with DOS_ROUTE: the program reads the
 * opening route's inputs from ROUTE.BIN instead of the keyboard, one tick per picture, writes the game's
 * state at each checkpoint to ROUTE.LOG with a screenshot, and the drawing time of every room to
 * TIMING.LOG. a normal build has none of it. */
#ifdef DOS_ROUTE
DeceptusU8 routeOpen(void);
void routePictureStart(void);
DeceptusU16 routeButtons(void);
/* after a picture: 0 when the route has ended. */
DeceptusU8 routePictureEnd(const DeceptusAdventure* game, const DeceptusU8* picture, const DeceptusU8* palette);
void routeClose(const char* failure);
#else
#define routeOpen() 0
#define routePictureStart()
#define routeButtons() 0
#define routePictureEnd(game, picture, palette) 1
#define routeClose(failure) ((void)(failure))
#endif
#endif
