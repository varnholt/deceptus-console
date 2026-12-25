#include "arith.h"
#include "deceptus/physics.h"
#include "deceptus/tickrate.h"

/* the longest move one piece of a body's movement makes: less than one collision cell. */
#define PIECE_MAX (DECEPTUS_FIXED(DECEPTUS_CELL_SIZE) - 1)

/* the parentheses keep the macro of the same name (deceptus/types.h) from replacing it. */
DeceptusI16(deceptusFloor)(DeceptusFixed value)
{
   if (value >= 0)
   {
      return (DeceptusI16)(value / DECEPTUS_ONE);
   }
   return (DeceptusI16)(-1 - ((-1 - value) / DECEPTUS_ONE));
}

DeceptusI16 deceptusRateStep(DeceptusU8* fraction, DeceptusU16 per_tick_256)
{
   DeceptusU16 total;
   total = (DeceptusU16)(*fraction + per_tick_256);
   *fraction = (DeceptusU8)total;
   return (DeceptusI16)(total >> 8);
}

DeceptusU8 roomCellReference(const DeceptusRoom* room, DeceptusI16 column, DeceptusI16 row)
{
   if (column < 0 || column >= room->columns || row < 0)
   {
      return DECEPTUS_SOLID;
   }
   if (row >= room->rows)
   {
      return DECEPTUS_EMPTY;
   }
   /* an explicit 16x16 -> 32-bit product: the same value everywhere, and one multiply instruction
      instead of a library call on 16-bit cpus (include/arith.h). */
   return room->collision[arithMulU16((DeceptusU16)row, (DeceptusU16)room->columns) + (DeceptusU16)column];
}

#ifndef PLATFORM_ROOM_CELL
DeceptusU8 deceptusCell(const DeceptusRoom* room, DeceptusI16 column, DeceptusI16 row)
{
   return roomCellReference(room, column, row);
}
#endif

/* a cell is DECEPTUS_ONE * DECEPTUS_CELL_SIZE units wide: the floor of the pixel's floor by the cell size
   is the floor by that product, one division instead of two. */
DeceptusI16(deceptusPositionCell)(DeceptusFixed position)
{
   if (position >= 0)
   {
      return (DeceptusI16)(position / (DECEPTUS_ONE * DECEPTUS_CELL_SIZE));
   }
   return (DeceptusI16)(-1 - ((-1 - position) / (DECEPTUS_ONE * DECEPTUS_CELL_SIZE)));
}

/* cells per solid bin of the mechanism set, and the cells its bins cover along each axis. */
#define BIN_CELLS (DECEPTUS_SOLID_BIN_SIZE / DECEPTUS_CELL_SIZE)
#define BINNED_CELLS (DECEPTUS_SOLID_BIN_COUNT * BIN_CELLS)

/* whether a mechanism may cover a cell of a block inside the room's sides and below its top, by the solid
   bins of the block's columns and rows. without a candidate there deceptusMechanismSolid finds nothing,
   and this inline test is much cheaper than its call. */
static DeceptusU8 blockMayHoldMechanism(
   const DeceptusMechanismSet* mechanisms,
   DeceptusI16 left,
   DeceptusI16 top,
   DeceptusI16 right,
   DeceptusI16 bottom
)
{
   DeceptusU32 columns, rows;
   DeceptusI16 bin;
   if ((right >= BINNED_CELLS) || (bottom >= BINNED_CELLS))
   {
      return 1;
   }
   columns = 0;
   for (bin = left / BIN_CELLS; bin <= right / BIN_CELLS; ++bin)
   {
      columns |= mechanisms->solid_columns[bin];
   }
   rows = 0;
   for (bin = top / BIN_CELLS; bin <= bottom / BIN_CELLS; ++bin)
   {
      rows |= mechanisms->solid_rows[bin];
   }
   return ((columns & rows) | mechanisms->solid_outside) != 0;
}

/* whether any cell from left, top to right, bottom stops a body: its collision value has a bit of mask,
 * or a solid mechanism covers it. cells beyond the room's sides and top are solid, those below it empty.
 * a query reads a whole block of cells, so it finds the first row's cells with one multiply and steps
 * from row to row by the room's width. a mechanism is solid in a cell when its rectangle overlaps the
 * cell's; the cells tile the block and every mechanism rectangle has a positive size, so one test of the
 * block's rectangle answers for all of them.
 * sideways leaves moveable boxes out: a body moving sideways meets them at their exact edge. */
static DeceptusU8 cellsBlock(
   const DeceptusRoom* room,
   const DeceptusMechanismSet* mechanisms,
   DeceptusI16 left,
   DeceptusI16 top,
   DeceptusI16 right,
   DeceptusI16 bottom,
   DeceptusU8 mask,
   DeceptusU8 sideways
)
{
   DeceptusRect bounds;
   const DeceptusU8* cells;
   DeceptusI16 column, row;
   if ((left > right) || (top > bottom))
   {
      return 0;
   }
   /* a solid border cell is in the block, and every mask holds DECEPTUS_SOLID. */
   if ((left < 0) || (right >= room->columns) || (top < 0))
   {
      return 1;
   }
   if (top < room->rows)
   {
      cells = room->collision + arithMulU16((DeceptusU16)top, room->columns);
      for (row = top; (row <= bottom) && (row < room->rows); ++row)
      {
         for (column = left; column <= right; ++column)
         {
            if (cells[column] & mask)
            {
               return 1;
            }
         }
         cells += room->columns;
      }
   }
   if ((mechanisms == 0) || (mechanisms->count == 0) || (blockMayHoldMechanism(mechanisms, left, top, right, bottom) == 0))
   {
      return 0;
   }
   bounds.x = left * DECEPTUS_CELL_SIZE;
   bounds.y = top * DECEPTUS_CELL_SIZE;
   bounds.width = (right - left + 1) * DECEPTUS_CELL_SIZE;
   bounds.height = (bottom - top + 1) * DECEPTUS_CELL_SIZE;
   return sideways ? deceptusMechanismSidewaysSolid(mechanisms, &bounds) : deceptusMechanismSolid(mechanisms, &bounds);
}

/* next_x stopped at the near edge of any moveable box the body would enter moving sideways. the body
 * keeps its velocity against a box, so pushing one does not start again from rest every tick. */
static DeceptusFixed stopAtBoxes(
   const DeceptusEntity* entity,
   const DeceptusMechanismSet* mechanisms,
   DeceptusFixed velocity_x,
   DeceptusFixed next_x,
   DeceptusU8 half_width,
   DeceptusU8 height
)
{
   const DeceptusMoveableBox* box;
   DeceptusI16 top, bottom;
   DeceptusU8 index;
   if (mechanisms == 0)
   {
      return next_x;
   }
   top = deceptusFloor(entity->y) - height;
   bottom = deceptusFloor(entity->y);
   for (index = 0; index < mechanisms->box_count; ++index)
   {
      box = &mechanisms->boxes[index];
      if ((top >= box->bounds.y + box->bounds.height) || (bottom <= box->bounds.y))
      {
         continue;
      }
      /* the side the body's centre is on decides, so rounding never lets it slip inside a box. */
      if ((velocity_x > 0) && (entity->x < box->x + DECEPTUS_FIXED(box->bounds.width / 2)) &&
          (next_x + DECEPTUS_FIXED(half_width) > box->x))
      {
         next_x = box->x - DECEPTUS_FIXED(half_width);
      }
      else if ((velocity_x < 0) && (entity->x >= box->x + DECEPTUS_FIXED(box->bounds.width / 2)) &&
               (next_x - DECEPTUS_FIXED(half_width) < box->x + DECEPTUS_FIXED(box->bounds.width)))
      {
         next_x = box->x + DECEPTUS_FIXED(box->bounds.width + half_width);
      }
   }
   return next_x;
}

DeceptusU8 deceptusBodyClear(
   const DeceptusRoom* room,
   const DeceptusMechanismSet* mechanisms,
   DeceptusFixed x,
   DeceptusFixed y,
   DeceptusU8 half_width,
   DeceptusU8 height
)
{
   return !cellsBlock(
      room,
      mechanisms,
      deceptusPositionCell(x - DECEPTUS_FIXED(half_width)),
      deceptusPositionCell(y - DECEPTUS_FIXED(height)),
      deceptusPositionCell(x + DECEPTUS_FIXED(half_width - 1)),
      deceptusPositionCell(y - 1),
      DECEPTUS_SOLID,
      0
   );
}

static void moveHorizontalPiece(
   const DeceptusRoom* room,
   DeceptusEntity* entity,
   DeceptusU8 half_width,
   DeceptusU8 height,
   const DeceptusMechanismSet* mechanisms
)
{
   DeceptusFixed next_x, velocity_x;
   DeceptusI16 column, top, bottom;
   velocity_x = entity->velocity_x;
   next_x = entity->x + entity->velocity_x;
   top = deceptusPositionCell(entity->y - DECEPTUS_FIXED(height));
   bottom = deceptusPositionCell(entity->y - 1);
   if (entity->velocity_x == 0)
   {
      return;
   }
   column = deceptusPositionCell(next_x + DECEPTUS_FIXED(entity->velocity_x > 0 ? half_width - 1 : -half_width));
   if (cellsBlock(room, mechanisms, column, top, column, bottom, DECEPTUS_SOLID, 1))
   {
      if (entity->velocity_x > 0)
      {
         next_x = DECEPTUS_FIXED(column * DECEPTUS_CELL_SIZE - half_width);
      }
      else
      {
         next_x = DECEPTUS_FIXED((column + 1) * DECEPTUS_CELL_SIZE + half_width);
      }
      entity->velocity_x = 0;
   }
   entity->x = stopAtBoxes(entity, mechanisms, velocity_x, next_x, half_width, height);
}

static void moveVerticalPiece(
   const DeceptusRoom* room,
   DeceptusEntity* entity,
   DeceptusU8 half_width,
   DeceptusU8 height,
   const DeceptusMechanismSet* mechanisms
)
{
   DeceptusFixed next_y;
   DeceptusI16 row, old_bottom;
   DeceptusU8 mask;
   next_y = entity->y + entity->velocity_y;
   old_bottom = deceptusFloor(entity->y);
   row = deceptusPositionCell(entity->velocity_y >= 0 ? next_y - 1 : next_y - DECEPTUS_FIXED(height));
   entity->grounded = 0;
   /* a body falling onto a one-way platform from above lands on it. */
   mask = DECEPTUS_SOLID;
   if (!entity->drop_ticks && entity->velocity_y >= 0 && old_bottom <= row * DECEPTUS_CELL_SIZE)
   {
      mask |= DECEPTUS_ONE_WAY;
   }
   if (cellsBlock(
          room,
          mechanisms,
          deceptusPositionCell(entity->x - DECEPTUS_FIXED(half_width)),
          row,
          deceptusPositionCell(entity->x + DECEPTUS_FIXED(half_width - 1)),
          row,
          mask,
          0
       ))
   {
      if (entity->velocity_y >= 0)
      {
         next_y = DECEPTUS_FIXED(row * DECEPTUS_CELL_SIZE);
         entity->grounded = 1;
      }
      else
      {
         next_y = DECEPTUS_FIXED((row + 1) * DECEPTUS_CELL_SIZE + height);
      }
      entity->velocity_y = 0;
   }
   entity->y = next_y;
}

/* a piece checks only the cells where it ends, so a move of a cell or more, as at a low tick rate, goes in
   pieces of less than a cell and never passes through a wall, floor or platform one cell thick. a slower
   move is one piece, unchanged. */
static DeceptusFixed nextPiece(DeceptusFixed remaining)
{
   if (remaining > PIECE_MAX)
   {
      return PIECE_MAX;
   }
   if (remaining < -PIECE_MAX)
   {
      return -PIECE_MAX;
   }
   return remaining;
}

void deceptusMoveHorizontalDynamic(
   const DeceptusRoom* room,
   DeceptusEntity* entity,
   DeceptusU8 half_width,
   DeceptusU8 height,
   const DeceptusMechanismSet* mechanisms
)
{
   DeceptusFixed velocity_x, remaining;
   velocity_x = entity->velocity_x;
   remaining = velocity_x;
   do
   {
      entity->velocity_x = nextPiece(remaining);
      remaining -= entity->velocity_x;
      moveHorizontalPiece(room, entity, half_width, height, mechanisms);
      if (entity->velocity_x == 0)
      {
         return;
      }
   } while (remaining != 0);
   entity->velocity_x = velocity_x;
}

void deceptusMoveVerticalDynamic(
   const DeceptusRoom* room,
   DeceptusEntity* entity,
   DeceptusU8 half_width,
   DeceptusU8 height,
   const DeceptusMechanismSet* mechanisms
)
{
   DeceptusFixed velocity_y, remaining;
   velocity_y = entity->velocity_y;
   remaining = velocity_y;
   do
   {
      entity->velocity_y = nextPiece(remaining);
      remaining -= entity->velocity_y;
      moveVerticalPiece(room, entity, half_width, height, mechanisms);
      if ((entity->velocity_y == 0) && (velocity_y != 0))
      {
         return;
      }
   } while (remaining != 0);
   entity->velocity_y = velocity_y;
}

void deceptusMoveHorizontal(const DeceptusRoom* room, DeceptusEntity* entity, DeceptusU8 half_width, DeceptusU8 height)
{
   deceptusMoveHorizontalDynamic(room, entity, half_width, height, 0);
}

void deceptusMoveVertical(const DeceptusRoom* room, DeceptusEntity* entity, DeceptusU8 half_width, DeceptusU8 height)
{
   deceptusMoveVerticalDynamic(room, entity, half_width, height, 0);
}

DeceptusI16 deceptusWallSide(const DeceptusRoom* room, const DeceptusEntity* entity, const DeceptusMechanismSet* mechanisms)
{
   DeceptusI16 side, column, first, last;
   first = deceptusPositionCell(entity->y - DECEPTUS_FIXED(24));
   last = deceptusPositionCell(entity->y - DECEPTUS_FIXED(8));
   for (side = -1; side <= 1; side += 2)
   {
      column = deceptusPositionCell(entity->x + DECEPTUS_FIXED(side * 9));
      if (cellsBlock(room, mechanisms, column, first, column, last, DECEPTUS_SOLID, 0))
      {
         return side;
      }
   }
   return 0;
}
