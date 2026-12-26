/* original counterparts: player/playerrope.cpp and player/playerropehold.cpp. */
#include <string.h>
#include "arith.h"
#include "deceptus/physics.h"
#include "deceptus/tickrate.h"

/* rates in sub-pixels per second (squared), durations in milliseconds: include/deceptus/tickrate.h. a metre of
   the original is 48 px, 768 sub-pixels; its rope accelerations are taken as shares of its gravity, 8 m/s^2. */
#define ROPE_GRAVITY_256 DECEPTUS_ACCEL_256(14400L)
/* the original's swing push, 4 m/s^2 along the swing: half the gravity. high up the rope he gets less of it:
   0.7 of it at the top, all of it from 3 m of rope above his hands. */
#define ROPE_CONTROL_256 DECEPTUS_ACCEL_256(7200L)
#define ROPE_TOP_PUSH_SHARE_256 179
#define ROPE_FULL_PUSH_ALONG 2304
/* the rope rubs where it hangs: it brakes the swing in proportion to its pull, less below 0.5 m/s, and
   never further than to a stop. the original brakes by 0.22 of the pull, so that pumping in time tops out
   at about 75 degrees. the consoles already lose speed each tick when his hands are put back on the
   circle, so they keep only the share that gives the same 75 degrees. */
#define ROPE_FRICTION_SHARE_256 4
#define ROPE_FRICTION_FULL_SPEED DECEPTUS_SPEED(384)
/* up and down climb at 0.3 m/s, but not higher than 0.75 m below the anchor, about his own height. */
#define ROPE_CLIMB_SPEED DECEPTUS_SPEED(230)
#define ROPE_CLIMB_MIN_ALONG 576
/* his speed down the rope at the catch carries him on, braked by half the gravity (grabrope.cpp slide_friction). */
#define ROPE_SLIDE_FRICTION_256 DECEPTUS_ACCEL_256(7200L)
#define ROPE_JUMP_OFF_SPEED DECEPTUS_SPEED(2640)
/* letting go with jump also pushes 1.5 m/s towards the side held. */
#define ROPE_JUMP_OFF_PUSH DECEPTUS_SPEED(1152)
#define ROPE_PULL_SPEED DECEPTUS_SPEED(1140)
/* the rope may sag this far past its length before it carries him: the console chain is not held straight
   above his hands as the original's is. */
#define ROPE_SLACK 115
#define ROPE_REGRAB_TICKS DECEPTUS_TICKS_MS(1000)
#define ROPE_GRACE_TICKS DECEPTUS_TICKS_MS(600)
/* the climb shows the next of its frames every 0.0408 m of rope climbed (31 1/3 sub-pixels), as the original's
   player_rope_hang distance_per_frame: the frame follows the hold's distance from the anchor, not time. */
#define ROPE_CLIMB_FRAME_STEP_NUMERATOR 94
#define ROPE_CLIMB_FRAME_STEP_DENOMINATOR 3
/* a held body moves at most 7620 sub-pixels per second, just under a cell per tick at 60 Hz. at a lower tick
   rate a tick may move further: the move is made in pieces (include/deceptus/physics.h). */
#define ROPE_VELOCITY_LIMIT DECEPTUS_SPEED(7620)

/* the distance along the rope is the radius without its slack. the original counts it upwards, so the frames play
   forwards while he climbs up. */
static DeceptusU8 ropeClimbFrame(const DeceptusPlayerRope* hold)
{
   DeceptusU16 along;
   DeceptusU32 steps;
   along = hold->radius > ROPE_SLACK ? hold->radius - ROPE_SLACK : 0;
   /* whole frame steps, rounded up: counted downwards and taken modulo the (power of two) frame count, that is the
      frame of the distance counted upwards. */
   steps = arithDivU32U16(arithMulU16(along, ROPE_CLIMB_FRAME_STEP_DENOMINATOR) + ROPE_CLIMB_FRAME_STEP_NUMERATOR - 1,
                          ROPE_CLIMB_FRAME_STEP_NUMERATOR);
   return (DeceptusU8)((0U - steps) & (DECEPTUS_PLAYER_ROPE_FRAMES - 1));
}

void deceptusPlayerRopeReset(DeceptusEngine* engine)
{
   memset(&engine->player_rope, 0, sizeof(engine->player_rope));
}

static DeceptusFixed playerRopeLimit(DeceptusI32 velocity)
{
   if (velocity > ROPE_VELOCITY_LIMIT)
   {
      return ROPE_VELOCITY_LIMIT;
   }
   if (velocity < -ROPE_VELOCITY_LIMIT)
   {
      return -ROPE_VELOCITY_LIMIT;
   }
   return (DeceptusFixed)velocity;
}

static void playerRopeMove(DeceptusEngine* engine)
{
   DeceptusEntity* player;
   DeceptusU8 grounded;
   player = &engine->entities[0];
   grounded = player->grounded;
   player->velocity_x = playerRopeLimit(player->velocity_x);
   player->velocity_y = playerRopeLimit(player->velocity_y);
   deceptusMoveHorizontalDynamic(engine->room, player, 8, 30, &engine->mechanisms);
   deceptusMoveVerticalDynamic(engine->room, player, 8, 30, &engine->mechanisms);
   if (player->grounded && !grounded)
   {
      deceptusEventPush(engine, DECEPTUS_EVENT_LAND);
   }
   player->frame = player->velocity_y < 0 ? 16 : 17;
}

/* this tick's gravity in 1/256 sub-pixels: the room's per-tick value, or the default. */
static DeceptusI32 playerRopeGravity256(const DeceptusEngine* engine)
{
   if (engine->room->player_gravity)
   {
      return (DeceptusI32)engine->room->player_gravity * 256;
   }
   return ROPE_GRAVITY_256;
}

/* this tick's gravity: the room's per-tick value, or the default carried through the player's fraction. */
static DeceptusI16 playerRopeGravity(DeceptusEngine* engine)
{
   if (engine->room->player_gravity)
   {
      return engine->room->player_gravity;
   }
   return deceptusRateStep(&engine->entities[0].gravity_fraction, ROPE_GRAVITY_256);
}

/* a per-tick rate in 1/256 sub-pixels of either sign as whole sub-pixels, the rest carried in fraction. */
static DeceptusI16 playerRopeSignedStep(DeceptusU8* fraction, DeceptusI32 per_tick_256)
{
   if (per_tick_256 < 0)
   {
      return (DeceptusI16)-deceptusRateStep(fraction, (DeceptusU16)-per_tick_256);
   }
   return deceptusRateStep(fraction, (DeceptusU16)per_tick_256);
}

static DeceptusU8 playerRopeNear(const DeceptusGrabRope* rope, const DeceptusEntity* player)
{
   DeceptusU8 node;
   DeceptusI16 x, y, left, right, top, bottom, first_x, first_y, second_x, second_y;
   x = deceptusFloor(player->x);
   y = deceptusFloor(player->y);
   for (node = 1; node < rope->node_count; ++node)
   {
      first_x = deceptusFloor(rope->x[node - 1]);
      first_y = deceptusFloor(rope->y[node - 1]);
      second_x = deceptusFloor(rope->x[node]);
      second_y = deceptusFloor(rope->y[node]);
      left = (first_x < second_x ? first_x : second_x) - 8;
      right = (first_x > second_x ? first_x : second_x) + 8;
      top = (first_y < second_y ? first_y : second_y) - 8;
      bottom = (first_y > second_y ? first_y : second_y) + 8;
      if (x + 8 > left && x - 8 < right && y > top && y - 30 < bottom)
      {
         return 1;
      }
   }
   return 0;
}

/* the rope between two nodes at rest, in sub-pixels. */
static DeceptusU16 playerRopeSegment(const DeceptusEngine* engine, const DeceptusGrabRope* rope)
{
   return (DeceptusU16)(engine->mechanisms.definitions[rope->mechanism_index].bounds.height * 16 / rope->node_count);
}

/* the player's hand relative to the rope's suspension point, in sub-pixels. */
static void playerRopeHand(const DeceptusEngine* engine, const DeceptusMechanismDef* definition, DeceptusI32* dx, DeceptusI32* dy)
{
   *dx = (DeceptusI32)engine->entities[0].x - DECEPTUS_FIXED(definition->bounds.x);
   *dy = (DeceptusI32)engine->entities[0].y - DECEPTUS_FIXED(DECEPTUS_PLAYER_ROPE_HAND_OFFSET) - DECEPTUS_FIXED(definition->bounds.y);
}

static DeceptusU8 playerRopeGrab(DeceptusEngine* engine)
{
   DeceptusEntity* player;
   DeceptusPlayerRope* hold;
   const DeceptusGrabRope* rope;
   const DeceptusMechanismDef* definition;
   DeceptusI32 dx, dy, down_speed;
   DeceptusU16 best, distance, segment_length;
   DeceptusU8 index, node, closest;
   player = &engine->entities[0];
   hold = &engine->player_rope;
   if (player->grounded || player->in_water)
   {
      return 0;
   }
   for (index = 0; index < engine->grab_ropes.count; ++index)
   {
      rope = &engine->grab_ropes.ropes[index];
      /* only the rope just let go of stays out of reach for a moment; another one can be caught mid-jump.
         separate tests: 816-tcc gets compound guards around continue and return wrong (docs/SNES.md). */
      if (hold->regrab_ticks && (index == hold->released_rope))
      {
         continue;
      }
      if ((engine->mechanisms.states[rope->mechanism_index].enabled == 0) || (playerRopeNear(rope, player) == 0))
      {
         continue;
      }
      definition = &engine->mechanisms.definitions[rope->mechanism_index];
      closest = 0;
      best = 65535;
      for (node = 0; node < rope->node_count; ++node)
      {
         distance = deceptusGrabRopeDistance(
            (DeceptusI32)player->x - rope->x[node],
            (DeceptusI32)player->y - DECEPTUS_FIXED(DECEPTUS_PLAYER_ROPE_HAND_OFFSET) - rope->y[node]
         );
         if (distance < best)
         {
            best = distance;
            closest = node;
         }
      }
      segment_length = playerRopeSegment(engine, rope);
      hold->attached = 1;
      hold->rope_index = index;
      hold->node_index = closest;
      hold->link_length = best < segment_length ? best : segment_length;
      hold->radius = (DeceptusU16)(segment_length * closest + hold->link_length + ROPE_SLACK);
      /* whatever speed he has down the rope is not thrown away: he slides on with it until friction stops
         him. his speed across the rope stays with him and becomes the swing. */
      playerRopeHand(engine, definition, &dx, &dy);
      distance = deceptusGrabRopeDistance(dx, dy);
      /* set with if and else: 816-tcc stores a ?: value through a pointer wrongly (docs/SNES.md). */
      hold->slide_speed = 0;
      if (distance)
      {
         down_speed = arithDivS32U16(((DeceptusI32)player->velocity_x * dx + (DeceptusI32)player->velocity_y * dy) * 16, distance);
         if (down_speed > 0)
         {
            hold->slide_speed = (DeceptusU16)(down_speed * 16);
         }
      }
      hold->slide_fraction = 0;
      player->coyote_ticks = 0;
      player->jump_buffer_ticks = 0;
      player->crouched = 0;
      player->bend_ticks = 0;
      player->animation_ticks = 0;
      player->frame = ropeClimbFrame(hold);
      return 1;
   }
   return 0;
}

/* moves his hold along the rope by distance sub-pixels, down when positive, between the anchor and the
   rope's end, and holds the rope at the node nearest his hands. */
static void playerRopeMoveAlong(DeceptusEngine* engine, DeceptusI16 distance)
{
   DeceptusPlayerRope* hold;
   const DeceptusGrabRope* rope;
   DeceptusI32 along, last;
   DeceptusU16 segment;
   hold = &engine->player_rope;
   rope = &engine->grab_ropes.ropes[hold->rope_index];
   segment = playerRopeSegment(engine, rope);
   last = (DeceptusI32)segment * (rope->node_count - 1);
   along = (DeceptusI32)hold->radius - ROPE_SLACK + distance;
   if (along < 0)
   {
      along = 0;
   }
   if (along > last)
   {
      along = last;
   }
   hold->radius = (DeceptusU16)(along + ROPE_SLACK);
   if (hold->link_length == 0)
   {
      hold->node_index = (DeceptusU8)((along + segment / 2) / segment);
      if (hold->node_index == 0)
      {
         hold->node_index = 1;
      }
   }
}

static DeceptusU8 playerRopeAtEnd(const DeceptusEngine* engine)
{
   const DeceptusPlayerRope* hold;
   const DeceptusGrabRope* rope;
   hold = &engine->player_rope;
   rope = &engine->grab_ropes.ropes[hold->rope_index];
   return (DeceptusI32)hold->radius - ROPE_SLACK >= (DeceptusI32)playerRopeSegment(engine, rope) * (rope->node_count - 1);
}

/* the slide after the catch, braked by the rope's friction. */
static void playerRopeSlide(DeceptusEngine* engine)
{
   DeceptusPlayerRope* hold;
   hold = &engine->player_rope;
   if (hold->slide_speed == 0)
   {
      return;
   }
   if (hold->slide_speed > ROPE_SLIDE_FRICTION_256)
   {
      hold->slide_speed = (DeceptusU16)(hold->slide_speed - ROPE_SLIDE_FRICTION_256);
   }
   else
   {
      hold->slide_speed = 0;
   }
   playerRopeMoveAlong(engine, deceptusRateStep(&hold->slide_fraction, hold->slide_speed));
   if (playerRopeAtEnd(engine))
   {
      hold->slide_speed = 0;
   }
}

/* up and down climb along the rope and cancel each other out; at the top he stops where he is. */
static void playerRopeClimb(DeceptusEngine* engine, const DeceptusInput* input)
{
   const DeceptusPlayerRope* hold;
   DeceptusI16 direction;
   hold = &engine->player_rope;
   direction = ((input->held & DECEPTUS_DOWN) != 0) - ((input->held & DECEPTUS_UP) != 0);
   if (direction > 0)
   {
      playerRopeMoveAlong(engine, (DeceptusI16)ROPE_CLIMB_SPEED);
   }
   else if (direction < 0)
   {
      if ((DeceptusI32)hold->radius - ROPE_SLACK > ROPE_CLIMB_MIN_ALONG)
      {
         playerRopeMoveAlong(engine, (DeceptusI16)-ROPE_CLIMB_SPEED);
      }
   }
}

/* high up the rope he is about as long as the rope above him and cannot throw his weight into the swing. */
static DeceptusU16 playerRopePushShare256(const DeceptusPlayerRope* hold)
{
   DeceptusI32 along;
   along = (DeceptusI32)hold->radius - ROPE_SLACK - ROPE_CLIMB_MIN_ALONG;
   if (along <= 0)
   {
      return ROPE_TOP_PUSH_SHARE_256;
   }
   if (along >= ROPE_FULL_PUSH_ALONG - ROPE_CLIMB_MIN_ALONG)
   {
      return 256;
   }
   return (DeceptusU16)(ROPE_TOP_PUSH_SHARE_256 + (256 - ROPE_TOP_PUSH_SHARE_256) * along / (ROPE_FULL_PUSH_ALONG - ROPE_CLIMB_MIN_ALONG));
}

/* the friction where the rope hangs brakes the swing in proportion to the rope's pull, his weight along it
   plus what keeps him on the circle, so the swing tops out at the same angle at any length of rope. */
static void playerRopeBrake(DeceptusEngine* engine, DeceptusI32 dx, DeceptusI32 dy, DeceptusU16 distance)
{
   DeceptusEntity* player;
   DeceptusPlayerRope* hold;
   DeceptusI32 across, speed, pull, friction;
   player = &engine->entities[0];
   hold = &engine->player_rope;
   /* his speed across the rope, positive turning from down towards the right. */
   across = arithDivS32U16((DeceptusI32)player->velocity_y * dx - (DeceptusI32)player->velocity_x * dy, distance);
   speed = across < 0 ? -across : across;
   if (speed == 0)
   {
      return;
   }
   pull = arithDivS32U16(playerRopeGravity256(engine) * dy, distance) + arithDivS32U16(speed * speed * 256, distance);
   if (pull <= 0)
   {
      return;
   }
   friction = (pull * ROPE_FRICTION_SHARE_256) >> 8;
   if (speed < ROPE_FRICTION_FULL_SPEED)
   {
      friction = friction * speed / ROPE_FRICTION_FULL_SPEED;
   }
   if (friction > speed * 256)
   {
      friction = speed * 256;
   }
   if (across > 0)
   {
      friction = -friction;
   }
   player->velocity_x =
      playerRopeLimit(player->velocity_x + playerRopeSignedStep(&hold->brake_fraction_x, arithDivS32U16(-friction * dy, distance)));
   player->velocity_y =
      playerRopeLimit(player->velocity_y + playerRopeSignedStep(&hold->brake_fraction_y, arithDivS32U16(friction * dx, distance)));
}

static void playerRopeJumpOff(DeceptusEngine* engine, const DeceptusInput* input)
{
   DeceptusPlayerRope* hold;
   DeceptusEntity* player;
   DeceptusI16 direction;
   hold = &engine->player_rope;
   player = &engine->entities[0];
   hold->attached = 0;
   hold->released_rope = hold->rope_index;
   hold->regrab_ticks = ROPE_REGRAB_TICKS;
   hold->grace_ticks = ROPE_GRACE_TICKS;
   /* jumpOff: half the ordinary jump lift, and a push towards the side held. */
   direction = ((input->held & DECEPTUS_RIGHT) != 0) - ((input->held & DECEPTUS_LEFT) != 0);
   player->velocity_x = playerRopeLimit((DeceptusI32)player->velocity_x + direction * ROPE_JUMP_OFF_PUSH);
   player->velocity_y = playerRopeLimit((DeceptusI32)player->velocity_y - ROPE_JUMP_OFF_SPEED + playerRopeGravity(engine));
   deceptusEventPush(engine, DECEPTUS_EVENT_JUMP);
   playerRopeMove(engine);
}

DeceptusU8 deceptusPlayerRopeTick(DeceptusEngine* engine, const DeceptusInput* input)
{
   DeceptusPlayerRope* hold;
   DeceptusEntity* player;
   const DeceptusGrabRope* rope;
   const DeceptusMechanismDef* definition;
   DeceptusI32 dx, dy, square, acceleration_x, acceleration_y, push_256;
   DeceptusFixed previous_x, previous_y, next_x, next_y;
   DeceptusI16 direction, control;
   DeceptusU16 distance, pull;
   DeceptusU8 grabbed;
   hold = &engine->player_rope;
   player = &engine->entities[0];
   if (hold->regrab_ticks)
   {
      --hold->regrab_ticks;
   }
   if (hold->grace_ticks)
   {
      --hold->grace_ticks;
   }
   if (player->in_water)
   {
      deceptusPlayerRopeReset(engine);
      return 0;
   }
   grabbed = 0;
   if (!hold->attached)
   {
      grabbed = playerRopeGrab(engine);
   }
   if (!hold->attached)
   {
      if (hold->grace_ticks && !player->grounded)
      {
         player->velocity_y = playerRopeLimit((DeceptusI32)player->velocity_y + playerRopeGravity(engine));
         playerRopeMove(engine);
         return 1;
      }
      return 0;
   }
   if (hold->rope_index >= engine->grab_ropes.count)
   {
      deceptusPlayerRopeReset(engine);
      return 0;
   }
   rope = &engine->grab_ropes.ropes[hold->rope_index];
   definition = &engine->mechanisms.definitions[rope->mechanism_index];
   if (!engine->mechanisms.states[rope->mechanism_index].enabled)
   {
      deceptusPlayerRopeReset(engine);
      return 0;
   }
   if (!grabbed && (input->pressed & DECEPTUS_JUMP))
   {
      playerRopeJumpOff(engine, input);
      return 1;
   }
   playerRopeSlide(engine);
   playerRopeClimb(engine, input);
   direction = ((input->held & DECEPTUS_RIGHT) != 0) - ((input->held & DECEPTUS_LEFT) != 0);
   if (direction)
   {
      player->facing_left = direction < 0;
   }
   previous_x = player->x;
   previous_y = player->y;
   playerRopeHand(engine, definition, &dx, &dy);
   square = dx * dx + dy * dy;
   acceleration_x = acceleration_y = 0;
   if (square && direction)
   {
      /* the product goes through a 32-bit variable: 816-tcc multiplies a small long constant by a 16-bit
         value in 16 bits. */
      push_256 = playerRopePushShare256(hold);
      push_256 = push_256 * ROPE_CONTROL_256 / 256;
      control = deceptusRateStep(&hold->control_fraction, (DeceptusU16)push_256);
      acceleration_x = (DeceptusI32)direction * control * dy * dy / square;
      acceleration_y = -(DeceptusI32)direction * control * dx * dy / square;
   }
   distance = deceptusGrabRopeDistance(dx, dy);
   if (distance)
   {
      playerRopeBrake(engine, dx, dy, distance);
   }
   player->velocity_x = playerRopeLimit((DeceptusI32)player->velocity_x + acceleration_x);
   player->velocity_y = playerRopeLimit((DeceptusI32)player->velocity_y + playerRopeGravity(engine) + acceleration_y);
   playerRopeMove(engine);
   if (hold->link_length)
   {
      pull = hold->link_length < ROPE_PULL_SPEED ? hold->link_length : ROPE_PULL_SPEED;
      hold->link_length -= pull;
      hold->radius -= pull;
   }
   playerRopeHand(engine, definition, &dx, &dy);
   distance = deceptusGrabRopeDistance(dx, dy);
   if (distance > hold->radius && distance)
   {
      next_x = (DeceptusFixed)(DECEPTUS_FIXED(definition->bounds.x) + dx * hold->radius / distance);
      next_y = (DeceptusFixed)(DECEPTUS_FIXED(definition->bounds.y + DECEPTUS_PLAYER_ROPE_HAND_OFFSET) + dy * hold->radius / distance);
      if (deceptusBodyClear(engine->room, &engine->mechanisms, next_x, next_y, 8, 30))
      {
         player->x = next_x;
         player->y = next_y;
      }
   }
   player->velocity_x = playerRopeLimit((DeceptusI32)player->x - previous_x);
   player->velocity_y = playerRopeLimit((DeceptusI32)player->y - previous_y);
   deceptusGrabRopePin(engine, hold->rope_index, hold->node_index, player->x, player->y - DECEPTUS_FIXED(DECEPTUS_PLAYER_ROPE_HAND_OFFSET));
   player->frame = ropeClimbFrame(hold);
   return 1;
}
