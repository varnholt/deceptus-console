#ifndef DECEPTUS_PHYSICS_H
#define DECEPTUS_PHYSICS_H

#include "deceptus/engine.h"

/* signed room-local fixed position to collision-cell coordinate. */
DeceptusI16 deceptusPositionCell(DeceptusFixed position);
#if defined(__GNUC__) && (DECEPTUS_ONE * DECEPTUS_CELL_SIZE == 128)
/* the floor by the cell size in fixed units, as an arithmetic shift (deceptusFloor, deceptus/types.h). */
#define deceptusPositionCell(position) ((DeceptusI16)((DeceptusFixed)(position) >> 7))
#endif
DeceptusU8 deceptusBodyClear(
   const DeceptusRoom* room,
   const DeceptusMechanismSet* mechanisms,
   DeceptusFixed x,
   DeceptusFixed y,
   DeceptusU8 half_width,
   DeceptusU8 height
);
/* axis-separated swept body movement. a move of a cell or more per tick, as at a
 * low tick rate, is made in pieces of less than a cell; the caller supplies its
 * body size and applies acceleration. */
void deceptusMoveHorizontal(const DeceptusRoom* room, DeceptusEntity* entity, DeceptusU8 half_width, DeceptusU8 height);
void deceptusMoveVertical(const DeceptusRoom* room, DeceptusEntity* entity, DeceptusU8 half_width, DeceptusU8 height);
void deceptusMoveHorizontalDynamic(
   const DeceptusRoom* room,
   DeceptusEntity* entity,
   DeceptusU8 half_width,
   DeceptusU8 height,
   const DeceptusMechanismSet* mechanisms
);
void deceptusMoveVerticalDynamic(
   const DeceptusRoom* room,
   DeceptusEntity* entity,
   DeceptusU8 half_width,
   DeceptusU8 height,
   const DeceptusMechanismSet* mechanisms
);

DeceptusI16 deceptusWallSide(const DeceptusRoom* room, const DeceptusEntity* entity, const DeceptusMechanismSet* mechanisms);

#endif
