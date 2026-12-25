#ifndef AMIGA_VIDEO_MESSAGEBOX_H
#define AMIGA_VIDEO_MESSAGEBOX_H

#include "amiga_message_box.h"
#include "deceptus/adventure.h"
#include "opening_renderer.h"

/* the dialogue box: its own bitplane region, shown by the copper on the box rows (messagebox.c). */

/* the room's page in the region (BOX_NO_PAGE: none) and whether the list being built shows it. */
#define BOX_NO_PAGE 0xffff
extern DeceptusU16 box_page;
extern DeceptusU8 box_visible;
/* set while composed text rows wait for the vertical blank to copy them into the region. */
extern volatile DeceptusU8 box_commit;
/* per list: its COLOR01 move in the box palette, 0 when the list shows no box. */
extern DeceptusU16* box_palette_moves[PAGE_COUNT];

void resetMessageBox(void);
/* the open dialogue's page in the room's box file, BOX_NO_PAGE when no box shows. */
DeceptusU16 messageBoxPage(const DeceptusAdventure* game);
/* lends the box its memory before the picture's bobs take frames from the arena. */
void lendBoxMemoryAhead(const DeceptusAdventure* game);
/* work for the next page that touches no page, while the previous page waits to be shown. */
void prepareMessageBoxAhead(const DeceptusAdventure* game);
/* one step of preparing the open page; whether the region holds a page to show. */
DeceptusU8 prepareMessageBox(const DeceptusAdventure* game);
/* whether a box is shown or being prepared. */
DeceptusU8 messageBoxWanted(void);
/* in the vertical blank: the composed text rows into the region. */
void commitBoxText(void);
/* the plane pointer events of a list that shows the box. */
void boxCopper(DeceptusU16** cursor, const DeceptusU16* start, DeceptusU16* wraps, DeceptusU16 delay);

#endif
