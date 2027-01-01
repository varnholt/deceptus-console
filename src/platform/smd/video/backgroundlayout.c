/* the tile cache as the assembler in scroll_cells.S addresses it. tools/build_smd.py compiles this file
 * to assembler text and keeps its "#define" lines as backgroundlayout.h, so the offsets always come
 * from background_work.h as the compiler lays it out. */
#include <stddef.h>
#include "background_work.h"

#define LAYOUT(name, value) __asm__ volatile("\n#define " #name " %c0" : : "n"(value))

/* the scroll loops hand the assembler the resident patterns, and it finds the other fields from there. */
typedef char ResidentFirst[(offsetof(SmdBackgroundWork, resident) == 0) ? 1 : -1];

void backgroundLayout(void)
{
   LAYOUT(CACHE_SLOTS, SMD_WORLD_SLOTS);
   LAYOUT(CACHE_HASH_BYTES_MASK, (WORLD_HASH - 1) * 2);
   LAYOUT(CACHE_MAX_UPLOADS, MAX_UPLOADS);
   LAYOUT(CACHE_REFERENCES, offsetof(SmdBackgroundWork, references));
   LAYOUT(CACHE_FREE_SLOTS, offsetof(SmdBackgroundWork, free_slots));
   LAYOUT(CACHE_HASH, offsetof(SmdBackgroundWork, hash_slots));
   LAYOUT(CACHE_UPLOADS, offsetof(SmdBackgroundWork, uploads));
   LAYOUT(CACHE_FREE_HEAD, offsetof(SmdBackgroundWork, free_head));
   LAYOUT(CACHE_FREE_COUNT, offsetof(SmdBackgroundWork, free_count));
   LAYOUT(CACHE_UPLOAD_COUNT, offsetof(SmdBackgroundWork, upload_count));
   LAYOUT(CACHE_PENDING, offsetof(SmdBackgroundWork, pending));
   LAYOUT(CACHE_RELOAD, offsetof(SmdBackgroundWork, reload));
}
