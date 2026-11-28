#include "deceptus/renderblend.h"

#define JUMP_FIXED (RENDER_BLEND_JUMP_PIXELS * DECEPTUS_ONE)

static DeceptusI16 blendValue(DeceptusI16 from, DeceptusI16 to, DeceptusI16 jump, DeceptusU8 fraction)
{
   DeceptusI16 distance;
   distance = (DeceptusI16)(to - from);
   if ((distance > jump) || (distance < -jump))
   {
      return to;
   }
   /* a signed division rounds toward zero, so a move left and a move right blend alike. */
   return (DeceptusI16)(from + (DeceptusI16)(((DeceptusI32)distance * fraction) / 256));
}

/* the camera moves in whole pixels and follows the player's pixel position. blended on its own its
 * rounding adds to the player's, and the player wobbles a pixel against the scene. while it kept its
 * place relative to the player through the latest tick, it keeps it while drawing too. */
static DeceptusI16 blendCamera(
   DeceptusI16 from, DeceptusI16 to, DeceptusFixed player_from, DeceptusFixed player_to, DeceptusFixed player_drawn, DeceptusU8 fraction)
{
   DeceptusI16 offset;
   offset = (DeceptusI16)(to - deceptusFloor(player_to));
   if ((DeceptusI16)(from - deceptusFloor(player_from)) == offset)
   {
      return (DeceptusI16)(deceptusFloor(player_drawn) + offset);
   }
   return blendValue(from, to, RENDER_BLEND_JUMP_PIXELS, fraction);
}

void renderBlendCapture(RenderBlend* blend, const DeceptusEngine* engine)
{
   DeceptusU16 index;
   for (index = 0; index < DECEPTUS_ENTITY_CAPACITY; ++index)
   {
      blend->entity_x[index] = engine->entities[index].x;
      blend->entity_y[index] = engine->entities[index].y;
   }
   blend->camera_x = engine->camera_x;
   blend->camera_y = engine->camera_y;
}

void renderBlendBegin(RenderBlend* blend, DeceptusEngine* engine, DeceptusU8 fraction)
{
   DeceptusU16 index;
   DeceptusEntity* entity;
   for (index = 0; index < DECEPTUS_ENTITY_CAPACITY; ++index)
   {
      entity = &engine->entities[index];
      blend->kept_x[index] = entity->x;
      blend->kept_y[index] = entity->y;
      entity->x = blendValue(blend->entity_x[index], entity->x, JUMP_FIXED, fraction);
      entity->y = blendValue(blend->entity_y[index], entity->y, JUMP_FIXED, fraction);
   }
   blend->kept_camera_x = engine->camera_x;
   blend->kept_camera_y = engine->camera_y;
   engine->camera_x = blendCamera(blend->camera_x, engine->camera_x, blend->entity_x[0], blend->kept_x[0], engine->entities[0].x, fraction);
   engine->camera_y = blendCamera(blend->camera_y, engine->camera_y, blend->entity_y[0], blend->kept_y[0], engine->entities[0].y, fraction);
   blend->drawing = 1;
}

void renderBlendEnd(RenderBlend* blend, DeceptusEngine* engine)
{
   DeceptusU16 index;
   if (!blend->drawing)
   {
      return;
   }
   for (index = 0; index < DECEPTUS_ENTITY_CAPACITY; ++index)
   {
      engine->entities[index].x = blend->kept_x[index];
      engine->entities[index].y = blend->kept_y[index];
   }
   engine->camera_x = blend->kept_camera_x;
   engine->camera_y = blend->kept_camera_y;
   blend->drawing = 0;
}
