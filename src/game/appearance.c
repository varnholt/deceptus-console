#include "deceptus/appearance.h"
#include "deceptus/enemies.h"
#include "deceptus/itemicon.h"
#include "deceptus/mechanismparts.h"
#include "deceptus/ropelink.h"
#include "deceptus/spikeball.h"

typedef struct DeceptusAppearanceOutput
{
   DeceptusSpriteEmitter emit;
   void* context;
} DeceptusAppearanceOutput;

static DeceptusU8 addSprite(
   DeceptusAppearanceOutput* output,
   DeceptusU8 family,
   DeceptusU16 frame,
   DeceptusI16 x,
   DeceptusI16 y,
   DeceptusU8 flip
)
{
   DeceptusSpriteAppearance sprite;
   sprite.family = family;
   sprite.frame = frame;
   sprite.x = x;
   sprite.y = y;
   sprite.flip_x = flip;
   return output->emit(output->context, &sprite);
}

static DeceptusU8 playerSprites(
   const DeceptusAdventure* game,
   const DeceptusDraw* draw,
   const DeceptusAppearanceDef* definition,
   DeceptusPlayerAnimation* animation,
   DeceptusAppearanceOutput* output
)
{
   const DeceptusEngine* engine;
   const DeceptusHeadtorchPose *pose, *poses;
   DeceptusDraw sword;
   DeceptusI16 x, y, helmet_x, helmet_y;
   DeceptusU8 family, image, flip, climbing;
   engine = &game->campaign.engine;
   image = draw->frame;
   x = draw->x;
   y = draw->y;
   flip = draw->flip_x;
   pose = 0;
   if (game->has_sword)
   {
      if (deceptusPlayerSwordAppearance(game, animation, &definition->sword, &sword) != DECEPTUS_APPEARANCE_READY)
      {
         return 0;
      }
      image = sword.frame;
      x = sword.x;
      y = sword.y;
      flip = 0;
      /* on the rope the sword appearance is a rope climb frame. */
      climbing = sword.kind == DECEPTUS_PLAYER_ROPE;
      family = climbing ? DECEPTUS_SPRITE_PLAYER_ROPE : DECEPTUS_SPRITE_PLAYER_SWORD;
      poses = climbing ? definition->rope : definition->sword_poses;
      if (poses)
      {
         pose = &poses[image];
      }
   }
   else if (draw->kind == DECEPTUS_PLAYER_SWIM && image < 26)
   {
      family = DECEPTUS_SPRITE_PLAYER_SWIM;
      if (definition->swim)
      {
         pose = &definition->swim[image];
      }
   }
   else if (draw->kind == DECEPTUS_PLAYER_ROPE && image < DECEPTUS_PLAYER_ROPE_SWORD_FIRST)
   {
      family = DECEPTUS_SPRITE_PLAYER_ROPE;
      if (definition->rope)
      {
         pose = &definition->rope[image];
      }
   }
   else if (draw->kind == DECEPTUS_PLAYER && image < 26)
   {
      family = DECEPTUS_SPRITE_PLAYER;
      if (definition->normal)
      {
         pose = &definition->normal[engine->entities[0].facing_left ? 1 : 0][image];
      }
   }
   else
   {
      return 0;
   }
   if (deceptusItemHeadtorchEquipped(game) && pose && pose->valid)
   {
      if ((pose->side > 1) || (definition->lamp_offsets == 0))
      {
         return 0;
      }
      helmet_x = deceptusFloor(engine->entities[0].x) - engine->camera_x + pose->x;
      helmet_y = deceptusFloor(engine->entities[0].y) - engine->camera_y + pose->y;
      if ((addSprite(output, DECEPTUS_SPRITE_HEADTORCH, pose->side, helmet_x, helmet_y, 0) == 0) ||
          (addSprite(
              output,
              DECEPTUS_SPRITE_HEADTORCH_BEAM,
              0,
              helmet_x + definition->lamp_offsets[pose->side][0] - (pose->side ? 64 : 0),
              helmet_y + definition->lamp_offsets[pose->side][1] - 16,
              pose->side
           ) == 0))
      {
         return 0;
      }
   }
   return addSprite(output, family, image, x, y, flip);
}

/* a spike ball's chain is worked out link by link in one pass rather than once per part. */
static DeceptusU8 spikeBallSprites(const DeceptusEngine* engine, DeceptusAppearanceOutput* output, DeceptusU16 index)
{
   DeceptusU8 images[SPIKE_BALL_PART_COUNT];
   DeceptusI16 xs[SPIKE_BALL_PART_COUNT], ys[SPIKE_BALL_PART_COUNT];
   DeceptusU8 part;
   spikeBallParts(&engine->mechanisms, index, images, xs, ys);
   for (part = 0; part < SPIKE_BALL_PART_COUNT; ++part)
   {
      if (!addSprite(output, SPRITE_SPIKE_BALL, images[part], xs[part] - engine->camera_x, ys[part] - engine->camera_y, 0))
      {
         return 0;
      }
   }
   return 1;
}

static DeceptusU8 mechanismIndexSprites(const DeceptusEngine* engine, DeceptusAppearanceOutput* output, DeceptusU16 index)
{
   MechanismPart piece;
   DeceptusU8 part, parts;
   parts = mechanismSinglePart(engine, index, &piece);
   if (parts != MECHANISM_NOT_SINGLE_PART)
   {
      return (parts == 0) || addSprite(output, piece.family, piece.image, piece.x - engine->camera_x, piece.y - engine->camera_y, 0);
   }
   parts = mechanismPartCount(engine, index);
   if ((parts != 0) && (engine->mechanisms.definitions[index].kind == MECHANISM_SPIKE_BALL))
   {
      return spikeBallSprites(engine, output, index);
   }
   for (part = 0; part < parts; ++part)
   {
      mechanismPart(engine, index, part, &piece);
      if (!addSprite(output, piece.family, piece.image, piece.x - engine->camera_x, piece.y - engine->camera_y, 0))
      {
         return 0;
      }
   }
   return 1;
}

/* sprites emitted earlier are drawn in front of later ones: the mechanisms in front of the player
 * come before him, from the list the room start keeps of them. */
static DeceptusU8 frontMechanismSprites(const DeceptusEngine* engine, DeceptusAppearanceOutput* output)
{
   DeceptusU16 index;
   DeceptusU8 front;
   for (front = 0; front < engine->mechanisms.front_count; ++front)
   {
      index = engine->mechanisms.front_indices[front];
      if (!isMechanismOffScreen(engine, index) && !mechanismIndexSprites(engine, output, index))
      {
         return 0;
      }
   }
   return 1;
}

/* the mechanisms behind the player that can show a sprite, after him, from the list the room start
 * keeps of them. */
static DeceptusU8 backMechanismSprites(const DeceptusEngine* engine, DeceptusAppearanceOutput* output)
{
   DeceptusU16 index;
   DeceptusU8 back;
   for (back = 0; back < engine->mechanisms.back_count; ++back)
   {
      index = engine->mechanisms.back_indices[back];
      if (!isMechanismOffScreen(engine, index) && !mechanismIndexSprites(engine, output, index))
      {
         return 0;
      }
   }
   return 1;
}

static DeceptusU8 ropeSprites(const DeceptusEngine* engine, DeceptusAppearanceOutput* output)
{
   DeceptusU8 rope;
   for (rope = 0; rope < engine->grab_ropes.count; ++rope)
   {
      if (isRopeOnScreen(engine, rope) && (emitRopePieces(engine, rope, output->emit, output->context) == 0))
      {
         return 0;
      }
   }
   return 1;
}

/* the open inventory shows only the selected item's picture; the menu covers the room. */
static DeceptusU8 inventorySprites(const DeceptusAdventure* game, DeceptusAppearanceOutput* output)
{
   DeceptusI16 x;
   if ((game->selection == 0) || (game->selection > ITEM_ICON_COUNT))
   {
      return 1;
   }
   x = (DeceptusI16)(((game->campaign.engine.video.width - ITEM_ICON_CELL) / 2) & ~7);
   return addSprite(output, SPRITE_ITEM_ICON, (DeceptusU16)(game->selection - 1), x, ITEM_ICON_TOP, 0);
}

DeceptusU8 deceptusAppearanceVisit(
   const DeceptusAdventure* game,
   const DeceptusFrame* frame,
   const DeceptusAppearanceDef* definition,
   DeceptusPlayerAnimation* animation,
   DeceptusSpriteEmitter emit,
   void* context
)
{
   const DeceptusDraw* draw;
   DeceptusU8 index, family;
   DeceptusAppearanceOutput destination;
   DeceptusAppearanceOutput* output;
   if (!emit)
   {
      return 0;
   }
   destination.emit = emit;
   destination.context = context;
   output = &destination;
   if (game->campaign.mode == DECEPTUS_CAMPAIGN_TITLE)
   {
      return 1;
   }
   if (game->campaign.mode == DECEPTUS_MENU_INVENTORY)
   {
      return inventorySprites(game, output);
   }
   if (!frontMechanismSprites(&game->campaign.engine, output))
   {
      return 0;
   }
   for (index = 0; index < frame->count; ++index)
   {
      draw = &frame->draws[index];
      if (draw->kind == DECEPTUS_PLAYER || draw->kind == DECEPTUS_PLAYER_SWIM || draw->kind == DECEPTUS_PLAYER_ROPE)
      {
         if (!playerSprites(game, draw, definition, animation, output))
         {
            return 0;
         }
         continue;
      }
      switch (draw->kind)
      {
         case DECEPTUS_RAT:
            family = DECEPTUS_SPRITE_RAT;
            break;
         case DECEPTUS_BLOB_2:
            family = DECEPTUS_SPRITE_BLOB;
            break;
         case DECEPTUS_ARROW_TRAP:
            family = DECEPTUS_SPRITE_ARROW_TRAP;
            break;
         case DECEPTUS_ARROW_MUZZLE:
            family = DECEPTUS_SPRITE_ARROW_MUZZLE;
            break;
         case DECEPTUS_ARROW:
            family = DECEPTUS_SPRITE_ARROW;
            break;
         case DECEPTUS_CANNON_2:
            family = DECEPTUS_SPRITE_CANNON;
            break;
         case DECEPTUS_CANNONBALL:
            family = DECEPTUS_SPRITE_CANNONBALL;
            break;
         case DECEPTUS_ORB:
            family = DECEPTUS_SPRITE_ORB;
            break;
         case DECEPTUS_FROG_BLUE:
            family = DECEPTUS_SPRITE_FROG_BLUE;
            break;
         case DECEPTUS_BLUE_FIREBALL:
            family = DECEPTUS_SPRITE_BLUE_FIREBALL;
            break;
         case DECEPTUS_WATER_SPLASH:
            family = DECEPTUS_SPRITE_SPLASH;
            break;
         default:
            return 0;
      }
      if (!addSprite(output, family, draw->frame, draw->x, draw->y, draw->flip_x))
      {
         return 0;
      }
   }
   if (!backMechanismSprites(&game->campaign.engine, output))
   {
      return 0;
   }
   if (definition->rope_sprites)
   {
      return definition->rope_sprites(&game->campaign.engine, output->emit, output->context);
   }
   return ropeSprites(&game->campaign.engine, output);
}
