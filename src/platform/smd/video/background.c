#include <genesis.h>
#include "opening_video.h"

/* the tile cache's hash holds slot numbers; a slot's pattern is its resident entry. 4096 entries
   for at most 1408 slots keep the table a third full, so a probe rarely walks past its home. */
#define WORLD_HASH 4096
#define WORLD_WIDTH 41
#define WORLD_HEIGHT 29
/* the most cells the camera may move in one presentation before the window is loaded anew. */
#define STEP_CELLS_MAX 4
#define WORLD_CLIPS 8
#define EMPTY 65535U
#define MAX_UPLOADS 192
/* per-slot state bits: an upload is owed, or the slot sits in the free ring. */
#define SLOT_PENDING 1
#define SLOT_QUEUED 2
/* the window's two edge columns, which a scroll step loads anew. */
#define EDGE_LEFT 0
#define EDGE_RIGHT 1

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

static SmdBackgroundWork work;

/* the scroll loops in scroll_cells.S, and the functions of this file they call for their rare cases. */
void smdScrollColumn(
   DeceptusU16* map,
   void* cursors,
   const SmdRomBlob* blob,
   const DeceptusU16* hash,
   const DeceptusU16* resident,
   DeceptusU16* references,
   DeceptusU16 x,
   DeceptusU16 top,
   DeceptusU16 count,
   DeceptusU16 rows,
   DeceptusU16 pattern_count
);
DeceptusU8 smdScrollRow(
   DeceptusU16* map,
   void* run,
   DeceptusU16 x,
   DeceptusU16 count,
   DeceptusU16 skip,
   const DeceptusU16* hash,
   const DeceptusU16* resident,
   DeceptusU16* references,
   DeceptusU16 pattern_count
);
DeceptusU16 smdTileAcquire(DeceptusU16 pattern);
DeceptusU16 smdTileAcquireMissing(DeceptusU16 pattern);
const DeceptusU8* smdTileCursorCell(void* cursor, const SmdRomBlob* blob, DeceptusU16 row, DeceptusU16 column);
static const SmdStage* stage;
static DeceptusU16 source_flags;
static DeceptusI16 scroll_x, scroll_y;
/* a fast clip (one the converter gave a table of its cells' unpacked tiles) gives each of its cells
   a pattern number of its own above the room's patterns, so the cell keeps one video memory slot
   whose tile is rewritten from ROM when the frame changes; clip_base is the first such number per
   clip, or EMPTY. pattern_limit is one past the last. */
static DeceptusU16 clip_base[WORLD_CLIPS], pattern_limit;
DeceptusU8 smd_background_error, smd_background_full;
DeceptusU16 smd_background_dma_bytes, smd_background_uploads;

static DeceptusU16 mapAddress(DeceptusI16 x, DeceptusI16 y)
{
   return (y & 31) * 64 + (x & 63);
}

/* fibonacci hashing: a room's patterns are numbered in runs, and a home close to the pattern
   number turned those runs into long probe clusters once released patterns stay resident. */
static DeceptusU16 hashHome(DeceptusU16 pattern)
{
   return (DeceptusU16)((DeceptusU16)(pattern * 40503U) >> 4) & (WORLD_HASH - 1);
}

/* backward-shift deletion keeps the linear probe table free of tombstones. scrolling releases
   patterns constantly, and a tombstone rebuild rehashed every resident slot. */
static void hashDelete(DeceptusU16 hole)
{
   DeceptusU16 next, home, slot;
   next = hole;
   while (1)
   {
      next = (next + 1) & (WORLD_HASH - 1);
      slot = work.hash_slots[next];
      if (slot == EMPTY)
      {
         break;
      }
      home = hashHome(work.resident[slot]);
      /* an entry may fill the hole unless its home lies cyclically in (hole, next]. */
      if (hole <= next ? (home <= hole || home > next) : (home <= hole && home > next))
      {
         work.hash_slots[hole] = slot;
         hole = next;
      }
   }
   work.hash_slots[hole] = EMPTY;
}

/* the pattern's entry, or the empty entry where it would go; EMPTY when the table is full. */
static DeceptusU16 hashFind(DeceptusU16 pattern)
{
   DeceptusU16 key, count, slot;
   key = hashHome(pattern);
   for (count = 0; count < WORLD_HASH; ++count)
   {
      slot = work.hash_slots[key];
      if ((slot == EMPTY) || (work.resident[slot] == pattern))
      {
         return key;
      }
      key = (key + 1) & (WORLD_HASH - 1);
   }
   return EMPTY;
}

static void resetCache(void)
{
   DeceptusU16 index;
   memset(&work, 0, sizeof(work));
   memset(work.hash_slots, 0xff, sizeof(work.hash_slots));
   for (index = 0; index < SMD_WORLD_SLOTS; ++index)
   {
      work.resident[index] = EMPTY;
      if (index)
      {
         work.free_slots[index - 1] = index;
         work.pending[index] = SLOT_QUEUED;
      }
   }
   work.resident[0] = 0;
   work.references[0] = EMPTY;
   work.free_head = 0;
   work.free_count = SMD_WORLD_SLOTS - 1;
   work.pending[0] = SLOT_PENDING;
   work.uploads[0] = 0;
   work.upload_count = 1;
   work.dirty_rows[0][0] = work.dirty_rows[0][1] = EMPTY;
   work.dirty_rows[1][0] = work.dirty_rows[1][1] = EMPTY;
   work.dirty_column[0] = work.dirty_column[1] = 255;
   memset(work.row_right, 63, sizeof(work.row_right));
   work.reload = 1;
   smd_background_full = 1;
}

/* drops one reference to the slot of a map entry that was just cleared. */
static __inline__ void releaseSlot(DeceptusU16 slot)
{
   DeceptusU16 tail;
   if (!slot || !work.references[slot])
   {
      return;
   }
   /* a released pattern stays resident and hashed at the back of the free ring, so an animated
      clip that cycles back to it, or a scroll that returns, finds it in VRAM instead of decoding
      and uploading it again. it is only evicted when its slot is reused. */
   if (!--work.references[slot] && !(work.pending[slot] & SLOT_QUEUED))
   {
      work.pending[slot] |= SLOT_QUEUED;
      tail = work.free_head + work.free_count;
      if (tail >= SMD_WORLD_SLOTS)
      {
         tail -= SMD_WORLD_SLOTS;
      }
      work.free_slots[tail] = slot;
      ++work.free_count;
   }
}

static void releaseCell(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y)
{
   DeceptusU16* entry;
   DeceptusU16 slot;
   entry = &work.maps[plane][mapAddress(x, y)];
   slot = *entry & 0x7ff;
   *entry = 0;
   releaseSlot(slot);
}

/* the oldest released slot whose pattern nobody acquired again, with that pattern evicted from the
   hash. slots revived while queued are dropped from the ring here and requeued on release. */
static DeceptusU16 takeFreeSlot(void)
{
   DeceptusU16 slot, key;
   while (work.free_count)
   {
      slot = work.free_slots[work.free_head];
      if (++work.free_head >= SMD_WORLD_SLOTS)
      {
         work.free_head = 0;
      }
      --work.free_count;
      work.pending[slot] &= (DeceptusU8)~SLOT_QUEUED;
      if (work.references[slot])
      {
         continue;
      }
      if (work.resident[slot] != EMPTY)
      {
         key = hashFind(work.resident[slot]);
         if ((key == EMPTY) || (work.hash_slots[key] != slot))
         {
            smd_background_error = 2;
            return EMPTY;
         }
         hashDelete(key);
         work.resident[slot] = EMPTY;
      }
      return slot;
   }
   smd_background_error = 2;
   return EMPTY;
}

/* owes the slot's tile an upload at the next commit. */
static void queueUpload(DeceptusU16 slot)
{
   if (work.pending[slot] & SLOT_PENDING)
   {
      return;
   }
   work.pending[slot] |= SLOT_PENDING;
   if (work.upload_count < MAX_UPLOADS)
   {
      work.uploads[work.upload_count++] = slot;
   }
   else
   {
      work.reload = 1;
      smd_background_full = 1;
   }
   smd_background_dma_bytes += 32;
}

/* a slot for a pattern that is not resident, with one reference: the oldest released slot, whose
   tile is sent at the next commit. */
static DeceptusU16 acquireMissing(DeceptusU16 pattern)
{
   DeceptusU16 key, slot;
   slot = takeFreeSlot();
   if (slot == EMPTY)
   {
      return 0;
   }
   /* evicting the slot's previous pattern shifted the probe sequence. */
   key = hashFind(pattern);
   if (key == EMPTY)
   {
      smd_background_error = 2;
      return 0;
   }
   work.resident[slot] = pattern;
   queueUpload(slot);
   work.hash_slots[key] = slot;
   work.references[slot] = 1;
   return slot;
}

static DeceptusU16 acquire(DeceptusU16 pattern)
{
   DeceptusU16 key, slot;
   if (!pattern)
   {
      return 0;
   }
   if (pattern >= pattern_limit)
   {
      smd_background_error = 1;
      return 0;
   }
   key = hashFind(pattern);
   if (key == EMPTY)
   {
      smd_background_error = 2;
      return 0;
   }
   slot = work.hash_slots[key];
   if (slot == EMPTY)
   {
      return acquireMissing(pattern);
   }
   /* a fast clip cell's tile is only kept current while the cell is shown. */
   if ((pattern >= stage->pattern_count) && !work.references[slot])
   {
      queueUpload(slot);
   }
   ++work.references[slot];
   return slot;
}

static DeceptusU8 clipEnabled(const SmdBackgroundAnimation* clip, DeceptusU16 flags)
{
   return (flags & clip->required_flags) == clip->required_flags && !(flags & clip->forbidden_flags);
}

static DeceptusU8 cellValue(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU16* pattern_out, DeceptusU16* attributes_out)
{
   const SmdRomBlob* blob;
   const SmdBackgroundAnimation* clip;
   const DeceptusU8* cell;
   DeceptusU16 row, column, index, pattern, attributes, winner;
   pattern = attributes = 0;
   if (x >= 0 && y >= 0 && x < stage->columns && y < stage->rows)
   {
      blob = plane ? &stage->foreground : &stage->background;
      row = y;
      column = x;
      winner = EMPTY;
      for (index = 0; index < stage->animation_count; ++index)
      {
         clip = &stage->animations[index];
         if (clip->plane == plane && clipEnabled(clip, source_flags) && x >= clip->left && y >= clip->top &&
             x < clip->left + clip->columns && y < clip->top + clip->rows)
         {
            blob = &clip->cells;
            row = work.frame[index] * clip->rows + y - clip->top;
            column = x - clip->left;
            winner = index;
         }
      }
      cell = smdCell(blob, row, column);
      if (!cell)
      {
         smd_background_error = 1;
         return 0;
      }
      pattern = ((DeceptusU16)cell[0] << 8) | cell[1];
      if ((winner != EMPTY) && (clip_base[winner] != EMPTY))
      {
         clip = &stage->animations[winner];
         pattern = clip_base[winner] + (y - clip->top) * clip->columns + column;
      }
      attributes = ((DeceptusU16)cell[2] << 8) | cell[3];
   }
   *pattern_out = pattern;
   *attributes_out = attributes;
   return 1;
}

/* marks the map cell for upload, as its plane's column (dirty 1) or within its row. */
static void markCell(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU8 dirty)
{
   DeceptusU16 column, index;
   /* one column per plane goes up as a column; a second in the same presentation, when the window
    * steps more than one cell, goes up with the rows. */
   if ((dirty == 1) && ((work.dirty_column[plane] >= 64) || (work.dirty_column[plane] == (x & 63))))
   {
      work.dirty_column[plane] = (DeceptusU8)(x & 63);
   }
   else
   {
      index = y & 31;
      column = x & 63;
      if (!(work.dirty_rows[plane][index >> 4] & (1U << (index & 15))))
      {
         work.row_left[plane][index] = work.row_right[plane][index] = (DeceptusU8)column;
      }
      else
      {
         if (column < work.row_left[plane][index])
         {
            work.row_left[plane][index] = (DeceptusU8)column;
         }
         if (column > work.row_right[plane][index])
         {
            work.row_right[plane][index] = (DeceptusU8)column;
         }
      }
      work.dirty_rows[plane][index >> 4] |= 1U << (index & 15);
   }
}

static void storeCell(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU8 dirty, DeceptusU16 pattern, DeceptusU16 attributes)
{
   work.maps[plane][mapAddress(x, y)] = acquire(pattern) | attributes;
   markCell(plane, x, y, dirty);
}

static void loadCell(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU8 dirty)
{
   DeceptusU16 pattern, attributes;
   if (cellValue(plane, x, y, &pattern, &attributes))
   {
      storeCell(plane, x, y, dirty, pattern, attributes);
   }
}

/* whether an enabled clip covers the cell, so that cellValue reads it from the clip's frames. */
static DeceptusU8 cellInClip(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y)
{
   const SmdBackgroundAnimation* clip;
   DeceptusU16 index;
   for (index = 0; index < stage->animation_count; ++index)
   {
      clip = &stage->animations[index];
      if ((clip->plane == plane) && clipEnabled(clip, source_flags) && (x >= clip->left) && (y >= clip->top) &&
          (x < clip->left + clip->columns) && (y < clip->top + clip->rows))
      {
         return 1;
      }
   }
   return 0;
}

/* the cell at column of the blob's row, as smdCell finds it, read on from where the cursor stopped. a
   column left of the cursor's run starts the cursor again from the row's start. */
static const DeceptusU8* cursorCell(SmdRowCursor* cursor, const SmdRomBlob* blob, DeceptusU16 row, DeceptusU16 column)
{
   const DeceptusU8 *run, *end;
   DeceptusU16 first, count, bytes;
   DeceptusU8 code;
   if ((row >= blob->blocks) || (column >= blob->block_bytes / 4) || (blob->unit_bytes != 4))
   {
      smd_graphics_error = 1;
      return 0;
   }
   if ((cursor->row_plus_one != row + 1) || (column < cursor->first))
   {
      cursor->row_plus_one = row + 1;
      cursor->run = smdBlockStart(blob, row);
      cursor->first = 0;
   }
   end = smdBlockStart(blob, row + 1);
   run = cursor->run;
   first = cursor->first;
   while (run < end)
   {
      code = *run;
      count = (code < 128) ? code + 1 : code - 127;
      bytes = (code < 128) ? count * 4 : 4;
      if (run + 1 + bytes > end)
      {
         break;
      }
      if (column < first + count)
      {
         cursor->run = run;
         cursor->first = first;
         return run + 1 + ((code < 128) ? (column - first) * 4 : 0);
      }
      run += 1 + bytes;
      first += count;
   }
   cursor->row_plus_one = 0;
   smd_graphics_error = 1;
   return 0;
}

DeceptusU16 smdTileAcquire(DeceptusU16 pattern)
{
   return acquire(pattern);
}

DeceptusU16 smdTileAcquireMissing(DeceptusU16 pattern)
{
   return acquireMissing(pattern);
}

const DeceptusU8* smdTileCursorCell(void* cursor, const SmdRomBlob* blob, DeceptusU16 row, DeceptusU16 column)
{
   return cursorCell((SmdRowCursor*)cursor, blob, row, column);
}

/* loadCell for a cell of the window's edge column, through that edge's cursor in the cell's row. */
static void loadEdgeCell(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU8 edge)
{
   const DeceptusU8* cell;
   if ((x < 0) || (y < 0) || (x >= stage->columns) || (y >= stage->rows) || cellInClip(plane, x, y))
   {
      loadCell(plane, x, y, 1);
      return;
   }
   cell = cursorCell(&work.edges[plane][y & 31][edge], plane ? &stage->foreground : &stage->background, y, x);
   if (!cell)
   {
      smd_background_error = 1;
      return;
   }
   storeCell(plane, x, y, 1, ((DeceptusU16)cell[0] << 8) | cell[1], ((DeceptusU16)cell[2] << 8) | cell[3]);
}

/* whether an enabled clip of the plane covers part of the column, where cellValue reads the clip. */
static DeceptusU8 columnHasClip(DeceptusU8 plane, DeceptusI16 x)
{
   const SmdBackgroundAnimation* clip;
   DeceptusU16 index;
   for (index = 0; index < stage->animation_count; ++index)
   {
      clip = &stage->animations[index];
      if ((clip->plane == plane) && clipEnabled(clip, source_flags) && (x >= clip->left) && (x < clip->left + clip->columns))
      {
         return 1;
      }
   }
   return 0;
}

/* smdScrollColumn for count cells of the column from row top down. */
static void scrollColumnCells(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 top, DeceptusU16 count, DeceptusU8 edge)
{
   smdScrollColumn(
      work.maps[plane] + (x & 63),
      &work.edges[plane][0][edge],
      plane ? &stage->foreground : &stage->background,
      work.hash_slots,
      work.resident,
      work.references,
      (DeceptusU16)x,
      (DeceptusU16)top,
      count,
      stage->rows,
      stage->pattern_count
   );
}

/* the window's new edge column, as loadEdgeCell loads it cell by cell: the checks that hold for
   the whole column are made once, and smdScrollColumn (scroll_cells.S) loads the cells. in a column
   a clip touches, the clip's cells keep the per-cell path and the cells between them still go
   through smdScrollColumn, top to bottom, so the cache takes the same slots. a column outside the
   room or one that cannot go up as the plane's column keeps the per-cell path. */
static void loadEdgeColumn(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 top, DeceptusU8 edge)
{
   const SmdRomBlob* blob;
   DeceptusI16 y, start;
   DeceptusU16 column;
   blob = plane ? &stage->foreground : &stage->background;
   column = x & 63;
   if ((x < 0) || (x >= stage->columns) || (x >= blob->block_bytes / 4) || (blob->unit_bytes != 4) || (stage->rows > blob->blocks) ||
       ((work.dirty_column[plane] < 64) && (work.dirty_column[plane] != column)))
   {
      for (y = top; y < top + WORLD_HEIGHT; ++y)
      {
         loadEdgeCell(plane, x, y, edge);
      }
      return;
   }
   work.dirty_column[plane] = (DeceptusU8)column;
   if (!columnHasClip(plane, x))
   {
      scrollColumnCells(plane, x, top, WORLD_HEIGHT, edge);
      return;
   }
   y = top;
   while (y < top + WORLD_HEIGHT)
   {
      if (cellInClip(plane, x, y))
      {
         loadEdgeCell(plane, x, y, edge);
         ++y;
         continue;
      }
      start = y;
      while ((y < top + WORLD_HEIGHT) && !cellInClip(plane, x, y))
      {
         ++y;
      }
      scrollColumnCells(plane, x, start, (DeceptusU16)(y - start), edge);
   }
}

/* releaseCell for every cell of a window column, top to bottom. */
static void releaseColumn(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 top)
{
   DeceptusU16 *map, *entry;
   DeceptusU16 row, slot;
   map = work.maps[plane] + (x & 63);
   for (row = 0; row < WORLD_HEIGHT; ++row)
   {
      entry = map + (((DeceptusU16)(top + row) & 31) << 6);
      slot = *entry & 0x7ff;
      *entry = 0;
      releaseSlot(slot);
   }
}

/* releaseCell for every cell of a window row from left to right, except column skip. */
static void releaseRow(DeceptusU8 plane, DeceptusI16 y, DeceptusI16 left, DeceptusI16 skip)
{
   DeceptusU16 *map, *entry;
   DeceptusI16 x;
   DeceptusU16 slot;
   map = work.maps[plane] + (((DeceptusU16)y & 31) << 6);
   for (x = left; x < left + WORLD_WIDTH; ++x)
   {
      if (x == skip)
      {
         continue;
      }
      entry = map + (x & 63);
      slot = *entry & 0x7ff;
      *entry = 0;
      releaseSlot(slot);
   }
}

/* an animated clip's next frame usually repeats most of its cells. a cell whose pattern and
   attributes already sit in the map keeps its slot, so it is neither re-hashed nor re-sent. */
static void refreshCellWith(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU16 pattern, DeceptusU16 attributes)
{
   DeceptusU16 current;
   current = work.maps[plane][mapAddress(x, y)];
   if (!(attributes & 0x7ff) && (current & ~0x7ff) == attributes && work.resident[current & 0x7ff] == pattern)
   {
      return;
   }
   releaseCell(plane, x, y);
   storeCell(plane, x, y, 2, pattern, attributes);
}

static void refreshCell(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y)
{
   DeceptusU16 pattern, attributes;
   if (cellValue(plane, x, y, &pattern, &attributes))
   {
      refreshCellWith(plane, x, y, pattern, attributes);
   }
}

/* whether a later enabled clip on the same plane overlaps this one. cellValue lets the later clip
   win, so only an uncovered clip may take its cells straight from its own frame data. */
static DeceptusU8 clipCovered(DeceptusU16 index)
{
   const SmdBackgroundAnimation *clip, *other;
   DeceptusU16 later;
   clip = &stage->animations[index];
   for (later = index + 1; later < stage->animation_count; ++later)
   {
      other = &stage->animations[later];
      if (other->plane == clip->plane && clipEnabled(other, source_flags) && other->left < clip->left + clip->columns &&
          clip->left < other->left + other->columns && other->top < clip->top + clip->rows && clip->top < other->top + other->rows)
      {
         return 1;
      }
   }
   return 0;
}

/* whether an enabled clip after this one on its plane covers the cell, so that cellValue shows it. */
static DeceptusU8 cellInLaterClip(DeceptusU16 index, DeceptusI16 x, DeceptusI16 y)
{
   const SmdBackgroundAnimation *clip, *other;
   DeceptusU16 later;
   clip = &stage->animations[index];
   for (later = index + 1; later < stage->animation_count; ++later)
   {
      other = &stage->animations[later];
      if ((other->plane == clip->plane) && clipEnabled(other, source_flags) && (x >= other->left) && (y >= other->top) &&
          (x < other->left + other->columns) && (y < other->top + other->rows))
      {
         return 1;
      }
   }
   return 0;
}

/* sequential reader over one run-length row of map cells. */
typedef struct SmdCellRun
{
   const DeceptusU8 *source, *end, *cell;
   DeceptusU16 left;
   DeceptusU8 literal;
} SmdCellRun;

static DeceptusU8 cellRunStart(SmdCellRun* run, const SmdRomBlob* blob, DeceptusU16 row)
{
   if (row >= blob->blocks || blob->unit_bytes != 4)
   {
      return 0;
   }
   run->source = smdBlockStart(blob, row);
   run->end = smdBlockStart(blob, row + 1);
   run->left = 0;
   return 1;
}

static const DeceptusU8* cellRunNext(SmdCellRun* run)
{
   const DeceptusU8* cell;
   DeceptusU8 code;
   if (!run->left)
   {
      if (run->source >= run->end)
      {
         return 0;
      }
      code = *run->source++;
      run->literal = code < 128;
      run->left = run->literal ? code + 1 : code - 127;
      run->cell = run->source;
      run->source += run->literal ? run->left * 4 : 4;
      if (run->source > run->end)
      {
         run->left = 0;
         run->source = run->end;
         return 0;
      }
   }
   cell = run->cell;
   if (run->literal)
   {
      run->cell += 4;
   }
   --run->left;
   return cell;
}

/* whether two encoded rows are the same bytes, and so hold the same cells. */
static DeceptusU8 sameEncodedRow(const SmdCellRun* a, const SmdCellRun* b)
{
   const DeceptusU8 *x, *y;
   if ((a->end - a->source) != (b->end - b->source))
   {
      return 0;
   }
   for (x = a->source, y = b->source; x < a->end; ++x, ++y)
   {
      if (*x != *y)
      {
         return 0;
      }
   }
   return 1;
}

/* a clip that stepped to its next frame only changes the cells whose data differs from the frame
   before; both frames' rows are read side by side instead of resolving every cell of the clip.
   a row that repeats the frame before byte for byte is skipped whole. */
static void refreshClipRow(
   const SmdBackgroundAnimation* clip,
   DeceptusU16 frame,
   DeceptusU16 previous,
   DeceptusI16 y,
   DeceptusI16 clip_left,
   DeceptusI16 clip_right,
   DeceptusU8 covered
)
{
   SmdCellRun now, before;
   const DeceptusU8 *a, *b;
   DeceptusI16 x;
   DeceptusU8 compare;
   compare = cellRunStart(&now, &clip->cells, frame * clip->rows + y - clip->top) &&
             cellRunStart(&before, &clip->cells, previous * clip->rows + y - clip->top);
   if (compare && sameEncodedRow(&now, &before))
   {
      return;
   }
   for (x = clip->left; compare && x < clip_left; ++x)
   {
      compare = cellRunNext(&now) && cellRunNext(&before);
   }
   for (x = clip_left; x < clip_right; ++x)
   {
      if (compare)
      {
         a = cellRunNext(&now);
         b = cellRunNext(&before);
         if (a && b && a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3])
         {
            continue;
         }
         compare = a && b;
         /* the reader already holds the new cell; resolving it again walked the row from its start. */
         if (a && !covered)
         {
            refreshCellWith(clip->plane, x, y, ((DeceptusU16)a[0] << 8) | a[1], ((DeceptusU16)a[2] << 8) | a[3]);
            continue;
         }
      }
      refreshCell(clip->plane, x, y);
   }
}

/* whether an enabled clip of the plane covers part of the window row, where cellValue reads the clip. */
static DeceptusU8 rowHasClip(DeceptusU8 plane, DeceptusI16 y, DeceptusI16 left)
{
   const SmdBackgroundAnimation* clip;
   DeceptusU16 index;
   for (index = 0; index < stage->animation_count; ++index)
   {
      clip = &stage->animations[index];
      if ((clip->plane == plane) && clipEnabled(clip, source_flags) && (y >= clip->top) && (y < clip->top + clip->rows) &&
          (left < clip->left + clip->columns) && (left + WORLD_WIDTH > clip->left))
      {
         return 1;
      }
   }
   return 0;
}

/* cellRunNext count times: whole runs are stepped over at once. */
static DeceptusU8 cellRunSkip(SmdCellRun* run, DeceptusU16 count)
{
   DeceptusU16 taken;
   while (count)
   {
      if (!run->left)
      {
         if (!cellRunNext(run))
         {
            return 0;
         }
         --count;
         continue;
      }
      taken = (count < run->left) ? count : run->left;
      if (run->literal)
      {
         run->cell += taken * 4;
      }
      run->left -= taken;
      count -= taken;
   }
   return 1;
}

/* a clip that stepped to its next frame, when the converter listed the cells that differ from the
   frame before (clip_changes in tools/smd_opening_assets.py): only those are visited, where reading
   both frames' rows cost about 3,500 cycles per row. a fast clip's cell keeps its own pattern number
   and slot, so a changed tile is only rewritten in place, and the map entry only changes with the
   cell's attributes. any other cell takes the listed pattern. a cell a later clip covers shows that
   clip and is resolved in full. */
static void refreshChangedCells(
   DeceptusU16 index,
   DeceptusI16 clip_left,
   DeceptusI16 clip_top,
   DeceptusI16 clip_right,
   DeceptusI16 clip_bottom,
   DeceptusU8 covered
)
{
   const SmdBackgroundAnimation* clip;
   const DeceptusU16 *change, *end;
   DeceptusU16 *entry, cell, row_start;
   DeceptusI16 x, y;
   clip = &stage->animations[index];
   change = clip->changes + clip->change_offsets[work.frame[index]] * 3;
   end = clip->changes + clip->change_offsets[work.frame[index] + 1] * 3;
   /* the cells come in order, row by row. */
   row_start = 0;
   y = clip->top;
   for (; change < end; change += 3)
   {
      cell = change[0] & 0x7fff;
      while (cell >= row_start + clip->columns)
      {
         row_start += clip->columns;
         ++y;
      }
      x = (DeceptusI16)(clip->left + (cell - row_start));
      if ((y < clip_top) || (y >= clip_bottom) || (x < clip_left) || (x >= clip_right))
      {
         continue;
      }
      if (clip_base[index] == EMPTY)
      {
         if (covered)
         {
            refreshCell(clip->plane, x, y);
         }
         else
         {
            refreshCellWith(clip->plane, x, y, change[1], change[2]);
         }
         continue;
      }
      entry = &work.maps[clip->plane][mapAddress(x, y)];
      if ((covered && cellInLaterClip(index, x, y)) || (change[2] & 0x7ff) || (work.resident[*entry & 0x7ff] != clip_base[index] + cell))
      {
         refreshCell(clip->plane, x, y);
         continue;
      }
      if (change[0] & 0x8000)
      {
         queueUpload(*entry & 0x7ff);
      }
      if ((*entry & ~0x7ff) != change[2])
      {
         *entry = (*entry & 0x7ff) | change[2];
         markCell(clip->plane, x, y, 2);
      }
   }
}

/* a new window row in one pass over its run-length row, instead of walking the row from its start
   for each cell. rows a clip covers, or that leave the room, take loadCell per cell; the cells are
   stored in the same order either way, so the cache ends in the same state. skip is a column the
   caller loads itself. the cells all go up with the row, which is marked dirty once for the columns
   stored here, as storeCell would mark it cell by cell. */
static void loadRow(DeceptusU8 plane, DeceptusI16 y, DeceptusI16 left, DeceptusI16 skip)
{
   SmdCellRun run;
   DeceptusU16* map;
   DeceptusI16 x, start, inside_left, inside_right;
   DeceptusU16 index, column, lowest, highest;
   DeceptusU8 clips;
   if ((y < 0) || (y >= stage->rows) || !cellRunStart(&run, plane ? &stage->foreground : &stage->background, y))
   {
      for (x = left; x < left + WORLD_WIDTH; ++x)
      {
         if (x != skip)
         {
            loadCell(plane, x, y, 2);
         }
      }
      return;
   }
   /* the columns of the window inside the room; cells outside it are empty (slot 0). a clip's cells
      come from its frames through loadCell; the others from the row's runs. */
   inside_left = (left > 0) ? left : 0;
   inside_right = (left + WORLD_WIDTH < stage->columns) ? left + WORLD_WIDTH : stage->columns;
   clips = rowHasClip(plane, y, left);
   if (!cellRunSkip(&run, (DeceptusU16)inside_left))
   {
      smd_graphics_error = smd_background_error = 1;
      return;
   }
   index = y & 31;
   map = work.maps[plane] + (index << 6);
   lowest = 63;
   highest = 0;
   /* without a clip, the cells inside the room go through smdScrollRow; those outside it are empty. */
   x = left;
   if (!clips && (inside_left < inside_right))
   {
      if (!smdScrollRow(
             map,
             &run,
             (DeceptusU16)inside_left,
             (DeceptusU16)(inside_right - inside_left),
             (DeceptusU16)skip,
             work.hash_slots,
             work.resident,
             work.references,
             stage->pattern_count
          ))
      {
         smd_graphics_error = smd_background_error = 1;
         return;
      }
   }
   if (!clips)
   {
      for (x = left; x < left + WORLD_WIDTH; ++x)
      {
         if (x == skip)
         {
            continue;
         }
         column = x & 63;
         if ((x < inside_left) || (x >= inside_right))
         {
            map[column] = 0;
         }
         lowest = (column < lowest) ? column : lowest;
         highest = (column > highest) ? column : highest;
      }
   }
   for (; x < left + WORLD_WIDTH; ++x)
   {
      column = x & 63;
      if ((x < inside_left) || (x >= inside_right))
      {
         if (x != skip)
         {
            map[column] = 0;
            lowest = (column < lowest) ? column : lowest;
            highest = (column > highest) ? column : highest;
         }
         continue;
      }
      if (!cellInClip(plane, x, y))
      {
         /* the cells up to the next clip cell go through smdScrollRow, in the same order. */
         for (start = x; (x + 1 < inside_right) && !cellInClip(plane, x + 1, y); ++x)
         {
         }
         if (!smdScrollRow(
                map,
                &run,
                (DeceptusU16)start,
                (DeceptusU16)(x + 1 - start),
                (DeceptusU16)skip,
                work.hash_slots,
                work.resident,
                work.references,
                stage->pattern_count
             ))
         {
            smd_graphics_error = smd_background_error = 1;
            return;
         }
         for (; start <= x; ++start)
         {
            column = start & 63;
            if (start != skip)
            {
               lowest = (column < lowest) ? column : lowest;
               highest = (column > highest) ? column : highest;
            }
         }
         continue;
      }
      if (!cellRunNext(&run))
      {
         smd_graphics_error = smd_background_error = 1;
         return;
      }
      if (x != skip)
      {
         loadCell(plane, x, y, 2);
      }
   }
   if (lowest > highest)
   {
      return;
   }
   if (!(work.dirty_rows[plane][index >> 4] & (1U << (index & 15))))
   {
      work.row_left[plane][index] = (DeceptusU8)lowest;
      work.row_right[plane][index] = (DeceptusU8)highest;
      work.dirty_rows[plane][index >> 4] |= 1U << (index & 15);
      return;
   }
   if (lowest < work.row_left[plane][index])
   {
      work.row_left[plane][index] = (DeceptusU8)lowest;
   }
   if (highest > work.row_right[plane][index])
   {
      work.row_right[plane][index] = (DeceptusU8)highest;
   }
}

static void loadWindow(DeceptusI16 left, DeceptusI16 top)
{
   DeceptusU16 plane;
   DeceptusI16 y;
   DeceptusU16 frames[WORLD_CLIPS], elapsed[WORLD_CLIPS];
   memcpy(frames, work.frame, sizeof(frames));
   memcpy(elapsed, work.elapsed, sizeof(elapsed));
   resetCache();
   memcpy(work.frame, frames, sizeof(frames));
   memcpy(work.elapsed, elapsed, sizeof(elapsed));
   for (plane = 0; plane < 2; ++plane)
   {
      for (y = top; y < top + WORLD_HEIGHT; ++y)
      {
         loadRow((DeceptusU8)plane, y, left, -1);
      }
   }
   work.loaded = 1;
}

void smdBackgroundLoad(DeceptusU8 room)
{
   const SmdBackgroundAnimation* clip;
   DeceptusU16 index;
   smd_background_error = smd_graphics_error = 0;
   if (room >= SMD_STAGE_COUNT)
   {
      smd_background_error = 1;
      return;
   }
   stage = &smd_stages[room];
   if (stage->animation_count > WORLD_CLIPS)
   {
      smd_background_error = 1;
      return;
   }
   memset(&work, 0, sizeof(work));
   work.flags = source_flags;
   pattern_limit = stage->pattern_count;
   for (index = 0; index < stage->animation_count; ++index)
   {
      clip = &stage->animations[index];
      clip_base[index] = EMPTY;
      if (clip->tiles)
      {
         clip_base[index] = pattern_limit;
         pattern_limit += clip->columns * clip->rows;
      }
   }
   PAL_setColors(0, stage->palette, 32, CPU);
}

void smdBackgroundSetFlags(DeceptusU16 flags)
{
   source_flags = flags;
}

/* moves the window by at most one cell along each axis: the cells it leaves are released and the
 * column and row it enters are loaded. */
static void shiftWindow(DeceptusI16 left, DeceptusI16 top)
{
   DeceptusU16 plane;
   DeceptusI16 added;
   for (plane = 0; plane < 2; ++plane)
   {
      if (left != work.left)
      {
         releaseColumn((DeceptusU8)plane, left > work.left ? work.left : work.left + WORLD_WIDTH - 1, work.top);
      }
      if (top != work.top)
      {
         releaseRow(
            (DeceptusU8)plane,
            top > work.top ? work.top : work.top + WORLD_HEIGHT - 1,
            work.left,
            (left == work.left) ? -1 : (left > work.left ? work.left : work.left + WORLD_WIDTH - 1)
         );
      }
   }
   for (plane = 0; plane < 2; ++plane)
   {
      added = -1;
      if (left != work.left)
      {
         added = left > work.left ? left + WORLD_WIDTH - 1 : left;
         loadEdgeColumn((DeceptusU8)plane, added, top, (left > work.left) ? EDGE_RIGHT : EDGE_LEFT);
      }
      if (top != work.top)
      {
         loadRow((DeceptusU8)plane, top > work.top ? top + WORLD_HEIGHT - 1 : top, left, added);
      }
   }
   work.left = left;
   work.top = top;
}

/* one cell from current towards target. */
static DeceptusI16 stepTowards(DeceptusI16 current, DeceptusI16 target)
{
   if (target > current)
   {
      return (DeceptusI16)(current + 1);
   }
   return (DeceptusI16)(target < current ? current - 1 : current);
}

static DeceptusU8 isNear(DeceptusI16 current, DeceptusI16 target)
{
   return (target >= current - STEP_CELLS_MAX) && (target <= current + STEP_CELLS_MAX);
}

void smdBackgroundPrepare(DeceptusI16 camera_x, DeceptusI16 camera_y)
{
   const SmdBackgroundAnimation* clip;
   DeceptusU16 index, duration, plane, half, rows;
   DeceptusU8 dirty, active, stepped, covered;
   DeceptusI16 left, top, x, y, clip_left, clip_top, clip_right, clip_bottom;
   if (smd_background_error)
   {
      return;
   }
   scroll_x = camera_x;
   scroll_y = camera_y;
   left = camera_x / 8;
   top = camera_y / 8;
   smd_background_dma_bytes = 0;
   dirty = stepped = 0;
   for (index = 0; index < stage->animation_count; ++index)
   {
      clip = &stage->animations[index];
      active = clipEnabled(clip, source_flags);
      if (active != clipEnabled(clip, work.flags))
      {
         dirty |= 1U << index;
         work.frame[index] = work.elapsed[index] = 0;
      }
      else if (active && clip->frames > 1)
      {
         duration = clip->durations ? clip->durations[work.frame[index]] : clip->frame_ticks;
         if (!duration)
         {
            smd_background_error = 1;
            return;
         }
         if (++work.elapsed[index] >= duration)
         {
            work.elapsed[index] = 0;
            if (++work.frame[index] >= clip->frames)
            {
               work.frame[index] = 0;
            }
            dirty |= 1U << index;
            stepped |= 1U << index;
         }
      }
   }
   if (!work.loaded || !isNear(work.left, left) || !isNear(work.top, top))
   {
      loadWindow(left, top);
   }
   else
   {
      /* a presentation that runs several ticks may move the camera several cells; stepping there
       * costs a column or row per cell, where a reload decodes the whole window. */
      while ((left != work.left) || (top != work.top))
      {
         shiftWindow(stepTowards(work.left, left), stepTowards(work.top, top));
      }
      for (index = 0; index < stage->animation_count; ++index)
      {
         if (!(dirty & (1U << index)))
         {
            continue;
         }
         clip = &stage->animations[index];
         covered = clipCovered(index);
         clip_left = left > clip->left ? left : clip->left;
         clip_top = top > clip->top ? top : clip->top;
         clip_right = left + WORLD_WIDTH < clip->left + clip->columns ? left + WORLD_WIDTH : clip->left + clip->columns;
         clip_bottom = top + WORLD_HEIGHT < clip->top + clip->rows ? top + WORLD_HEIGHT : clip->top + clip->rows;
         if ((stepped & (1U << index)) && clip->changes)
         {
            refreshChangedCells(index, clip_left, clip_top, clip_right, clip_bottom, covered);
            continue;
         }
         for (y = clip_top; y < clip_bottom; ++y)
         {
            if (stepped & (1U << index))
            {
               refreshClipRow(
                  clip, work.frame[index], work.frame[index] ? work.frame[index] - 1 : clip->frames - 1, y, clip_left, clip_right, covered
               );
               continue;
            }
            for (x = clip_left; x < clip_right; ++x)
            {
               refreshCell(clip->plane, x, y);
            }
         }
      }
   }
   if (smd_background_error == 2 && !smd_background_full)
   {
      smd_background_error = 0;
      loadWindow(left, top);
   }
   work.left = left;
   work.top = top;
   work.flags = source_flags;
   smd_background_uploads = work.upload_count;
   for (plane = 0; plane < 2; ++plane)
   {
      if (work.dirty_column[plane] < 64)
      {
         smd_background_dma_bytes += 64;
         for (index = 0; index < 32; ++index)
         {
            work.column[plane][index] = work.maps[plane][index * 64 + work.dirty_column[plane]];
         }
      }
      /* only the set bits of the dirty words, as in smdBackgroundCommit. */
      for (half = 0; half < 2; ++half)
      {
         index = half * 16;
         for (rows = work.dirty_rows[plane][half]; rows; rows >>= 1, ++index)
         {
            if (rows & 1)
            {
               smd_background_dma_bytes += (work.row_right[plane][index] - work.row_left[plane][index] + 1) * 2;
            }
         }
      }
   }
   if (smd_background_dma_bytes > 5500)
   {
      smd_background_full = 1;
   }
}

/* the tile of a fast clip cell's own pattern number: the cell's tile in its clip's current frame,
   unpacked in ROM. */
static const DeceptusU32* clipTile(DeceptusU16 pattern)
{
   const SmdBackgroundAnimation* clip;
   DeceptusU16 index, offset, size;
   for (index = 0; index < stage->animation_count; ++index)
   {
      clip = &stage->animations[index];
      size = clip->columns * clip->rows;
      if ((clip_base[index] != EMPTY) && (pattern >= clip_base[index]) && (pattern - clip_base[index] < size))
      {
         offset = pattern - clip_base[index];
         return clip->raw + clip->tiles[work.frame[index] * size + offset] * 8;
      }
   }
   smd_background_error = 1;
   return 0;
}

void smdBackgroundCommit(void)
{
   const DeceptusU32* tile;
   DeceptusU16 index, slot, plane, row, base, half, rows;
   if (smd_background_error)
   {
      return;
   }
   for (index = 0; index < (work.reload ? SMD_WORLD_SLOTS : work.upload_count); ++index)
   {
      slot = work.reload ? index : work.uploads[index];
      if ((work.pending[slot] & SLOT_PENDING) && work.resident[slot] != EMPTY)
      {
         if (work.resident[slot] >= stage->pattern_count)
         {
            tile = clipTile(work.resident[slot]);
            if (!tile)
            {
               return;
            }
            smdWriteTiles(tile, slot, 1);
         }
         else
         {
            if (!smdUnpackTiles(&stage->patterns, work.resident[slot], slot))
            {
               return;
            }
         }
      }
      work.pending[slot] &= (DeceptusU8)~SLOT_PENDING;
   }
   work.reload = 0;
   work.upload_count = 0;
   for (plane = 0; plane < 2; ++plane)
   {
      base = plane ? 0xc000 : 0xe000;
      /* walk the set bits of each dirty word instead of testing all 32 rows: testing a row by its
         bit cost about 150 cycles, so a still screen spent close to 10,000 cycles finding nothing. */
      for (half = 0; half < 2; ++half)
      {
         row = half * 16;
         for (rows = work.dirty_rows[plane][half]; rows; rows >>= 1, ++row)
         {
            if (rows & 1)
            {
               DMA_doDma(
                  DMA_VRAM,
                  &work.maps[plane][row * 64 + work.row_left[plane][row]],
                  base + row * 128 + work.row_left[plane][row] * 2,
                  work.row_right[plane][row] - work.row_left[plane][row] + 1,
                  2
               );
            }
         }
      }
      if (work.dirty_column[plane] < 64)
      {
         DMA_doDma(DMA_VRAM, work.column[plane], base + work.dirty_column[plane] * 2, 32, 128);
      }
      work.dirty_column[plane] = 255;
      work.dirty_rows[plane][0] = work.dirty_rows[plane][1] = 0;
   }
   VDP_setAutoInc(2);
   VDP_setHorizontalScroll(BG_A, -scroll_x);
   VDP_setHorizontalScroll(BG_B, -scroll_x);
   VDP_setVerticalScroll(BG_A, scroll_y);
   VDP_setVerticalScroll(BG_B, scroll_y);
   smd_background_full = 0;
}
