#include <assert.h>
#include <string.h>
#include "deceptus/game.h"

static DeceptusU8 cells[80 * 64];
static DeceptusEngine engine, baseline;
static DeceptusRoom room;
static DeceptusMechanismDef rope = {109, {320, 48, 7, 234}, 0, 0, 22, DECEPTUS_MECH_GRAB_ROPE, 1, 0};
static const DeceptusVideoCaps video = {240, 160, DECEPTUS_DRAW_CAPACITY};

static void setup(void)
{
   DeceptusU16 x;
   memset(&room, 0, sizeof(room));
   memset(cells, 0, sizeof(cells));
   for (x = 0; x < 80; ++x)
   {
      cells[50 * 80 + x] = DECEPTUS_SOLID;
   }
   room.collision = cells;
   room.columns = 80;
   room.rows = 64;
   room.spawn_x = 320;
   room.spawn_y = 288;
   room.patrol_x = -1;
   room.door_x = -1;
   room.max_health = 100;
   room.mechanisms = &rope;
   room.mechanism_count = 1;
   deceptusInit(&engine, &room, &video);
}

int main(void)
{
   DeceptusU16 tick, radius;
   DeceptusI16 x, y;
   DeceptusFixed still_x, still_y;
   DeceptusFrame frame;
   setup();
   assert(!engine.content_error && engine.grab_ropes.count == 1);
   assert(engine.mechanisms.states[0].visible);
   assert(engine.grab_ropes.ropes[0].node_count == 22);
   assert(deceptusGrabRopePointAt(&engine, 0, 0, &x, &y) && x == 320 && y == 48);
   /* the rope starts hanging at rest, its links stretched by the default gravity. */
   assert(deceptusGrabRopePointAt(&engine, 0, 1000, &x, &y) && y == 300);
   assert(deceptusGrabRopeLength(&engine, 0) == 252);
   deceptusTick(&engine, 0);
   assert(engine.player_rope.attached && engine.player_rope.node_index > 0);
   deceptusRender(&engine, &frame);
   assert(frame.count && frame.draws[0].kind == DECEPTUS_PLAYER_ROPE);
   baseline = engine;
   for (tick = 0; tick < 30; ++tick)
   {
      deceptusTick(&engine, 0);
   }
   still_x = engine.entities[0].x;
   still_y = engine.entities[0].y;
   engine = baseline;
   for (tick = 0; tick < 30; ++tick)
   {
      deceptusTick(&engine, DECEPTUS_UP | DECEPTUS_DOWN);
   }
   assert(engine.entities[0].x == still_x && engine.entities[0].y == still_y);
   /* up climbs: his hold moves up the rope at 0.3 m/s, but stops 0.75 m below the anchor. down climbs back. */
   engine = baseline;
   radius = engine.player_rope.radius;
   for (tick = 0; tick < 60; ++tick)
   {
      deceptusTick(&engine, DECEPTUS_UP);
   }
   assert(engine.player_rope.attached && engine.player_rope.radius < radius - DECEPTUS_FIXED(12));
   for (tick = 0; tick < 1200; ++tick)
   {
      deceptusTick(&engine, DECEPTUS_UP);
   }
   assert(engine.player_rope.attached && engine.player_rope.radius > DECEPTUS_FIXED(36));
   assert(engine.player_rope.radius < DECEPTUS_FIXED(36 + 10));
   radius = engine.player_rope.radius;
   for (tick = 0; tick < 60; ++tick)
   {
      deceptusTick(&engine, DECEPTUS_DOWN);
   }
   assert(engine.player_rope.attached && engine.player_rope.radius > radius + DECEPTUS_FIXED(12));
   engine = baseline;
   for (tick = 0; tick < 45; ++tick)
   {
      deceptusTick(&engine, DECEPTUS_RIGHT);
   }
   assert(engine.player_rope.attached && engine.entities[0].x > still_x + DECEPTUS_FIXED(12));
   assert(engine.health == 100 && !engine.content_error);
   x = engine.entities[0].velocity_x;
   deceptusTick(&engine, DECEPTUS_JUMP | DECEPTUS_RIGHT);
   assert(!engine.player_rope.attached && engine.player_rope.regrab_ticks == 60);
   assert(engine.player_rope.grace_ticks == 36);
   /* jumping off pushes him the way he holds. */
   assert(engine.entities[0].velocity_x > x + 10);
   deceptusPlacePlayer(&engine, 320, 288);
   assert(!engine.player_rope.attached && !engine.player_rope.regrab_ticks);
   engine.entities[0].grounded = 1;
   deceptusTick(&engine, 0);
   assert(!engine.player_rope.attached);
   rope.value = 25;
   setup();
   assert(engine.content_error);
   rope.value = 22;
   return 0;
}
