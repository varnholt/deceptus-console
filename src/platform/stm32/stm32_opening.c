#include "stm32_opening.h"
#include "deceptus/animation.h"
#include "deceptus/appearance.h"
#include "deceptus/enemies.h"
#include "deceptus/game.h"
#include "deceptus/grabrope.h"
#include "deceptus/itemheadtorch.h"
#include "deceptus/mechanismparts.h"
#include "deceptus/playeranimation.h"
#include "deceptus/playersword.h"
#include "deceptus/thunderstorm.h"
#include "deceptus/tickrate.h"
#include "gba_assets.h"
#include "gba_headtorch_resources.h"
#include "gba_rope_resources.h"
#include "gba_sword_resources.h"
#include "opening_assets.h"

#define STM32_VIEW_WIDTH 240
#define STM32_VIEW_HEIGHT 160
#define STM32_SPRITE_CAPACITY 256
#define STM32_SPRITE_ACTOR 1
#define STM32_SPRITE_ROPE 2
#define STM32_SPRITE_MECHANISM 0
#define STM32_MAX_ANIMATION_CLIPS 4
#define STM32_MAX_PATTERNS 8192
#define STM32_MAX_PATTERN_BYTES (STM32_MAX_PATTERNS * 32)
#define STM32_MAX_CELL_BYTES 65536
#define STM32_MAX_ANIMATION_CELL_BYTES 65536
#define STM32_MAX_ANIMATION_DURATION_BYTES 512
#define STM32_ROOM_SCRATCH_BYTES (512UL + STM32_MAX_PATTERN_BYTES + STM32_MAX_CELL_BYTES * 3UL + STM32_MAX_ANIMATION_DURATION_BYTES)
#define STM32_MAX_ROOM_PIXELS 1100000UL
#define STM32_LINE_CAPACITY 1024
#define STM32_FONT_WHITE 0xFFFF
#define STM32_TICK_ACCUMULATOR 1000
#define STM32_MAX_CATCH_UP 4
#define STM32_NO_RESOURCE 65535

typedef struct Stm32OpeningSprite
{
   DeceptusU16 resource;
   DeceptusI16 x, y;
   DeceptusU16 angle;
   DeceptusU8 kind;
   DeceptusU8 flip_x;
   DeceptusU8 priority;
} Stm32OpeningSprite;

typedef struct Stm32OpeningState
{
   const DeceptusStm32Board* board;
   const DeceptusU8* blob;
   DeceptusU8* scratch;
   DeceptusU8* shared;
   DeceptusU8* room;
   DeceptusU8* room_palette;
   DeceptusU8* room_patterns;
   DeceptusU8* room_cells;
   DeceptusU8* room_foreground_cells;
   DeceptusU8* room_animation_cells;
   DeceptusU8* room_animation_durations;
   DeceptusU8* room_background;
   DeceptusU8* room_foreground;
   const Stm32OpeningArea* area;
   const GbaMechanismResource* mechanism_table;
   const DeceptusU16* actors_palette;
   const DeceptusU8* actors_frames;
   const DeceptusU8* mechanism_palettes;
   const DeceptusU8* mechanism_frames;
   const DeceptusU8* ui;
   const DeceptusU8* font;
   const DeceptusU8* menu_texture;
   const DeceptusU8* menu_map;
   const DeceptusI16* menu_sine;
   DeceptusU16 menu_palette565[256];
   DeceptusU16 palette565[256];
   DeceptusU16 actor_palette565[256];
   DeceptusU16 room_width, room_height, room_columns, room_rows, room_pattern_count;
   DeceptusU8 room_index;
   DeceptusU8 storm_level;
   DeceptusU8 initialized;
   DeceptusU32 tick_accumulator;
   DeceptusU16 menu_angle;
   DeceptusU16 previous_tick;
   DeceptusU16 previous_flags;
   DeceptusAnimation animation_clocks[STM32_MAX_ANIMATION_CLIPS];
   DeceptusU8 animation_active[STM32_MAX_ANIMATION_CLIPS];
   DeceptusU16 animation_frames[STM32_MAX_ANIMATION_CLIPS];
   const DeceptusInteraction* hud_prompt_action;
   DeceptusU16 hud_prompt_start;
   Stm32OpeningSprite sprites[STM32_SPRITE_CAPACITY];
   DeceptusU16 sprite_count;
   DeceptusU16 scale;
   DeceptusU16 offset_x;
   DeceptusU16 offset_y;
} Stm32OpeningState;

static Stm32OpeningState g_opening;
static DeceptusAdventure g_adventure;
static DeceptusFrame g_frame;
static DeceptusU16 g_scenery_flags;
static DeceptusU16 g_view[STM32_VIEW_WIDTH * STM32_VIEW_HEIGHT];
static DeceptusU16 g_line[STM32_LINE_CAPACITY];
static const DeceptusI16 g_rope_sines[32] = {0, 50,  98,  142,  181,  213,  237,  251,  256,  251,  237,  213,  181,  142,  98,  50,
                                             0, -50, -98, -142, -181, -213, -237, -251, -256, -251, -237, -213, -181, -142, -98, -50};

static DeceptusU16 stm32ReadU16(const DeceptusU8* source)
{
   return (DeceptusU16)(source[0] | ((DeceptusU16)source[1] << 8));
}

static DeceptusU16 stm32Rgb555To565(DeceptusU16 colour)
{
   DeceptusU16 red, green, blue;

   red = colour & 31;
   green = (colour >> 5) & 31;
   blue = (colour >> 10) & 31;
   return (DeceptusU16)((red << 11) | (((green << 1) | (green >> 4)) << 5) | blue);
}

static DeceptusU16 stm32Darken(DeceptusU16 colour)
{
   DeceptusU16 red, green, blue;

   red = (colour >> 11) >> 1;
   green = ((colour >> 5) & 63) >> 1;
   blue = (colour & 31) >> 1;
   return (DeceptusU16)((red << 11) | (green << 5) | blue);
}

static DeceptusU8 stm32MenuRequested(void)
{
   DeceptusU8 mode;

   mode = g_adventure.campaign.mode;
   return (DeceptusU8)(mode == DECEPTUS_CAMPAIGN_TITLE || mode == DECEPTUS_MENU_EXIT ||
                       ((mode == DECEPTUS_MENU_OPTIONS || mode == DECEPTUS_MENU_CONTROLS) &&
                        g_adventure.options_return == DECEPTUS_CAMPAIGN_TITLE));
}

static void stm32Copy(const DeceptusU8* source, DeceptusU8* destination, DeceptusU32 bytes)
{
   DeceptusU32 index;

   for (index = 0; index < bytes; ++index)
   {
      destination[index] = source[index];
   }
}

static void stm32PaletteRebuild(DeceptusU8 level)
{
   DeceptusU16 index, colour, word, red, green, blue;
   DeceptusU8 entry, entry_index;

   for (index = 0; index < 256; ++index)
   {
      word = stm32ReadU16(g_opening.room_palette + index * 2);
      red = word & 31;
      green = (word >> 5) & 31;
      blue = (word >> 10) & 31;
      if (level != 0 && g_opening.area != 0)
      {
         for (entry_index = 0; entry_index < g_opening.area->storm_count; ++entry_index)
         {
            entry = g_opening.area->storm_entries[entry_index];
            if (entry == index)
            {
               red = thunderstormChannel((DeceptusU8)red, 31, level);
               green = thunderstormChannel((DeceptusU8)green, 31, level);
               blue = thunderstormChannel((DeceptusU8)blue, 31, level);
               break;
            }
         }
      }
      colour = (DeceptusU16)(red | (green << 5) | (blue << 10));
      g_opening.palette565[index] = stm32Rgb555To565(colour);
   }
}

static void stm32WriteTile(DeceptusU16 column, DeceptusU16 row, const DeceptusU8* cell, DeceptusU8* destination)
{
   const DeceptusU8 *tile, *source;
   DeceptusU16 pattern, attributes, x, y, sx, sy;
   DeceptusU8 value, bank, flip_x, flip_y;

   if (column >= g_opening.room_columns || row >= g_opening.room_rows)
   {
      return;
   }
   pattern = stm32ReadU16(cell);
   attributes = stm32ReadU16(cell + 2);
   flip_x = (attributes & 0x0400) != 0;
   flip_y = (attributes & 0x0800) != 0;
   bank = (DeceptusU8)((attributes >> 12) & 15);
   if (pattern >= g_opening.room_pattern_count)
   {
      pattern = 0;
   }
   tile = g_opening.room_patterns + (DeceptusU32)pattern * 32;
   for (y = 0; y < 8; ++y)
   {
      sy = flip_y ? (DeceptusU16)(7 - y) : y;
      source = tile + sy * 4;
      for (x = 0; x < 8; ++x)
      {
         sx = flip_x ? (DeceptusU16)(7 - x) : x;
         value = (DeceptusU8)((source[sx >> 1] >> ((sx & 1) * 4)) & 15);
         destination[((DeceptusU32)row * 8 + y) * g_opening.room_width + column * 8 + x] = value ? (DeceptusU8)((bank << 4) | value) : 0;
      }
   }
}
static DeceptusU8* stm32PlaneCells(DeceptusU8 plane)
{
   return plane ? g_opening.room_foreground_cells : g_opening.room_cells;
}

static DeceptusU8* stm32PlanePixels(DeceptusU8 plane)
{
   return plane ? g_opening.room_foreground : g_opening.room_background;
}

static void stm32ComposeBasePlane(DeceptusU8 plane)
{
   DeceptusU8 *cells, *pixels;
   DeceptusU16 column, row;

   cells = stm32PlaneCells(plane);
   pixels = stm32PlanePixels(plane);
   for (row = 0; row < g_opening.room_rows; ++row)
   {
      for (column = 0; column < g_opening.room_columns; ++column)
      {
         stm32WriteTile(column, row, cells + ((DeceptusU32)row * g_opening.room_columns + column) * 4, pixels);
      }
   }
}

static DeceptusU8 stm32ClipActive(const Stm32OpeningAnimation* clip, DeceptusU16 flags)
{
   return (DeceptusU8)((flags & clip->required_flags) == clip->required_flags && !(flags & clip->forbidden_flags));
}

static void stm32ComposeClip(const Stm32OpeningAnimation* clip, DeceptusU16 frame, DeceptusU8 active)
{
   const DeceptusU8 *base, *source;
   DeceptusU8* pixels;
   DeceptusU16 column, row;

   base = stm32PlaneCells(clip->plane & 1);
   pixels = stm32PlanePixels(clip->plane & 1);
   for (row = clip->top; row < (DeceptusU16)(clip->top + clip->rows); ++row)
   {
      for (column = clip->left; column < (DeceptusU16)(clip->left + clip->columns); ++column)
      {
         if (column >= g_opening.room_columns || row >= g_opening.room_rows)
         {
            continue;
         }
         if (active)
         {
            source = g_opening.room_animation_cells + (clip->cells_offset - g_opening.area->animation_cells_offset) +
                     (((DeceptusU32)frame * clip->rows + (row - clip->top)) * clip->columns + (column - clip->left)) * 4;
         }
         else
         {
            source = base + ((DeceptusU32)row * g_opening.room_columns + column) * 4;
         }
         stm32WriteTile(column, row, source, pixels);
      }
   }
}

static void stm32LoadRoom(DeceptusU8 room)
{
   const Stm32OpeningArea* area;
   const Stm32OpeningAnimation* clip;
   DeceptusU8 index, active;
   DeceptusU32 cell_bytes;

   area = &deceptusStm32OpeningData.areas[room];
   g_opening.area = area;
   g_opening.room_index = room;
   g_opening.room_columns = area->columns;
   g_opening.room_rows = area->rows;
   g_opening.room_width = (DeceptusU16)(area->columns * 8);
   g_opening.room_height = (DeceptusU16)(area->rows * 8);
   g_opening.room_pattern_count = area->pattern_count;
   cell_bytes = (DeceptusU32)area->columns * area->rows * 4;
   if (cell_bytes > STM32_MAX_CELL_BYTES)
   {
      cell_bytes = STM32_MAX_CELL_BYTES;
   }
   stm32Copy(g_opening.blob + area->palette_offset, g_opening.room_palette, 512);
   stm32Copy(g_opening.blob + area->patterns_offset, g_opening.room_patterns, (DeceptusU32)area->pattern_count * 32);
   stm32Copy(g_opening.blob + area->cells_offset, g_opening.room_cells, cell_bytes);
   stm32Copy(g_opening.blob + area->foreground_offset, g_opening.room_foreground_cells, cell_bytes);
   if (area->animation_cells_bytes <= STM32_MAX_ANIMATION_CELL_BYTES)
   {
      stm32Copy(g_opening.blob + area->animation_cells_offset, g_opening.room_animation_cells, area->animation_cells_bytes);
   }
   if (area->animation_durations_bytes <= STM32_MAX_ANIMATION_DURATION_BYTES)
   {
      stm32Copy(g_opening.blob + area->animation_durations_offset, g_opening.room_animation_durations, area->animation_durations_bytes);
   }
   stm32PaletteRebuild(0);
   g_opening.storm_level = 0;
   stm32ComposeBasePlane(0);
   stm32ComposeBasePlane(1);
   for (index = 0; index < STM32_MAX_ANIMATION_CLIPS; ++index)
   {
      deceptusAnimationReset(&g_opening.animation_clocks[index]);
      g_opening.animation_active[index] = 0;
      g_opening.animation_frames[index] = 0;
   }
   for (index = 0; index < area->animation_count && index < STM32_MAX_ANIMATION_CLIPS; ++index)
   {
      clip = &deceptusStm32OpeningAnimations[area->animation_first + index];
      active = stm32ClipActive(clip, g_scenery_flags);
      g_opening.animation_active[index] = active;
      g_opening.animation_frames[index] = 0;
      if (active)
      {
         stm32ComposeClip(clip, 0, 1);
      }
   }
   g_opening.previous_tick = g_adventure.campaign.engine.ticks;
   g_opening.previous_flags = g_scenery_flags;
   g_opening.hud_prompt_action = 0;
}

static void stm32UpdateAnimations(void)
{
   const Stm32OpeningArea* area;
   const Stm32OpeningAnimation* clip;
   const DeceptusU16* durations;
   DeceptusU16 ticks, index, flags;
   DeceptusU8 active, changed;

   area = g_opening.area;
   flags = g_scenery_flags;
   if (area == 0)
   {
      return;
   }
   ticks = (DeceptusU16)(g_adventure.campaign.engine.ticks - g_opening.previous_tick);
   if (ticks > 8)
   {
      for (index = 0; index < area->animation_count && index < STM32_MAX_ANIMATION_CLIPS; ++index)
      {
         deceptusAnimationReset(&g_opening.animation_clocks[index]);
         clip = &deceptusStm32OpeningAnimations[area->animation_first + index];
         active = stm32ClipActive(clip, flags);
         stm32ComposeClip(clip, 0, active);
         g_opening.animation_active[index] = active;
         g_opening.animation_frames[index] = 0;
      }
      g_opening.previous_tick = g_adventure.campaign.engine.ticks;
      g_opening.previous_flags = flags;
      return;
   }
   g_opening.previous_tick = g_adventure.campaign.engine.ticks;
   for (index = 0; index < area->animation_count && index < STM32_MAX_ANIMATION_CLIPS; ++index)
   {
      clip = &deceptusStm32OpeningAnimations[area->animation_first + index];
      active = stm32ClipActive(clip, flags);
      changed = 0;
      if (ticks != 0)
      {
         if (clip->duration_bytes != 0)
         {
            durations =
               (const DeceptusU16*)(g_opening.room_animation_durations + (clip->durations_offset - area->animation_durations_offset));
            changed = deceptusAnimationAdvanceTimed(&g_opening.animation_clocks[index], clip->frames, durations, ticks, 1);
         }
         else
         {
            changed = deceptusAnimationAdvance(&g_opening.animation_clocks[index], clip->frames, clip->frame_ticks, ticks, 1);
         }
      }
      if (active != g_opening.animation_active[index] ||
          (active && (changed || g_opening.animation_clocks[index].frame != g_opening.animation_frames[index])))
      {
         stm32ComposeClip(clip, g_opening.animation_clocks[index].frame, active);
         g_opening.animation_active[index] = active;
         g_opening.animation_frames[index] = g_opening.animation_clocks[index].frame;
      }
   }
   g_opening.previous_flags = flags;
}

static DeceptusU8 stm32AddSprite(
   DeceptusU16 resource,
   DeceptusI16 x,
   DeceptusI16 y,
   DeceptusU16 angle,
   DeceptusU8 kind,
   DeceptusU8 flip_x,
   DeceptusU8 priority
)
{
   Stm32OpeningSprite* sprite;

   if (g_opening.sprite_count >= STM32_SPRITE_CAPACITY)
   {
      if (g_adventure.campaign.engine.content_error == 0)
      {
         g_adventure.campaign.engine.content_error = 4;
      }
      return 0;
   }
   sprite = &g_opening.sprites[g_opening.sprite_count++];
   sprite->resource = resource;
   sprite->x = x;
   sprite->y = y;
   sprite->angle = angle;
   sprite->kind = kind;
   sprite->flip_x = flip_x;
   sprite->priority = priority;
   return 1;
}

static DeceptusU16 stm32MechanismFamilyFirst(DeceptusU8 family)
{
   switch (family)
   {
      case DECEPTUS_SPRITE_LEVER:
         return GBA_LEVER_FIRST;
      case DECEPTUS_SPRITE_SPIKES:
         return GBA_SPIKES_FIRST;
      case DECEPTUS_SPRITE_BLOCK:
         return GBA_BLOCK_FIRST;
      case DECEPTUS_SPRITE_COLLAPSING:
         return GBA_COLLAPSE_FIRST;
      case DECEPTUS_SPRITE_IRON_DOOR:
         return GBA_IRON_DOOR_FIRST;
      case DECEPTUS_SPRITE_WOODEN_PLANKS:
         return GBA_WOODEN_PLANKS_FIRST;
      case DECEPTUS_SPRITE_MOVEABLE_BOX:
         return GBA_MOVEABLE_BOX_FIRST;
      case SPRITE_CRUSHER:
         return GBA_CRUSHER_FIRST;
      case SPRITE_FLOOR_SPIKES:
         return GBA_FLOOR_SPIKES_FIRST;
      case SPRITE_SPIKE_BALL:
         return GBA_SPIKE_BALL_FIRST;
      case SPRITE_CHECKPOINT_CLOCK:
         return GBA_CHECKPOINT_CLOCK_FIRST;
      default:
         return STM32_NO_RESOURCE;
   }
}

static void stm32AddMechanismObjects(DeceptusU8 front)
{
   DeceptusEngine* engine;
   MechanismPart part;
   const GbaMechanismResource* entry;
   DeceptusU16 index, first, resource;
   DeceptusU8 part_index, parts;
   DeceptusI16 x, y;

   engine = &g_adventure.campaign.engine;
   for (index = 0; index < engine->mechanisms.count; ++index)
   {
      if (((engine->mechanisms.definitions[index].flags & MECHANISM_IN_FRONT) != 0) != front)
      {
         continue;
      }
      parts = mechanismPartCount(engine, index);
      for (part_index = 0; part_index < parts; ++part_index)
      {
         mechanismPart(engine, index, part_index, &part);
         first = stm32MechanismFamilyFirst(part.family);
         if (first == STM32_NO_RESOURCE)
         {
            continue;
         }
         resource = (DeceptusU16)(first + part.image);
         if (resource >= GBA_MECHANISM_FRAME_COUNT)
         {
            engine->content_error = 1;
            continue;
         }
         entry = &g_opening.mechanism_table[resource];
         x = (DeceptusI16)(part.x - g_frame.camera_x + (entry->reserved & 255));
         y = (DeceptusI16)(part.y - g_frame.camera_y + (entry->reserved >> 8));
         if (x <= -(DeceptusI16)(entry->columns * 16) || x >= STM32_VIEW_WIDTH || y <= -(DeceptusI16)(entry->rows * 16) ||
             y >= STM32_VIEW_HEIGHT)
         {
            continue;
         }
         if (!stm32AddSprite(resource, x, y, 0, STM32_SPRITE_MECHANISM, 0, 2))
         {
            return;
         }
      }
   }
}

static DeceptusU16 stm32EnemyResource(DeceptusU16 kind, DeceptusU16 frame)
{
   switch (kind)
   {
      case DECEPTUS_WATER_SPLASH:
         return (DeceptusU16)(GBA_SPLASH_FIRST + frame);
      case DECEPTUS_BLOB_2:
         return (DeceptusU16)(GBA_BLOB_FIRST + frame);
      case DECEPTUS_PLAYER_SWIM:
         return (DeceptusU16)(GBA_SWIM_FIRST + frame);
      case DECEPTUS_PLAYER_SWORD:
         return (DeceptusU16)(GBA_SWORD_FIRST + frame);
      case DECEPTUS_RAT:
         return (DeceptusU16)(GBA_RAT_FIRST + frame);
      case DECEPTUS_ARROW_TRAP:
         return (DeceptusU16)(GBA_TRAP_FIRST + frame);
      case DECEPTUS_ARROW_MUZZLE:
         return (DeceptusU16)(GBA_MUZZLE_FIRST + frame);
      case DECEPTUS_ARROW:
         return (DeceptusU16)(GBA_ARROW_FIRST + frame);
      case DECEPTUS_CANNON_2:
         return (DeceptusU16)(GBA_CANNON_FIRST + frame);
      case DECEPTUS_CANNONBALL:
         return (DeceptusU16)(GBA_CANNONBALL_FIRST + frame);
      case DECEPTUS_ORB:
         return (DeceptusU16)(GBA_ORB_FIRST + frame);
      case DECEPTUS_FROG_BLUE:
         return (DeceptusU16)(GBA_FROG_BLUE_FIRST + frame);
      case DECEPTUS_BLUE_FIREBALL:
         return (DeceptusU16)(GBA_BLUE_FIREBALL_FIRST + frame);
      case DECEPTUS_HEADTORCH:
         return (DeceptusU16)(GBA_HEADTORCH_FIRST + frame);
      case DECEPTUS_HEADTORCH_BEAM:
         return GBA_HEADTORCH_BEAM_FIRST;
      case DECEPTUS_PLAYER_ROPE:
         return (DeceptusU16)(GBA_PLAYER_ROPE_FIRST + frame);
      default:
         return STM32_NO_RESOURCE;
   }
}

static void stm32AddEnemyObjects(const DeceptusDraw* draw)
{
   DeceptusEngine* engine;
   const GbaMechanismResource* entry;
   DeceptusU16 resource;
   DeceptusU8 priority;
   DeceptusI16 x, y;

   engine = &g_adventure.campaign.engine;
   resource = stm32EnemyResource(draw->kind, draw->frame);
   if (resource == STM32_NO_RESOURCE)
   {
      engine->content_error = 6;
      return;
   }
   if (resource >= GBA_MECHANISM_FRAME_COUNT)
   {
      engine->content_error = 1;
      return;
   }
   entry = &g_opening.mechanism_table[resource];
   x = (DeceptusI16)(draw->x + (entry->reserved & 255));
   y = (DeceptusI16)(draw->y + (entry->reserved >> 8));
   priority = draw->kind == DECEPTUS_HEADTORCH_BEAM ? 1 : 2;
   if (x <= -(DeceptusI16)(entry->columns * 16) || x >= STM32_VIEW_WIDTH || y <= -(DeceptusI16)(entry->rows * 16) || y >= STM32_VIEW_HEIGHT)
   {
      return;
   }
   stm32AddSprite(resource, x, y, 0, STM32_SPRITE_MECHANISM, draw->flip_x, priority);
}

static DeceptusU16 stm32RopeAngle(DeceptusI16 x, DeceptusI16 y)
{
   DeceptusI16 small, large, swap;
   DeceptusU16 angle;

   small = x < 0 ? -x : x;
   large = y < 0 ? -y : y;
   swap = small > large;
   if (swap)
   {
      angle = (DeceptusU16)small;
      small = large;
      large = (DeceptusI16)angle;
   }
   small = (DeceptusI16)(small * 1024);
   angle = small < large * 101 ? 0 : small < large * 311 ? 1 : small < large * 548 ? 2 : small < large * 840 ? 3 : 4;
   if (swap)
   {
      angle = (DeceptusU16)(8 - angle);
   }
   if (y < 0)
   {
      angle = (DeceptusU16)(16 - angle);
   }
   return (DeceptusU16)((x < 0 ? 32 - angle : angle) & 31);
}

static void stm32AddRopeObjects(void)
{
   DeceptusEngine* engine;
   const DeceptusGrabRope* chain;
   DeceptusU16 best_angle, distance, length, height, slice, along, remaining, interval;
   DeceptusU8 rope, node, previous_node;
   DeceptusI16 x, y, end_x, end_y, dx, dy, center;
   DeceptusI32 reciprocal, delta_x, delta_y;

   engine = &g_adventure.campaign.engine;
   if (!engine->grab_ropes.count)
   {
      return;
   }
   for (rope = 0; rope < engine->grab_ropes.count; ++rope)
   {
      chain = &engine->grab_ropes.ropes[rope];
      if (!engine->mechanisms.states[chain->mechanism_index].visible)
      {
         continue;
      }
      length = deceptusGrabRopeLength(engine, rope);
      x = deceptusFloor(chain->x[0]);
      y = deceptusFloor(chain->y[0]);
      node = 1;
      previous_node = 255;
      reciprocal = 0;
      for (distance = 0; distance < length; distance = (DeceptusU16)(distance + height))
      {
         height = distance ? 8 : 16;
         if (height > length - distance)
         {
            height = (DeceptusU16)(length - distance);
         }
         slice = distance ? height : 0;
         along = (DeceptusU16)((distance + height) * 16);
         while (node + 1 < chain->node_count && chain->cumulative_length[node] < along)
         {
            ++node;
         }
         interval = (DeceptusU16)(chain->cumulative_length[node] - chain->cumulative_length[node - 1]);
         remaining = (DeceptusU16)(along - chain->cumulative_length[node - 1]);
         if (remaining > interval)
         {
            remaining = interval;
         }
         if (node != previous_node)
         {
            reciprocal = interval ? 65536L / interval : 0;
            previous_node = node;
         }
         delta_x = (DeceptusI32)chain->x[node] - chain->x[node - 1];
         delta_y = (DeceptusI32)chain->y[node] - chain->y[node - 1];
         end_x = deceptusFloor((DeceptusFixed)(chain->x[node - 1] + delta_x * remaining * reciprocal / 65536));
         end_y = deceptusFloor((DeceptusFixed)(chain->y[node - 1] + delta_y * remaining * reciprocal / 65536));
         dx = (DeceptusI16)(end_x - x);
         dy = (DeceptusI16)(end_y - y);
         best_angle = stm32RopeAngle(dx, dy);
         center = (DeceptusI16)(8 - gba_rope_slice_tops[slice]);
         x = (DeceptusI16)(x + g_rope_sines[best_angle] * center / 256 - g_frame.camera_x - 16);
         y = (DeceptusI16)(y + g_rope_sines[(best_angle + 8) & 31] * center / 256 - g_frame.camera_y - 16);
         if (x <= -32 || x >= STM32_VIEW_WIDTH || y <= -32 || y >= STM32_VIEW_HEIGHT)
         {
            x = end_x;
            y = end_y;
            continue;
         }
         if (!stm32AddSprite((DeceptusU16)(GBA_GRAB_ROPE_FIRST + slice), x, y, best_angle, STM32_SPRITE_ROPE, 0, 2))
         {
            return;
         }
         x = end_x;
         y = end_y;
      }
   }
}
static void stm32BuildSprites(void)
{
   DeceptusEngine* engine;
   DeceptusU8 mode;
   DeceptusU8 actor_count;
   DeceptusU16 index;
   const DeceptusDraw* draw;

   engine = &g_adventure.campaign.engine;
   mode = g_adventure.campaign.mode;
   g_opening.sprite_count = 0;
   if (stm32MenuRequested())
   {
      return;
   }
   if (mode == DECEPTUS_CAMPAIGN_TITLE || mode == DECEPTUS_CAMPAIGN_FINISHED || mode == DECEPTUS_CAMPAIGN_READY)
   {
      return;
   }
   if (engine->mechanisms.front_count)
   {
      stm32AddMechanismObjects(1);
   }
   actor_count = 0;
   for (index = 0; index < g_frame.count; ++index)
   {
      draw = &g_frame.draws[index];
      if (draw->kind >= DECEPTUS_RAT)
      {
         stm32AddEnemyObjects(draw);
         continue;
      }
      if (actor_count >= 3)
      {
         engine->content_error = 4;
         break;
      }
      if (draw->frame >= GBA_ACTOR_FRAME_COUNT || draw->palette > 1)
      {
         engine->content_error = 1;
         continue;
      }
      stm32AddSprite(
         (DeceptusU16)(draw->frame + (draw->palette ? GBA_ACTOR_FRAME_COUNT : 0)), draw->x, draw->y, 0, STM32_SPRITE_ACTOR, draw->flip_x, 2
      );
      ++actor_count;
   }
   stm32AddMechanismObjects(0);
   stm32AddRopeObjects();
}

static void stm32DrawMechanismSprite(const Stm32OpeningSprite* sprite)
{
   const GbaMechanismResource* entry;
   const DeceptusU8 *frames, *palette, *frame;
   DeceptusU16 row, column, piece, py, px, value, dest_x, dest_y, source_x;
   DeceptusI16 screen_x, screen_y;

   entry = &g_opening.mechanism_table[sprite->resource];
   frames = g_opening.mechanism_frames + entry->offset;
   palette = g_opening.mechanism_palettes + entry->palette_offset;
   for (row = 0; row < entry->rows; ++row)
   {
      for (column = 0; column < entry->columns; ++column)
      {
         piece = (DeceptusU16)(row * entry->columns + column);
         if (sprite->flip_x)
         {
            dest_x = (DeceptusU16)(sprite->x + (entry->columns - 1 - column) * 16);
         }
         else
         {
            dest_x = (DeceptusU16)(sprite->x + column * 16);
         }
         dest_y = (DeceptusU16)(sprite->y + row * 16);
         if ((DeceptusI16)dest_x <= -16 || dest_x >= STM32_VIEW_WIDTH || (DeceptusI16)dest_y <= -16 || dest_y >= STM32_VIEW_HEIGHT)
         {
            continue;
         }
         frame = frames + (DeceptusU32)piece * 256;
         for (py = 0; py < 16; ++py)
         {
            screen_y = (DeceptusI16)((DeceptusI16)dest_y + py);
            if (screen_y < 0 || screen_y >= STM32_VIEW_HEIGHT)
            {
               continue;
            }
            for (px = 0; px < 16; ++px)
            {
               screen_x = (DeceptusI16)((DeceptusI16)dest_x + px);
               if (screen_x < 0 || screen_x >= STM32_VIEW_WIDTH)
               {
                  continue;
               }
               source_x = sprite->flip_x ? (DeceptusU16)(15 - px) : px;
               value = frame[((py >> 3) * 2 + (source_x >> 3)) * 64 + (py & 7) * 8 + (source_x & 7)];
               if (!value || value < entry->palette_first || value >= (DeceptusU16)(entry->palette_first + entry->palette_count))
               {
                  continue;
               }
               g_view[(DeceptusU32)screen_y * STM32_VIEW_WIDTH + screen_x] =
                  stm32Rgb555To565(stm32ReadU16(palette + (value - entry->palette_first) * 2));
            }
         }
      }
   }
}

static void stm32DrawActorSprite(const Stm32OpeningSprite* sprite)
{
   const DeceptusU8* frame;
   DeceptusU16 row, column, piece, py, px, value, dest_x, dest_y, source_x;
   DeceptusI16 screen_x, screen_y;

   for (row = 0; row < 3; ++row)
   {
      for (column = 0; column < 2; ++column)
      {
         piece = (DeceptusU16)(row * 2 + column);
         if (sprite->flip_x)
         {
            dest_x = (DeceptusU16)(sprite->x + (1 - column) * 16);
         }
         else
         {
            dest_x = (DeceptusU16)(sprite->x + column * 16);
         }
         dest_y = (DeceptusU16)(sprite->y + row * 16);
         if ((DeceptusI16)dest_x <= -16 || dest_x >= STM32_VIEW_WIDTH || (DeceptusI16)dest_y <= -16 || dest_y >= STM32_VIEW_HEIGHT)
         {
            continue;
         }
         frame = g_opening.actors_frames + (DeceptusU32)sprite->resource * 1536 + (DeceptusU32)piece * 256;
         for (py = 0; py < 16; ++py)
         {
            screen_y = (DeceptusI16)((DeceptusI16)dest_y + py);
            if (screen_y < 0 || screen_y >= STM32_VIEW_HEIGHT)
            {
               continue;
            }
            for (px = 0; px < 16; ++px)
            {
               screen_x = (DeceptusI16)((DeceptusI16)dest_x + px);
               if (screen_x < 0 || screen_x >= STM32_VIEW_WIDTH)
               {
                  continue;
               }
               source_x = sprite->flip_x ? (DeceptusU16)(15 - px) : px;
               value = frame[((py >> 3) * 2 + (source_x >> 3)) * 64 + (py & 7) * 8 + (source_x & 7)];
               if (value)
               {
                  g_view[(DeceptusU32)screen_y * STM32_VIEW_WIDTH + screen_x] = g_opening.actor_palette565[value];
               }
            }
         }
      }
   }
}

static void stm32DrawRopeSprite(const Stm32OpeningSprite* sprite)
{
   const GbaMechanismResource* entry;
   const DeceptusU8 *frame, *palette;
   DeceptusI16 center_x, center_y, dx, dy, tx, ty, screen_x, screen_y;
   DeceptusI16 cosine, sine;
   DeceptusU16 sx, sy, value;

   entry = &g_opening.mechanism_table[sprite->resource];
   frame = g_opening.mechanism_frames + entry->offset;
   palette = g_opening.mechanism_palettes + entry->palette_offset;
   sine = g_rope_sines[sprite->angle];
   cosine = g_rope_sines[(sprite->angle + 8) & 31];
   center_x = (DeceptusI16)(sprite->x + 16);
   center_y = (DeceptusI16)(sprite->y + 16);
   for (dy = -16; dy < 16; ++dy)
   {
      screen_y = (DeceptusI16)(center_y + dy);
      if (screen_y < 0 || screen_y >= STM32_VIEW_HEIGHT)
      {
         continue;
      }
      for (dx = -16; dx < 16; ++dx)
      {
         screen_x = (DeceptusI16)(center_x + dx);
         if (screen_x < 0 || screen_x >= STM32_VIEW_WIDTH)
         {
            continue;
         }
         tx = (DeceptusI16)((cosine * dx + sine * dy + 128) >> 8);
         ty = (DeceptusI16)((-sine * dx + cosine * dy + 128) >> 8);
         if (tx < -8 || tx > 7 || ty < -8 || ty > 7)
         {
            continue;
         }
         sx = (DeceptusU16)(tx + 8);
         sy = (DeceptusU16)(ty + 8);
         value = frame[((sy >> 3) * 2 + (sx >> 3)) * 64 + (sy & 7) * 8 + (sx & 7)];
         if (!value || value < entry->palette_first || value >= (DeceptusU16)(entry->palette_first + entry->palette_count))
         {
            continue;
         }
         g_view[(DeceptusU32)screen_y * STM32_VIEW_WIDTH + screen_x] =
            stm32Rgb555To565(stm32ReadU16(palette + (value - entry->palette_first) * 2));
      }
   }
}

static void stm32DrawSprites(void)
{
   const Stm32OpeningSprite* sprite;
   DeceptusU16 index;
   DeceptusU8 pass, priority;

   for (pass = 0; pass < 2; ++pass)
   {
      priority = pass == 0 ? 2 : 1;
      for (index = g_opening.sprite_count; index > 0; --index)
      {
         sprite = &g_opening.sprites[index - 1];
         if (sprite->priority != priority)
         {
            continue;
         }
         if (sprite->kind == STM32_SPRITE_ACTOR)
         {
            stm32DrawActorSprite(sprite);
         }
         else if (sprite->kind == STM32_SPRITE_ROPE)
         {
            stm32DrawRopeSprite(sprite);
         }
         else
         {
            stm32DrawMechanismSprite(sprite);
         }
      }
   }
}

static void stm32DrawBackground(const DeceptusFrame* frame, DeceptusU8 dim)
{
   const DeceptusU8* pixels;
   DeceptusU16 y, x, colour, index;
   DeceptusI32 source_y, source_x;

   pixels = g_opening.room_background;
   for (y = 0; y < STM32_VIEW_HEIGHT; ++y)
   {
      source_y = (DeceptusI32)frame->camera_y + y;
      for (x = 0; x < STM32_VIEW_WIDTH; ++x)
      {
         source_x = (DeceptusI32)frame->camera_x + x;
         colour = 0;
         if (source_x >= 0 && source_x < g_opening.room_width && source_y >= 0 && source_y < g_opening.room_height)
         {
            index = pixels[(DeceptusU32)source_y * g_opening.room_width + (DeceptusU32)source_x];
            colour = g_opening.palette565[index];
            if (dim)
            {
               colour = stm32Darken(colour);
            }
         }
         g_view[(DeceptusU32)y * STM32_VIEW_WIDTH + x] = colour;
      }
   }
}

static void stm32DrawForeground(const DeceptusFrame* frame, DeceptusU8 dim)
{
   const DeceptusU8* pixels;
   DeceptusU16 y, x, colour, index;
   DeceptusI32 source_y, source_x;

   pixels = g_opening.room_foreground;
   for (y = 0; y < STM32_VIEW_HEIGHT; ++y)
   {
      source_y = (DeceptusI32)frame->camera_y + y;
      if (source_y < 0 || source_y >= g_opening.room_height)
      {
         continue;
      }
      for (x = 0; x < STM32_VIEW_WIDTH; ++x)
      {
         source_x = (DeceptusI32)frame->camera_x + x;
         if (source_x < 0 || source_x >= g_opening.room_width)
         {
            continue;
         }
         index = pixels[(DeceptusU32)source_y * g_opening.room_width + (DeceptusU32)source_x];
         if (!index)
         {
            continue;
         }
         colour = g_opening.palette565[index];
         if (dim)
         {
            colour = stm32Darken(colour);
         }
         g_view[(DeceptusU32)y * STM32_VIEW_WIDTH + x] = colour;
      }
   }
}

static void stm32DrawUiRegion(
   DeceptusU16 resource,
   DeceptusI16 dest_x,
   DeceptusI16 dest_y,
   DeceptusU16 source_x,
   DeceptusU16 source_y,
   DeceptusU16 width,
   DeceptusU16 height
)
{
   const GbaUiResource* image;
   const DeceptusU8 *graphics, *palette, *tile;
   DeceptusU16 colours[16];
   DeceptusU16 index, sx, sy, map_x, map_y, cell, pattern, tile_x, tile_y, value;
   DeceptusI16 left, top, right, bottom, dx, dy;

   if (resource >= DECEPTUS_STM32_UI_RESOURCE_COUNT)
   {
      return;
   }
   image = &gba_ui_resources[resource];
   graphics = g_opening.ui + image->graphics;
   palette = g_opening.ui + image->palette;
   for (index = 0; index < 16; ++index)
   {
      colours[index] = stm32Rgb555To565(stm32ReadU16(palette + index * 2));
   }
   left = dest_x < 0 ? 0 : dest_x;
   top = dest_y < 0 ? 0 : dest_y;
   right = (DeceptusI16)(dest_x + width);
   if (right > STM32_VIEW_WIDTH)
   {
      right = STM32_VIEW_WIDTH;
   }
   bottom = (DeceptusI16)(dest_y + height);
   if (bottom > STM32_VIEW_HEIGHT)
   {
      bottom = STM32_VIEW_HEIGHT;
   }
   for (dy = top; dy < bottom; ++dy)
   {
      sy = (DeceptusU16)(source_y + (dy - dest_y));
      map_y = sy >> 3;
      if (map_y >= image->rows)
      {
         continue;
      }
      tile_y = sy & 7;
      for (dx = left; dx < right; ++dx)
      {
         sx = (DeceptusU16)(source_x + (dx - dest_x));
         map_x = sx >> 3;
         if (map_x >= image->columns)
         {
            continue;
         }
         cell = stm32ReadU16(g_opening.ui + image->map + ((DeceptusU32)map_y * image->columns + map_x) * 2);
         pattern = cell & 1023;
         if (pattern >= 192)
         {
            pattern = (DeceptusU16)(pattern - 64);
         }
         tile_x = sx & 7;
         tile = graphics + (DeceptusU32)pattern * 32;
         value = (DeceptusU16)((tile[tile_y * 4 + (tile_x >> 1)] >> ((tile_x & 1) * 4)) & 15);
         if (value)
         {
            g_view[(DeceptusU32)dy * STM32_VIEW_WIDTH + dx] = colours[value];
         }
      }
   }
}

static void stm32DrawUiImage(DeceptusU16 resource, DeceptusI16 x, DeceptusI16 y)
{
   const GbaUiResource* image;

   if (resource >= DECEPTUS_STM32_UI_RESOURCE_COUNT)
   {
      return;
   }
   image = &gba_ui_resources[resource];
   stm32DrawUiRegion(resource, x, y, 0, 0, (DeceptusU16)(image->columns * 8), (DeceptusU16)(image->rows * 8));
}

static void stm32DrawCue(DeceptusU16 resource, DeceptusI16 x, DeceptusI16 y)
{
   const GbaUiResource* image;
   DeceptusI16 width;

   if (resource >= DECEPTUS_STM32_UI_RESOURCE_COUNT)
   {
      return;
   }
   image = &gba_ui_resources[resource];
   width = (DeceptusI16)(image->columns * 8);
   if (x < 0)
   {
      x = 0;
   }
   if (x > 192)
   {
      x = 192;
   }
   if (y < 0)
   {
      y = 0;
   }
   if (y > 112)
   {
      y = 112;
   }
   stm32DrawUiRegion(resource, x, y, 0, 0, 48, 48);
   stm32DrawUiRegion(resource, (DeceptusI16)(240 - width), 136, 0, 48, (DeceptusU16)width, 24);
}

static void stm32DrawGlyph(DeceptusU16 x, DeceptusU16 y, DeceptusU8 character)
{
   const DeceptusU8* glyph;
   DeceptusU16 px, py;
   DeceptusU8 packed;

   if (character >= 'a' && character <= 'z')
   {
      character = (DeceptusU8)(character - ('a' - 'A'));
   }
   if (character < 32 || character > 127)
   {
      character = 32;
   }
   glyph = g_opening.font + (character - 31) * 32;
   for (py = 0; py < 8; ++py)
   {
      if (y + py >= STM32_VIEW_HEIGHT)
      {
         break;
      }
      for (px = 0; px < 8; ++px)
      {
         if (x + px >= STM32_VIEW_WIDTH)
         {
            break;
         }
         packed = glyph[py * 4 + (px >> 1)];
         if ((packed >> ((px & 1) * 4)) & 15)
         {
            g_view[(DeceptusU32)(y + py) * STM32_VIEW_WIDTH + x + px] = STM32_FONT_WHITE;
         }
      }
   }
}

static void stm32DrawText(DeceptusU16 row, DeceptusU16 column, const char* text)
{
   DeceptusU8 character;

   while (*text && column < 30 && row < 20)
   {
      character = (DeceptusU8)*text++;
      stm32DrawGlyph((DeceptusU16)(column * 8), (DeceptusU16)(row * 8), character);
      ++column;
   }
}

static void stm32DrawNumber(DeceptusU16 row, DeceptusU16 column, DeceptusU16 value, DeceptusU8 digits)
{
   char text[6];
   DeceptusU16 quotient;
   DeceptusU8 index;

   if (digits > 5)
   {
      digits = 5;
   }
   text[digits] = 0;
   for (index = digits; index > 0; --index)
   {
      quotient = (DeceptusU16)(value / 10);
      text[index - 1] = (char)('0' + value - quotient * 10);
      value = quotient;
   }
   stm32DrawText(row, column, text);
}

static void stm32DrawLines(DeceptusU16 row, const char* text)
{
   char line[29];
   DeceptusU8 length;

   while (*text && row < 19)
   {
      length = 0;
      while (*text && *text != '\n' && length < 28)
      {
         line[length++] = *text++;
      }
      line[length] = 0;
      stm32DrawText(row++, 1, line);
      if (*text == '\n')
      {
         ++text;
      }
   }
}

static void stm32DrawRoomTitle(void)
{
   const char* text;
   DeceptusU16 index;
   DeceptusU8 character;

   if (!g_adventure.room_label_ticks || g_adventure.campaign.mode != DECEPTUS_CAMPAIGN_PLAYING)
   {
      return;
   }
   text = gba_stages[g_adventure.campaign.room_index].title;
   if (text == 0)
   {
      return;
   }
   for (index = 0; index < 28 && text[index]; ++index)
   {
      character = (DeceptusU8)text[index];
      stm32DrawGlyph((DeceptusU16)(8 + index * 8), 16, character);
   }
}

static void stm32DrawHud(void)
{
   DeceptusEngine* engine;
   DeceptusU8 mode;
   const DeceptusAdventureRoom* room;
   const DeceptusInteraction* action;
   const GbaUiPresentation* presentation;
   const DeceptusMechanismDef* definition;
   DeceptusU16 index, resource, elapsed;
   DeceptusI16 column, x, y;

   engine = &g_adventure.campaign.engine;
   mode = g_adventure.campaign.mode;
   if (mode != DECEPTUS_CAMPAIGN_PLAYING)
   {
      g_opening.hud_prompt_action = 0;
   }
   if (mode == DECEPTUS_CAMPAIGN_TITLE)
   {
      stm32DrawUiImage(gba_menu_main[g_adventure.selection], 0, 0);
      return;
   }
   if ((mode == DECEPTUS_DIALOGUE || mode == DECEPTUS_NOTIFICATION) && g_adventure.dialogue)
   {
      for (index = 0; index < GBA_UI_PRESENTATIONS; ++index)
      {
         presentation = &gba_ui_presentations[index];
         if (presentation->action == g_adventure.dialogue)
         {
            stm32DrawUiImage((DeceptusU16)(presentation->page_first + g_adventure.page), 8, 8);
            return;
         }
      }
      stm32DrawLines(14, g_adventure.dialogue->pages[g_adventure.page]);
      return;
   }
   if (mode == DECEPTUS_MENU_PAUSE)
   {
      stm32DrawUiImage(gba_menu_pause[g_adventure.selection], 0, 0);
      return;
   }
   if (mode == DECEPTUS_MENU_INVENTORY)
   {
      stm32DrawUiImage(gba_menu_inventory[g_adventure.selection], 0, 0);
      return;
   }
   if (mode == DECEPTUS_MENU_CONTROLS)
   {
      stm32DrawUiImage(gba_menu_controls[0], 0, 0);
      return;
   }
   if (mode == DECEPTUS_MENU_OPTIONS)
   {
      stm32DrawUiImage(gba_menu_options[g_adventure.selection], 0, 0);
      return;
   }
   if (mode == DECEPTUS_MENU_CONFIRM)
   {
      stm32DrawUiImage(gba_menu_confirm[g_adventure.selection], 0, 0);
      return;
   }
   if (mode == DECEPTUS_MENU_EXIT)
   {
      stm32DrawUiImage(gba_menu_exit[0], 0, 0);
      return;
   }
   if (engine->content_error)
   {
      stm32DrawText(18, 2, "CONTENT LIMIT");
      stm32DrawNumber(18, 18, engine->content_error, 2);
      return;
   }
   room = &g_adventure.definition->rooms[g_adventure.campaign.room_index];
   if (g_adventure.prompt < room->interaction_count)
   {
      action = &room->interactions[g_adventure.prompt];
      for (index = 0; index < GBA_UI_PRESENTATIONS; ++index)
      {
         presentation = &gba_ui_presentations[index];
         if (presentation->action != action)
         {
            continue;
         }
         if (g_opening.hud_prompt_action != action)
         {
            g_opening.hud_prompt_action = action;
            g_opening.hud_prompt_start = engine->ticks;
         }
         elapsed = (DeceptusU16)(engine->ticks - g_opening.hud_prompt_start);
         if (elapsed >= 28)
         {
            resource = (DeceptusU16)(presentation->cue_count - 1);
         }
         else
         {
            resource = (DeceptusU16)(elapsed * 5 / 3);
         }
         if (resource >= presentation->cue_count)
         {
            resource = (DeceptusU16)(presentation->cue_count - 1);
         }
         resource = (DeceptusU16)(resource + presentation->cue_first);
         stm32DrawCue(
            resource, (DeceptusI16)(presentation->x - g_frame.camera_x - 24), (DeceptusI16)(presentation->y - g_frame.camera_y - 24)
         );
         stm32DrawRoomTitle();
         return;
      }
      column = (DeceptusI16)((deceptusFloor(engine->entities[0].x) - g_frame.camera_x) / 8 - 3);
      if (column < 1)
      {
         column = 1;
      }
      if (column > 20)
      {
         column = 20;
      }
      stm32DrawText(7, (DeceptusU16)column, action->grant_item ? "UP TAKE" : action->cost_item ? "UP USE" : "UP");
   }
   else
   {
      g_opening.hud_prompt_action = 0;
      x = deceptusFloor(engine->entities[0].x);
      y = deceptusFloor(engine->entities[0].y);
      for (index = 0; index < engine->mechanisms.count; ++index)
      {
         definition = &engine->mechanisms.definitions[index];
         if (definition->kind == DECEPTUS_MECH_LEVER && x + 8 > definition->bounds.x &&
             x - 8 < (DeceptusI16)(definition->bounds.x + definition->bounds.width) && y > definition->bounds.y &&
             y - 30 < (DeceptusI16)(definition->bounds.y + definition->bounds.height))
         {
            stm32DrawText(7, 13, "UP");
            break;
         }
      }
   }
   stm32DrawRoomTitle();
}

static void stm32DrawMenuBackdrop(void)
{
   const DeceptusU8 *texture, *map;
   DeceptusU16 y, x, tile, value;
   DeceptusI16 sine, cosine, tx, ty;
   DeceptusI32 bgx, bgy, px, py;

   texture = g_opening.menu_texture;
   map = g_opening.menu_map;
   sine = g_opening.menu_sine[g_opening.menu_angle];
   cosine = g_opening.menu_sine[(g_opening.menu_angle + 1024) & 4095];
   bgx = 16384L - (DeceptusI32)cosine * 120 + (DeceptusI32)sine * 80;
   bgy = 16384L - (DeceptusI32)sine * 120 - (DeceptusI32)cosine * 80;
   for (y = 0; y < STM32_VIEW_HEIGHT; ++y)
   {
      for (x = 0; x < STM32_VIEW_WIDTH; ++x)
      {
         px = ((DeceptusI32)cosine * x - (DeceptusI32)sine * y + bgx) >> 8;
         py = ((DeceptusI32)sine * x + (DeceptusI32)cosine * y + bgy) >> 8;
         tx = (DeceptusI16)(px & 127);
         ty = (DeceptusI16)(py & 127);
         tile = map[(ty >> 3) * 16 + (tx >> 3)];
         value = texture[(DeceptusU32)tile * 64 + (ty & 7) * 8 + (tx & 7)];
         g_view[(DeceptusU32)y * STM32_VIEW_WIDTH + x] = g_opening.menu_palette565[value];
      }
   }
}
static void stm32SwordPrepare(void)
{
   static DeceptusPlayerAnimation animation = DECEPTUS_PLAYER_ANIMATION_INITIALIZER;
   static const DeceptusSwordAnimationDef definition = {
      gba_sword_clips, gba_sword_durations, sizeof(gba_sword_durations), sizeof(gba_sword_clips) / sizeof(gba_sword_clips[0])
   };
   DeceptusDraw appearance, *draw;
   DeceptusU16 index;
   DeceptusU8 result;

   result = deceptusPlayerSwordAppearance(&g_adventure, &animation, &definition, &appearance);
   if (result == DECEPTUS_APPEARANCE_BAD_CONTENT)
   {
      g_adventure.campaign.engine.content_error = 4;
   }
   if (result != DECEPTUS_APPEARANCE_READY)
   {
      return;
   }
   for (index = 0; index < g_frame.count; ++index)
   {
      draw = &g_frame.draws[index];
      if (draw->kind == DECEPTUS_PLAYER || draw->kind == DECEPTUS_PLAYER_SWIM || draw->kind == DECEPTUS_PLAYER_ROPE)
      {
         *draw = appearance;
      }
   }
}

static void stm32HeadtorchPrepare(void)
{
   const GbaHeadtorchPose* pose;
   const DeceptusDraw* body;
   DeceptusDraw helmet, beam;
   DeceptusI16 x, y;
   DeceptusU16 index, player_index;

   if (!deceptusItemHeadtorchEquipped(&g_adventure))
   {
      return;
   }
   pose = 0;
   player_index = 0;
   for (index = 0; index < g_frame.count; ++index)
   {
      body = &g_frame.draws[index];
      if (body->kind == DECEPTUS_PLAYER)
      {
         pose = &gba_headtorch_normal[g_adventure.campaign.engine.entities[0].facing_left][body->frame];
      }
      else if (body->kind == DECEPTUS_PLAYER_SWIM)
      {
         pose = &gba_headtorch_swim[body->frame];
      }
      else if (body->kind == DECEPTUS_PLAYER_SWORD)
      {
         pose = &gba_headtorch_sword[body->frame];
      }
      else if (body->kind == DECEPTUS_PLAYER_ROPE)
      {
         pose = &gba_headtorch_rope[body->frame];
      }
      if (pose)
      {
         player_index = index;
         break;
      }
   }
   if (!pose || !pose->valid)
   {
      return;
   }
   if (g_frame.count + 2 > DECEPTUS_DRAW_CAPACITY)
   {
      g_adventure.campaign.engine.content_error = 4;
      return;
   }
   x = (DeceptusI16)(deceptusFloor(g_adventure.campaign.engine.entities[0].x) - g_frame.camera_x + pose->x);
   y = (DeceptusI16)(deceptusFloor(g_adventure.campaign.engine.entities[0].y) - g_frame.camera_y + pose->y);
   helmet.x = x;
   helmet.y = y;
   helmet.kind = DECEPTUS_HEADTORCH;
   helmet.frame = pose->side;
   helmet.palette = 0;
   helmet.flip_x = 0;
   beam = helmet;
   beam.kind = DECEPTUS_HEADTORCH_BEAM;
   beam.frame = 0;
   beam.x = (DeceptusI16)(beam.x + gba_headtorch_lamp_offsets[pose->side][0] - (pose->side ? 64 : 0));
   beam.y = (DeceptusI16)(beam.y + gba_headtorch_lamp_offsets[pose->side][1] - 16);
   beam.flip_x = pose->side;
   for (index = g_frame.count; index > player_index; --index)
   {
      g_frame.draws[index] = g_frame.draws[index - 1];
   }
   g_frame.draws[player_index] = helmet;
   g_frame.draws[g_frame.count + 1] = beam;
   g_frame.count += 2;
}

static void stm32PresentView(void)
{
   const DeceptusStm32Board* board;
   DeceptusU16* framebuffer;
   DeceptusU16 display_width, display_height, y, x, k, sx, sy, colour, destination;
   DeceptusU32 row_offset;

   board = g_opening.board;
   if (board == 0 || board->framebuffer == 0)
   {
      return;
   }
   framebuffer = board->framebuffer();
   if (framebuffer == 0)
   {
      return;
   }
   display_width = board->width();
   display_height = board->height();
   for (y = 0; y < display_height; ++y)
   {
      for (x = 0; x < display_width && x < STM32_LINE_CAPACITY; ++x)
      {
         g_line[x] = 0;
      }
      if (y >= g_opening.offset_y && y < (DeceptusU16)(g_opening.offset_y + STM32_VIEW_HEIGHT * g_opening.scale))
      {
         sy = (DeceptusU16)((y - g_opening.offset_y) / g_opening.scale);
         if (sy >= STM32_VIEW_HEIGHT)
         {
            sy = STM32_VIEW_HEIGHT - 1;
         }
         for (sx = 0; sx < STM32_VIEW_WIDTH; ++sx)
         {
            colour = g_view[(DeceptusU32)sy * STM32_VIEW_WIDTH + sx];
            destination = (DeceptusU16)(g_opening.offset_x + sx * g_opening.scale);
            for (k = 0; k < g_opening.scale && destination + k < display_width && destination + k < STM32_LINE_CAPACITY; ++k)
            {
               g_line[destination + k] = colour;
            }
         }
      }
      row_offset = (DeceptusU32)y * display_width;
      for (x = 0; x < display_width && x < STM32_LINE_CAPACITY; ++x)
      {
         framebuffer[row_offset + x] = g_line[x];
      }
   }
   if (board->present != 0)
   {
      board->present();
   }
}

static void stm32Render(void)
{
   DeceptusU8 menu_backdrop, dim, mode, level;

   mode = g_adventure.campaign.mode;
   deceptusRender(&g_adventure.campaign.engine, &g_frame);
   stm32SwordPrepare();
   stm32HeadtorchPrepare();
   menu_backdrop = stm32MenuRequested();
   if (menu_backdrop)
   {
      g_opening.menu_angle = (DeceptusU16)((g_opening.menu_angle + 3) & 4095);
      stm32DrawMenuBackdrop();
      stm32DrawHud();
      stm32PresentView();
      return;
   }
   stm32UpdateAnimations();
   level = thunderstormLevel(&g_adventure.thunderstorm);
   if (level != g_opening.storm_level)
   {
      stm32PaletteRebuild(level);
      g_opening.storm_level = level;
   }
   dim = (DeceptusU8)(g_adventure.campaign.engine.paused || (mode != DECEPTUS_CAMPAIGN_PLAYING && mode != DECEPTUS_NOTIFICATION));
   stm32DrawBackground(&g_frame, dim);
   stm32BuildSprites();
   stm32DrawSprites();
   stm32DrawForeground(&g_frame, dim);
   stm32DrawHud();
   stm32PresentView();
}

const DeceptusAdventure* deceptusStm32OpeningGame(void)
{
   return &g_adventure;
}

void deceptusStm32OpeningInit(const DeceptusStm32Board* board, const DeceptusU8* data, DeceptusU8* scratch)
{
   const Stm32OpeningData* opening;
   DeceptusVideoCaps video;
   DeceptusU32 shared_end, room_base;
   DeceptusU8* background_base;
   DeceptusU16 index, width, height, word, red, green, blue, colour;

   if (board == 0 || data == 0 || scratch == 0)
   {
      return;
   }
   board->init();
   opening = &deceptusStm32OpeningData;
   g_opening.board = board;
   g_opening.blob = data;
   g_opening.scratch = scratch;
   g_opening.shared = scratch;
   shared_end = opening->areas[0].palette_offset;
   stm32Copy(data, scratch, shared_end);
   room_base = shared_end + 15UL;
   room_base &= ~15UL;
   g_opening.room = scratch + room_base;
   g_opening.room_palette = g_opening.room;
   g_opening.room_patterns = g_opening.room + 512UL;
   g_opening.room_cells = g_opening.room_patterns + STM32_MAX_PATTERN_BYTES;
   g_opening.room_foreground_cells = g_opening.room_cells + STM32_MAX_CELL_BYTES;
   g_opening.room_animation_cells = g_opening.room_foreground_cells + STM32_MAX_CELL_BYTES;
   g_opening.room_animation_durations = g_opening.room_animation_cells + STM32_MAX_ANIMATION_CELL_BYTES;
   background_base = g_opening.room + STM32_ROOM_SCRATCH_BYTES;
   g_opening.room_background = background_base;
   g_opening.room_foreground = background_base + STM32_MAX_ROOM_PIXELS;
   g_opening.mechanism_table = (const GbaMechanismResource*)(scratch + opening->mechanisms_table_offset);
   g_opening.actors_palette = (const DeceptusU16*)(scratch + opening->actors_palette_offset);
   g_opening.actors_frames = scratch + opening->actors_offset;
   g_opening.mechanism_palettes = scratch + opening->mechanisms_palette_offset;
   g_opening.mechanism_frames = scratch + opening->mechanisms_offset;
   g_opening.ui = scratch + opening->ui_offset;
   g_opening.font = scratch + opening->font_offset;
   g_opening.menu_texture = scratch + opening->menu_texture_offset;
   g_opening.menu_map = scratch + opening->menu_map_offset;
   g_opening.menu_sine = (const DeceptusI16*)(scratch + opening->menu_sine_offset);
   for (index = 0; index < 256; ++index)
   {
      word = stm32ReadU16(scratch + opening->actors_palette_offset + index * 2);
      g_opening.actor_palette565[index] = stm32Rgb555To565(word);
      word = stm32ReadU16(scratch + opening->menu_palette_offset + index * 2);
      red = word & 31;
      green = (word >> 5) & 31;
      blue = (word >> 10) & 31;
      red = (DeceptusU16)(red - red * 7 / 16);
      green = (DeceptusU16)(green - green * 7 / 16);
      blue = (DeceptusU16)(blue - blue * 7 / 16);
      colour = (DeceptusU16)(red | (green << 5) | (blue << 10));
      g_opening.menu_palette565[index] = stm32Rgb555To565(colour);
   }
   width = board->width();
   height = board->height();
   g_opening.scale = (DeceptusU16)(width / STM32_VIEW_WIDTH);
   if (height / STM32_VIEW_HEIGHT < g_opening.scale)
   {
      g_opening.scale = (DeceptusU16)(height / STM32_VIEW_HEIGHT);
   }
   if (g_opening.scale == 0)
   {
      g_opening.scale = 1;
   }
   g_opening.offset_x = (DeceptusU16)((width - STM32_VIEW_WIDTH * g_opening.scale) / 2);
   g_opening.offset_y = (DeceptusU16)((height - STM32_VIEW_HEIGHT * g_opening.scale) / 2);
   video.width = STM32_VIEW_WIDTH;
   video.height = STM32_VIEW_HEIGHT;
   video.max_draws = DECEPTUS_DRAW_CAPACITY;
   deceptusAdventureInit(&g_adventure, &stm32_tutorial_definition, &video);
   g_scenery_flags = deceptusAdventurePresentationFlags(&g_adventure);
   g_opening.menu_angle = 0;
   g_opening.tick_accumulator = 0;
   g_opening.sprite_count = 0;
   g_opening.initialized = 1;
   stm32LoadRoom(0);
   stm32Render();
}

void deceptusStm32OpeningUpdate(DeceptusU16 buttons, DeceptusU32 elapsed_ms)
{
   DeceptusU32 accumulator, ticks;

   if (!g_opening.initialized)
   {
      return;
   }
   if (elapsed_ms > 500)
   {
      elapsed_ms = 500;
   }
   accumulator = g_opening.tick_accumulator + elapsed_ms * DECEPTUS_TICK_HZ;
   ticks = accumulator / STM32_TICK_ACCUMULATOR;
   if (ticks > STM32_MAX_CATCH_UP)
   {
      ticks = STM32_MAX_CATCH_UP;
      accumulator = 0;
   }
   else
   {
      accumulator %= STM32_TICK_ACCUMULATOR;
   }
   g_opening.tick_accumulator = accumulator;
   while (ticks)
   {
      --ticks;
      if (deceptusAdventureTick(&g_adventure, buttons))
      {
         g_scenery_flags = deceptusAdventurePresentationFlags(&g_adventure);
         stm32LoadRoom(g_adventure.campaign.room_index);
         g_opening.tick_accumulator = 0;
         break;
      }
   }
   g_scenery_flags = deceptusAdventurePresentationFlags(&g_adventure);
   stm32Render();
}

#ifdef DECEPTUS_STM32_SIMULATION
void deceptusStm32OpeningSimRoom(DeceptusU8 room)
{
   DeceptusVideoCaps video;
   const DeceptusRoom* room_definition;

   video.width = STM32_VIEW_WIDTH;
   video.height = STM32_VIEW_HEIGHT;
   video.max_draws = DECEPTUS_DRAW_CAPACITY;
   deceptusAdventureInit(&g_adventure, &stm32_tutorial_definition, &video);
   g_adventure.campaign.mode = DECEPTUS_CAMPAIGN_PLAYING;
   g_adventure.campaign.room_index = room;
   room_definition = g_adventure.definition->campaign->rooms[room];
   deceptusInit(&g_adventure.campaign.engine, room_definition, &g_adventure.campaign.video);
   deceptusTick(&g_adventure.campaign.engine, 0);
   g_scenery_flags = deceptusAdventurePresentationFlags(&g_adventure);
   stm32LoadRoom(room);
   stm32Render();
}
#endif

void deceptusStm32OpeningRun(const DeceptusStm32Board* board, const DeceptusU8* data, DeceptusU8* scratch)
{
   DeceptusU32 previous_ms, now_ms, elapsed_ms;

   deceptusStm32OpeningInit(board, data, scratch);
   previous_ms = board->milliseconds();
   for (;;)
   {
      now_ms = board->milliseconds();
      elapsed_ms = now_ms - previous_ms;
      previous_ms = now_ms;
      deceptusStm32OpeningUpdate(board->buttons(), elapsed_ms);
   }
}
