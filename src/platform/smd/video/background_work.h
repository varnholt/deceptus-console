#ifndef SMD_BACKGROUND_WORK_H
#define SMD_BACKGROUND_WORK_H
/* the background's tile cache and window, shared by background.c, the assembler that works on them
   (scroll_cells.S) and backgroundlayout.c, which hands that assembler the offsets. */
#include "opening_video.h"

/* the tile cache's hash holds slot numbers; a slot's pattern is its resident entry. 4096 entries
   for at most 1408 slots keep the table a third full, so a probe rarely walks past its home. */
#define WORLD_HASH 4096
#define EMPTY 65535U
#define MAX_UPLOADS 192
/* per-slot state bits: an upload is owed, or the slot sits in the free ring. */
#define SLOT_PENDING 1
#define SLOT_QUEUED 2
#define WORLD_CLIPS 8

/* a reader parked in one run-length map row: the run holding the last cell read. reading the next
   or the same column is then one step, where a reader from the row's start walks every run before
   the column. */
typedef struct SmdRowCursor
{
   const DeceptusU8* run;
   /* the row read plus one; 0 when the cursor holds no row. */
   DeceptusU16 row_plus_one;
   /* the column of the run's first cell. */
   DeceptusU16 first;
} SmdRowCursor;

typedef struct SmdBackgroundWork
{
   DeceptusU16 resident[SMD_WORLD_SLOTS], references[SMD_WORLD_SLOTS], free_slots[SMD_WORLD_SLOTS];
   DeceptusU16 hash_slots[WORLD_HASH];
   DeceptusU16 maps[2][2048], uploads[MAX_UPLOADS], column[2][32];
   DeceptusU16 frame[WORLD_CLIPS], elapsed[WORLD_CLIPS], dirty_rows[2][2];
   /* per plane and window row (y & 31), a cursor at each edge column. */
   SmdRowCursor edges[2][32][2];
   DeceptusU16 free_head, free_count, upload_count, flags;
   DeceptusI16 left, top;
   DeceptusU8 pending[SMD_WORLD_SLOTS], loaded, reload, dirty_column[2];
   DeceptusU8 row_left[2][32], row_right[2][32];
} SmdBackgroundWork;

#endif
