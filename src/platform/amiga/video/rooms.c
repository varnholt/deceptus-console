#include "rooms.h"
#include "../system/keyboard.h"
#include "../system/system.h"
#include "amiga_native_assets.h"
#include "amiga_opening_assets.h"
#include "deceptus/roomcontent.h"
#include "opening_video.h"

/* for the debugger: the banks actually allocated (see system.c). */
extern volatile DeceptusU32 amiga_memory_debug[4];

/* the resource banks come from free memory at startup: at least the converter's budget, more when the
   machine has it. a static Chip RAM array this large forces one huge contiguous load hunk. */
#define RESERVE_CHIP_BYTES (16UL * 1024)
#define RESERVE_OTHER_BYTES (24UL * 1024)
static DeceptusU8* resource_normal;
static DeceptusU16* resource_chip;
static DeceptusU32 resource_normal_bytes, resource_chip_bytes;
static DeceptusU8 simulation[AMIGA_ROOM_BYTES];
static DeceptusMechanismDef mechanisms[AMIGA_ROOM_MECHANISMS];
static DeceptusMechanismTiming timings[AMIGA_ROOM_MECHANISMS];
static DeceptusU16 targets[AMIGA_ROOM_TARGETS];
static DeceptusEnemyDef enemies[AMIGA_ROOM_ENEMIES];
static DeceptusPathPoint paths[AMIGA_ROOM_PATHS];
static DeceptusRoomContent content =
   {{0}, {0}, mechanisms, timings, targets, enemies, paths, AMIGA_ROOM_MECHANISMS, AMIGA_ROOM_TARGETS, AMIGA_ROOM_ENEMIES, AMIGA_ROOM_PATHS
};
static AmigaGraphics graphics;
static DeceptusU16 room_loads;
static DeceptusU8 sword_graphics;
static DeceptusU32 tile_cache_offset;
static DeceptusU32 chip_cache_offset;
static AmigaTileArchive native_tiles;
static const DeceptusU8* tile_animations;
static DeceptusU32 tile_animation_bytes;
static const DeceptusU8* message_boxes;
static DeceptusU32 message_box_bytes;

static DeceptusU32 bankSize(DeceptusU8 chip, DeceptusU32 minimum, DeceptusU32 reserve)
{
   DeceptusU32 largest;
   largest = amigaSystemLargest(chip) & ~3UL;
   return largest >= minimum + reserve ? largest - reserve : minimum;
}

DeceptusU8 amigaRoomsAllocate(void)
{
   resource_normal_bytes = bankSize(0, AMIGA_RESOURCE_NORMAL_BYTES, RESERVE_OTHER_BYTES);
   resource_normal = (DeceptusU8*)amigaSystemAllocate(resource_normal_bytes, 0);
   if (!resource_normal)
   {
      amigaSystemReportMemory("Deceptus room data", resource_normal_bytes, 0);
      return 0;
   }
   resource_chip_bytes = bankSize(1, AMIGA_RESOURCE_CHIP_BYTES, RESERVE_CHIP_BYTES);
   resource_chip = (DeceptusU16*)amigaSystemAllocate(resource_chip_bytes, 1);
   if (!resource_chip)
   {
      amigaSystemReportMemory("Deceptus room graphics", resource_chip_bytes, 1);
      amigaSystemReportMemory("Deceptus room data (allocated)", resource_normal_bytes, 0);
      amigaRoomsRelease();
      return 0;
   }
   amiga_memory_debug[2] = resource_normal_bytes;
   amiga_memory_debug[3] = resource_chip_bytes;
   return 1;
}

void amigaRoomsRelease(void)
{
   amigaSystemFree(resource_chip, resource_chip ? resource_chip_bytes : 0);
   amigaSystemFree(resource_normal, resource_normal ? resource_normal_bytes : 0);
   resource_chip = 0;
   resource_normal = 0;
}

DeceptusU32 amigaRoomBankBytes(DeceptusU8 chip)
{
   return chip ? resource_chip_bytes : resource_normal_bytes;
}

const AmigaTileArchive* amigaRoomTiles(void)
{
   return &native_tiles;
}

const DeceptusU8* amigaRoomMessageBoxes(DeceptusU32* size)
{
   *size = message_box_bytes;
   return message_boxes;
}

const DeceptusU8* amigaRoomTileAnimations(DeceptusU32* size)
{
   *size = tile_animation_bytes;
   return tile_animations;
}

const AmigaGraphics* amigaRoomGraphics(void)
{
   return &graphics;
}

DeceptusU16 amigaRoomLoads(void)
{
   return room_loads;
}

DeceptusU8* amigaRoomScratch(DeceptusU32* size)
{
   *size = resource_normal_bytes - tile_cache_offset;
   return resource_normal + tile_cache_offset;
}

DeceptusU8* amigaRoomChipScratch(DeceptusU32* size)
{
   *size = resource_chip_bytes - chip_cache_offset;
   return (DeceptusU8*)resource_chip + chip_cache_offset;
}

static void roomPath(char* destination, const char* prefix, DeceptusU8 room, const char* suffix, DeceptusU8 two_digits)
{
   while (*prefix)
   {
      *destination++ = *prefix++;
   }
   if (room >= 10 || two_digits)
   {
      *destination++ = (char)('0' + room / 10);
   }
   *destination++ = (char)('0' + room % 10);
   while (*suffix)
   {
      *destination++ = *suffix++;
   }
   *destination = 0;
}

DeceptusU8 amigaRoomSwordGraphics(void)
{
   return sword_graphics;
}

static DeceptusU16 nativeWord(const DeceptusU8* bytes)
{
   return ((DeceptusU16)bytes[0] << 8) | bytes[1];
}

static DeceptusU32 nativeLong(const DeceptusU8* bytes)
{
   return ((DeceptusU32)nativeWord(bytes) << 16) | nativeWord(bytes + 2);
}

static DeceptusU8 loadTileGraphics(DeceptusU8 room, DeceptusU8 sword)
{
   const DeceptusU32* sizes;
   AmigaGraphicsFrames frames;
   DeceptusU8 *chip, *normal, *tail;
   DeceptusU32 metadata, atlas, animations, sprite_bytes, hardware_bytes, available, split, index, table, end, atlas_at, animation_at,
      sprites_at, tail_at;
   char path[64];
   sizes = amiga_streamed_sizes[room][sword != 0];
   atlas = sizes[0];
   metadata = sizes[1];
   sprite_bytes = sizes[2];
   animations = sizes[3];
   hardware_bytes = sizes[4];
   chip = (DeceptusU8*)resource_chip;
   normal = resource_normal;
   /* the cpu reads dictionaries, animations and compressed sprites, so they fill the non-chip bank
      first; only a sprite tail spills into Chip RAM, after the hardware sprite frames, which sprite
      DMA and the blitter read in place. */
   tail_at = (hardware_bytes + 3) & ~3UL;
   atlas_at = (metadata + 3) & ~3UL;
   animation_at = (atlas_at + atlas + 3) & ~3UL;
   sprites_at = (animation_at + animations + 3) & ~3UL;
   if (!atlas || !metadata || sprites_at > resource_normal_bytes)
   {
      return 0;
   }
   roomPath(path, "Build:assets/area", room, sword ? "/graphics-sword.ans" : "/graphics.ans", 0);
   if (amigaSystemReadFile(path, normal, metadata) != metadata)
   {
      return 0;
   }
   available = resource_normal_bytes - sprites_at;
   split = sprite_bytes;
   table = nativeLong(normal + 40);
   if (table > metadata || (DeceptusU32)nativeWord(normal + 10) * 28 > metadata - table)
   {
      return 0;
   }
   if (sprite_bytes > available)
   {
      /* split only at an independent compressed block boundary. hardware frames (their mark at byte
         23 of the record, graphics.c) lie in their own payload: their ends are no boundaries of this one. */
      split = 0;
      for (index = 0; index < nativeWord(normal + 10); ++index)
      {
         if (normal[table + index * 28 + 23])
         {
            continue;
         }
         end = nativeLong(normal + table + index * 28 + 14) + nativeLong(normal + table + index * 28 + 18);
         if (end <= available && end > split)
         {
            split = end;
         }
      }
   }
   if ((tail_at > resource_chip_bytes) || (sprite_bytes - split > resource_chip_bytes - tail_at))
   {
      return 0;
   }
   roomPath(path, "Build:assets/area", room, sword ? "/graphics-sword.atg" : "/graphics.atg", 0);
   if (amigaSystemReadFile(path, normal + atlas_at, atlas) != atlas || !amigaTileArchiveInit(&native_tiles, normal + atlas_at, atlas))
   {
      return 0;
   }
   roomPath(path, "Build:assets/area", room, sword ? "/graphics-sword.ant" : "/graphics.ant", 0);
   if (amigaSystemReadFile(path, normal + animation_at, animations) != animations)
   {
      return 0;
   }
   tile_animations = normal + animation_at;
   tile_animation_bytes = animations;
   roomPath(path, "Build:assets/area", room, sword ? "/graphics-sword.ahs" : "/graphics.ahs", 0);
   if (hardware_bytes && (amigaSystemReadFile(path, chip, hardware_bytes) != hardware_bytes))
   {
      return 0;
   }
   tail = chip + tail_at;
   roomPath(path, "Build:assets/area", room, sword ? "/graphics-sword.asb" : "/graphics.asb", 0);
   frames.sprites = normal + sprites_at;
   frames.sprite_size = sprite_bytes;
   frames.first_size = split;
   frames.tail = tail;
   frames.hardware = (const DeceptusU16*)chip;
   frames.hardware_size = hardware_bytes;
   if ((amigaSystemReadFilePair(path, normal + sprites_at, split, tail, resource_chip_bytes - tail_at) != sprite_bytes) ||
       !amigaGraphicsInit(&graphics, normal, metadata, &frames))
   {
      return 0;
   }
   tile_cache_offset = (sprites_at + split + 3) & ~3UL;
   chip_cache_offset = tail_at + ((sprite_bytes - split + 3) & ~3UL);
   /* the room's message boxes come with the room, while the screen is blank anyway; without them
      (no file, no room) dialogues show the plain box. */
   message_boxes = 0;
   message_box_bytes = amigaOpeningVideoMessageBoxBytes(room);
   if (message_box_bytes)
   {
      /* cpu-read like the dictionaries: non-chip scratch first, Chip scratch when a room fills it. */
      roomPath(path, "Build:assets/area", room, "/messagebox.amb", 0);
      if (tile_cache_offset + message_box_bytes <= resource_normal_bytes)
      {
         if (amigaSystemReadFile(path, normal + tile_cache_offset, message_box_bytes) == message_box_bytes)
         {
            message_boxes = normal + tile_cache_offset;
            tile_cache_offset = (tile_cache_offset + message_box_bytes + 3) & ~3UL;
         }
      }
      else if (chip_cache_offset + message_box_bytes <= resource_chip_bytes &&
               amigaSystemReadFile(path, chip + chip_cache_offset, message_box_bytes) == message_box_bytes)
      {
         message_boxes = chip + chip_cache_offset;
         chip_cache_offset = (chip_cache_offset + message_box_bytes + 3) & ~3UL;
      }
   }
   if (!message_boxes)
   {
      message_box_bytes = 0;
   }
   sword_graphics = sword;
   amigaOpeningVideoReset();
   return 1;
}

DeceptusU8 amigaRoomLoadGraphics(DeceptusU8 room, DeceptusU8 sword)
{
   if (room >= AMIGA_OPENING_ROOMS)
   {
      return 0;
   }
   amigaOpeningVideoSuspend();
   amigaKeyboardReset();
   return loadTileGraphics(room, sword);
}

const DeceptusRoom* amigaRoomLoad(void* context, DeceptusU8 room)
{
   const DeceptusAdventure* game;
   char path[64];
   DeceptusU32 size;
   game = (const DeceptusAdventure*)context;
   if (room >= AMIGA_OPENING_ROOMS)
   {
      return 0;
   }
   amigaOpeningVideoSuspend();
   roomPath(path, "Build:assets/rooms/room", room, ".drm", 1);
   size = amigaSystemReadFile(path, simulation, sizeof(simulation));
   if (!deceptusRoomContentLoad(&content, simulation, size) || !amigaRoomLoadGraphics(room, game && game->has_sword))
   {
      return 0;
   }
   ++room_loads;
   return &content.room;
}
