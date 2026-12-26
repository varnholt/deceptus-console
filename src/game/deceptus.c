#include <string.h>
#include "deceptus/checkpointclock.h"
#include "deceptus/crusher.h"
#include "deceptus/enemies.h"
#include "deceptus/extra.h"
#include "deceptus/floorspikes.h"
#include "deceptus/game.h"
#include "deceptus/moveablebox.h"
#include "deceptus/physics.h"
#include "deceptus/playerwater.h"
#include "deceptus/spikeball.h"
#include "deceptus/tickrate.h"

#define PLAYER_HALF_WIDTH 8
#define PLAYER_HEIGHT 30
/* rates in sub-pixels per second (squared), durations in milliseconds: include/deceptus/tickrate.h. */
#define GRAVITY_256 DECEPTUS_ACCEL_256(14400L)
#define MAX_FALL DECEPTUS_SPEED(4800)
#define JUMP_SPEED DECEPTUS_SPEED(5280)
#define MAX_SPEED DECEPTUS_SPEED(2100)
#define ACCELERATION_256 DECEPTUS_ACCEL_256(14400L)
#define FRICTION_256 DECEPTUS_ACCEL_256(21600L)
#define JUMP_CUT_SPEED DECEPTUS_SPEED(1680)
#define WALL_SLIDE_SPEED DECEPTUS_SPEED(1920)
#define DROP_SPEED DECEPTUS_SPEED(960)
#define STOMP_SPEED DECEPTUS_SPEED(3000)
#define PATROL_SPEED DECEPTUS_SPEED(540)
#define COYOTE_TICKS DECEPTUS_TICKS_MS(100)
#define JUMP_BUFFER_TICKS DECEPTUS_TICKS_MS(100)
#define DROP_TICKS DECEPTUS_TICKS_MS(333)
#define HURT_TICKS DECEPTUS_TICKS_MS(1000)
/* bending down takes 283 ms through the 18 bend_frames entries. */
#define BEND_TICKS DECEPTUS_TICKS_MS(283)
/* a jump starts its gravity carry at one half, so gravity rounds to nearest from the take-off: every
 * jump reaches the same height, whatever fraction the ticks on the ground left. with a whole gravity per
 * tick, as at 60 Hz, the carry stays at the half and nothing changes. */
#define GRAVITY_CARRY_HALF 128
/* a tick at a lower rate than 60 Hz applies part of its gravity after the move instead of before it: the
 * body then follows the path the 60 Hz simulation takes (gravity before the move drops it by half a
 * tick's gravity per tick, and that half grows with the tick). at 60 Hz all gravity comes before the move. */
#define GRAVITY_SHARE_SCALE 120
#define GRAVITY_SHARE_AFTER_MOVE (60 - DECEPTUS_TICK_HZ)

/* a pushed body moves at most 7620 sub-pixels per second, just under a cell per tick at 60 Hz. at a lower
 * tick rate a tick may move further: the move is made in pieces (include/deceptus/physics.h). */
#define FORCE_LIMIT DECEPTUS_SPEED(7620)

static DeceptusI16 gravityAfterMove(DeceptusI16 gravity_step)
{
   return (DeceptusI16)((gravity_step * GRAVITY_SHARE_AFTER_MOVE + GRAVITY_SHARE_SCALE / 2) / GRAVITY_SHARE_SCALE);
}

static void respawn(DeceptusEngine* engine)
{
   DeceptusEntity* player;
   player = &engine->entities[0];
   player->x = DECEPTUS_FIXED(engine->checkpoint_x);
   player->y = DECEPTUS_FIXED(engine->checkpoint_y);
   player->velocity_x = 0;
   player->velocity_y = 0;
   player->grounded = 0;
   player->coyote_ticks = 0;
   player->jump_buffer_ticks = 0;
   player->crouched = 0;
   player->bend_ticks = 0;
   player->drop_ticks = 0;
   deceptusPlayerRopeReset(engine);
}

static void updateCamera(DeceptusEngine* engine)
{
   DeceptusI16 maximum_camera, target;
   const DeceptusEntity* player;
   player = &engine->entities[0];
   target = deceptusFloor(player->x) - engine->video.width / 2;
   maximum_camera = engine->room->columns * DECEPTUS_CELL_SIZE - engine->video.width;
   if (maximum_camera < 0)
   {
      maximum_camera = 0;
   }
   if (target < 0)
   {
      target = 0;
   }
   if (target > maximum_camera)
   {
      target = maximum_camera;
   }
   engine->camera_x = target;
   target = deceptusFloor(player->y) - (DeceptusI16)(engine->video.height * 3 / 4);
   maximum_camera = engine->room->rows * DECEPTUS_CELL_SIZE - engine->video.height;
   if (maximum_camera < 0)
   {
      maximum_camera = 0;
   }
   if (target < 0)
   {
      target = 0;
   }
   if (target > maximum_camera)
   {
      target = maximum_camera;
   }
   engine->camera_y = target;
}

/* the health the player starts a room with, and gets back on respawn or from a health extra. */
static DeceptusU8 fullHealth(const DeceptusRoom* room)
{
   if (room->max_health)
   {
      return room->max_health;
   }
   return 3;
}

void deceptusInit(DeceptusEngine* engine, const DeceptusRoom* room, const DeceptusVideoCaps* video)
{
   DeceptusVideoCaps saved_video;
   saved_video = *video;
   memset(engine, 0, sizeof(*engine));
   engine->room = room;
   engine->video = saved_video;
   engine->health = fullHealth(room);
   engine->checkpoint_x = room->spawn_x;
   engine->checkpoint_y = room->spawn_y;
   engine->content_error = !deceptusMechanismsInit(
      &engine->mechanisms, room->mechanisms, room->mechanism_count, room->mechanism_targets, room->mechanism_target_count
   );
   deceptusMechanismsConfigure(&engine->mechanisms, room->mechanism_timings);
   crushersInit(&engine->mechanisms);
   floorSpikesInit(&engine->mechanisms);
   spikeBallsInit(&engine->mechanisms);
   checkpointClocksInit(&engine->mechanisms);
   extrasInit(&engine->mechanisms);
   if ((deceptusGrabRopesInit(engine) == 0) || (deceptusMoveableBoxesInit(engine) == 0))
   {
      engine->content_error = 9;
   }
   deceptusSpawn(engine, DECEPTUS_PLAYER, room->spawn_x, room->spawn_y);
   if (room->patrol_x >= 0)
   {
      deceptusSpawn(engine, DECEPTUS_PATROL, room->patrol_x, room->patrol_y);
   }
   if (room->door_x >= 0)
   {
      deceptusSpawn(engine, DECEPTUS_DOOR, room->door_x, room->door_y);
   }
   deceptusEnemiesInit(engine);
   updateCamera(engine);
}

static DeceptusFixed approach(DeceptusFixed value, DeceptusFixed target, DeceptusI16 amount)
{
   if (value < target)
   {
      value += amount;
      return value > target ? target : value;
   }
   if (value > target)
   {
      value -= amount;
      return value < target ? target : value;
   }
   return value;
}

static void updatePlayer(DeceptusEngine* engine, const DeceptusInput* input)
{
   static const DeceptusU8 bend_frames[18] = {0, 0, 0, 1, 1, 2, 2, 2, 3, 3, 4, 4, 5, 5, 5, 6, 6, 6};
   DeceptusEntity* player;
   DeceptusFixed target, speed;
   DeceptusI16 direction, wall, gravity_step, gravity_after_move;
   DeceptusU16 gravity;
   DeceptusU8 height, was_grounded, wall_checked;
   player = &engine->entities[0];
   if (deceptusPlayerWaterTick(engine, input))
   {
      deceptusPlayerRopeReset(engine);
      return;
   }
   if (deceptusPlayerRopeTick(engine, input))
   {
      return;
   }
   was_grounded = player->grounded;
   if ((input->held & DECEPTUS_DOWN) && player->grounded)
   {
      player->crouched = 1;
   }
   else if (player->crouched &&
            deceptusBodyClear(engine->room, &engine->mechanisms, player->x, player->y, PLAYER_HALF_WIDTH, PLAYER_HEIGHT))
   {
      player->crouched = 0;
   }
   if (player->crouched)
   {
      if (player->bend_ticks < BEND_TICKS)
      {
         ++player->bend_ticks;
      }
   }
   else if (player->bend_ticks)
   {
      --player->bend_ticks;
   }
   wall = 0;
   wall_checked = 0;
   direction = 0;
   if (input->held & DECEPTUS_LEFT)
   {
      --direction;
   }
   if (input->held & DECEPTUS_RIGHT)
   {
      ++direction;
   }
   if (player->crouched && !(engine->room->skills & DECEPTUS_SKILL_CRAWL) && !(input->pressed & DECEPTUS_JUMP))
   {
      direction = 0;
      player->velocity_x = 0;
   }
   speed = engine->room->player_speed ? engine->room->player_speed : MAX_SPEED;
   target = direction * speed;
   player->velocity_x =
      approach(player->velocity_x, target, deceptusRateStep(&player->speed_fraction, direction ? ACCELERATION_256 : FRICTION_256));
   if (direction)
   {
      player->facing_left = direction < 0;
   }
   if (player->grounded)
   {
      player->coyote_ticks = COYOTE_TICKS;
   }
   else if (player->coyote_ticks)
   {
      --player->coyote_ticks;
   }
   if (player->jump_buffer_ticks)
   {
      --player->jump_buffer_ticks;
   }
   if (player->drop_ticks)
   {
      --player->drop_ticks;
   }
   if ((input->pressed & DECEPTUS_JUMP) && (input->held & DECEPTUS_DOWN) && player->grounded &&
       (deceptusCell(engine->room, deceptusPositionCell(player->x), deceptusPositionCell(player->y)) & DECEPTUS_ONE_WAY))
   {
      player->drop_ticks = DROP_TICKS;
      player->grounded = 0;
      player->coyote_ticks = 0;
      player->jump_buffer_ticks = 0;
      player->velocity_y = DROP_SPEED;
      player->crouched = 0;
      player->bend_ticks = 0;
   }
   else if ((input->pressed & DECEPTUS_JUMP) && !player->crouched)
   {
      player->jump_buffer_ticks = JUMP_BUFFER_TICKS;
   }
   if (player->jump_buffer_ticks && player->coyote_ticks)
   {
      player->velocity_y = -JUMP_SPEED;
      player->gravity_fraction = GRAVITY_CARRY_HALF;
      player->jump_buffer_ticks = 0;
      player->coyote_ticks = 0;
      player->grounded = 0;
      deceptusEventPush(engine, DECEPTUS_EVENT_JUMP);
   }
   if (player->jump_buffer_ticks && !player->grounded && !player->coyote_ticks && (engine->room->skills & DECEPTUS_SKILL_WALL_JUMP))
   {
      wall = deceptusWallSide(engine->room, player, &engine->mechanisms);
      wall_checked = 1;
      if (wall)
      {
         player->velocity_y = -JUMP_SPEED;
         player->gravity_fraction = GRAVITY_CARRY_HALF;
         player->velocity_x = -wall * speed;
         player->jump_buffer_ticks = 0;
         deceptusEventPush(engine, DECEPTUS_EVENT_JUMP);
      }
   }
   /* a released jump cuts ascent; buffered landings still get an initial jump. */
   if ((input->released & DECEPTUS_JUMP) && player->velocity_y < -JUMP_CUT_SPEED)
   {
      player->velocity_y = -JUMP_CUT_SPEED;
   }
   if (engine->room->player_gravity)
   {
      if ((player->velocity_y >= 0) && engine->room->player_fall_gravity)
      {
         gravity = ((DeceptusU16)engine->room->player_fall_gravity << 8) | engine->room->player_fall_gravity_fraction;
      }
      else
      {
         gravity = ((DeceptusU16)engine->room->player_gravity << 8) | engine->room->player_gravity_fraction;
      }
      gravity_step = deceptusRateStep(&player->gravity_fraction, gravity);
   }
   else
   {
      gravity_step = deceptusRateStep(&player->gravity_fraction, GRAVITY_256);
   }
   gravity_after_move = gravityAfterMove(gravity_step);
   player->velocity_y += gravity_step - gravity_after_move;
   if (!wall_checked && direction && !player->grounded && player->velocity_y > WALL_SLIDE_SPEED && (engine->room->skills & DECEPTUS_SKILL_WALL_JUMP))
   {
      wall = deceptusWallSide(engine->room, player, &engine->mechanisms);
   }
   if (wall && direction == wall && !player->grounded && player->velocity_y > WALL_SLIDE_SPEED)
   {
      player->velocity_y = WALL_SLIDE_SPEED;
   }
   if (player->velocity_y > MAX_FALL)
   {
      player->velocity_y = MAX_FALL;
   }
   height = DECEPTUS_PLAYER_HEIGHT(player);
   deceptusMoveableBoxesPush(engine, player, PLAYER_HALF_WIDTH, height);
   deceptusMoveHorizontalDynamic(engine->room, player, PLAYER_HALF_WIDTH, height, &engine->mechanisms);
   deceptusMoveVerticalDynamic(engine->room, player, PLAYER_HALF_WIDTH, height, &engine->mechanisms);
   if (!player->grounded)
   {
      player->velocity_y += gravity_after_move;
   }
   if (player->grounded && !was_grounded)
   {
      deceptusEventPush(engine, DECEPTUS_EVENT_LAND);
   }
   ++player->animation_ticks;
   /* a step sounds 3.75 times a second while running. */
   if (player->grounded && player->velocity_x &&
       DECEPTUS_CLOCK_FRAME(player->animation_ticks, 15, 4) != DECEPTUS_CLOCK_FRAME((DeceptusU16)(player->animation_ticks - 1), 15, 4))
   {
      deceptusEventPush(engine, DECEPTUS_EVENT_STEP);
   }
   if (!player->grounded)
   {
      player->frame = player->velocity_y < 0 ? 16 : 17;
   }
   else if (player->crouched || player->bend_ticks)
   {
      player->frame = 19 + bend_frames[BEND_TICKS == 17 ? player->bend_ticks : player->bend_ticks * 17 / BEND_TICKS];
   }
   else if (direction)
   {
      player->frame = 8 + DECEPTUS_CLOCK_FRAME(player->animation_ticks, 15, 1) % 8;
   }
   else
   {
      player->frame = DECEPTUS_CLOCK_FRAME(player->animation_ticks, 15, 2) % 8;
   }
}

static void hurt(DeceptusEngine* engine, DeceptusU16 damage)
{
   /* keep both rejection branches explicit for the 65816 compiler. */
   if (engine->hurt_ticks)
   {
      return;
   }
   if (!damage)
   {
      return;
   }
   engine->hurt_ticks = HURT_TICKS;
   engine->health = damage >= engine->health ? 0 : (DeceptusU8)(engine->health - damage);
   if (!engine->health)
   {
      ++engine->deaths;
      engine->health = fullHealth(engine->room);
      respawn(engine);
   }
   else if (!engine->room->max_health)
   {
      respawn(engine);
   }
   deceptusEventPush(engine, DECEPTUS_EVENT_HURT);
}

static void updateActors(DeceptusEngine* engine, const DeceptusInput* input)
{
   DeceptusU16 index;
   DeceptusEntity *player, *entity;
   DeceptusI16 distance_x, distance_y, ahead, below;
   player = &engine->entities[0];
   for (index = 1; index < DECEPTUS_ENTITY_CAPACITY; ++index)
   {
      entity = &engine->entities[index];
      if (!entity->active)
      {
         continue;
      }
      if (entity->kind == DECEPTUS_PATROL)
      {
         entity->velocity_x = entity->facing_left ? -PATROL_SPEED : PATROL_SPEED;
         ahead = deceptusPositionCell(entity->x + DECEPTUS_FIXED(entity->facing_left ? -12 : 12));
         below = deceptusPositionCell(entity->y + DECEPTUS_ONE);
         if (!(deceptusCell(engine->room, ahead, below) & (DECEPTUS_SOLID | DECEPTUS_ONE_WAY)))
         {
            entity->facing_left = !entity->facing_left;
            entity->velocity_x = -entity->velocity_x;
         }
         entity->velocity_y += deceptusRateStep(&entity->gravity_fraction, GRAVITY_256);
         if (entity->velocity_y > MAX_FALL)
         {
            entity->velocity_y = MAX_FALL;
         }
         deceptusMoveHorizontalDynamic(engine->room, entity, PLAYER_HALF_WIDTH, PLAYER_HEIGHT, &engine->mechanisms);
         if (!entity->velocity_x)
         {
            entity->facing_left = !entity->facing_left;
         }
         deceptusMoveVerticalDynamic(engine->room, entity, PLAYER_HALF_WIDTH, PLAYER_HEIGHT, &engine->mechanisms);
         entity->frame = 8 + DECEPTUS_CLOCK_FRAME(engine->ticks, 10, 1) % 8;
      }
      distance_x = deceptusFloor(player->x - entity->x);
      distance_y = deceptusFloor(player->y - entity->y);
      if (distance_x > -18 && distance_x < 18 && distance_y > -24 && distance_y < 24)
      {
         if (entity->kind == DECEPTUS_PATROL)
         {
            if (player->velocity_y > 0 && distance_y < -12)
            {
               entity->active = 0;
               player->velocity_y = -STOMP_SPEED;
               player->gravity_fraction = GRAVITY_CARRY_HALF;
               deceptusEventPush(engine, DECEPTUS_EVENT_JUMP);
            }
            else
            {
               hurt(engine, 1);
            }
         }
         else if (entity->kind == DECEPTUS_DOOR && (input->pressed & DECEPTUS_UP))
         {
            ++engine->door_entries;
            respawn(engine);
            deceptusEventPush(engine, DECEPTUS_EVENT_DOOR);
         }
      }
   }
}

void deceptusPlacePlayer(DeceptusEngine* engine, DeceptusI16 x, DeceptusI16 y)
{
   deceptusPlayerRopeReset(engine);
   engine->entities[0].x = DECEPTUS_FIXED(x);
   engine->entities[0].y = DECEPTUS_FIXED(y);
   engine->entities[0].velocity_x = 0;
   engine->entities[0].velocity_y = 0;
   engine->entities[0].grounded = 0;
   updateCamera(engine);
}

void deceptusTick(DeceptusEngine* engine, DeceptusU16 buttons)
{
   DeceptusInput input;
   DeceptusU16 mechanism_index;
   DeceptusI16 mechanism_slot;
   DeceptusEntity* player;
   DeceptusRect player_rect;
   const DeceptusMechanismEvent* mechanism_event;
   const DeceptusMechanismDef* mechanism;
   if (engine->content_error)
   {
      return;
   }
   input.held = buttons;
   input.pressed = buttons & ~engine->previous_buttons;
   input.released = engine->previous_buttons & ~buttons;
   engine->previous_buttons = buttons;
   engine->event_count = 0;
   engine->event_overflow = 0;
   if (input.pressed & DECEPTUS_RESTART)
   {
      deceptusInit(engine, engine->room, &engine->video);
      /* init clears state, so preserve held buttons to avoid repeat edges. */
      engine->previous_buttons = buttons;
      return;
   }
   if (input.pressed & DECEPTUS_PAUSE)
   {
      engine->paused = !engine->paused;
   }
   if (engine->paused)
   {
      return;
   }
   ++engine->ticks;
   if (engine->hurt_ticks)
   {
      --engine->hurt_ticks;
   }
   deceptusGrabRopesTick(engine);
   deceptusMoveableBoxesFall(engine);
   updatePlayer(engine, &input);
   player = &engine->entities[0];
   player_rect.x = deceptusFloor(player->x) - PLAYER_HALF_WIDTH;
   player_rect.y = deceptusFloor(player->y) - DECEPTUS_PLAYER_HEIGHT(player);
   player_rect.width = PLAYER_HALF_WIDTH * 2;
   player_rect.height = DECEPTUS_PLAYER_HEIGHT(player);
   deceptusMechanismsTick(&engine->mechanisms, &player_rect, (input.pressed & DECEPTUS_UP) != 0);
   checkpointClocksTick(&engine->mechanisms);
   for (mechanism_index = 0; mechanism_index < engine->mechanisms.event_count; ++mechanism_index)
   {
      mechanism_event = &engine->mechanisms.events[mechanism_index];
      if (mechanism_event->kind == DECEPTUS_MECH_REACHED)
      {
         mechanism_slot = deceptusMechanismFind(&engine->mechanisms, mechanism_event->source_id);
         mechanism = &engine->mechanisms.definitions[mechanism_slot];
         engine->checkpoint_x = mechanism->bounds.x + mechanism->bounds.width / 2;
         engine->checkpoint_y = mechanism->bounds.y + mechanism->bounds.height;
         engine->checkpoint_id = mechanism->source_id;
         deceptusEventPush(engine, DECEPTUS_EVENT_CHECKPOINT);
      }
      else if (mechanism_event->kind == DECEPTUS_MECH_FORCE)
      {
         player->velocity_x += (DeceptusI8)(mechanism_event->value & 255);
         player->velocity_y += (DeceptusI8)(mechanism_event->value >> 8);
         if (player->velocity_x > FORCE_LIMIT)
         {
            player->velocity_x = FORCE_LIMIT;
         }
         if (player->velocity_x < -FORCE_LIMIT)
         {
            player->velocity_x = -FORCE_LIMIT;
         }
         if (player->velocity_y > FORCE_LIMIT)
         {
            player->velocity_y = FORCE_LIMIT;
         }
         if (player->velocity_y < -FORCE_LIMIT)
         {
            player->velocity_y = -FORCE_LIMIT;
         }
      }
      else if (mechanism_event->kind == DECEPTUS_MECH_HIT)
      {
         hurt(engine, mechanism_event->value);
      }
   }
   if (extrasTick(&engine->mechanisms, &player_rect) != 0)
   {
      /* extra.cpp: a health extra refills health. the consoles keep their fixed maximum, so the
       * maximum it adds is not applied (docs/PORTING_BACKLOG.md). */
      engine->health = fullHealth(engine->room);
      deceptusEventPush(engine, DECEPTUS_EVENT_ITEM);
   }
   if (crushersTick(&engine->mechanisms, &player_rect) | spikeBallsTick(&engine->mechanisms, &player_rect))
   {
      /* crusher blades and spike balls are deadly in the source: they kill at once, during the contact
       * invulnerability too. */
      engine->hurt_ticks = 0;
      hurt(engine, engine->room->max_health ? engine->health : 1);
   }
   hurt(engine, floorSpikesTick(&engine->mechanisms, &player_rect));
   hurt(engine, deceptusEnemiesTick(engine));
   updateActors(engine, &input);
   player = &engine->entities[0];
   if (deceptusFloor(player->y) > engine->room->rows * DECEPTUS_CELL_SIZE + PLAYER_HEIGHT ||
       (deceptusCell(engine->room, deceptusPositionCell(player->x), deceptusPositionCell(player->y - 1)) & DECEPTUS_HAZARD))
   {
      /* falling must recover even during the contact invulnerability interval. */
      engine->hurt_ticks = 0;
      hurt(engine, engine->room->max_health ? engine->health : 1);
   }
   updateCamera(engine);
}

void deceptusRender(const DeceptusEngine* engine, DeceptusFrame* frame)
{
   DeceptusU16 index;
   DeceptusI16 screen_x, screen_y;
   const DeceptusEntity* entity;
   DeceptusDraw* draw;
   frame->count = 0;
   frame->camera_x = engine->camera_x;
   frame->camera_y = engine->camera_y;
   deceptusPlayerWaterRender(engine, frame);
   for (index = 0; index < DECEPTUS_ENTITY_CAPACITY; ++index)
   {
      entity = &engine->entities[index];
      if (entity->kind >= DECEPTUS_RAT)
      {
         continue;
      }
      if (!entity->active)
      {
         continue;
      }
      if (index == 0)
      {
         if (engine->hurt_ticks)
         {
            if (DECEPTUS_CLOCK_FRAME(engine->hurt_ticks, 15, 1) & 1)
            {
               continue;
            }
         }
      }
      screen_x = deceptusFloor(entity->x) - engine->camera_x - 16;
      screen_y = deceptusFloor(entity->y) - engine->camera_y - 48;
      if (index == 0 && engine->player_rope.attached)
      {
         screen_x -= 20;
      }
      if (screen_x <= (index == 0 && engine->player_rope.attached ? -72 : -32) || screen_x >= engine->video.width || screen_y <= -48 ||
          screen_y >= engine->video.height)
      {
         continue;
      }
      if (frame->count >= DECEPTUS_DRAW_CAPACITY || frame->count >= engine->video.max_draws)
      {
         break;
      }
      draw = &frame->draws[frame->count++];
      draw->x = screen_x;
      draw->y = screen_y;
      draw->frame = entity->kind == DECEPTUS_DOOR ? 18 : entity->frame;
      draw->palette = entity->kind == DECEPTUS_PATROL ? 1 : 0;
      draw->flip_x = entity->facing_left;
      draw->kind = entity->kind;
      if (index == 0 && engine->player_rope.attached)
      {
         draw->kind = DECEPTUS_PLAYER_ROPE;
         draw->frame = entity->frame + (entity->facing_left ? DECEPTUS_PLAYER_ROPE_FRAMES : 0);
         draw->flip_x = 0;
      }
      else if (index == 0 && entity->in_water)
      {
         draw->kind = DECEPTUS_PLAYER_SWIM;
         draw->x -= 20;
         draw->frame += entity->facing_left ? 13 : 0;
         draw->flip_x = 0;
      }
   }
   deceptusEnemiesRender(engine, frame);
}
