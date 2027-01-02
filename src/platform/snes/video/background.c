#include "background.h"
#include <snes.h>
#include <string.h>
#include "background_work.h"

/* the interface font, from VRAM 1400, ends below the foreground overflow patterns. */
#if SNES_FONT_BYTES > (SNES_BG_OVERFLOW_ADDRESS - 0x1400) * 2
#error source_font_overlaps_foreground_overflow_patterns
#endif

DeceptusU16 snes_background_dma_bytes;
DeceptusU16 snes_background_compactions;
DeceptusU16 snes_background_hash_probes, snes_background_hash_rebuilds;
static const SnesStage* stage;
static DeceptusU16 source_flags;

static DeceptusU16 mapAddress(DeceptusI16 x, DeceptusI16 y)
{
   return (x & 31) + ((y & 31) << 5) + ((x & 32) ? 1024 : 0);
}

static DeceptusU16 slotTile(DeceptusU8 plane, DeceptusU16 slot)
{
   if (!plane)
   {
      return slot;
   }
   return slot < SNES_BG_SHARED_SLOTS ? slot + 256 : slot - 1024 + SNES_BG_OVERFLOW_TILE;
}

static DeceptusU16 tileSlot(DeceptusU8 plane, DeceptusU16 tile)
{
   tile &= 1023;
   if (!plane)
   {
      return tile;
   }
   return tile >= 256 ? tile - 256 : tile - SNES_BG_OVERFLOW_TILE + 1024;
}

static DeceptusU8 slotAddressable(DeceptusU8 plane, DeceptusU16 slot)
{
   if (!plane)
   {
      return slot < 1024;
   }
   if (slot < SNES_BG_SHARED_SLOTS)
   {
      return 1;
   }
   return slot >= 1024;
}

/* the home entry of a key. patterns are numbered in scan order, so a column or row brings in runs
 * of neighbouring keys: the shifts spread them over the table, which keeps the probe runs short
 * (background_hash.asm and background_cell.asm compute the same). */
#define hashHome(key) ((DeceptusU16)(((key) ^ ((key) << 5) ^ ((key) >> 3)) & (SNES_BG_HASH - 1)))

#ifdef SNES_BACKGROUND_ASM
/* background_hash.asm addresses the hash arrays by these fixed offsets. */
typedef char SnesBackgroundHashKeysOffset[(DECEPTUS_BG_OFFSET(hash_keys) == 6864) ? 1 : -1];
DeceptusU16 snesBackgroundHashFind(DeceptusU16 pattern, DeceptusU16 insert);
#define hashFind(pattern, insert) snesBackgroundHashFind((pattern), (insert))

/* background_cell.asm streams the common cells: inside the room, outside every
 * enabled clip of the plane, resident pattern, release that keeps a reference.
 * it reads the work area by these fixed offsets and the room through this view,
 * and calls the c functions below for every other case before changing state. */
typedef char SnesBackgroundReferencesOffset[(DECEPTUS_BG_OFFSET(references) == 2288) ? 1 : -1];
typedef char SnesBackgroundHashSlotsOffset[(DECEPTUS_BG_OFFSET(hash_slots) == 10960) ? 1 : -1];
typedef char SnesBackgroundMapsOffset[(DECEPTUS_BG_OFFSET(maps) == 15056) ? 1 : -1];
typedef char SnesBackgroundDirtyColumnsOffset[(DECEPTUS_BG_OFFSET(dirty_columns) == 29474) ? 1 : -1];
typedef char SnesBackgroundScrollCells[(SNES_BG_SCROLL_CELLS == 3) ? 1 : -1];
typedef char SnesBackgroundRefreshChangedOffset[(DECEPTUS_BG_OFFSET(scratch.refresh_changed) == 29482) ? 1 : -1];
typedef char SnesBackgroundSlotListsOffset
   [(DECEPTUS_BG_OFFSET(resident) == 0 && DECEPTUS_BG_OFFSET(unused_slots) == 4576 && DECEPTUS_BG_OFFSET(uploads) == 23248 &&
     DECEPTUS_BG_OFFSET(pending) == 27186 && DECEPTUS_BG_OFFSET(domains) == 28330)
       ? 1
       : -1];
typedef char SnesBackgroundCountsOffset
   [(DECEPTUS_BG_OFFSET(unused_count) == 30450 && DECEPTUS_BG_OFFSET(upload_count) == 30452 && DECEPTUS_BG_OFFSET(hash_tombstones) == 30458)
       ? 1
       : -1];
typedef char SnesBackgroundDirtyRowsOffset[(DECEPTUS_BG_OFFSET(dirty_rows) == 30440) ? 1 : -1];
typedef char SnesBackgroundDmaBytesOffset[(DECEPTUS_BG_OFFSET(dma_bytes) == 30448) ? 1 : -1];
typedef char SnesBackgroundRoomCellsOffset[(DECEPTUS_BG_OFFSET(room_cells) == 30456) ? 1 : -1];
typedef char SnesBackgroundRowOffsetsOffset[(DECEPTUS_BG_OFFSET(row_offsets) == 30466) ? 1 : -1];
typedef char SnesBackgroundStatusErrorOffset[(DECEPTUS_BG_OFFSET(status.error) == 32524) ? 1 : -1];
typedef char SnesBackgroundDmaListOffset
   [(DECEPTUS_BG_OFFSET(dma_count) == 25600 && DECEPTUS_BG_OFFSET(dma) == 25602 && SNES_BG_DMA_COMMANDS == 192 &&
     SNES_BG_SLOT_ADDRESS(1024) == 0x1880 && SNES_BG_SLOT_ADDRESS(0) == 0x2000)
       ? 1
       : -1];
typedef char SnesBackgroundBatchOffset
   [(DECEPTUS_BG_OFFSET(dma_batch_count) == 32536 && DECEPTUS_BG_OFFSET(dma_batch_ends) == 32538 && SNES_BG_DMA_BATCHES == 4 &&
     DECEPTUS_BG_OFFSET(dma_last_budget) == 32546 && DECEPTUS_BG_OFFSET(cooling_taken) == 32548 && SNES_BG_SLOTS == 1144 &&
     SNES_BG_DMA_BUDGET == 36000U && SNES_BG_DMA_COMMAND_COST == 768U)
       ? 1
       : -1];
/* background_cell.asm and background_ram.asm size and address the slot lists by these values. */
typedef char SnesBackgroundSlotLinks
   [(SNES_BG_SLOT_LINKS == 1150 && SNES_BG_FREE_LIST == SNES_BG_SLOTS && SNES_BG_COOLING_LIST == SNES_BG_SLOTS + 3) ? 1 : -1];
/* the room's pattern chunks, for the upload staging in background_cell.asm. */
const DeceptusU8* const* snes_background_pattern_chunks;
void snesBackgroundStageUploads(void);
DeceptusU8 snesBackgroundBatchDma(void);
void snesBackgroundClearUploads(void);
#define stageUploads snesBackgroundStageUploads
#define batchDma snesBackgroundBatchDma
typedef struct SnesBackgroundCellView
{
   DeceptusU16 columns, rows, pattern_count;
   const DeceptusU8* const* chunks[2];
   /* per plane, the union of the enabled clip rectangles; right 0 when none. */
   DeceptusU16 clip_left[2], clip_top[2], clip_right[2], clip_bottom[2];
   /* the room's cache pool, which static cells never name. */
   DeceptusU16 pool_first, pool_end;
   /* one bit per pattern that cells of both planes show (SnesStage.shared_patterns). */
   const DeceptusU8* shared_patterns;
} SnesBackgroundCellView;
#define DECEPTUS_VIEW_OFFSET(member) ((unsigned long)&((SnesBackgroundCellView*)0)->member)
typedef char SnesBackgroundCellViewSize[(sizeof(SnesBackgroundCellView) == 40) ? 1 : -1];
typedef char SnesBackgroundCellViewPool
   [(DECEPTUS_VIEW_OFFSET(pool_first) == 32 && DECEPTUS_VIEW_OFFSET(pool_end) == 34 && DECEPTUS_VIEW_OFFSET(shared_patterns) == 36) ? 1
                                                                                                                                    : -1];
typedef char SnesBackgroundOverflowTile[(SNES_BG_OVERFLOW_TILE == 136) ? 1 : -1];
typedef char SnesBackgroundCellViewChunks[(DECEPTUS_VIEW_OFFSET(chunks) == 8) ? 1 : -1];
typedef char SnesBackgroundCellViewClips
   [(DECEPTUS_VIEW_OFFSET(clip_left) == 16 && DECEPTUS_VIEW_OFFSET(clip_top) == 20 && DECEPTUS_VIEW_OFFSET(clip_right) == 24 &&
     DECEPTUS_VIEW_OFFSET(clip_bottom) == 28)
       ? 1
       : -1];
SnesBackgroundCellView snes_background_cell_view;
/* one direct clip refresh: its rectangle, plane and the offset of its first
 * cell in the clip's cells, all of whose offsets lie below its cell count. */
typedef struct SnesBackgroundClipRefresh
{
   const DeceptusU8* const* chunks;
   DeceptusU16 plane, left, top, right, bottom, offset, columns;
} SnesBackgroundClipRefresh;
#define DECEPTUS_REFRESH_OFFSET(member) ((unsigned long)&((SnesBackgroundClipRefresh*)0)->member)
typedef char SnesBackgroundClipRefreshLayout
   [(DECEPTUS_REFRESH_OFFSET(plane) == 4 && DECEPTUS_REFRESH_OFFSET(offset) == 14 && DECEPTUS_REFRESH_OFFSET(columns) == 16) ? 1 : -1];
SnesBackgroundClipRefresh snes_background_clip_refresh;
void snesBackgroundRefreshClipFast(void);
void snesBackgroundLoadCellFast(DeceptusU16 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU16 dirty);
void snesBackgroundReleaseCellFast(DeceptusU16 plane, DeceptusI16 x, DeceptusI16 y);
#define loadCell(plane, x, y, dirty) snesBackgroundLoadCellFast((plane), (x), (y), (dirty))
#define releaseCell(plane, x, y) snesBackgroundReleaseCellFast((plane), (x), (y))
void snesBackgroundLoadCellsFast(DeceptusU16 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU16 count, DeceptusU16 down);
void snesBackgroundReleaseCellsFast(DeceptusU16 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU16 count, DeceptusU16 down);
#define loadCells(plane, x, y, count, down) snesBackgroundLoadCellsFast((plane), (x), (y), (count), (down))
#define releaseCells(plane, x, y, count, down) snesBackgroundReleaseCellsFast((plane), (x), (y), (count), (down))
#else
static DeceptusU16 hashFind(DeceptusU16 pattern, DeceptusU8 insert)
{
   DeceptusU16 key, count, deleted;
   key = hashHome(pattern);
   deleted = SNES_BG_EMPTY;
   for (count = 0; count < SNES_BG_HASH; ++count)
   {
      if (work->hash_keys[key] == pattern)
      {
         if (count + 1 > snes_background_hash_probes)
         {
            snes_background_hash_probes = count + 1;
         }
         return key;
      }
      if (work->hash_keys[key] == SNES_BG_EMPTY)
      {
         if (count + 1 > snes_background_hash_probes)
         {
            snes_background_hash_probes = count + 1;
         }
         return insert && deleted != SNES_BG_EMPTY ? deleted : key;
      }
      if (insert && deleted == SNES_BG_EMPTY && work->hash_keys[key] == SNES_BG_DELETED)
      {
         deleted = key;
      }
      key = (key + 1) & (SNES_BG_HASH - 1);
   }
   snes_background_hash_probes = SNES_BG_HASH;
   return deleted;
}

#define loadCell(plane, x, y, dirty) snesBackgroundLoadCell((plane), (x), (y), (dirty))
#define releaseCell(plane, x, y) snesBackgroundReleaseCell((plane), (x), (y))
#endif
void snesBackgroundLoadCell(DeceptusU16 plane_index, DeceptusI16 x, DeceptusI16 y, DeceptusU16 dirty);
void snesBackgroundReleaseCell(DeceptusU16 plane_index, DeceptusI16 x, DeceptusI16 y);

/* backward-shift deletion keeps linear probing free of tombstones. rebuilding
 * the table cost several frames of C on this CPU whenever enough tombstones
 * had accumulated; lookups find exactly the same slots either way. */
static void hashRemove(DeceptusU16 hole)
{
   DeceptusU16 next, moved, home;
   next = hole;
   while (1)
   {
      next = (next + 1) & (SNES_BG_HASH - 1);
      moved = work->hash_keys[next];
      if (moved == SNES_BG_EMPTY)
      {
         break;
      }
      if (moved == SNES_BG_DELETED)
      {
         continue;
      }
      home = hashHome(moved);
      /* an entry may fill the hole when the hole lies on its probe path. */
      if (((next - home) & (SNES_BG_HASH - 1)) >= ((next - hole) & (SNES_BG_HASH - 1)))
      {
         work->hash_keys[hole] = moved;
         work->hash_slots[hole] = work->hash_slots[next];
         hole = next;
      }
   }
   work->hash_keys[hole] = SNES_BG_EMPTY;
}

/* which planes can address a pool slot (slotAddressable): both, plane 0 only, plane 1 only. */
static DeceptusU16 slotKind(DeceptusU16 slot)
{
   if (slot < 768)
   {
      return 0;
   }
   if (slot < 1024)
   {
      return 1;
   }
   return 2;
}

static void unlinkSlot(DeceptusU16 slot)
{
   DeceptusU16 next, previous;
   next = snes_background_slot_next[slot];
   previous = snes_background_slot_prev[slot];
   snes_background_slot_next[previous] = next;
   snes_background_slot_prev[next] = previous;
}

static void appendSlot(DeceptusU16 list, DeceptusU16 slot)
{
   DeceptusU16 last;
   last = snes_background_slot_prev[list];
   snes_background_slot_next[last] = slot;
   snes_background_slot_prev[slot] = last;
   snes_background_slot_next[slot] = list;
   snes_background_slot_prev[list] = slot;
}

/* moves every slot of list from to the end of list to. */
static void spliceList(DeceptusU16 to, DeceptusU16 from)
{
   DeceptusU16 first, last, tail;
   first = snes_background_slot_next[from];
   if (first == from)
   {
      return;
   }
   last = snes_background_slot_prev[from];
   tail = snes_background_slot_prev[to];
   snes_background_slot_next[tail] = first;
   snes_background_slot_prev[first] = tail;
   snes_background_slot_next[last] = to;
   snes_background_slot_prev[to] = last;
   snes_background_slot_next[from] = from;
   snes_background_slot_prev[from] = from;
}

/* an unreferenced slot found by its pattern leaves its list. */
static void reviveSlot(DeceptusU16 slot)
{
   if (work->references[slot] == 0)
   {
      unlinkSlot(slot);
   }
}

/* drops the hash entries of the pattern a slot still holds. */
static void forgetPattern(DeceptusU16 slot)
{
   DeceptusU16 domain, key;
   for (domain = 0; domain < 2; ++domain)
   {
      if (work->domains[slot] & (1U << domain))
      {
         key = hashFind(work->resident[slot] | (domain << 14), 0);
         if (key != SNES_BG_EMPTY)
         {
            hashRemove(key);
         }
      }
   }
   work->domains[slot] = 0;
   work->resident[slot] = SNES_BG_EMPTY;
}

static void rebuildHash(void)
{
   DeceptusU16 index, domain, key, pattern;
   for (index = 0; index < SNES_BG_HASH; ++index)
   {
      work->hash_keys[index] = SNES_BG_EMPTY;
   }
   work->hash_tombstones = 0;
   for (index = 1; index < SNES_BG_SLOTS; ++index)
   {
      if (work->domains[index] == 0)
      {
         continue;
      }
      for (domain = 0; domain < 2; ++domain)
      {
         if (work->domains[index] & (1U << domain))
         {
            pattern = work->resident[index] | (domain << 14);
            key = hashFind(pattern, 1);
            if (key == SNES_BG_EMPTY)
            {
               work->status.error = 2;
               return;
            }
            work->hash_keys[key] = pattern;
            work->hash_slots[key] = index;
         }
      }
   }
   ++snes_background_hash_rebuilds;
}

static void resetCache(void)
{
   DeceptusU16 index, plane, slot;
   for (index = 0; index < SNES_BG_HASH; ++index)
   {
      work->hash_keys[index] = SNES_BG_EMPTY;
   }
   for (index = 0; index < SNES_BG_SLOTS; ++index)
   {
      work->resident[index] = SNES_BG_EMPTY;
      work->references[index] = 0;
      work->pending[index] = 0;
      work->domains[index] = 0;
   }
   /* the cache allocates from the room's pool only; every other slot is fixed to the patterns
    * the converter placed there. */
   work->cooling_taken = 0;
   snes_background_last_claim_key = SNES_BG_EMPTY;
   for (index = SNES_BG_SLOTS; index < SNES_BG_SLOT_LINKS; ++index)
   {
      snes_background_slot_next[index] = index;
      snes_background_slot_prev[index] = index;
   }
   for (slot = stage->pool_first; slot < stage->pool_end; ++slot)
   {
      appendSlot(SNES_BG_FREE_LIST + slotKind(slot), slot);
   }
   for (plane = 0; plane < 2; ++plane)
   {
      for (index = 0; index < 2048; ++index)
      {
         work->maps[plane][index] = slotTile((DeceptusU8)plane, 0);
      }
      work->dirty_rows[plane][0] = 65535U;
      work->dirty_rows[plane][1] = 65535U;
      work->dirty_columns[plane][0] = 0;
   }
   work->resident[0] = 0;
   work->references[0] = SNES_BG_EMPTY;
   work->uploads[0] = 0;
   work->pending[0] = 1;
   work->upload_count = 1;
   work->dma_bytes = 8192 + 32;
   work->hash_tombstones = 0;
}

void snesBackgroundReleaseCell(DeceptusU16 plane_index, DeceptusI16 x, DeceptusI16 y)
{
   DeceptusU16 address, slot;
   DeceptusU8 plane;
   plane = (DeceptusU8)plane_index;
   address = mapAddress(x, y);
   slot = tileSlot(plane, work->maps[plane][address]);
   work->maps[plane][address] = slotTile(plane, 0);
   if (slot == 0)
   {
      return;
   }
   if (work->references[slot] == 0)
   {
      return;
   }
   if (!--work->references[slot])
   {
      appendSlot(SNES_BG_COOLING_LIST + slotKind(slot), slot);
      snes_background_slot_freed[slot] = snes_background_preparation;
   }
}

static void queueUpload(DeceptusU16 slot)
{
   if (!work->pending[slot])
   {
      work->pending[slot] = 1;
      work->uploads[work->upload_count++] = slot;
      work->dma_bytes += 32;
   }
}

/* the slot of a static cell, whose attribute word names its fixed tile; uploads the pattern when
 * the slot last held another one. */
static DeceptusU16 placeStaticPattern(DeceptusU8 plane, DeceptusU16 pattern, DeceptusU16 attributes)
{
   DeceptusU16 slot;
   slot = tileSlot(plane, attributes);
   if ((pattern >= stage->pattern_count) || (slot >= SNES_BG_SLOTS) || (slotAddressable(plane, slot) == 0) ||
       ((slot >= stage->pool_first) && (slot < stage->pool_end)))
   {
      work->status.error = 1;
      return 0;
   }
   if (work->resident[slot] != pattern)
   {
      work->resident[slot] = pattern;
      queueUpload(slot);
   }
   return slot;
}

/* the oldest slot of the lists at first (free or cooling) that the plane can address, taken out of
 * its list with its old pattern forgotten; SNES_BG_EMPTY when there is none. slots only this plane
 * addresses go first, so the shared ones stay for the other plane. */
static DeceptusU16 takeSlot(DeceptusU8 plane, DeceptusU16 first);

/* the slot after the last claimed one, when the pattern follows the last claimed pattern and that
 * slot is free (unreferenced, not cooling) and addressable, taken with its old pattern forgotten;
 * else SNES_BG_EMPTY. */
static DeceptusU16 takeNextSlot(DeceptusU8 plane, DeceptusU16 domain_key)
{
   DeceptusU16 slot;
   slot = snes_background_last_claim_slot + 1;
   if ((domain_key - 1 != snes_background_last_claim_key) || (slot >= stage->pool_end) || (work->references[slot] != 0) ||
       (snes_background_slot_freed[slot] == snes_background_preparation) || (slotAddressable(plane, slot) == 0))
   {
      return SNES_BG_EMPTY;
   }
   unlinkSlot(slot);
   forgetPattern(slot);
   return slot;
}

static DeceptusU16 takeSlot(DeceptusU8 plane, DeceptusU16 first)
{
   DeceptusU16 list, slot;
   list = first + 1 + plane;
   if (snes_background_slot_next[list] == list)
   {
      list = first;
      if (snes_background_slot_next[list] == list)
      {
         return SNES_BG_EMPTY;
      }
   }
   slot = snes_background_slot_next[list];
   unlinkSlot(slot);
   forgetPattern(slot);
   return slot;
}

/* the slots released by the previous preparation join the free ones, after them: its commit is
 * done before this preparation's commit uploads anything. */
static void releaseCooling(void)
{
   DeceptusU16 kind;
   for (kind = 0; kind < 3; ++kind)
   {
      spliceList(SNES_BG_FREE_LIST + kind, SNES_BG_COOLING_LIST + kind);
   }
   work->cooling_taken = 0;
   ++snes_background_preparation;
}

static DeceptusU16 acquirePattern(DeceptusU8 plane, DeceptusU16 pattern)
{
   DeceptusU16 key, slot, domain_key, other, index;
   if (!pattern)
   {
      return 0;
   }
   if (pattern >= stage->pattern_count)
   {
      work->status.error = 1;
      return 0;
   }
   domain_key = pattern | ((DeceptusU16)plane << 14);
   key = hashFind(domain_key, 1);
   if (key == SNES_BG_EMPTY)
   {
      work->status.error = 2;
      return 0;
   }
   if (work->hash_keys[key] == domain_key)
   {
      slot = work->hash_slots[key];
      reviveSlot(slot);
   }
   else
   {
      slot = SNES_BG_EMPTY;
      other = hashFind(domain_key ^ 16384, 0);
      if (other != SNES_BG_EMPTY && work->hash_keys[other] == (domain_key ^ 16384))
      {
         index = work->hash_slots[other];
         if (slotAddressable(plane, index))
         {
            slot = index;
            reviveSlot(slot);
         }
      }
      if (slot == SNES_BG_EMPTY)
      {
         slot = takeNextSlot(plane, domain_key);
         if (slot == SNES_BG_EMPTY)
         {
            slot = takeSlot(plane, SNES_BG_FREE_LIST);
         }
         if (slot == SNES_BG_EMPTY)
         {
            /* a slot released during this preparation: the commit then writes the released
             * edges before any upload. */
            slot = takeSlot(plane, SNES_BG_COOLING_LIST);
            if (slot != SNES_BG_EMPTY)
            {
               work->cooling_taken = 1;
            }
         }
         if (slot == SNES_BG_EMPTY)
         {
            work->status.error = 2;
            return 0;
         }
         work->resident[slot] = pattern;
         queueUpload(slot);
         snes_background_last_claim_key = domain_key;
         snes_background_last_claim_slot = slot;
         /* forgetting the slot's old pattern may have moved hash entries. */
         key = hashFind(domain_key, 1);
         if (key == SNES_BG_EMPTY)
         {
            work->status.error = 2;
            return 0;
         }
      }
      if (work->hash_keys[key] == SNES_BG_DELETED)
      {
         --work->hash_tombstones;
      }
      work->hash_keys[key] = domain_key;
      work->hash_slots[key] = slot;
      work->domains[slot] |= (DeceptusU8)(1U << plane);
   }
   ++work->references[slot];
   return slot;
}

static DeceptusU8 clipEnabled(const SnesBackgroundAnimation* clip, DeceptusU16 flags)
{
   if ((flags & clip->required_flags) != clip->required_flags)
   {
      return 0;
   }
   if (flags & clip->forbidden_flags)
   {
      return 0;
   }
   return 1;
}

/* per clip, its plane plus one while source_flags enable it, else zero. every
 * cell lookup consults every clip, so the flag test is done once per change. */
static DeceptusU8 clip_planes[SNES_BG_CLIPS];
/* per plane, the enabled clips in ascending index order, so cell lookups visit
 * only the clips that can replace that plane's cell and later clips still win. */
static DeceptusU8 plane_clips[2][SNES_BG_CLIPS], plane_clip_count[2];

static void updateClipPlanes(void)
{
   DeceptusU16 index;
   DeceptusU8 plane;
#ifdef SNES_BACKGROUND_ASM
   const SnesBackgroundAnimation* clip;
   SnesBackgroundCellView* view;
   view = &snes_background_cell_view;
   view->columns = stage->columns;
   view->rows = stage->rows;
   view->pattern_count = stage->pattern_count;
   view->pool_first = stage->pool_first;
   view->pool_end = stage->pool_end;
   view->shared_patterns = stage->shared_patterns;
   snes_background_pattern_chunks = stage->patterns.chunks;
   view->chunks[0] = stage->background.chunks;
   view->chunks[1] = stage->foreground.chunks;
   view->clip_right[0] = 0;
   view->clip_right[1] = 0;
#endif
   plane_clip_count[0] = 0;
   plane_clip_count[1] = 0;
   for (index = 0; index < SNES_BG_CLIPS; ++index)
   {
      clip_planes[index] = 0;
      if (index < stage->animation_count)
      {
         if (clipEnabled(&stage->animations[index], source_flags))
         {
            clip_planes[index] = (DeceptusU8)(stage->animations[index].plane + 1);
            plane = stage->animations[index].plane;
            if (plane < 2)
            {
               plane_clips[plane][plane_clip_count[plane]] = (DeceptusU8)index;
               ++plane_clip_count[plane];
#ifdef SNES_BACKGROUND_ASM
               clip = &stage->animations[index];
               if (!view->clip_right[plane])
               {
                  view->clip_left[plane] = clip->left;
                  view->clip_top[plane] = clip->top;
                  view->clip_right[plane] = clip->left + clip->columns;
                  view->clip_bottom[plane] = clip->top + clip->rows;
               }
               else
               {
                  if (clip->left < view->clip_left[plane])
                  {
                     view->clip_left[plane] = clip->left;
                  }
                  if (clip->top < view->clip_top[plane])
                  {
                     view->clip_top[plane] = clip->top;
                  }
                  if (clip->left + clip->columns > view->clip_right[plane])
                  {
                     view->clip_right[plane] = clip->left + clip->columns;
                  }
                  if (clip->top + clip->rows > view->clip_bottom[plane])
                  {
                     view->clip_bottom[plane] = clip->top + clip->rows;
                  }
               }
#endif
            }
         }
      }
   }
}

/* the source pattern and attributes a window cell shows, after animation clips. */
static void cellSource(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU16* pattern_out, DeceptusU16* attributes_out)
{
   DeceptusU16 pattern, attributes, index, entry, offset, limit, within;
   const SnesRomBlob* blob;
   const SnesBackgroundAnimation* clip;
   const DeceptusU16* words;
   pattern = 0;
   attributes = 0;
   if (x >= 0 && y >= 0 && x < stage->columns && y < stage->rows)
   {
      blob = plane ? &stage->foreground : &stage->background;
      if (y < SNES_BG_ROW_TABLE)
      {
         offset = work->row_offsets[y] + x;
      }
      else
      {
         offset = (DeceptusU16)y * stage->columns + x;
      }
      limit = work->room_cells;
      for (entry = 0; entry < plane_clip_count[plane]; ++entry)
      {
         index = plane_clips[plane][entry];
         clip = &stage->animations[index];
         if (x >= clip->left && y >= clip->top && x < clip->left + clip->columns && y < clip->top + clip->rows)
         {
            blob = &clip->cells;
            offset = (work->clip_frame[index] * clip->rows + (y - clip->top)) * clip->columns + (x - clip->left);
            limit = work->clip_cells[index];
         }
      }
      if (offset >= limit)
      {
         work->status.error = 1;
      }
      else
      {
         words = (const DeceptusU16*)blob->chunks[offset >> 13];
         within = (offset & 8191) * 2;
         pattern = words[within];
         attributes = words[within + 1];
      }
   }
   *pattern_out = pattern;
   *attributes_out = attributes;
}

/* adds a map column to the plane's changed columns; more than SNES_BG_SCROLL_CELLS is an error. */
static void markColumnDirty(DeceptusU8 plane, DeceptusU8 column)
{
   DeceptusU8* columns;
   DeceptusU8 index;
   columns = work->dirty_columns[plane];
   for (index = 1; index <= columns[0]; ++index)
   {
      if (columns[index] == column)
      {
         return;
      }
   }
   if (columns[0] == SNES_BG_SCROLL_CELLS)
   {
      work->status.error = 1;
      return;
   }
   columns[++columns[0]] = column;
   work->dma_bytes += 64;
}

void snesBackgroundLoadCell(DeceptusU16 plane_index, DeceptusI16 x, DeceptusI16 y, DeceptusU16 dirty)
{
   DeceptusU16 pattern, attributes, index, bit, row;
   DeceptusU8 plane;
   plane = (DeceptusU8)plane_index;
   cellSource(plane, x, y, &pattern, &attributes);
   index = mapAddress(x, y);
   if (pattern & SNES_BG_STATIC_CELL)
   {
      pattern = placeStaticPattern(plane, pattern & SNES_BG_PATTERN_BITS, attributes);
   }
   else
   {
      pattern = acquirePattern(plane, pattern);
   }
   attributes = (attributes & 0xdc00) | (plane ? 0x2000 : 0);
   work->maps[plane][index] = slotTile(plane, pattern) | attributes;
   if (dirty == 1)
   {
      markColumnDirty(plane, (DeceptusU8)(x & 63));
   }
   else if (dirty == 2)
   {
      row = (y & 31) >> 4;
      bit = 1U << (y & 15);
      if (!(work->dirty_rows[plane][row] & bit))
      {
         work->dirty_rows[plane][row] |= bit;
         work->dma_bytes += 128;
      }
   }
}

/* whether a resident window cell would show a different pattern or attributes after reloading. */
static DeceptusU8 cellChanged(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y)
{
   DeceptusU16 pattern, attributes, word, address, slot, expected;
   cellSource(plane, x, y, &pattern, &attributes);
   /* separate statements: 816-tcc fails on calls nested inside array indices. */
   address = mapAddress(x, y);
   word = work->maps[plane][address];
   slot = tileSlot(plane, word);
   if (work->resident[slot] != pattern)
   {
      return 1;
   }
   expected = (attributes & 0xdc00) | (plane ? 0x2000 : 0);
   if ((word & 0xfc00) != expected)
   {
      return 1;
   }
   return 0;
}

/* whether a refresh of this clip may read its cells directly: it must be the
 * enabled, topmost source of every cell it covers and lie inside the stage. */
static DeceptusU8 clipDirect(DeceptusU16 index)
{
   DeceptusU16 other;
   const SnesBackgroundAnimation *clip, *later;
   clip = &stage->animations[index];
   if (clip_planes[index] != clip->plane + 1)
   {
      return 0;
   }
   if (clip->left + clip->columns > stage->columns)
   {
      return 0;
   }
   if (clip->top + clip->rows > stage->rows)
   {
      return 0;
   }
   for (other = index + 1; other < stage->animation_count; ++other)
   {
      if (clip_planes[other] == clip->plane + 1)
      {
         later = &stage->animations[other];
         if (later->left < clip->left + clip->columns)
         {
            if (clip->left < later->left + later->columns)
            {
               if (later->top < clip->top + clip->rows)
               {
                  if (clip->top < later->top + later->rows)
                  {
                     return 0;
                  }
               }
            }
         }
      }
   }
   return 1;
}

#ifdef SNES_BACKGROUND_ASM
typedef struct SnesCellRect
{
   DeceptusI16 left, top, right, bottom;
} SnesCellRect;

/* whether a refresh of this clip may read its cells directly, as clipDirect, except that one later
 * enabled clip of the plane may cover part of it: cover is that part (right 0 when none). its
 * cells show the later clip, so this clip's frame changes never reach them. */
static DeceptusU8 clipDirectCover(DeceptusU16 index, SnesCellRect* cover)
{
   DeceptusU16 other;
   const SnesBackgroundAnimation *clip, *later;
   clip = &stage->animations[index];
   cover->right = 0;
   if ((clip_planes[index] != clip->plane + 1) || (clip->left + clip->columns > stage->columns) || (clip->top + clip->rows > stage->rows))
   {
      return 0;
   }
   for (other = index + 1; other < stage->animation_count; ++other)
   {
      if (clip_planes[other] != clip->plane + 1)
      {
         continue;
      }
      later = &stage->animations[other];
      if ((later->left >= clip->left + clip->columns) || (clip->left >= later->left + later->columns) ||
          (later->top >= clip->top + clip->rows) || (clip->top >= later->top + later->rows))
      {
         continue;
      }
      if (cover->right)
      {
         return 0;
      }
      cover->left = (DeceptusI16)((later->left > clip->left) ? later->left : clip->left);
      cover->top = (DeceptusI16)((later->top > clip->top) ? later->top : clip->top);
      cover->right = (DeceptusI16)((later->left + later->columns < clip->left + clip->columns) ? later->left + later->columns
                                                                                               : clip->left + clip->columns);
      cover->bottom =
         (DeceptusI16)((later->top + later->rows < clip->top + clip->rows) ? later->top + later->rows : clip->top + clip->rows);
   }
   return 1;
}

/* both refresh passes over one rectangle of a clip in assembly. */
static void refreshClipRect(DeceptusU16 index, DeceptusI16 left, DeceptusI16 top, DeceptusI16 right, DeceptusI16 bottom)
{
   const SnesBackgroundAnimation* clip;
   if ((left >= right) || (top >= bottom))
   {
      return;
   }
   clip = &stage->animations[index];
   snes_background_clip_refresh.chunks = clip->cells.chunks;
   snes_background_clip_refresh.plane = clip->plane;
   snes_background_clip_refresh.left = (DeceptusU16)left;
   snes_background_clip_refresh.top = (DeceptusU16)top;
   snes_background_clip_refresh.right = (DeceptusU16)right;
   snes_background_clip_refresh.bottom = (DeceptusU16)bottom;
   snes_background_clip_refresh.offset = (work->clip_frame[index] * clip->rows + (top - clip->top)) * clip->columns + (left - clip->left);
   snes_background_clip_refresh.columns = clip->columns;
   snesBackgroundRefreshClipFast();
}

/* the refresh rectangle without the covered part: the bands above and below it, then the cells
 * left and right of it. */
static void refreshClipAround(DeceptusU16 index, const SnesCellRect* refresh, const SnesCellRect* cover)
{
   DeceptusI16 top, bottom, left, right;
   if (cover->right == 0)
   {
      refreshClipRect(index, refresh->left, refresh->top, refresh->right, refresh->bottom);
      return;
   }
   top = (cover->top > refresh->top) ? cover->top : refresh->top;
   bottom = (cover->bottom < refresh->bottom) ? cover->bottom : refresh->bottom;
   if (top > refresh->bottom)
   {
      top = refresh->bottom;
   }
   if (bottom < top)
   {
      bottom = top;
   }
   left = (cover->left > refresh->left) ? cover->left : refresh->left;
   if (left > refresh->right)
   {
      left = refresh->right;
   }
   right = (cover->right < refresh->right) ? cover->right : refresh->right;
   if (right < left)
   {
      right = left;
   }
   refreshClipRect(index, refresh->left, refresh->top, refresh->right, top);
   refreshClipRect(index, refresh->left, top, left, bottom);
   refreshClipRect(index, right, top, refresh->right, bottom);
   refreshClipRect(index, refresh->left, bottom, refresh->right, refresh->bottom);
}
#endif

/* whether the loaded room's sizes agree with its resources and its pool is one the cache can use:
 * the whole cache, or shared slots both planes address. */
static DeceptusU8 stageValid(void)
{
   DeceptusU32 cells;
   if ((stage->animation_count > SNES_BG_CLIPS) || (stage->pattern_count > 16384))
   {
      return 0;
   }
   if ((stage->pool_first == 0) || (stage->pool_first > stage->pool_end) ||
       ((stage->pool_end != SNES_BG_SLOTS) && (stage->pool_end > SNES_BG_SHARED_SLOTS)))
   {
      return 0;
   }
   cells = (DeceptusU32)stage->columns * stage->rows;
   if ((cells == 0) || (cells > 65535) || (stage->background.bytes != cells * 4) || (stage->foreground.bytes != cells * 4) ||
       (stage->patterns.bytes != (DeceptusU32)stage->pattern_count * 32))
   {
      return 0;
   }
   return 1;
}

void snesBackgroundLoad(DeceptusU8 room)
{
   DeceptusU16 index, row_offset;
   DeceptusU32 cells;
   const SnesBackgroundAnimation* clip;
   work->status.error = 0;
   work->status.uploads = 0;
   snes_background_compactions = 0;
   snes_background_hash_probes = 0;
   snes_background_hash_rebuilds = 0;
   work->status.full = 1;
   if (room >= SNES_STAGE_COUNT)
   {
      work->status.error = 1;
      room = 0;
   }
   stage = &snes_stages[room];
   work->stage = stage;
   if (stageValid() == 0)
   {
      work->status.error = 1;
   }
   work->room_cells = (DeceptusU16)((DeceptusU32)stage->columns * stage->rows);
   row_offset = 0;
   for (index = 0; index < SNES_BG_ROW_TABLE; ++index)
   {
      work->row_offsets[index] = row_offset;
      row_offset += stage->columns;
   }
   work->loaded = 0;
   work->flags = 0;
   source_flags = 0;
   updateClipPlanes();
   for (index = 0; index < SNES_BG_CLIPS; ++index)
   {
      work->clip_frame[index] = 0;
      work->clip_elapsed[index] = 0;
      work->clip_cells[index] = 0;
      if (index < stage->animation_count)
      {
         clip = &stage->animations[index];
         cells = (DeceptusU32)clip->frames * clip->columns * clip->rows;
         if (cells == 0 || cells > 65535 || clip->cells.bytes != cells * 4)
         {
            work->status.error = 1;
         }
         work->clip_cells[index] = (DeceptusU16)cells;
      }
   }
}

void snesBackgroundSetFlags(DeceptusU16 flags)
{
   if (flags == source_flags)
   {
      return;
   }
   source_flags = flags;
   updateClipPlanes();
}

static void loadWindow(DeceptusI16 left, DeceptusI16 top)
{
   DeceptusI16 x, y;
   DeceptusU16 plane;
   resetCache();
   work->status.full = 1;
   for (plane = 0; plane < 2; ++plane)
   {
      for (y = top; y < top + SNES_BG_HEIGHT; ++y)
      {
         for (x = left; x < left + SNES_BG_WIDTH; ++x)
         {
            loadCell((DeceptusU8)plane, x, y, 0);
         }
      }
   }
   work->loaded = 1;
}

static void stageDma(const void* source, DeceptusU16 target, DeceptusU16 bytes, DeceptusU8 increment)
{
   dmaMemory memory;
   SnesVramDmaCommand* command;
   if (work->dma_count >= SNES_BG_DMA_COMMANDS)
   {
      work->dma_count = SNES_BG_EMPTY;
      return;
   }
   memory.mem.p = (void*)source;
   /* one pointer to the command: the compiler multiplies every indexed access through a library
    * routine. */
   command = &work->dma[work->dma_count++];
   command->source = memory.mem.c.addr;
   command->bank = memory.mem.c.bank;
   command->increment = increment;
   command->target = target;
   command->bytes = bytes;
}

#ifndef SNES_BACKGROUND_ASM
/* one transfer per upload, except that an upload whose slot and pattern both follow the previous
 * upload's, in the same pattern chunk and address range, extends the previous transfer. */
static void stageUploads(void)
{
   DeceptusU16 index, slot, pattern, previous_slot, previous_pattern;
   const DeceptusU8* bytes;
   previous_slot = SNES_BG_EMPTY;
   previous_pattern = SNES_BG_EMPTY;
   for (index = 0; index < work->upload_count; ++index)
   {
      slot = work->uploads[index];
      pattern = work->resident[slot];
      if (pattern != SNES_BG_EMPTY)
      {
         if ((slot - 1 == previous_slot) && (pattern - 1 == previous_pattern) && ((pattern & 1023) != 0) && (slot != 1024) &&
             (work->dma_count != SNES_BG_EMPTY))
         {
            work->dma[work->dma_count - 1].bytes += 32;
         }
         else
         {
            bytes = stage->patterns.chunks[pattern >> 10] + (pattern & 1023) * 32;
            stageDma(bytes, SNES_BG_SLOT_ADDRESS(slot), 32, 0x80);
         }
         previous_slot = slot;
         previous_pattern = pattern;
      }
   }
}
#endif

static DeceptusU16 columnAddress(DeceptusU16 column, DeceptusU16 row)
{
   return (column & 31) + row * 32 + ((column >= 32) ? 1024 : 0);
}

/* one map column through a buffer of 32 words, which the commit reads. the column's words lie one
 * map row (32 words) apart. */
static void stageColumn(DeceptusU16* buffer, DeceptusU16 plane, DeceptusU16 column)
{
   DeceptusU16 row, address;
   const DeceptusU16* source;
   address = columnAddress(column, 0);
   source = &work->maps[plane][address];
   for (row = 0; row < 32; ++row)
   {
      buffer[row] = *source;
      source += 32;
   }
   stageDma(buffer, (plane ? 0x0800 : 0) + address, 64, 0x81);
}

#define SNES_BG_MAP_ROWS 32
#define SNES_BG_MAP_ROW_WORDS 32
#define SNES_BG_MAP_HALF_WORDS (SNES_BG_MAP_ROWS * SNES_BG_MAP_ROW_WORDS)

/* map rows first to end - 1 of a plane. consecutive rows lie one after the other in the work area
 * and in video memory, within each half of the 64-column map, so a run takes one command per half:
 * a command costs the commit as much as 96 bytes (SNES_BG_DMA_COMMAND_COST). */
static void stageMapRows(DeceptusU16 plane, DeceptusU16 first, DeceptusU16 end)
{
   DeceptusU16 base, offset, bytes;
   base = plane ? 0x0800 : 0;
   offset = first * SNES_BG_MAP_ROW_WORDS;
   bytes = (end - first) * SNES_BG_MAP_ROW_WORDS * 2;
   stageDma(&work->maps[plane][offset], base + offset, bytes, 0x80);
   stageDma(&work->maps[plane][SNES_BG_MAP_HALF_WORDS + offset], base + SNES_BG_MAP_HALF_WORDS + offset, bytes, 0x80);
}

static void stageMaps(void)
{
   DeceptusU16 plane, row, column, mask, index, run;
   for (plane = 0; plane < 2; ++plane)
   {
      mask = work->dirty_rows[plane][0];
      run = 0;
      for (row = 0; row < SNES_BG_MAP_ROWS; ++row)
      {
         if (row == 16)
         {
            mask = work->dirty_rows[plane][1];
         }
         if ((mask & 1) != 0)
         {
            ++run;
         }
         else if (run != 0)
         {
            stageMapRows(plane, row - run, row);
            run = 0;
         }
         mask >>= 1;
      }
      if (run != 0)
      {
         stageMapRows(plane, SNES_BG_MAP_ROWS - run, SNES_BG_MAP_ROWS);
      }
      for (index = 0; index < work->dirty_columns[plane][0]; ++index)
      {
         column = work->dirty_columns[plane][index + 1];
         stageColumn(work->scratch.columns.changed[plane][index], plane, column);
      }
   }
}

/* the map row and column that left the window, blank by now. a commit spread over several vblanks
 * writes them first: a slot whose pattern changes for an entering cell served only cells that left,
 * so the frame still showing meanwhile never shows a pattern before its map. */
static void stageReleasedEdges(void)
{
   DeceptusU16 plane, row, base, index;
   for (plane = 0; plane < 2; ++plane)
   {
      base = plane ? 0x0800 : 0;
      for (index = 0; index < work->released_rows[0]; ++index)
      {
         row = work->released_rows[index + 1];
         stageDma(&work->maps[plane][row * 32], base + row * 32, 64, 0x80);
         stageDma(&work->maps[plane][1024 + row * 32], base + 1024 + row * 32, 64, 0x80);
      }
      for (index = 0; index < work->released_columns[0]; ++index)
      {
         stageColumn(work->scratch.columns.released[plane][index], plane, work->released_columns[index + 1]);
      }
   }
}

/* puts the released edges' commands in front of those already staged, for a commit spread over
 * several vblanks: the staged commands wait in a copy while the edges are staged first, which
 * leaves the same list as staging the edges first, without staging the uploads and maps again.
 * two block copies: moving the commands one by one cost the SA-1 most of a display frame on fast
 * camera moves. */
static SnesVramDmaCommand staged_copy[SNES_BG_DMA_COMMANDS];
static void moveReleasedEdgesFirst(void)
{
   DeceptusU16 staged, count;
   staged = work->dma_count;
   memcpy(staged_copy, work->dma, staged * sizeof(SnesVramDmaCommand));
   work->dma_count = 0;
   stageReleasedEdges();
   count = work->dma_count;
   if ((count == SNES_BG_EMPTY) || (count + staged > SNES_BG_DMA_COMMANDS))
   {
      work->dma_count = SNES_BG_EMPTY;
      return;
   }
   memcpy(&work->dma[count], staged_copy, staged * sizeof(SnesVramDmaCommand));
   work->dma_count = count + staged;
}

#ifndef SNES_BACKGROUND_ASM
/* the vblank cost of a staged command. */
static DeceptusU16 commandCost(const SnesVramDmaCommand* command)
{
   return SNES_BG_DMA_COMMAND_COST + command->bytes * 8;
}

/* ends batches of the commands up to end where a batch would exceed the budget; zero when that
 * takes a batch beyond limit ends. */
static DeceptusU8 batchGreedy(DeceptusU16 end, DeceptusU8 limit)
{
   /* 16 bits hold a batch: the budget plus one command stays below 65536. */
   DeceptusU16 cost, command, index;
   work->dma_batch_count = 0;
   cost = 0;
   for (index = 0; index < end; ++index)
   {
      command = commandCost(&work->dma[index]);
      if ((cost + command > SNES_BG_DMA_BUDGET) && (cost != 0))
      {
         if (work->dma_batch_count == limit)
         {
            return 0;
         }
         work->dma_batch_ends[work->dma_batch_count++] = index;
         cost = 0;
      }
      cost += command;
   }
   return 1;
}

/* ends the staged commands' vblank batches: the last one within dma_last_budget, so the sprites
 * commit in its vblank too, the ones before it where a batch would exceed the budget. a list that
 * takes more than SNES_BG_DMA_BATCHES that way is batched by the budget alone; zero when even
 * that needs more. */
static DeceptusU8 batchDma(void)
{
   DeceptusU16 start, cost, command;
   start = work->dma_count;
   cost = 0;
   while (start > 0)
   {
      command = commandCost(&work->dma[start - 1]);
      if ((start != work->dma_count) && (cost + command > work->dma_last_budget))
      {
         break;
      }
      cost += command;
      --start;
   }
   if (batchGreedy(start, SNES_BG_DMA_BATCHES - 2))
   {
      if (start != 0)
      {
         work->dma_batch_ends[work->dma_batch_count++] = start;
      }
      work->dma_batch_ends[work->dma_batch_count++] = work->dma_count;
      return 1;
   }
   if (!batchGreedy(work->dma_count, SNES_BG_DMA_BATCHES - 1))
   {
      return 0;
   }
   work->dma_batch_ends[work->dma_batch_count++] = work->dma_count;
   return 1;
}
#endif

static void prepareDma(void)
{
   DeceptusU16 index, slot, plane;
   work->dma_count = 0;
   work->dma_batch_count = 0;
   if (work->dma_bytes == 0)
   {
      return;
   }
   stageUploads();
   stageMaps();
   if (work->dma_count == SNES_BG_EMPTY)
   {
      work->status.full = 1;
   }
   else if (!work->status.full)
   {
      if (!batchDma())
      {
         work->status.full = 1;
      }
      else if ((work->dma_batch_count > 1) && work->cooling_taken)
      {
         moveReleasedEdgesFirst();
         if ((work->dma_count == SNES_BG_EMPTY) || (batchDma() == 0))
         {
            work->status.full = 1;
         }
      }
   }
   if (work->dma_count != SNES_BG_EMPTY)
   {
#ifdef SNES_BACKGROUND_ASM
      snesBackgroundClearUploads();
#else
      for (index = 0; index < work->upload_count; ++index)
      {
         slot = work->uploads[index];
         work->pending[slot] = 0;
      }
      work->upload_count = 0;
#endif
      for (plane = 0; plane < 2; ++plane)
      {
         work->dirty_rows[plane][0] = 0;
         work->dirty_rows[plane][1] = 0;
         work->dirty_columns[plane][0] = 0;
      }
   }
}

static DeceptusI16 stepToward(DeceptusI16 from, DeceptusI16 to)
{
   if (from < to)
   {
      return from + 1;
   }
   if (from > to)
   {
      return from - 1;
   }
   return from;
}

/* moves the window by at most one cell on each axis: releases the column and row that leave it,
 * loads those that enter, and notes the released ones for a commit spread over several vblanks. */
#ifndef SNES_BACKGROUND_ASM
/* count cells from (x, y), down a column when down is nonzero, otherwise along a row; none is
 * marked dirty. */
static void loadCells(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU16 count, DeceptusU8 down)
{
   for (; count; --count)
   {
      loadCell(plane, x, y, 0);
      if (down)
      {
         ++y;
      }
      else
      {
         ++x;
      }
   }
}

static void releaseCells(DeceptusU8 plane, DeceptusI16 x, DeceptusI16 y, DeceptusU16 count, DeceptusU8 down)
{
   for (; count; --count)
   {
      releaseCell(plane, x, y);
      if (down)
      {
         ++y;
      }
      else
      {
         ++x;
      }
   }
}
#endif

/* adds a map row to the plane's changed rows. */
static void markRowDirty(DeceptusU8 plane, DeceptusI16 y)
{
   DeceptusU16 row, bit;
   row = (y & 31) >> 4;
   bit = 1U << (y & 15);
   if (!(work->dirty_rows[plane][row] & bit))
   {
      work->dirty_rows[plane][row] |= bit;
      work->dma_bytes += 128;
   }
}

/* the column and the row the camera step leaves are released, the ones it enters loaded, each in
 * one call per plane; the entered edges are marked dirty once. */
static void scrollStep(DeceptusI16 left, DeceptusI16 top)
{
   DeceptusI16 x, y, added_column;
   DeceptusU16 plane;
   if ((left != work->left) && (stage->pool_first != stage->pool_end))
   {
      x = (left > work->left) ? work->left : work->left + SNES_BG_WIDTH - 1;
      work->released_columns[++work->released_columns[0]] = (DeceptusU8)(x & 63);
   }
   if ((top != work->top) && (stage->pool_first != stage->pool_end))
   {
      y = (top > work->top) ? work->top : work->top + SNES_BG_HEIGHT - 1;
      work->released_rows[++work->released_rows[0]] = (DeceptusU8)(y & 31);
   }
   for (plane = 0; plane < 2; ++plane)
   {
      if ((left != work->left) && (stage->pool_first != stage->pool_end))
      {
         x = (left > work->left) ? work->left : work->left + SNES_BG_WIDTH - 1;
         releaseCells((DeceptusU8)plane, x, work->top, SNES_BG_HEIGHT, 1);
      }
      if ((top != work->top) && (stage->pool_first != stage->pool_end))
      {
         y = (top > work->top) ? work->top : work->top + SNES_BG_HEIGHT - 1;
         releaseCells((DeceptusU8)plane, work->left, y, SNES_BG_WIDTH, 0);
      }
      added_column = -1;
      if (left != work->left)
      {
         added_column = (left > work->left) ? left + SNES_BG_WIDTH - 1 : left;
         markColumnDirty((DeceptusU8)plane, (DeceptusU8)(added_column & 63));
         loadCells((DeceptusU8)plane, added_column, top, SNES_BG_HEIGHT, 1);
      }
      if (top != work->top)
      {
         y = (top > work->top) ? top + SNES_BG_HEIGHT - 1 : top;
         markRowDirty((DeceptusU8)plane, y);
         /* the entered column, at either end of the row, is loaded already. */
         if (added_column == left)
         {
            loadCells((DeceptusU8)plane, left + 1, y, SNES_BG_WIDTH - 1, 0);
         }
         else if (added_column == left + SNES_BG_WIDTH - 1)
         {
            loadCells((DeceptusU8)plane, left, y, SNES_BG_WIDTH - 1, 0);
         }
         else
         {
            loadCells((DeceptusU8)plane, left, y, SNES_BG_WIDTH, 0);
         }
      }
   }
   work->left = left;
   work->top = top;
}

void snesBackgroundReserve(DeceptusU16 lines)
{
   work->dma_last_budget = SNES_BG_LINE_CYCLES;
   if (lines < SNES_BG_LAST_VBLANK_LINES - 1)
   {
      work->dma_last_budget = (SNES_BG_LAST_VBLANK_LINES - lines) * SNES_BG_LINE_CYCLES;
   }
}

void snesBackgroundPrepare(DeceptusI16 camera_x, DeceptusI16 camera_y)
{
   DeceptusI16 left, top, x, y, refresh_left, refresh_top, refresh_right, refresh_bottom;
   DeceptusU16 index, duration;
   DeceptusU8 dirty_clips, active, full_refresh;
   DeceptusU16 offset, within, address, word, slot, expected;
   DeceptusU8* changed;
   DeceptusU8 direct;
#ifdef SNES_BACKGROUND_ASM
   DeceptusU32 last;
   SnesCellRect refresh, cover;
#endif
   const DeceptusU16* words;
   const SnesBackgroundAnimation* clip;
   if (work->status.error)
   {
      return;
   }
   work->scroll_x = camera_x;
   work->scroll_y = camera_y;
   work->dma_bytes = 0;
   releaseCooling();
   snes_background_hash_probes = 0;
   if (work->loaded)
   {
      if (work->hash_tombstones > 128)
      {
         rebuildHash();
      }
   }
   left = camera_x / 8;
   top = camera_y / 8;
   dirty_clips = 0;
   for (index = 0; index < stage->animation_count; ++index)
   {
      clip = &stage->animations[index];
      active = clipEnabled(clip, source_flags);
      if (active != clipEnabled(clip, work->flags))
      {
         dirty_clips |= (DeceptusU8)(1U << index);
         work->clip_frame[index] = 0;
         work->clip_elapsed[index] = 0;
      }
      else if (active && clip->frames > 1)
      {
         duration = clip->durations ? clip->durations[work->clip_frame[index]] : clip->frame_ticks;
         if (!duration)
         {
            work->status.error = 1;
            return;
         }
         if (++work->clip_elapsed[index] >= duration)
         {
            work->clip_elapsed[index] = 0;
            if (++work->clip_frame[index] >= clip->frames)
            {
               work->clip_frame[index] = 0;
            }
            dirty_clips |= (DeceptusU8)(1U << index);
         }
      }
   }
   work->released_rows[0] = 0;
   work->released_columns[0] = 0;
   full_refresh = work->loaded == 0;
   if ((left < work->left - SNES_BG_SCROLL_CELLS) || (left > work->left + SNES_BG_SCROLL_CELLS) ||
       (top < work->top - SNES_BG_SCROLL_CELLS) || (top > work->top + SNES_BG_SCROLL_CELLS))
   {
      full_refresh = 1;
   }
   if (full_refresh)
   {
      loadWindow(left, top);
   }
   else
   {
      /* one cell at a time: each step streams one column, one row or both. */
      while ((work->left != left) || (work->top != top))
      {
         scrollStep(stepToward(work->left, left), stepToward(work->top, top));
      }
      for (index = 0; index < stage->animation_count; ++index)
      {
         if (!(dirty_clips & (1U << index)))
         {
            continue;
         }
         clip = &stage->animations[index];
         refresh_left = left;
         if (refresh_left < (DeceptusI16)clip->left)
         {
            refresh_left = (DeceptusI16)clip->left;
         }
         refresh_top = top;
         if (refresh_top < (DeceptusI16)clip->top)
         {
            refresh_top = (DeceptusI16)clip->top;
         }
         refresh_right = left + SNES_BG_WIDTH;
         if (refresh_right > (DeceptusI16)(clip->left + clip->columns))
         {
            refresh_right = (DeceptusI16)(clip->left + clip->columns);
         }
         refresh_bottom = top + SNES_BG_HEIGHT;
         if (refresh_bottom > (DeceptusI16)(clip->top + clip->rows))
         {
            refresh_bottom = (DeceptusI16)(clip->top + clip->rows);
         }
         /* most clip cells show the same pattern in consecutive frames; those
          * keep their reference, slot and map word. the changed cells retain
          * row order and release every old reference before reloading. */
#ifdef SNES_BACKGROUND_ASM
         if (refresh_left < refresh_right && refresh_top < refresh_bottom && clipDirectCover(index, &cover))
         {
            /* the last cell of the refresh rectangle bounds every offset the passes read. */
            last = ((DeceptusU32)work->clip_frame[index] * clip->rows + (DeceptusU16)(refresh_bottom - 1 - clip->top)) * clip->columns +
                   (DeceptusU16)(refresh_right - 1 - clip->left);
            if (last < work->clip_cells[index])
            {
               refresh.left = refresh_left;
               refresh.top = refresh_top;
               refresh.right = refresh_right;
               refresh.bottom = refresh_bottom;
               refreshClipAround(index, &refresh, &cover);
               continue;
            }
         }
#endif
         changed = work->scratch.refresh_changed;
         direct = clipDirect(index);
         for (y = refresh_top; y < refresh_bottom; ++y)
         {
            /* consecutive cells of a clip frame row are consecutive source words. */
            offset = (work->clip_frame[index] * clip->rows + (y - clip->top)) * clip->columns + (refresh_left - clip->left);
            for (x = refresh_left; x < refresh_right; ++x)
            {
               if (direct && offset < work->clip_cells[index])
               {
                  words = (const DeceptusU16*)clip->cells.chunks[offset >> 13];
                  within = (offset & 8191) * 2;
                  address = mapAddress(x, y);
                  word = work->maps[clip->plane][address];
                  slot = tileSlot(clip->plane, word);
                  expected = (words[within + 1] & 0xdc00) | (clip->plane ? 0x2000 : 0);
                  *changed = 0;
                  if (work->resident[slot] != words[within])
                  {
                     *changed = 1;
                  }
                  if ((word & 0xfc00) != expected)
                  {
                     *changed = 1;
                  }
               }
               else
               {
                  *changed = cellChanged(clip->plane, x, y);
               }
               if (*changed)
               {
                  releaseCell(clip->plane, x, y);
               }
               ++offset;
               ++changed;
            }
         }
         changed = work->scratch.refresh_changed;
         for (y = refresh_top; y < refresh_bottom; ++y)
         {
            for (x = refresh_left; x < refresh_right; ++x)
            {
               if (*changed)
               {
                  loadCell(clip->plane, x, y, 2);
               }
               ++changed;
            }
         }
      }
   }
   if (work->status.error == 2)
   {
      if (work->status.full == 0)
      {
         /* plane address domains can fragment although the visible set fits.
          * rebuild once before publishing; a genuine budget failure stays an error. */
         work->status.error = 0;
         ++snes_background_compactions;
         loadWindow(left, top);
      }
   }
   work->left = left;
   work->top = top;
   work->flags = source_flags;
   work->status.uploads = work->upload_count;
   snes_background_dma_bytes = work->dma_bytes;
   prepareDma();
}

#ifdef SNES_SA1
/* gives a staged command that sends map words from the work area, at offset there, the packet's
 * own copy of them; zero when the packet has no room left. */
static DeceptusU8 copyMapWords(SnesBackgroundPacket* packet, SnesVramDmaCommand* command, DeceptusU16 offset, DeceptusU16* used)
{
   dmaMemory copy;
   DeceptusU16 words;
   words = command->bytes / 2;
   if (*used + words > SNES_BG_PACKET_WORDS)
   {
      return 0;
   }
   memcpy(&packet->map_words[*used], snes_background_storage + offset, command->bytes);
   copy.mem.p = (void*)&packet->map_words[*used];
   command->source = copy.mem.c.addr;
   command->bank = copy.mem.c.bank;
   *used += words;
   return 1;
}

/* the packet's own copy of the staged commands and of the map words they send from the work area,
 * which the SA-1 changes while the S-CPU commits this packet. */
static void copyCommands(SnesBackgroundPacket* packet)
{
   dmaMemory storage;
   DeceptusU16 index, used, offset;
   storage.mem.p = (void*)snes_background_storage;
   memcpy(packet->dma, work->dma, packet->dma_count * sizeof(SnesVramDmaCommand));
   packet->commands = packet->dma;
   /* the work area lies within one bank, so a command reads it when it names that bank and an
    * address in its range. */
   used = 0;
   for (index = 0; (index < packet->dma_count) && (packet->serial == 0); ++index)
   {
      offset = (DeceptusU16)(packet->dma[index].source - storage.mem.c.addr);
      if ((packet->dma[index].bank != storage.mem.c.bank) || (offset >= sizeof(SnesBackgroundWork)))
      {
         continue;
      }
      if (copyMapWords(packet, &packet->dma[index], offset, &used) == 0)
      {
         packet->serial = 1;
      }
   }
}
#endif

void snesBackgroundStage(DeceptusU8 packet_index)
{
   SnesBackgroundPacket* packet;
   packet = &snes_background_packets[packet_index];
   packet->scroll_x = work->scroll_x;
   packet->scroll_y = work->scroll_y;
   packet->full = work->status.full;
   work->status.full = 0;
   /* values through the packet pointer are set by if and else: 816-tcc stores the value of a ?:,
    * && or || expression through an address it spills on one branch only. */
   packet->dma_count = work->dma_count;
   if (work->status.error)
   {
      packet->dma_count = 0;
   }
   /* an overflowed list leaves the commit to read the work area itself, and a full refresh sends
    * every map row from it. */
   packet->serial = packet->full;
   if (packet->dma_count == SNES_BG_EMPTY)
   {
      packet->serial = 1;
      return;
   }
   packet->dma_batch_count = work->dma_batch_count;
   memcpy(packet->dma_batch_ends, work->dma_batch_ends, sizeof(packet->dma_batch_ends));
#ifdef SNES_SA1
   copyCommands(packet);
#else
   /* one cpu prepares and commits in turn, so the commit reads the list in the work area. */
   packet->commands = work->dma;
   packet->serial = 1;
#endif
}
