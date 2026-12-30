#include "rooms.h"
#include "deceptus/roomcontent.h"
#include "dos_content.h"

/* the image: "RI01", the room count, then per room the offset and size of its simulation file and
   of its graphics file, all little-endian 32-bit numbers. */
#define IMAGE_HEADER_BYTES 8
#define IMAGE_ENTRY_BYTES 16

static const DeceptusU8* image_data;
static DeceptusU32 image_size;
static DeceptusMechanismDef mechanisms[DOS_ROOM_MECHANISMS];
static DeceptusMechanismTiming timings[DOS_ROOM_MECHANISMS];
static DeceptusU16 targets[DOS_ROOM_TARGETS];
static DeceptusEnemyDef enemies[DOS_ROOM_ENEMIES];
static DeceptusPathPoint paths[DOS_ROOM_PATHS];
static DeceptusRoomContent content =
   {{0}, {0}, mechanisms, timings, targets, enemies, paths, DOS_ROOM_MECHANISMS, DOS_ROOM_TARGETS, DOS_ROOM_ENEMIES, DOS_ROOM_PATHS};
static RoomGraphics graphics;
static DeceptusU16 load_count;

static DeceptusU32 readLong(const DeceptusU8* bytes)
{
   return bytes[0] | ((DeceptusU32)bytes[1] << 8) | ((DeceptusU32)bytes[2] << 16) | ((DeceptusU32)bytes[3] << 24);
}

static DeceptusU8 inside(DeceptusU32 offset, DeceptusU32 bytes)
{
   return offset <= image_size && bytes <= image_size - offset;
}

DeceptusU8 roomsOpen(const DeceptusU8* image, DeceptusU32 size)
{
   DeceptusU8 room;
   const DeceptusU8* entry;
   image_data = image;
   image_size = size;
   if (!image || size < IMAGE_HEADER_BYTES + DOS_ROOMS * IMAGE_ENTRY_BYTES || image[0] != 'R' || image[1] != 'I' || image[2] != '0' ||
       image[3] != '1' || readLong(image + 4) != DOS_ROOMS)
   {
      image_data = 0;
      return 0;
   }
   for (room = 0; room < DOS_ROOMS; ++room)
   {
      entry = image + IMAGE_HEADER_BYTES + room * IMAGE_ENTRY_BYTES;
      if (!inside(readLong(entry), readLong(entry + 4)) || !inside(readLong(entry + 8), readLong(entry + 12)))
      {
         image_data = 0;
         return 0;
      }
   }
   return 1;
}

const DeceptusRoom* roomsLoad(void* context, DeceptusU8 room)
{
   const DeceptusU8* entry;
   (void)context;
   if (!image_data || room >= DOS_ROOMS)
   {
      return 0;
   }
   entry = image_data + IMAGE_HEADER_BYTES + room * IMAGE_ENTRY_BYTES;
   if (!deceptusRoomContentLoad(&content, image_data + readLong(entry), readLong(entry + 4)) ||
       !roomGraphicsOpen(&graphics, image_data + readLong(entry + 8), readLong(entry + 12)))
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
