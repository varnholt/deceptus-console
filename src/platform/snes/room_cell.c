/* deceptusCell for the SNES (PLATFORM_ROOM_CELL, include/deceptus/engine.h). the reference pays a
 * 16x16 -> 32-bit product for every lookup, a library call on the 65816, and collision queries
 * look up many cells per tick. here a table holds each row's first cell for the room's column
 * count, so a lookup adds two 16-bit values. */
#include "deceptus/engine.h"

/* rows the table covers; rooms are shorter, and a lookup below it uses the reference. */
#define ROOM_CELL_TABLE_ROWS 256

static DeceptusU16 row_starts[ROOM_CELL_TABLE_ROWS];
/* the column count the table was built for (zero: none yet), and the rows it covers: those whose
 * cells all lie below 65536, so that a 16-bit sum gives the reference's index. */
static DeceptusU16 table_columns, table_rows;

/* columns is at least one. 16-bit arithmetic throughout: the compiler's long has 16 bits. */
static void buildRowStarts(DeceptusU16 columns)
{
   DeceptusU16 start, row;
   start = 0;
   for (row = 0; row < ROOM_CELL_TABLE_ROWS; ++row)
   {
      /* the row's last cell, start + columns - 1, must stay below 65536. */
      if ((DeceptusU16)(65535U - start) < (DeceptusU16)(columns - 1))
      {
         break;
      }
      row_starts[row] = start;
      if ((DeceptusU16)(65535U - start) < columns)
      {
         /* the next row would start beyond 65535. */
         ++row;
         break;
      }
      start += columns;
   }
   table_rows = row;
   table_columns = columns;
}

DeceptusU8 deceptusCell(const DeceptusRoom* room, DeceptusI16 column, DeceptusI16 row)
{
   if ((column < 0) || (column >= room->columns) || (row < 0))
   {
      return DECEPTUS_SOLID;
   }
   if (row >= room->rows)
   {
      return DECEPTUS_EMPTY;
   }
   if (table_columns != room->columns)
   {
      buildRowStarts(room->columns);
   }
   if ((DeceptusU16)row >= table_rows)
   {
      return roomCellReference(room, column, row);
   }
   return room->collision[row_starts[row] + (DeceptusU16)column];
}
