/* original counterpart: data/scripts/enemies/insect.lua. */
#include "deceptus/insect.h"
#include "deceptus/tickrate.h"

/* the source shows a walking frame for 40 ms and a resting frame for 200 ms. */
#define INSECT_WALK_FRAMES_PER_SECOND 25
#define INSECT_WALK_FRAME_COUNT 4
#define INSECT_REST_FRAMES_PER_SECOND 5
#define INSECT_REST_FRAME_COUNT 5
#define INSECT_FIRST_REST_FRAME INSECT_WALK_FRAME_COUNT
/* a speed in 1/256 sub-pixel per tick times a time in 1/INSECT_TIME_ONE tick, in sub-pixels. */
#define INSECT_DISTANCE_SHIFT 12
#define INSECT_DISTANCE_ONE (1L << INSECT_DISTANCE_SHIFT)

typedef char InsectDistanceShiftMatchesUnits[(INSECT_DISTANCE_ONE == 256L * INSECT_TIME_ONE) ? 1 : -1];

static const DeceptusI8 insect_step_x[INSECT_DIRECTION_COUNT] = {0, 0, 1, -1, 1, -1, 1, -1};
static const DeceptusI8 insect_step_y[INSECT_DIRECTION_COUNT] = {-1, 1, 0, 0, -1, -1, 1, 1};

/* the source draws from math.random; the port uses the same deterministic generator as the other
 * enemies, so every insect repeats its walks from its seed. a value 0..255. */
static DeceptusU8 nextRandom(Insect* insect)
{
   insect->random_seed = (DeceptusU16)(insect->random_seed * 17U + 31U);
   return (DeceptusU8)(insect->random_seed >> 8);
}

static DeceptusU16 randomDuration(Insect* insect, DeceptusU16 minimum, DeceptusU16 maximum)
{
   return (DeceptusU16)(minimum + ((arithMulU16(nextRandom(insect), maximum - minimum) + 128) >> 8));
}

static DeceptusFixed clamp(DeceptusFixed value, DeceptusFixed minimum, DeceptusFixed maximum)
{
   if (value < minimum)
   {
      return minimum;
   }
   return (value > maximum) ? maximum : value;
}

static DeceptusU16 directionSpeed(const InsectSettings* settings, DeceptusU8 direction)
{
   return ((insect_step_x[direction] != 0) && (insect_step_y[direction] != 0)) ? settings->diagonal_speed : settings->axis_speed;
}

#define INSECT_TIME_UNREACHABLE 0xFFFFU

/* the time a walk needs to reach the boundary it heads for on one axis, rounded to nearest. */
static DeceptusU16 timeToBoundary(DeceptusFixed position, DeceptusI8 step, DeceptusFixed minimum, DeceptusFixed maximum, DeceptusU16 speed)
{
   DeceptusU16 distance;
   DeceptusU32 time;
   if (step == 0)
   {
      return INSECT_TIME_UNREACHABLE;
   }
   distance = (DeceptusU16)((step > 0) ? (maximum - position) : (position - minimum));
   time = arithDivU32U16(((DeceptusU32)distance << INSECT_DISTANCE_SHIFT) + (speed >> 1), speed);
   return (time < INSECT_TIME_UNREACHABLE) ? (DeceptusU16)time : INSECT_TIME_UNREACHABLE;
}

/* where the walk ends on one axis. a walk cut short by this axis's boundary ends on it, as the
 * source does. */
static DeceptusFixed walkDestination(
   DeceptusFixed position,
   DeceptusI8 step,
   DeceptusFixed minimum,
   DeceptusFixed maximum,
   DeceptusU16 speed,
   DeceptusU16 duration,
   DeceptusU16 time_to_boundary
)
{
   DeceptusFixed distance;
   if ((step != 0) && (duration == time_to_boundary))
   {
      return (step > 0) ? maximum : minimum;
   }
   distance = (DeceptusFixed)((arithMulU16(speed, duration) + INSECT_DISTANCE_ONE / 2) >> INSECT_DISTANCE_SHIFT);
   return clamp((DeceptusFixed)(position + step * distance), minimum, maximum);
}

/* the position on one axis while walking: the destination less the part of the walk still left. */
static DeceptusFixed walkPosition(
   DeceptusFixed destination,
   DeceptusI8 step,
   DeceptusFixed minimum,
   DeceptusFixed maximum,
   DeceptusU16 speed,
   DeceptusU16 remaining
)
{
   DeceptusFixed distance;
   distance = (DeceptusFixed)((arithMulU16(speed, remaining) + INSECT_DISTANCE_ONE / 2) >> INSECT_DISTANCE_SHIFT);
   return clamp((DeceptusFixed)(destination - step * distance), minimum, maximum);
}

static void startResting(Insect* insect, const InsectSettings* settings)
{
   insect->resting = 1;
   insect->remaining = randomDuration(insect, settings->rest_minimum, settings->rest_maximum);
   insect->elapsed = 0;
}

static DeceptusU8 isBlocked(const Insect* insect, const InsectSettings* settings, DeceptusU8 direction)
{
   DeceptusI8 x, y;
   x = insect_step_x[direction];
   y = insect_step_y[direction];
   return ((x < 0) && (insect->x <= settings->left)) || ((x > 0) && (insect->x >= settings->right)) ||
          ((y < 0) && (insect->y <= settings->top)) || ((y > 0) && (insect->y >= settings->bottom));
}

static void startWalking(Insect* insect, const InsectSettings* settings)
{
   DeceptusU8 candidates[INSECT_DIRECTION_COUNT], count, direction;
   DeceptusU16 speed, duration, time_x, time_y;
   count = 0;
   for (direction = 0; direction < INSECT_DIRECTION_COUNT; ++direction)
   {
      if (!isBlocked(insect, settings, direction))
      {
         candidates[count++] = direction;
      }
   }
   /* a rectangle too small to move in still shows the resting animation. */
   if (count == 0)
   {
      startResting(insect, settings);
      return;
   }
   direction = candidates[nextRandom(insect) % count];
   speed = directionSpeed(settings, direction);
   duration = randomDuration(insect, settings->walk_minimum, settings->walk_maximum);
   time_x = timeToBoundary(insect->x, insect_step_x[direction], settings->left, settings->right, speed);
   time_y = timeToBoundary(insect->y, insect_step_y[direction], settings->top, settings->bottom, speed);
   duration = (time_x < duration) ? time_x : duration;
   duration = (time_y < duration) ? time_y : duration;
   insect->direction = direction;
   insect->destination_x = walkDestination(insect->x, insect_step_x[direction], settings->left, settings->right, speed, duration, time_x);
   insect->destination_y = walkDestination(insect->y, insect_step_y[direction], settings->top, settings->bottom, speed, duration, time_y);
   insect->remaining = duration;
   insect->elapsed = 0;
   insect->resting = 0;
}

void insectStart(Insect* insect, const InsectSettings* settings, DeceptusU16 random_seed)
{
   insect->x = (DeceptusFixed)(settings->left + ((settings->right - settings->left) >> 1));
   insect->y = (DeceptusFixed)(settings->top + ((settings->bottom - settings->top) >> 1));
   insect->random_seed = random_seed;
   insect->direction = 0;
   startWalking(insect, settings);
}

void insectTick(Insect* insect, const InsectSettings* settings)
{
   DeceptusU16 left, passed, speed;
   left = INSECT_TIME_ONE;
   while (left > 0)
   {
      passed = (insect->remaining < left) ? insect->remaining : left;
      left -= passed;
      insect->remaining -= passed;
      insect->elapsed += passed;
      if (!insect->resting)
      {
         speed = directionSpeed(settings, insect->direction);
         insect->x = walkPosition(
            insect->destination_x, insect_step_x[insect->direction], settings->left, settings->right, speed, insect->remaining
         );
         insect->y = walkPosition(
            insect->destination_y, insect_step_y[insect->direction], settings->top, settings->bottom, speed, insect->remaining
         );
      }
      if (insect->remaining == 0)
      {
         if (insect->resting)
         {
            startWalking(insect, settings);
         }
         else
         {
            startResting(insect, settings);
         }
      }
   }
}

DeceptusU8 insectFrame(const Insect* insect)
{
   DeceptusU16 shown;
   if (insect->resting)
   {
      shown = (DeceptusU16)arithDivU32U16(arithMulU16(insect->elapsed, INSECT_REST_FRAMES_PER_SECOND), INSECT_TIME_ONE * DECEPTUS_TICK_HZ);
      return (DeceptusU8)(INSECT_FIRST_REST_FRAME + shown % INSECT_REST_FRAME_COUNT);
   }
   shown = (DeceptusU16)arithDivU32U16(arithMulU16(insect->elapsed, INSECT_WALK_FRAMES_PER_SECOND), INSECT_TIME_ONE * DECEPTUS_TICK_HZ);
   return (DeceptusU8)(shown % INSECT_WALK_FRAME_COUNT);
}
