#ifndef DOS_VGA_H
#define DOS_VGA_H
#include "deceptus/types.h"

/* VGA mode 13h: 320 x 200 pixels, one byte each, 256 colours, refreshed at about 70 Hz. the game draws
 * into a picture in ordinary memory and copies it to the screen during the vertical blank. */
#define VGA_WIDTH 320
#define VGA_HEIGHT 200
/* display frames per second of mode 13h, in 1/1000 Hz (70.086 Hz). */
#define VGA_REFRESH_MILLIHERTZ 70086UL

/* switches to mode 13h with near pointers to video memory; 0 when the machine has no VGA. */
DeceptusU8 vgaOpen(void);
/* back to the text mode the program started in. */
void vgaClose(void);
/* all 256 entries, three 6-bit channels each. */
void vgaSetPalette(const DeceptusU8* colours);
/* entries [first, first + count), three 6-bit channels each. */
void vgaSetColours(DeceptusU8 first, DeceptusU16 count, const DeceptusU8* colours);
/* waits for the start of the next vertical blank. */
void vgaWaitBlank(void);
/* copies a 320 x 200 picture to the screen. */
void vgaPresent(const DeceptusU8* picture);
#endif
