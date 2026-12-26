# Grab rope

The shared C rope ports the original `mechanisms/rope.cpp`,
`mechanisms/grabrope.cpp`, `player/playerrope.cpp` and
`player/playerropehold.cpp` concepts. The imported Mausoleum rope retains
Tiled object **109**, `mausoleum_rope`, at world anchor `(2652, 1392)`
(room anchor `(396, 48)`). Its authored polyline is 234 pixels long with
22 chain bodies. As in the original setup, the final body is one segment
short of the nominal polyline end.

An airborne player automatically grabs a nearby rope. His speed down the
rope is kept: he slides on and the rope brakes him (4 m/s^2). Up and Down
climb at 0.3 m/s; Up stops 0.75 m below the anchor, Down at the rope's
end. Left and Right pump the swing. The push is 0.7 of full strength at
the top and full from 3 m down, and the rope's friction where it hangs
stops the pumped swing near 75 degrees, as in the original.

A fresh Jump releases the player, adds half the normal jump lift and a
1.5 m/s push towards the side held, and keeps his momentum for 36 ticks.
Only the rope he let go of is blocked for 60 ticks; another rope can be
caught at once. Entering water, placing the player or respawning clears
the attachment. Holding Jump before the grab does not immediately release
it.

Speeds use the port's usual mapping (1 m = 48 px = 768 sub-pixels,
original seconds = real seconds); accelerations are shares of the
console gravity. The original brakes the swing by 0.22 of the rope's
pull. The consoles already lose some speed every tick when the hands are
put back on the circle, so they keep only the friction share that gives
the same 75-degree top; at 50 and 25 ticks a second that loss is smaller
and the swing tops out about 5 to 10 degrees higher.

## Shared library boundary

`DECEPTUS_MECH_GRAB_ROPE` definitions are immutable room content. Bounds
identify the anchor and nominal length; `value` is the chain body count.
The importer accepts the source's straight, vertical, plain rope with
zero automatic push strength. Other variants remain explicit unsupported
content, rather than silently becoming this rope.

`src/engine/mechanisms/grabrope.c` and `grabropemotion.c` own chain
integration and constraints. As in the original, the chain touches
nothing: no walls, no mechanisms. The player holds on through his hand
alone. `deceptus_engine.grab_ropes` holds the
caller-owned positions, previous positions and cached arc lengths for at
most two ropes of at most 24 bodies each. No heap storage is used.

`src/engine/player/playerrope.c` owns automatic attachment, pumping and
release. Its caller-owned `deceptus_engine.player_rope` exposes
`attached`, `rope_index` and `node_index`, along with bounded link,
radius and cooldown state. Ordinary player collision remains shared
engine collision. Attached animation uses `DECEPTUS_PLAYER_ROPE` (19):
dstar's eight-frame climb (`player_rope_hang_*`). As in the original, the
frame follows the rope, not a clock: the next frame shows every 0.0408 m
of rope climbed, counted upwards, so he holds his pose while he hangs or
swings. The images are the climb facing right, facing left, then the same
two with the sword on his back. Each is the body with the original's
over-rope layer (both arms, the near leg) laid on top, because the
consoles draw the rope behind the player. The original hangs the rope from
each frame's hand anchor; the consoles hang it from the middle of the
frame, so the converter moves each frame sideways until the glove sits on
the rope. The original has no eye positions for the climb, so the helmet
is not shown on the rope.

The narrow chain API is declared in `include/deceptus/grabrope.h`:

| Function | Contract |
| --- | --- |
| `deceptusGrabRopesInit(engine)` | Validate definitions and initialize caller state; return zero on capacity or geometry failure. |
| `deceptusGrabRopesTick(engine)` | Advance enabled chains once per simulation tick. |
| `deceptusGrabRopePin(engine, rope, node, x, y)` | Constrain a grabbed chain body to the player's hand in room 12.4 coordinates. |
| `deceptusGrabRopeLength(engine, rope)` | Return visible arc length in pixels, or zero for an unavailable rope. |
| `deceptusGrabRopePointAt(engine, rope, distance_px, x, y)` | Query a room-pixel point along the visible chain, clamping past its end; return zero for an unavailable rope. |

Arc lengths are cached during simulation. Drawing queries walk at most
24 cached intervals and do not recompute square roots. The backend owns
sprites, affine matrices, palettes and OAM; it does not update rope or
attachment physics. The consoles draw the original seven-pixel-wide
artwork: the knot, then strand pieces turned along the rope. Tiling the
strand instead of stretching the original 141-pixel image preserves the
original pixel grid.

The map's `pin` property names the image row tied to the anchor; the
Mausoleum rope sets 11, the middle of its knot. The rows above it stand
still above the anchor, so the knot hangs straight over it and the strand
starts at the anchor. The original turns the knot's last rows below the
pin with the rope; the consoles keep the whole knot upright. Every rope
shares one pin (`ROPE_KNOT_PIN` in `include/deceptus/ropelink.h`), and the
importer rejects a rope with another pin, an unknown property, or a
`damping`, `weight` or `slide_friction` other than the original default.

## Console solver differences

The original uses Box2D chain bodies and distance joints. The C port uses
12.4 Verlet positions, two bounded distance-constraint passes and
integer square roots. Player attachment uses the original hand offset,
a shortening link and an anchor-radius constraint. This is a bounded
approximation, not a claim of identical Box2D trajectories. The chain
is damped every tick like the original grab rope (3 per second, the air
it moves through), so the free end trails behind a swinging player and a
let-go rope calms down within about a second. Velocity is capped below
one eight-pixel collision cell per tick. Lengths above 512 pixels and more than 24 chain
bodies are rejected.

`tests/playerrope_tests.c` checks source geometry, cached endpoint
queries, airborne attachment, climbing and its top limit, swing
movement, the jump-off push, release timers, grounded rejection, hanging rendering and capacity
failure. ROM fixtures additionally exercise rendered attachment and
simulation cadence; the opening route remains a separate ordinary-input
integration check.
