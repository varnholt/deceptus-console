#include "rooms.h"
#include <stdio.h>
#include "deceptus/roomcontent.h"
#include "dos_content.h"
#include "dos_limits.h"

static DeceptusU8 simulation[DOS_ROOM_BYTES];
static DeceptusMechanismDef mechanisms[DOS_ROOM_MECHANISMS];
static DeceptusMechanismTiming timings[DOS_ROOM_MECHANISMS];
static DeceptusU16 targets[DOS_ROOM_TARGETS];
static DeceptusEnemyDef enemies[DOS_ROOM_ENEMIES];
static DeceptusPathPoint paths[DOS_ROOM_PATHS];
static DeceptusRoomContent content =
   {{0}, {0}, mechanisms, timings, targets, enemies, paths, DOS_ROOM_MECHANISMS, DOS_ROOM_TARGETS, DOS_ROOM_ENEMIES, DOS_ROOM_PATHS};
/* one buffer for every room's graphics, the size of the largest: DJGPP's allocator rounds a block up
   to a power of two and does not merge freed blocks, so loading rooms of changing size would use up a
   4 MB machine. */
static DeceptusU8 graphics_file[DOS_ROOM_GRAPHICS_BYTES];
static RoomGraphics graphics;
static DeceptusU16 load_count;

static DeceptusU32 readSimulation(DeceptusU8 room)
{
   char path[32];
   FILE* file;
   size_t size;
   sprintf(path, "ROOMS\\ROOM%02u.DRM", (unsigned)room);
   file = fopen(path, "rb");
   if (!file)
   {
      return 0;
   }
   size = fread(simulation, 1, sizeof(simulation), file);
   fclose(file);
   return (DeceptusU32)size;
}

/* GFX\ROOMnn.GFX in place of the previous room's file. */
static DeceptusU8 readGraphics(DeceptusU8 room)
{
   char path[32];
   FILE* file;
   size_t size;
   roomGraphicsRelease(&graphics);
   sprintf(path, "GFX\\ROOM%02u.GFX", (unsigned)room);
   file = fopen(path, "rb");
   if (!file)
   {
      return 0;
   }
   size = fread(graphics_file, 1, sizeof(graphics_file), file);
   fclose(file);
   return roomGraphicsOpen(&graphics, graphics_file, (DeceptusU32)size);
}

const DeceptusRoom* roomsLoad(void* context, DeceptusU8 room)
{
   DeceptusU32 size;
   (void)context;
   if (room >= DOS_ROOMS)
   {
      return 0;
   }
   size = readSimulation(room);
   if (!size || !deceptusRoomContentLoad(&content, simulation, size) || !readGraphics(room))
   {
      return 0;
   }
   ++load_count;
   return &content.room;
}

const RoomGraphics* roomsGraphics(void)
{
   return &graphics;
}

DeceptusU16 roomsLoadCount(void)
{
   return load_count;
}

void roomsRelease(void)
{
   roomGraphicsRelease(&graphics);
}
