#ifndef ROPE_LINK_H
#define ROPE_LINK_H
#include "deceptus/appearance.h"
#include "deceptus/types.h"

/* the grab rope is drawn as straight pieces between points along it, each turned to its direction:
 * image k of a piece runs at -90 + 11.25 k degrees from straight down towards the right, so image
 * ROPE_LINK_ANGLES / 2 hangs straight down. the plain link images come first, then the knot piece,
 * which never turns; all are ROPE_LINK_CELL square around the piece's centre. */
#define ROPE_LINK_ANGLES 17
#define ROPE_LINK_IMAGE_KNOT ROPE_LINK_ANGLES
#define ROPE_LINK_IMAGE_COUNT (ROPE_LINK_ANGLES + 1)
#define ROPE_LINK_CELL 24
/* rope length per plain link, in pixels along the rope. a build may draw longer links (fewer pieces)
 * up to ROPE_LINK_CELL - 4; its piece images are made to match. */
#ifndef ROPE_LINK_LENGTH
#define ROPE_LINK_LENGTH 8
#endif
/* the knot at the top of the rope image: its rows, and the row tied to the anchor (the original's
 * pin property). the rows above the pin stand still above the anchor, so the knot piece hangs
 * straight with that row at its cell's centre, and the plain links start at the anchor. */
#define ROPE_KNOT_LENGTH 16
#define ROPE_KNOT_PIN 11

/* the angle image for a piece running dx, dy; a piece looks the same in both directions. */
DeceptusU8 ropeLinkAngle(DeceptusI16 dx, DeceptusI16 dy);
/* the cell's top left for a piece from x0, y0 to x1, y1 that covers covered px of a piece drawn
 * full px long: centred on its points, and a shorter last piece ending at x1, y1. */
void ropeLinkCell(
   DeceptusI16 x0,
   DeceptusI16 y0,
   DeceptusI16 x1,
   DeceptusI16 y1,
   DeceptusU16 covered,
   DeceptusU16 full,
   DeceptusI16* x,
   DeceptusI16* y
);

/* the shared grab rope drawing in parts, for a platform's own rope_sprites: whether a rope can show
   at the current camera, and its pieces in screen coordinates: the knot first, then the links. */
DeceptusU8 isRopeOnScreen(const struct DeceptusEngine* engine, DeceptusU8 rope);
DeceptusU8 emitRopePieces(const struct DeceptusEngine* engine, DeceptusU8 rope, DeceptusSpriteEmitter emit, void* context);
/* emitRopePieces with the same pieces, found by stepping along each link: one division per link and
   step size instead of a multiply and a division per piece. */
DeceptusU8 emitRopePiecesStepped(const struct DeceptusEngine* engine, DeceptusU8 rope, DeceptusSpriteEmitter emit, void* context);

#endif
