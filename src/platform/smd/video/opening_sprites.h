/* logical source frames mapped to bounded Mega Drive sprites and palette banks. */
#include <genesis.h>
#include "deceptus/appearance.h"
#include "deceptus/enemies.h"
#include "deceptus/ropelink.h"
#include "opening_video.h"
#include "ropepieces.h"
#include "smd_headtorch_resources.h"
#include "smd_sword_resources.h"

#define SMD_OBJ_REQUESTS 96
#define SMD_OBJ_PIECES SMD_OBJECT_SLOTS

typedef struct SmdObjRequest
{
   DeceptusU16 resource;
   DeceptusI16 x, y;
   DeceptusU8 flip, priority;
} SmdObjRequest;

typedef struct SmdObjSlot
{
   DeceptusU16 resource;
   DeceptusU8 piece, valid, used, held, pending, next;
} SmdObjSlot;

static SmdObjRequest smd_obj_requests[SMD_OBJ_REQUESTS];
/* a request with this resource stands for a run of rope links: its x is the first of them in
   smd_rope_links and its y how many. a link is one 16x16 piece, as if it were a request of its own. */
#define SMD_OBJ_ROPE_LINKS 65535U
#define SMD_ROPE_LINKS 64
typedef struct SmdRopeLink
{
   DeceptusU16 resource;
   DeceptusI16 x, y;
} SmdRopeLink;
static SmdRopeLink smd_rope_links[SMD_ROPE_LINKS];
static DeceptusU16 smd_rope_link_count, smd_rope_link_runs;
static DeceptusU16 smd_obj_active_resources[SMD_OBJ_REQUESTS];
static SmdObjSlot smd_obj_slots[SMD_OBJ_PIECES];
static DeceptusU8 smd_obj_heads[SMD_SPRITE_RESOURCE_COUNT], smd_obj_epochs[SMD_SPRITE_RESOURCE_COUNT];
static DeceptusU8 smd_obj_epoch;
static DeceptusU8 smd_obj_piece_links[64];
static DeceptusU16 smd_obj_unused, smd_obj_free_cursor;
/* slots whose tiles still have to be sent. kept as a count so that measuring the upload and the
   usual case of nothing to preload do not scan all 64 slots every presentation. */
static DeceptusU16 smd_obj_pending_count;
static union
{
   struct
   {
      DeceptusI8 objects[225];
      DeceptusI16 slivers[225];
   } ranges;
   struct
   {
      DeceptusU8 lines[224], slivers[224];
   } reference;
} smd_obj_budget;
#define smd_obj_lines smd_obj_budget.reference.lines
#define smd_obj_slivers smd_obj_budget.reference.slivers
static DeceptusU8 smd_obj_fast_budget;
/* lines touched by the fast budget, so the fit check skips the empty part of the screen. */
static DeceptusI16 smd_obj_budget_top, smd_obj_budget_bottom;
/* all slivers entered in the fast budget: no line can hold more than all objects and slivers. */
static DeceptusU16 smd_obj_budget_slivers;
static DeceptusU16 smd_obj_request_count, smd_obj_count;
static DeceptusU8 smd_sprite_overflow, smd_sprite_room_load, smd_sprite_blank;
static DeceptusU8 smd_sprite_initialized;
static DeceptusU16 smd_sprite_upload_bytes;

/* the inventory's item picture is drawn above the menu's high-priority tiles; the other sprites
 * stay below high-priority tiles. */
#define SMD_PRIORITY_ABOVE_PLANES 3

static void smdObjAdd(DeceptusU16 resource, DeceptusI16 x, DeceptusI16 y, DeceptusU8 flip, DeceptusU8 priority)
{
   const SmdSpriteResource* entry;
   SmdObjRequest* request;
   if (resource >= SMD_SPRITE_RESOURCE_COUNT)
   {
      smd_sprite_overflow = 1;
      return;
   }
   entry = &smd_sprite_resources[resource];
   x += entry->trim_x;
   y += entry->trim_y;
   if (x >= 320 || y >= 224 || x + entry->columns * 16 <= 0 || y + entry->rows * 16 <= 0)
   {
      return;
   }
   if (smd_obj_request_count >= SMD_OBJ_REQUESTS || entry->columns * entry->rows > 64)
   {
      smd_sprite_overflow = 1;
      return;
   }
   request = &smd_obj_requests[smd_obj_request_count++];
   request->resource = resource;
   request->x = x;
   request->y = y;
   request->flip = flip;
   request->priority = priority;
}

/* a frame's hardware objects relative to its position, as the last wholly on-screen request of
   that frame and flip produced them. while none of the frame's slots is reused, a later request of
   that frame and flip copies them with its position added instead of looking up and placing every
   piece; at a screen edge the objects smdObjEmitRequest would skip are left out. */
#define SMD_OBJ_SHAPES 8
#define SMD_OBJ_SHAPE_OBJECTS 12
#define SMD_OBJ_SHAPE_ROWS 6
#define SMD_OBJ_SHAPE_NONE 65535U
/* offsets are bytes because work memory is nearly full: the library's heap and the stack live
   in what the game leaves free. frames whose objects lie further out are not kept. */
typedef struct SmdObjShapeObject
{
   DeceptusU16 attributes;
   DeceptusI8 y, x;
} SmdObjShapeObject;
typedef struct SmdObjShapeRow
{
   DeceptusI8 y;
   DeceptusU8 height, objects, slivers;
} SmdObjShapeRow;
typedef struct SmdObjShape
{
   DeceptusU16 resource, stamp;
   DeceptusU8 flip, object_count, row_count;
   DeceptusU8 sizes[SMD_OBJ_SHAPE_OBJECTS];
   SmdObjShapeObject objects[SMD_OBJ_SHAPE_OBJECTS];
   SmdObjShapeRow rows[SMD_OBJ_SHAPE_ROWS];
} SmdObjShape;
static SmdObjShape smd_obj_shapes[SMD_OBJ_SHAPES];
static DeceptusU16 smd_obj_shape_stamp;

/* the kept shape of a frame and flip, or 0. */
static SmdObjShape* smdObjShapeFind(DeceptusU16 resource, DeceptusU16 flip)
{
   SmdObjShape* shape;
   for (shape = smd_obj_shapes; shape < smd_obj_shapes + SMD_OBJ_SHAPES; ++shape)
   {
      if ((shape->resource == resource) && (shape->flip == flip))
      {
         return shape;
      }
   }
   return 0;
}

static void smdObjShapesReset(void)
{
   DeceptusU16 index;
   for (index = 0; index < SMD_OBJ_SHAPES; ++index)
   {
      smd_obj_shapes[index].resource = SMD_OBJ_SHAPE_NONE;
   }
}

static void smdObjShapeForget(DeceptusU16 resource)
{
   SmdObjShape* shape;
   for (shape = smd_obj_shapes; shape < smd_obj_shapes + SMD_OBJ_SHAPES; ++shape)
   {
      if (shape->resource == resource)
      {
         shape->resource = SMD_OBJ_SHAPE_NONE;
      }
   }
}

static DeceptusU16 smdObjTile(DeceptusU16 slot)
{
   return SMD_OBJECT_FIRST + slot * SMD_OBJECT_TILES_PER_SLOT;
}

/* out of line: a miss is rare, and inlined it took registers from the per-piece loop. */
static DeceptusU16 __attribute__((noinline)) smdObjSlotFor(DeceptusU16 resource, DeceptusU8 piece)
{
   DeceptusU16 index;
   DeceptusU8 link, previous;
   SmdObjSlot* slot;
   for (link = smd_obj_heads[resource]; link; link = slot->next)
   {
      slot = &smd_obj_slots[link - 1];
      if (slot->piece == piece)
      {
         slot->used = 1;
         return link - 1;
      }
   }
   if (smd_obj_unused < SMD_OBJ_PIECES)
   {
      index = smd_obj_unused++;
   }
   else
   {
      for (index = smd_obj_free_cursor; index < SMD_OBJ_PIECES; ++index)
      {
         slot = &smd_obj_slots[index];
         if (!slot->used && !slot->held)
         {
            break;
         }
      }
      smd_obj_free_cursor = index < SMD_OBJ_PIECES ? index + 1 : SMD_OBJ_PIECES;
   }
   if (index >= SMD_OBJ_PIECES)
   {
      /* explicit pressure fallback: never overwrite displayed tiles unblanked. */
      smd_sprite_blank = 1;
      for (index = 0; index < SMD_OBJ_PIECES && smd_obj_slots[index].used; ++index)
      {
      }
   }
   if (index >= SMD_OBJ_PIECES)
   {
      smd_sprite_overflow = 1;
      return 65535;
   }
   slot = &smd_obj_slots[index];
   if (slot->valid)
   {
      smdObjShapeForget(slot->resource);
      previous = 0;
      link = smd_obj_heads[slot->resource];
      while (link && link != index + 1)
      {
         previous = link;
         link = smd_obj_slots[link - 1].next;
      }
      if (previous)
      {
         smd_obj_slots[previous - 1].next = slot->next;
      }
      else
      {
         smd_obj_heads[slot->resource] = slot->next;
      }
   }
   slot->resource = resource;
   slot->piece = piece;
   if (!slot->pending)
   {
      ++smd_obj_pending_count;
   }
   slot->valid = slot->used = slot->pending = 1;
   slot->next = smd_obj_heads[resource];
   smd_obj_heads[resource] = (DeceptusU8)(index + 1);
   return index;
}

static void smdObjResetCache(void)
{
   memset(smd_obj_slots, 0, sizeof(smd_obj_slots));
   memset(smd_obj_heads, 0, sizeof(smd_obj_heads));
   smd_obj_unused = smd_obj_free_cursor = 0;
   smd_obj_pending_count = 0;
   smdObjShapesReset();
}

/* the same fields VDP_setSpriteFull writes, without an out-of-line library call per object. */
static void smdObjHardware(DeceptusU16 index, DeceptusI16 x, DeceptusI16 y, DeceptusU8 size, DeceptusU16 attributes)
{
   VDPSprite* sprite;
   sprite = &vdpSpriteCache[index];
   sprite->y = y + 0x80;
   sprite->size = size;
   sprite->link = (DeceptusU8)(index + 1);
   sprite->attribut = attributes;
   sprite->x = x + 0x80;
}

static void smdObjPiece(
   DeceptusI16 x,
   DeceptusI16 y,
   DeceptusU16 tile,
   DeceptusU8 palette,
   DeceptusU8 flip,
   DeceptusU8 width,
   DeceptusU8 height
)
{
   DeceptusI16 top, bottom, line;
   DeceptusU8 slivers;
   if (x <= -(DeceptusI16)width || x >= 320 || y <= -(DeceptusI16)height || y >= 224)
   {
      return;
   }
   top = y < 0 ? 0 : y;
   bottom = y + height > 224 ? 224 : y + height;
   if (smd_obj_count >= 80)
   {
      smd_sprite_overflow = 1;
      return;
   }
   slivers = width >> 3;
   if (smd_obj_fast_budget)
   {
      if (top < smd_obj_budget_top)
      {
         smd_obj_budget_top = top;
      }
      if (bottom > smd_obj_budget_bottom)
      {
         smd_obj_budget_bottom = bottom;
      }
      ++smd_obj_budget.ranges.objects[top];
      --smd_obj_budget.ranges.objects[bottom];
      smd_obj_budget.ranges.slivers[top] += slivers;
      smd_obj_budget.ranges.slivers[bottom] -= slivers;
      smd_obj_budget_slivers += slivers;
   }
   else
   {
      for (line = top; line < bottom; ++line)
      {
         if (smd_obj_lines[line] >= 20 || smd_obj_slivers[line] + slivers > 40)
         {
            smd_sprite_overflow = 1;
            return;
         }
      }
      for (line = top; line < bottom; ++line)
      {
         ++smd_obj_lines[line];
         smd_obj_slivers[line] += slivers;
      }
   }
   smdObjHardware(smd_obj_count, x, y, SPRITE_SIZE(slivers, height >> 3), TILE_ATTR_FULL(palette, 0, 0, flip, tile));
   ++smd_obj_count;
}

/* out of line: only the exact-budget pass uses it per piece, and inlined into the request
   emitter it took registers from the fast pass. */
static void __attribute__((noinline)) smdObjQuads(
   DeceptusI16 x,
   DeceptusI16 y,
   DeceptusU16 tile,
   DeceptusU8 palette,
   DeceptusU8 flip,
   DeceptusU8 quads
)
{
   DeceptusU8 column, bits, fits;
   DeceptusI16 px, line, top, bottom;
   fits = 0;
   if ((quads & 5) && (quads & 10))
   {
      fits = 1;
      top = y < 0 ? 0 : y;
      bottom = y + 16 > 224 ? 224 : y + 16;
      for (line = top; !smd_obj_fast_budget && line < bottom; ++line)
      {
         if (smd_obj_lines[line] >= 20 || smd_obj_slivers[line] > 38)
         {
            fits = 0;
            break;
         }
      }
   }
   /* transparent quadrants may share one larger obj when its fetch budget fits. */
   if (quads == 15 || fits)
   {
      smdObjPiece(x, y, tile, palette, flip, 16, 16);
      return;
   }
   for (column = 0; column < 2; ++column)
   {
      bits = (quads >> column) & 5;
      px = x + (flip ? 1 - column : column) * 8;
      if (bits == 5)
      {
         smdObjPiece(px, y, tile + column * 2, palette, flip, 8, 16);
      }
      else
      {
         if (bits & 1)
         {
            smdObjPiece(px, y, tile + column * 2, palette, flip, 8, 8);
         }
         if (bits & 4)
         {
            smdObjPiece(px, y + 8, tile + column * 2 + 1, palette, flip, 8, 8);
         }
      }
   }
}

/* the fast budget's line counts for objects of one height that start on the same line. the
   difference arrays add up in any order, so a row of whole pieces is entered once. */
static void smdObjBudgetAdd(DeceptusI16 y, DeceptusI16 height, DeceptusU16 objects, DeceptusU16 slivers)
{
   DeceptusI16 top, bottom;
   top = y < 0 ? 0 : y;
   bottom = y + height > 224 ? 224 : y + height;
   if (top < smd_obj_budget_top)
   {
      smd_obj_budget_top = top;
   }
   if (bottom > smd_obj_budget_bottom)
   {
      smd_obj_budget_bottom = bottom;
   }
   smd_obj_budget.ranges.objects[top] += objects;
   smd_obj_budget.ranges.objects[bottom] -= objects;
   smd_obj_budget.ranges.slivers[top] += slivers;
   smd_obj_budget.ranges.slivers[bottom] -= slivers;
   smd_obj_budget_slivers += slivers;
}

/* smdObjQuads under the fast budget for a piece that cannot be one 16x16 object: each 8-pixel
   column becomes an 8x16 or 8x8 object, as smdObjPiece would place it, without its seven
   stacked arguments and per-call checks. returns the new object count. */
static DeceptusU16 smdObjSplit(DeceptusU16 count, DeceptusI16 x, DeceptusI16 y, DeceptusU16 attributes, DeceptusU16 quads)
{
   DeceptusU16 column, bits, flip;
   DeceptusI16 px, py, height;
   flip = attributes & 0x800;
   for (column = 0; column < 2; ++column)
   {
      bits = (quads >> column) & 5;
      if (!bits)
      {
         continue;
      }
      px = x + (flip ? 1 - column : column) * 8;
      py = bits == 4 ? y + 8 : y;
      height = bits == 5 ? 16 : 8;
      if (px <= -8 || px >= 320 || py <= -height || py >= 224)
      {
         continue;
      }
      if (count >= 80)
      {
         smd_sprite_overflow = 1;
         continue;
      }
      smdObjBudgetAdd(py, height, 1, 1);
      smdObjHardware(count, px, py, SPRITE_SIZE(1, height >> 3), attributes + column * 2 + (bits == 4));
      ++count;
   }
   return count;
}

static DeceptusU8 smdObjAppearance(void* context, const DeceptusSpriteAppearance* sprite)
{
   static const DeceptusU16 first[DECEPTUS_SPRITE_FAMILY_COUNT] = {
      SMD_ACTOR_FIRST,
      SMD_LEVER_FIRST,
      SMD_SPIKES_FIRST,
      SMD_BLOCK_FIRST,
      SMD_COLLAPSE_FIRST,
      SMD_RAT_FIRST,
      SMD_TRAP_FIRST,
      SMD_MUZZLE_FIRST,
      SMD_ARROW_FIRST,
      SMD_SWIM_FIRST,
      SMD_BLOB_FIRST,
      SMD_SPLASH_FIRST,
      SMD_SWORD_FIRST,
      SMD_CANNON_FIRST,
      SMD_CANNONBALL_FIRST,
      SMD_IRON_DOOR_FIRST,
      SMD_WOODEN_PLANKS_FIRST,
      SMD_HEADTORCH_FIRST,
      SMD_HEADTORCH_BEAM_FIRST,
      SMD_ORB_FIRST,
      SMD_FROG_BLUE_FIRST,
      SMD_BLUE_FIREBALL_FIRST,
      SMD_GRAB_ROPE_FIRST,
      SMD_PLAYER_ROPE_FIRST,
      SMD_MOVEABLE_BOX_FIRST,
      SMD_CRUSHER_FIRST,
      SMD_FLOOR_SPIKES_FIRST,
      SMD_SPIKE_BALL_FIRST,
      SMD_CHECKPOINT_CLOCK_FIRST,
      SMD_ROPE_LINK_FIRST,
      SMD_ITEM_ICON_FIRST,
      SMD_EXTRA_HEART_FIRST
   };
   (void)context;
   if (sprite->family >= DECEPTUS_SPRITE_FAMILY_COUNT)
   {
      return 0;
   }
   smdObjAdd(
      first[sprite->family] + sprite->frame,
      sprite->x,
      sprite->y,
      sprite->flip_x,
      sprite->family == SPRITE_ITEM_ICON ? SMD_PRIORITY_ABOVE_PLANES : 2
   );
   return 1;
}

/* index a resource's resident pieces once per request; walking the slot list for every piece
   made large frames quadratic. slots of active resources are protected by the caller, so the
   table stays valid while misses allocate. */
static void smdObjLinkPieces(DeceptusU16 resource, DeceptusU8 enable)
{
   DeceptusU16 link;
   for (link = smd_obj_heads[resource]; link; link = smd_obj_slots[link - 1].next)
   {
      smd_obj_piece_links[smd_obj_slots[link - 1].piece] = enable ? (DeceptusU8)link : 0;
   }
}

/* the slot holding a visible piece's tiles, allocating it on a miss; 65535 when none is free. */
static DeceptusU16 smdObjPieceSlot(DeceptusU16 resource, DeceptusU16 piece)
{
   DeceptusU16 link;
   link = smd_obj_piece_links[piece];
   if (link)
   {
      smd_obj_slots[link - 1].used = 1;
      return link - 1;
   }
   return smdObjSlotFor(resource, (DeceptusU8)piece);
}

/* one request's visible pieces under the fast budget, the common pass. timing sections with the
   V counter showed that a piece cost the 68000 well over a thousand cycles in bookkeeping rather
   than in one expensive step: byte counters re-extended for every index, globals re-read per
   piece, values spilled to the stack because the exact-budget path shared the loop, and every
   partial piece going through smdObjQuads and smdObjPiece with seven stacked arguments each.
   this loop walks word counters, keeps the object count local, enters the budget once per row
   of whole pieces and splits partial pieces inline. */
static void __attribute__((noinline)) smdObjEmitRequest(const SmdObjRequest* request)
{
   const DeceptusU8* quad_row;
   DeceptusU16 resource, slot, attributes, count, quads, row_pieces;
   DeceptusU16 row, column, rows, columns, piece;
   DeceptusI16 x, y, first_x, step;
   resource = request->resource;
   rows = smd_sprite_resources[resource].rows;
   columns = smd_sprite_resources[resource].columns;
   quad_row = smd_sprite_quads + smd_sprite_quad_offsets[resource];
   count = smd_obj_count;
   attributes =
      TILE_ATTR_FULL(smd_sprite_resources[resource].palette_bank, request->priority == SMD_PRIORITY_ABOVE_PLANES, 0, request->flip, 0);
   smdObjLinkPieces(resource, 1);
   step = request->flip ? -16 : 16;
   first_x = request->flip ? request->x + (columns - 1) * 16 : request->x;
   for (row = 0, y = request->y; row < rows; ++row, y += 16, quad_row += columns)
   {
      if (y <= -16 || y >= 224)
      {
         continue;
      }
      row_pieces = 0;
      piece = row * columns;
      for (column = 0, x = first_x; column < columns; ++column, x += step)
      {
         /* the converter sets a piece's opaque bit exactly when it has an occupied quadrant. */
         quads = quad_row[column];
         if (!quads || x <= -16 || x >= 320)
         {
            continue;
         }
         slot = smdObjPieceSlot(resource, piece + column);
         if (slot == 65535)
         {
            continue;
         }
         if (quads == 15 || ((quads & 5) && (quads & 10)))
         {
            /* transparent quadrants may share one larger obj under the fast budget. */
            if (count >= 80)
            {
               smd_sprite_overflow = 1;
               continue;
            }
            smdObjHardware(count, x, y, SPRITE_SIZE(2, 2), attributes | smdObjTile(slot));
            ++count;
            ++row_pieces;
         }
         else
         {
            count = smdObjSplit(count, x, y, attributes | smdObjTile(slot), quads);
         }
      }
      if (row_pieces)
      {
         smdObjBudgetAdd(y, 16, row_pieces, row_pieces * 2);
      }
   }
   smd_obj_count = count;
   smdObjLinkPieces(resource, 0);
}

/* a request no piece of which is culled at the screen edges. */
static DeceptusU8 smdObjWhollyVisible(const SmdObjRequest* request)
{
   const SmdSpriteResource* resource;
   resource = &smd_sprite_resources[request->resource];
   return (request->x >= 0) && (request->y >= 0) && (request->x + resource->columns * 16 <= 320) &&
          (request->y + resource->rows * 16 <= 224);
}

/* keeps the objects smdObjEmitRequest placed from index first on, relative to the request. */
static void smdObjShapeRecord(const SmdObjRequest* request, DeceptusU16 first)
{
   SmdObjShape* shape;
   const VDPSprite* sprite;
   SmdObjShapeObject* object;
   SmdObjShapeRow* row;
   DeceptusU16 index, count, height, slivers;
   DeceptusI16 x, y;
   count = smd_obj_count - first;
   if (count > SMD_OBJ_SHAPE_OBJECTS)
   {
      return;
   }
   /* the shape used longest ago makes room. */
   shape = smd_obj_shapes;
   for (index = 1; index < SMD_OBJ_SHAPES; ++index)
   {
      if ((DeceptusU16)(smd_obj_shape_stamp - smd_obj_shapes[index].stamp) > (DeceptusU16)(smd_obj_shape_stamp - shape->stamp))
      {
         shape = &smd_obj_shapes[index];
      }
   }
   shape->resource = SMD_OBJ_SHAPE_NONE;
   shape->stamp = smd_obj_shape_stamp++;
   shape->row_count = 0;
   for (index = 0; index < count; ++index)
   {
      sprite = &vdpSpriteCache[first + index];
      x = (DeceptusI16)(sprite->x - 0x80 - request->x);
      y = (DeceptusI16)(sprite->y - 0x80 - request->y);
      if ((x < -128) || (x > 127) || (y < -128) || (y > 127))
      {
         return;
      }
      object = &shape->objects[index];
      object->attributes = sprite->attribut & 0x7fff;
      object->y = (DeceptusI8)y;
      object->x = (DeceptusI8)x;
      shape->sizes[index] = sprite->size;
      /* the budget counts a 16x16 object as two slivers and a split column as one. */
      height = ((sprite->size & 3) + 1) * 8;
      slivers = sprite->size == SPRITE_SIZE(2, 2) ? 2 : 1;
      for (row = shape->rows; row < shape->rows + shape->row_count; ++row)
      {
         if ((row->y == object->y) && (row->height == height))
         {
            break;
         }
      }
      if (row == shape->rows + shape->row_count)
      {
         if (shape->row_count == SMD_OBJ_SHAPE_ROWS)
         {
            return;
         }
         ++shape->row_count;
         row->y = object->y;
         row->height = (DeceptusU8)height;
         row->objects = row->slivers = 0;
      }
      ++row->objects;
      row->slivers += slivers;
   }
   shape->object_count = (DeceptusU8)count;
   shape->flip = request->flip;
   shape->resource = request->resource;
}

/* places a request from its frame's kept shape; 0 when there is none to use. */
static DeceptusU8 smdObjEmitShape(const SmdObjRequest* request)
{
   SmdObjShape* shape;
   const SmdObjShapeObject* object;
   const SmdObjShapeRow* row;
   const DeceptusU8* size;
   VDPSprite* sprite;
   DeceptusU16 count, priority, index;
   DeceptusI16 x, y;
   shape = smdObjShapeFind(request->resource, request->flip);
   count = smd_obj_count;
   if (!shape || (count + shape->object_count > 80))
   {
      return 0;
   }
   shape->stamp = smd_obj_shape_stamp++;
   x = request->x + 0x80;
   y = request->y + 0x80;
   priority = request->priority == SMD_PRIORITY_ABOVE_PLANES ? 0x8000 : 0;
   sprite = &vdpSpriteCache[count];
   object = shape->objects;
   size = shape->sizes;
   for (index = shape->object_count; index; --index, ++object, ++sprite)
   {
      sprite->y = y + object->y;
      sprite->size = *size++;
      sprite->link = (DeceptusU8)++count;
      sprite->attribut = object->attributes | priority;
      sprite->x = x + object->x;
   }
   smd_obj_count = count;
   for (row = shape->rows, index = shape->row_count; index; --index, ++row)
   {
      smdObjBudgetAdd(request->y + row->y, row->height, row->objects, row->slivers);
   }
   return 1;
}

/* smdObjEmitShape for a request that reaches over a screen edge: an object is left out exactly
   when smdObjEmitRequest would skip its piece or column, and enters the budget on its own. */
static DeceptusU8 smdObjEmitShapeClipped(const SmdObjRequest* request)
{
   SmdObjShape* shape;
   const SmdObjShapeObject* object;
   VDPSprite* sprite;
   DeceptusU16 count, priority, index;
   DeceptusU8 size;
   DeceptusI16 x, y, width, height;
   shape = smdObjShapeFind(request->resource, request->flip);
   count = smd_obj_count;
   if (!shape || (count + shape->object_count > 80))
   {
      return 0;
   }
   shape->stamp = smd_obj_shape_stamp++;
   priority = request->priority == SMD_PRIORITY_ABOVE_PLANES ? 0x8000 : 0;
   sprite = &vdpSpriteCache[count];
   object = shape->objects;
   for (index = 0; index < shape->object_count; ++index, ++object)
   {
      x = request->x + object->x;
      y = request->y + object->y;
      size = shape->sizes[index];
      width = (DeceptusI16)((size >> 2) + 1) * 8;
      height = (DeceptusI16)((size & 3) + 1) * 8;
      if ((x <= -width) || (x >= 320) || (y <= -height) || (y >= 224))
      {
         continue;
      }
      smdObjBudgetAdd(y, height, 1, width >> 3);
      sprite->y = y + 0x80;
      sprite->size = size;
      sprite->link = (DeceptusU8)++count;
      sprite->attribut = object->attributes | priority;
      sprite->x = x + 0x80;
      ++sprite;
   }
   smd_obj_count = count;
   return 1;
}

/* smdObjEmitRequest, from the frame's kept shape when there is one. */
static void smdObjEmitRequestShaped(const SmdObjRequest* request)
{
   DeceptusU16 first;
   DeceptusU8 overflow;
   if (!smdObjWhollyVisible(request))
   {
      if (!smdObjEmitShapeClipped(request))
      {
         smdObjEmitRequest(request);
      }
      return;
   }
   if (smdObjEmitShape(request))
   {
      return;
   }
   first = smd_obj_count;
   overflow = smd_sprite_overflow;
   smdObjEmitRequest(request);
   if (!overflow && !smd_sprite_overflow)
   {
      smdObjShapeRecord(request, first);
   }
}

/* smdObjEmitRequest for each link of a run, one piece each: the pieces' slots are found without
   indexing a resource per link, and the links share one pass. */
static void __attribute__((noinline)) smdObjEmitRopeLinks(const SmdObjRequest* request)
{
   const SmdRopeLink *link, *end;
   DeceptusU16 slot, count, quads, attributes;
   count = smd_obj_count;
   for (link = &smd_rope_links[request->x], end = link + request->y; link < end; ++link)
   {
      quads = smd_sprite_quads[smd_sprite_quad_offsets[link->resource]];
      if ((link->y <= -16) || (link->y >= 224) || !quads || (link->x <= -16) || (link->x >= 320))
      {
         continue;
      }
      slot = smdObjSlotFor(link->resource, 0);
      if (slot == 65535)
      {
         continue;
      }
      attributes = TILE_ATTR_FULL(smd_sprite_resources[link->resource].palette_bank, 0, 0, 0, 0) | smdObjTile(slot);
      if (quads == 15 || ((quads & 5) && (quads & 10)))
      {
         if (count >= 80)
         {
            smd_sprite_overflow = 1;
            continue;
         }
         smdObjHardware(count, link->x, link->y, SPRITE_SIZE(2, 2), attributes);
         ++count;
         smdObjBudgetAdd(link->y, 16, 1, 2);
      }
      else
      {
         count = smdObjSplit(count, link->x, link->y, attributes, quads);
      }
   }
   smd_obj_count = count;
}

/* the exact-budget pass, for scenes whose fast packing does not fit: every piece is checked
   line by line through smdObjQuads. kept apart so it does not cost the fast loop registers. */
static void __attribute__((noinline)) smdObjEmitRequestExact(const SmdObjRequest* request)
{
   const DeceptusU8* quad_row;
   DeceptusU16 resource, slot, row, column, rows, columns;
   DeceptusI16 x, y, first_x, step;
   DeceptusU8 palette;
   resource = request->resource;
   rows = smd_sprite_resources[resource].rows;
   columns = smd_sprite_resources[resource].columns;
   palette = smd_sprite_resources[resource].palette_bank;
   quad_row = smd_sprite_quads + smd_sprite_quad_offsets[resource];
   smdObjLinkPieces(resource, 1);
   step = request->flip ? -16 : 16;
   first_x = request->flip ? request->x + (columns - 1) * 16 : request->x;
   for (row = 0, y = request->y; row < rows; ++row, y += 16, quad_row += columns)
   {
      for (column = 0, x = first_x; column < columns; ++column, x += step)
      {
         if (y <= -16 || y >= 224 || !quad_row[column] || x <= -16 || x >= 320)
         {
            continue;
         }
         slot = smdObjPieceSlot(resource, row * columns + column);
         if (slot != 65535)
         {
            smdObjQuads(x, y, smdObjTile(slot), palette, request->flip, quad_row[column]);
         }
      }
   }
   smdObjLinkPieces(resource, 0);
}

static void smdSpritesInit(void)
{
   DeceptusU16 index;
   if (!smd_sprite_initialized)
   {
      smdObjResetCache();
      ropePiecesInit();
      smd_sprite_initialized = 1;
   }
   for (index = 0; index < SMD_OBJ_PIECES; ++index)
   {
      smd_obj_slots[index].used = smd_obj_slots[index].held = 0;
   }
   VDP_resetSprites();
   smd_sprite_room_load = 1;
}

/* a rope hangs still in close to half of the Mausoleum's pictures. the pieces of the last rope drawn
   are kept with the points they were found for: while the points stay the same, so do the pieces. a
   rope longer than the kept pieces is drawn by the shared walk every time. */
#define SMD_ROPE_KEPT_PIECES 32

typedef struct SmdRopePieces
{
   DeceptusFixed node_x[DECEPTUS_GRAB_ROPE_NODES], node_y[DECEPTUS_GRAB_ROPE_NODES];
   RopePiece pieces[SMD_ROPE_KEPT_PIECES];
   DeceptusU8 rope, node_count, count;
   /* 0 until pieces are kept; 2 while the kept pieces overflowed and must not be used. */
   DeceptusU8 state;
} SmdRopePieces;

/* a run of rope links under the current budget: the exact pass takes each link as a request. */
static void smdObjEmitRopeLinksAs(const SmdObjRequest* request)
{
   SmdObjRequest single;
   DeceptusU16 index;
   if (smd_obj_fast_budget)
   {
      smdObjEmitRopeLinks(request);
      return;
   }
   single.flip = 0;
   single.priority = 2;
   for (index = request->x; index < request->x + request->y; ++index)
   {
      single.resource = smd_rope_links[index].resource;
      single.x = smd_rope_links[index].x;
      single.y = smd_rope_links[index].y;
      smdObjEmitRequestExact(&single);
   }
}

static SmdRopePieces smd_rope_pieces;

/* the points of the rope the kept pieces, or their overflow, were found for. */
static DeceptusU8 smdRopeKept(const DeceptusEngine* engine, DeceptusU8 rope)
{
   const DeceptusGrabRope* chain;
   DeceptusU8 node;
   chain = &engine->grab_ropes.ropes[rope];
   if ((smd_rope_pieces.state == 0) || (smd_rope_pieces.rope != rope) || (smd_rope_pieces.node_count != chain->node_count))
   {
      return 0;
   }
   for (node = 0; node < chain->node_count; ++node)
   {
      if ((smd_rope_pieces.node_x[node] != chain->x[node]) || (smd_rope_pieces.node_y[node] != chain->y[node]))
      {
         return 0;
      }
   }
   return 1;
}

/* the kept pieces as smdObjAdd would request them, in one request for the run: what smdObjAdd
   drops off screen is left out, and once the requests would have run out the rest are dropped as
   well. the rope comes last in a presentation's sprites, so no request after it is affected. returns 0, with nothing added, when the links
   do not fit smd_rope_links. */
static DeceptusU8 smdRopeLinksAdd(const DeceptusEngine* engine)
{
   const RopePiece* kept;
   const SmdSpriteResource* entry;
   SmdRopeLink* link;
   SmdObjRequest* request;
   DeceptusU16 index, first, resource, requests;
   DeceptusI16 x, y;
   /* the requests taken so far had every earlier link been a request of its own. */
   requests = smd_obj_request_count - smd_rope_link_runs + smd_rope_link_count;
   if ((smd_rope_link_count + smd_rope_pieces.count > SMD_ROPE_LINKS) || (smd_obj_request_count >= SMD_OBJ_REQUESTS))
   {
      return 0;
   }
   first = smd_rope_link_count;
   link = &smd_rope_links[first];
   for (index = 0, kept = smd_rope_pieces.pieces; index < smd_rope_pieces.count; ++index, ++kept)
   {
      resource = SMD_ROPE_LINK_FIRST + kept->frame;
      entry = &smd_sprite_resources[resource];
      x = (DeceptusI16)(kept->x - engine->camera_x + entry->trim_x);
      y = (DeceptusI16)(kept->y - engine->camera_y + entry->trim_y);
      if (x >= 320 || y >= 224 || x + 16 <= 0 || y + 16 <= 0)
      {
         continue;
      }
      /* each link would have taken a request of its own; the run's request is the first of them. */
      if (requests + (link - &smd_rope_links[first]) >= SMD_OBJ_REQUESTS)
      {
         smd_sprite_overflow = 1;
         break;
      }
      link->resource = resource;
      link->x = x;
      link->y = y;
      ++link;
   }
   if (link == &smd_rope_links[first])
   {
      return 1;
   }
   smd_rope_link_count = (DeceptusU16)(link - smd_rope_links);
   ++smd_rope_link_runs;
   request = &smd_obj_requests[smd_obj_request_count++];
   request->resource = SMD_OBJ_ROPE_LINKS;
   request->x = (DeceptusI16)first;
   request->y = (DeceptusI16)(smd_rope_link_count - first);
   request->flip = 0;
   request->priority = 2;
   return 1;
}

static DeceptusU8 smdRopePieces(const DeceptusEngine* engine, DeceptusU8 rope, DeceptusSpriteEmitter emit, void* context)
{
   const DeceptusGrabRope* chain;
   const RopePiece* kept;
   DeceptusSpriteAppearance piece;
   DeceptusU8 index;
   if (!smdRopeKept(engine, rope))
   {
      chain = &engine->grab_ropes.ropes[rope];
      memcpy(smd_rope_pieces.node_x, chain->x, sizeof(chain->x));
      memcpy(smd_rope_pieces.node_y, chain->y, sizeof(chain->y));
      smd_rope_pieces.node_count = chain->node_count;
      smd_rope_pieces.rope = rope;
      smd_rope_pieces.count = ropePiecesFind(chain, smd_rope_pieces.pieces, SMD_ROPE_KEPT_PIECES);
      smd_rope_pieces.state = (smd_rope_pieces.count <= SMD_ROPE_KEPT_PIECES) ? 1 : 2;
   }
   if (smd_rope_pieces.state != 1)
   {
      return emitRopePieces(engine, rope, emit, context);
   }
   if ((emit == smdObjAppearance) && smdRopeLinksAdd(engine))
   {
      return 1;
   }
   piece.family = SPRITE_ROPE_LINK;
   piece.flip_x = 0;
   for (index = 0, kept = smd_rope_pieces.pieces; index < smd_rope_pieces.count; ++index, ++kept)
   {
      piece.x = (DeceptusI16)(kept->x - engine->camera_x);
      piece.y = (DeceptusI16)(kept->y - engine->camera_y);
      piece.frame = kept->frame;
      if (!emit(context, &piece))
      {
         return 0;
      }
   }
   return 1;
}

static DeceptusU8 smdRopeSprites(const DeceptusEngine* engine, DeceptusSpriteEmitter emit, void* context)
{
   DeceptusU8 rope;
   for (rope = 0; rope < engine->grab_ropes.count; ++rope)
   {
      if (isRopeOnScreen(engine, rope) && !smdRopePieces(engine, rope, emit, context))
      {
         return 0;
      }
   }
   return 1;
}

static void smdSpritesPreparePass(const DeceptusAdventure* game, const DeceptusFrame* frame)
{
   DeceptusU16 index, other, resource, active_count;
   DeceptusU8 link;
   static DeceptusPlayerAnimation animation = DECEPTUS_PLAYER_ANIMATION_INITIALIZER;
   static const DeceptusAppearanceDef appearance = {
      {smd_sword_clips, smd_sword_durations, sizeof(smd_sword_durations), sizeof(smd_sword_clips) / sizeof(smd_sword_clips[0])},
      smd_headtorch_normal,
      smd_headtorch_swim,
      smd_headtorch_rope,
      smd_headtorch_sword,
      smd_headtorch_lamp_offsets,
      smdRopeSprites
   };
   smd_obj_request_count = smd_obj_count = 0;
   smd_rope_link_count = smd_rope_link_runs = 0;
   smd_sprite_overflow = smd_sprite_blank = 0;
   smd_obj_free_cursor = 0;
   memset(&smd_obj_budget, 0, sizeof(smd_obj_budget));
   smd_obj_budget_top = 224;
   smd_obj_budget_bottom = 0;
   smd_obj_budget_slivers = 0;
   for (index = 0; index < SMD_OBJ_PIECES; ++index)
   {
      smd_obj_slots[index].used = 0;
   }
   if (!deceptusAppearanceVisit(game, frame, &appearance, &animation, smdObjAppearance, 0))
   {
      smd_sprite_overflow = 1;
   }
   /* protect all existing frames needed later in this presentation. */
   active_count = 0;
   if (!++smd_obj_epoch)
   {
      memset(smd_obj_epochs, 0, sizeof(smd_obj_epochs));
      ++smd_obj_epoch;
   }
   for (index = 0; index < smd_obj_request_count; ++index)
   {
      resource = smd_obj_requests[index].resource;
      if (resource == SMD_OBJ_ROPE_LINKS)
      {
         for (other = smd_obj_requests[index].x; other < smd_obj_requests[index].x + smd_obj_requests[index].y; ++other)
         {
            resource = smd_rope_links[other].resource;
            if (smd_obj_epochs[resource] != smd_obj_epoch)
            {
               smd_obj_epochs[resource] = smd_obj_epoch;
               smd_obj_active_resources[active_count++] = resource;
            }
         }
         continue;
      }
      if (smd_obj_epochs[resource] != smd_obj_epoch)
      {
         smd_obj_epochs[resource] = smd_obj_epoch;
         smd_obj_active_resources[active_count++] = resource;
      }
   }
   for (other = 0; other < active_count; ++other)
   {
      for (link = smd_obj_heads[smd_obj_active_resources[other]]; link; link = smd_obj_slots[link - 1].next)
      {
         smd_obj_slots[link - 1].used = 1;
      }
   }
   for (index = 0; index < smd_obj_request_count; ++index)
   {
      if (smd_obj_requests[index].resource == SMD_OBJ_ROPE_LINKS)
      {
         smdObjEmitRopeLinksAs(&smd_obj_requests[index]);
      }
      else if (smd_obj_fast_budget)
      {
         smdObjEmitRequestShaped(&smd_obj_requests[index]);
      }
      else
      {
         smdObjEmitRequestExact(&smd_obj_requests[index]);
      }
   }
}

static DeceptusU8 smdObjBudgetFits(void)
{
   DeceptusI16 objects, slivers;
   DeceptusI16 line;
   /* a scene with at most 20 objects and 40 slivers in all fits on every line; most scenes do, and
      the line walk below cost up to about 9,000 cycles. */
   if ((smd_obj_count <= 20) && (smd_obj_budget_slivers <= 40))
   {
      return 1;
   }
   for (line = smd_obj_budget_top, objects = slivers = 0; line < smd_obj_budget_bottom; ++line)
   {
      objects += smd_obj_budget.ranges.objects[line];
      slivers += smd_obj_budget.ranges.slivers[line];
      if (objects > 20 || slivers > 40)
      {
         return 0;
      }
   }
   return 1;
}

static void smdSpritesPrepare(const DeceptusAdventure* game, const DeceptusFrame* frame)
{
   DeceptusU8 blank, overflow;
   smd_obj_fast_budget = 1;
   smdSpritesPreparePass(game, frame);
   if (!smdObjBudgetFits())
   {
      /* keep the exact quadrant path for scenes that need finer packing. */
      blank = smd_sprite_blank;
      overflow = smd_sprite_overflow;
      smd_obj_fast_budget = 0;
      smdSpritesPreparePass(game, frame);
      smd_sprite_blank |= blank;
      smd_sprite_overflow |= overflow;
   }
}

static void smdSpritesMeasure(void)
{
   smd_sprite_upload_bytes = smd_obj_pending_count * 128;
}

static void smdSpritesPreload(void)
{
   DeceptusU16 index;
   SmdObjSlot* slot;
   for (index = 0; smd_obj_pending_count && index < SMD_OBJ_PIECES; ++index)
   {
      slot = &smd_obj_slots[index];
      if (!slot->pending)
      {
         continue;
      }
      if (smd_sprite_raw_pieces[slot->resource] != SMD_SPRITE_PACKED_ONLY)
      {
         /* a piece is four tiles of eight long words. */
         smdWriteTiles(smd_sprite_raw + smd_sprite_raw_map[smd_sprite_raw_pieces[slot->resource] + slot->piece] * 32, smdObjTile(index), 4);
      }
      else
      {
         if (!smdUnpackTiles(&smd_sprite_resources[slot->resource].graphics, slot->piece, smdObjTile(index)))
         {
            return;
         }
      }
      slot->pending = 0;
      --smd_obj_pending_count;
   }
   smd_sprite_room_load = 0;
}

static void smdSpritesCommit(void)
{
   DeceptusU16 index;
   if (smd_obj_count)
   {
      VDP_setSpriteLink(smd_obj_count - 1, 0);
      VDP_updateSprites(smd_obj_count, DMA);
   }
   else
   {
      VDP_setSpriteFull(0, 0, 240, SPRITE_SIZE(1, 1), 0, 0);
      VDP_updateSprites(1, DMA);
   }
   /* four slots per pass: the copy itself is one byte move, so loop overhead was most of its cost. */
   for (index = 0; index < SMD_OBJ_PIECES; index += 4)
   {
      smd_obj_slots[index].held = smd_obj_slots[index].used;
      smd_obj_slots[index + 1].held = smd_obj_slots[index + 1].used;
      smd_obj_slots[index + 2].held = smd_obj_slots[index + 2].used;
      smd_obj_slots[index + 3].held = smd_obj_slots[index + 3].used;
   }
}
