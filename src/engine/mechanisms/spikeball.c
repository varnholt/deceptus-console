/* original counterpart: src/game/mechanisms/spikeball.cpp with its default properties.
 *
 * the source hangs a ball from ten Box2D chain bodies and pushes it a little while it swings left.
 * here the ball is a point on a rigid chain, moved by position Verlet steps and pulled back to the
 * chain's length after each one; the push keeps the source's direction. the length and the push were
 * fitted to a Box2D run of the source setup, which settles into a swing between about 78 degrees left
 * and 73 degrees right that turns every 122 ticks; this one swings between 77 and 69 every 124. */
#include "deceptus/spikeball.h"
#include "arith.h"
#include "deceptus/tickrate.h"

/* positions are kept in 1/256 px. */
#define POSITION_SHIFT 8
/* the chain length the fit gave; the Box2D ball keeps 125 to 153 px from the anchor. */
#define CHAIN_LENGTH ((DeceptusI32)140 << POSITION_SHIFT)
/* accelerations in 1/256 px per second squared, stepped in 1/256 of that per tick per tick.
 * 8 m/s^2 at 48 px per metre: 384 px/s^2, of which the fit keeps 27 * 3600 / 256 = 380. */
#define GRAVITY_256 DECEPTUS_ACCEL_256(27L * 3600L)
/* the source's impulse dt * push_factor 0.625 on the 0.64 kg ball, scaled by the fit. */
#define PUSH_256 DECEPTUS_ACCEL_256(4L * 3600L)
/* the anchor is the middle of the 24 px object. */
#define ANCHOR_OFFSET 12
/* the ball's 0.45 m radius. */
#define BALL_RADIUS 21
/* links sit at the eighths of the chain; the eighth one lies under the ball. */
#define LINK_STEPS (SPIKE_BALL_LINKS + 1)
#define LINK_STEPS_SHIFT 3
typedef char link_steps_are_a_power_of_two[(LINK_STEPS == (1 << LINK_STEPS_SHIFT)) ? 1 : -1];
/* the largest factor of a 16x16-bit product. */
#define LARGEST_16_BIT_FACTOR 65535UL
typedef char chain_length_fits_a_16_bit_factor[(CHAIN_LENGTH <= LARGEST_16_BIT_FACTOR) ? 1 : -1];

/* tan of the angles from straight down halfway between two ball images, in 1/256: image k shows the
 * ball turned 90 - 11.25 k degrees from straight down towards the right. they fall from first to
 * last, which ballImage's search relies on. */
static const DeceptusI16 rotation_bounds[SPIKE_BALL_ROTATIONS - 1] =
   {2599, 844, 479, 312, 210, 137, 78, 25, -25, -78, -137, -210, -312, -479, -844, -2599};

static const SpikeBall* findBall(const DeceptusMechanismSet* set, DeceptusU16 index)
{
   DeceptusU8 ball;
   for (ball = 0; ball < set->spike_ball_count; ++ball)
   {
      if (set->spike_balls[ball].mechanism_index == index)
      {
         return &set->spike_balls[ball];
      }
   }
   return 0;
}

/* the products below give exactly the c products' bits; 16-bit factors take the cpu's own multiply
 * where c would call a 32-bit multiply routine. */
static DeceptusU32 magnitudeOf(DeceptusI32 value)
{
   return (value < 0) ? (DeceptusU32)-value : (DeceptusU32)value;
}

static DeceptusU32 squareOf(DeceptusI32 value)
{
   DeceptusU32 magnitude;
   magnitude = magnitudeOf(value);
   if (magnitude <= LARGEST_16_BIT_FACTOR)
   {
      return arithSquareU16((DeceptusU16)magnitude);
   }
   return (DeceptusU32)(value * value);
}

static DeceptusI32 timesChainLength(DeceptusU32 magnitude)
{
   if (magnitude <= LARGEST_16_BIT_FACTOR)
   {
      return (DeceptusI32)arithMulU16((DeceptusU16)magnitude, (DeceptusU16)CHAIN_LENGTH);
   }
   return (DeceptusI32)(magnitude * (DeceptusU32)CHAIN_LENGTH);
}

/* value * CHAIN_LENGTH / length, truncated toward zero. a quotient of a 16-bit length that fits 16 bits,
 * as every one near the chain does, takes the cpu's own divide where c would call a 32-bit routine. */
static DeceptusI32 scaleToChain(DeceptusI32 value, DeceptusI32 length)
{
   DeceptusI32 product, quotient;
   product = timesChainLength(magnitudeOf(value));
   if ((product >= 0) && (length <= (DeceptusI32)LARGEST_16_BIT_FACTOR))
   {
      quotient = (DeceptusI32)arithDivU32U16((DeceptusU32)product, (DeceptusU16)length);
   }
   else
   {
      quotient = product / length;
   }
   return (value < 0) ? -quotient : quotient;
}

static void swing(SpikeBall* ball)
{
   DeceptusI32 velocity_x, velocity_y, length;
   DeceptusI16 push;
   velocity_x = ball->x - ball->previous_x;
   velocity_y = (ball->y - ball->previous_y) + deceptusRateStep(&ball->gravity_fraction, GRAVITY_256);
   if (velocity_x < 0)
   {
      /* the source pushes the ball left and down while it moves left. */
      push = deceptusRateStep(&ball->push_fraction, PUSH_256);
      velocity_x -= push;
      velocity_y += push;
   }
   ball->previous_x = ball->x;
   ball->previous_y = ball->y;
   ball->x += velocity_x;
   ball->y += velocity_y;
   length = (DeceptusI32)arithRootU32(squareOf(ball->x) + squareOf(ball->y));
   if (length != 0)
   {
      ball->x = scaleToChain(ball->x, length);
      ball->y = scaleToChain(ball->y, length);
   }
}

static DeceptusI16 anchorX(const DeceptusMechanismSet* set, DeceptusU16 index)
{
   return (DeceptusI16)(set->definitions[index].bounds.x + ANCHOR_OFFSET);
}

static DeceptusI16 anchorY(const DeceptusMechanismSet* set, DeceptusU16 index)
{
   return (DeceptusI16)(set->definitions[index].bounds.y + ANCHOR_OFFSET);
}

/* nonzero when the circle at centre_x, centre_y with BALL_RADIUS reaches into bounds. */
static DeceptusU8 touches(DeceptusI16 centre_x, DeceptusI16 centre_y, const DeceptusRect* bounds)
{
   DeceptusI32 near_x, near_y;
   near_x = centre_x;
   near_y = centre_y;
   if (near_x < bounds->x)
   {
      near_x = bounds->x;
   }
   else if (near_x > bounds->x + bounds->width)
   {
      near_x = bounds->x + bounds->width;
   }
   if (near_y < bounds->y)
   {
      near_y = bounds->y;
   }
   else if (near_y > bounds->y + bounds->height)
   {
      near_y = bounds->y + bounds->height;
   }
   near_x -= centre_x;
   near_y -= centre_y;
   return (DeceptusI32)(squareOf(near_x) + squareOf(near_y)) < (DeceptusI32)BALL_RADIUS * BALL_RADIUS;
}

/* height * bound for a height above the anchor's (positive). */
static DeceptusI32 heightTimesBound(DeceptusI32 height, DeceptusI16 bound)
{
   DeceptusI32 product;
   if (height > (DeceptusI32)LARGEST_16_BIT_FACTOR)
   {
      return height * bound;
   }
   product = (DeceptusI32)arithMulU16((DeceptusU16)height, (DeceptusU16)((bound < 0) ? -bound : bound));
   return (bound < 0) ? -product : product;
}

static DeceptusU8 ballImage(const SpikeBall* ball)
{
   DeceptusI32 across;
   DeceptusU8 first, last, middle;
   /* at or above the anchor's height: the outermost image on that side. kept to plain branches and
    * a loop with a single comparison: a while loop guarded by image < count && comparison froze the
    * SNES build. */
   if (ball->y <= 0)
   {
      if (ball->x > 0)
      {
         return 0;
      }
      return SPIKE_BALL_ROTATIONS - 1;
   }
   across = ball->x << POSITION_SHIFT;
   /* the first bound the ball lies right of, or the last image: as the bounds fall, so do their
    * products with the ball's height, and the images from that bound on all qualify. */
   first = 0;
   last = SPIKE_BALL_ROTATIONS - 1;
   while (first < last)
   {
      middle = (DeceptusU8)((first + last) / 2);
      if (across >= heightTimesBound(ball->y, rotation_bounds[middle]))
      {
         last = middle;
      }
      else
      {
         first = (DeceptusU8)(middle + 1);
      }
   }
   return first;
}

void spikeBallsInit(DeceptusMechanismSet* set)
{
   SpikeBall* ball;
   DeceptusU16 index;
   set->spike_ball_count = 0;
   for (index = 0; index < set->count; ++index)
   {
      if ((set->definitions[index].kind != MECHANISM_SPIKE_BALL) || (set->spike_ball_count == SPIKE_BALL_CAPACITY))
      {
         continue;
      }
      ball = &set->spike_balls[set->spike_ball_count++];
      ball->mechanism_index = (DeceptusU8)index;
      ball->x = CHAIN_LENGTH;
      ball->y = 0;
      ball->previous_x = ball->x;
      ball->previous_y = ball->y;
      ball->gravity_fraction = 0;
      ball->push_fraction = 0;
   }
}

DeceptusU8 spikeBallsTick(DeceptusMechanismSet* set, const DeceptusRect* bounds)
{
   SpikeBall* ball;
   DeceptusU8 index, touched;
   touched = 0;
   for (index = 0; index < set->spike_ball_count; ++index)
   {
      ball = &set->spike_balls[index];
      swing(ball);
      if (touches(
             (DeceptusI16)(anchorX(set, ball->mechanism_index) + (ball->x >> POSITION_SHIFT)),
             (DeceptusI16)(anchorY(set, ball->mechanism_index) + (ball->y >> POSITION_SHIFT)),
             bounds
          ))
      {
         touched = 1;
      }
   }
   return touched;
}

/* position * part / LINK_STEPS, truncated toward zero as c division, in pixels. the parts are drawn
 * every presentation: a 32-bit multiply and divide per link cost the 65816 a fifth of the spike ball
 * room's time, where at most seven additions and a shift do. */
static DeceptusI16 linkOffset(DeceptusI32 position, DeceptusU8 part)
{
   DeceptusI32 product;
   DeceptusU8 step;
   product = 0;
   for (step = 0; step < part; ++step)
   {
      product += position;
   }
   product = (product < 0) ? -((-product) >> LINK_STEPS_SHIFT) : (product >> LINK_STEPS_SHIFT);
   return (DeceptusI16)(product >> POSITION_SHIFT);
}

void spikeBallDrawArea(const DeceptusMechanismSet* set, DeceptusU16 index, DeceptusRect* area)
{
   const SpikeBall* ball;
   DeceptusI16 left, top, width, height;
   left = 0;
   top = 0;
   width = 0;
   height = 0;
   ball = findBall(set, index);
   /* a ball without its swing state is drawn with its corner at the anchor, a swinging one centred
    * on its position; the links lie between the anchor and the ball. branches, not ?:, for 816-tcc. */
   if (ball != 0)
   {
      width = (DeceptusI16)(ball->x >> POSITION_SHIFT);
      height = (DeceptusI16)(ball->y >> POSITION_SHIFT);
   }
   if (width < 0)
   {
      left = width;
      width = (DeceptusI16)-width;
   }
   if (height < 0)
   {
      top = height;
      height = (DeceptusI16)-height;
   }
   area->x = (DeceptusI16)(anchorX(set, index) + left - SPIKE_BALL_FRAME_SIZE / 2);
   area->y = (DeceptusI16)(anchorY(set, index) + top - SPIKE_BALL_FRAME_SIZE / 2);
   area->width = (DeceptusI16)(width + 2 * SPIKE_BALL_FRAME_SIZE);
   area->height = (DeceptusI16)(height + 2 * SPIKE_BALL_FRAME_SIZE);
}

void spikeBallPart(const DeceptusMechanismSet* set, DeceptusU16 index, DeceptusU8 part, DeceptusU8* image, DeceptusI16* x, DeceptusI16* y)
{
   const SpikeBall* ball;
   ball = findBall(set, index);
   if (ball == 0)
   {
      *image = SPIKE_BALL_ROTATIONS / 2;
      *x = anchorX(set, index);
      *y = anchorY(set, index);
      return;
   }
   if (part == 0)
   {
      *image = ballImage(ball);
      *x = (DeceptusI16)(anchorX(set, index) + (ball->x >> POSITION_SHIFT) - SPIKE_BALL_FRAME_SIZE / 2);
      *y = (DeceptusI16)(anchorY(set, index) + (ball->y >> POSITION_SHIFT) - SPIKE_BALL_FRAME_SIZE / 2);
      return;
   }
   /* the source alternates its two link sprites along the chain, starting with the first. a ?: stored
    * through a pointer is miscompiled by 816-tcc (docs/SNES.md), hence the branches. */
   if (part & 1)
   {
      *image = SPIKE_BALL_IMAGE_LINK_A;
   }
   else
   {
      *image = SPIKE_BALL_IMAGE_LINK_B;
   }
   *x = (DeceptusI16)(anchorX(set, index) + linkOffset(ball->x, part) - SPIKE_BALL_LINK_SIZE / 2);
   *y = (DeceptusI16)(anchorY(set, index) + linkOffset(ball->y, part) - SPIKE_BALL_LINK_SIZE / 2);
}

/* a chain along one axis, link by link from the anchor: linkOffset's quotient for the next part,
 * kept in 16 bits as whole eighths of the magnitude plus the remainder's share. */
typedef struct
{
   DeceptusI32 position;
   DeceptusU16 eighths, sum;
   DeceptusU8 remainder, negative, wide;
} LinkAxis;

static void linkAxisStart(LinkAxis* axis, DeceptusI32 position)
{
   DeceptusU16 magnitude;
   axis->position = position;
   axis->sum = 0;
   axis->wide = (position > (DeceptusI32)LARGEST_16_BIT_FACTOR) || (position < -(DeceptusI32)LARGEST_16_BIT_FACTOR);
   axis->negative = position < 0;
   magnitude = (DeceptusU16)(axis->negative ? -position : position);
   axis->eighths = (DeceptusU16)(magnitude >> LINK_STEPS_SHIFT);
   axis->remainder = (DeceptusU8)(magnitude & (LINK_STEPS - 1));
}

static DeceptusI16 linkAxisOffset(LinkAxis* axis, DeceptusU8 part)
{
   DeceptusU16 quotient;
   if (axis->wide)
   {
      return linkOffset(axis->position, part);
   }
   axis->sum = (DeceptusU16)(axis->sum + axis->eighths);
   quotient = (DeceptusU16)(axis->sum + (((DeceptusU16)axis->remainder * part) >> LINK_STEPS_SHIFT));
   /* the truncated quotient is shifted as a signed value: a negative one rounds away from zero. */
   if (axis->negative)
   {
      return (DeceptusI16) - (DeceptusI16)((quotient + ((1U << POSITION_SHIFT) - 1)) >> POSITION_SHIFT);
   }
   return (DeceptusI16)(quotient >> POSITION_SHIFT);
}

void spikeBallParts(const DeceptusMechanismSet* set, DeceptusU16 index, DeceptusU8* images, DeceptusI16* xs, DeceptusI16* ys)
{
   const SpikeBall* ball;
   LinkAxis across, down;
   DeceptusI16 anchor_x, anchor_y;
   DeceptusU8 part;
   ball = findBall(set, index);
   if (ball == 0)
   {
      for (part = 0; part < SPIKE_BALL_PART_COUNT; ++part)
      {
         spikeBallPart(set, index, part, &images[part], &xs[part], &ys[part]);
      }
      return;
   }
   anchor_x = anchorX(set, index);
   anchor_y = anchorY(set, index);
   images[0] = ballImage(ball);
   xs[0] = (DeceptusI16)(anchor_x + (ball->x >> POSITION_SHIFT) - SPIKE_BALL_FRAME_SIZE / 2);
   ys[0] = (DeceptusI16)(anchor_y + (ball->y >> POSITION_SHIFT) - SPIKE_BALL_FRAME_SIZE / 2);
   linkAxisStart(&across, ball->x);
   linkAxisStart(&down, ball->y);
   for (part = 1; part < SPIKE_BALL_PART_COUNT; ++part)
   {
      /* the source alternates its two link sprites along the chain, starting with the first. */
      if (part & 1)
      {
         images[part] = SPIKE_BALL_IMAGE_LINK_A;
      }
      else
      {
         images[part] = SPIKE_BALL_IMAGE_LINK_B;
      }
      xs[part] = (DeceptusI16)(anchor_x + linkAxisOffset(&across, part) - SPIKE_BALL_LINK_SIZE / 2);
      ys[part] = (DeceptusI16)(anchor_y + linkAxisOffset(&down, part) - SPIKE_BALL_LINK_SIZE / 2);
   }
}
