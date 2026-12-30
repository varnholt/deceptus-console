# How each console fits the original

The consoles play the original Deceptus opening with its own art, maps and rules.
They cannot keep everything: less memory, fewer colours and slower processors force
choices. This page lists those choices in one place: what the original does, what each
console does instead, and why.

It covers what you can see or feel while playing. How the speed is reached is in the
platform guides: [GBA](../GBA.md), [SNES](SNES.md), [Mega Drive](MEGA_DRIVE.md),
[Amiga](AMIGA.md), [MS-DOS](DOS.md). Missing features and content are listed in [status](STATUS.md) and
the [porting backlog](PORTING_BACKLOG.md).

Short names below: SMD is the Mega Drive, A500 and A1200 are the two Amiga builds, DOS is
the MS-DOS PC build.

## Rules that hold everywhere

- **Pixels stay as drawn.** Art keeps its size and pixel grid. Nothing is scaled,
  resampled or dithered, with one exception: the headtorch beam on the Amiga (see below).
- **Game speed is real time.** Every rate in the content is in seconds; each console
  turns it into ticks for its own tick rate. A late picture is caught up with extra
  ticks, not by slowing the game ([simulation timing](ARCHITECTURE.md#simulation-timing)).
  The SMD still plays slower than real time in busy rooms; see [status](STATUS.md).
- **Art changes are made by the converter, never by hand.** Colour fitting, frame
  selection and tinting happen in `tools/`.

## Screen and camera

| | Original | GBA | SNES | SMD | A500 / A1200 | DOS |
| --- | --- | --- | --- | --- | --- | --- |
| View in pixels | 640 x 360 | 240 x 160 | 256 x 224 | 320 x 224 | 320 x 224 | 320 x 200 |
| Camera | follows with its own easing and focus rules | locked on the player | locked | locked | locked | locked |

- **Why:** the screen sizes are the hardware's. The locked camera keeps the player
  centred across and three quarters down the screen, with no easing. It is cheap, the same
  on every console, and scrolls in small, even steps that the tile streaming can keep up
  with (`updateCamera` in `src/game/deceptus.c`).
- **DOS:** VGA's 256-colour mode has 200 rows, so the view is 24 rows shorter than on the
  Amiga. The dialogue box and the prompt keep their distance to the bottom edge; the menus
  moved up 12 rows (`src/platform/dos/video/ui.c`).

## Game rate

| | Original | GBA | SNES | SMD | A500 | A1200 | DOS |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Game ticks per second | 60 | 60 | 60 | 60 | 25 | 50 | 60 |

- **Why:** the A500 cannot draw 50 pictures a second, so it runs one tick per picture at
  25 Hz (`MACHINE_TICK_HZ` in `tools/amiga_opening_assets.py`). Timings stay in seconds,
  so the game is equally fast, only less smooth.
- **Side effect:** at 25 and 50 ticks a pumped rope swing tops out about 5 to 10 degrees
  higher than at 60 ([rope](ROPE.md)).
- **DOS:** 60 ticks a second, shown as 35 pictures a second (every second frame of the
  70 Hz VGA display). Each picture is drawn for its moment between two ticks, so movement
  stays even.

## Colours

| | What gets its own colours |
| --- | --- |
| Original | Full colour, with blending and shaders |
| GBA | 15 background palette banks of 16 colours per room; sprites in 256-colour mode. The player has colour slots 0 to 51; with the sword, 32 colours in slots 2 to 33 ([sword](SWORD.md)) |
| SNES | 7 background banks of 16 colours; the player one 16-colour palette, every other sprite family its own |
| SMD | 2 background banks; the player bank 2 (13 fitted colours plus black and white); all other sprites share bank 3 (15 colours). RGB333 colour depth |
| A500 / A1200 | 16 colours per room, shared by the scenery, enemies and mechanisms; the player has 15 colours of its own (hardware sprites) |
| DOS | 254 colours per room, shared by everything in the room (the two others are the interface's black and white). Up to 48 of them are kept for the sky, so the thunderstorm can light it alone. RGB666 colour depth |

- **Why:** palette size is the hardware's. Colours are fitted per room by the converter
  (Oklab distance, no dithering). Some original colours merge with near neighbours; the
  per-room `budget.json` files show how much survives.
- **Amiga detail:** because one room palette is built from everything that can appear in
  the room, adding an object to a room can move some background colours by one step
  (seen with the hearts, #157).
- **DOS detail:** no room of the opening fits in 254 colours exactly; the fitted palettes
  lose only near neighbours. Sprites count a quarter as much as the scenery when the
  colours are chosen (`tools/dos_assets.py`); `build/dos/assets/gfx/roomNN-preview.png`
  shows the result.
- **Water:** the original draws translucent water over swimmers. No console can blend
  that, so swim frames are tinted a quarter of the way to the water colour instead
  (`tools/water_tint.py`).
- **Thunderstorm:** the flash only rewrites the sky and far forest colours. On the Amiga
  the sprites then use the nearest unlit colour ([content pipeline](CONTENT_PIPELINE.md)).

## Player animations

The original player sheet has 30 animations without the sword, including death, dash,
double jump, wall slide, landing and dust. The consoles show a subset.

| | Original | All consoles |
| --- | --- | --- |
| Standing | idle 8 frames, plus blink | idle 8 frames |
| Running | run, run start and stop | run 8 frames |
| Jumping | jump start, up 2, midair 3, down 2, landing, dust | first frame of up, first frame of down |
| Crouching | bend down, crouched idle and blink | bend down 7 frames |
| Swimming | swim, swim idle | swim (in rooms with water) |
| On the rope | its own hanging animation | the 3 midair jump frames ([content pipeline](CONTENT_PIPELINE.md#grab-rope-artwork)) |
| Dying | death animation, then respawn | no animation: back at the checkpoint at once, full health |

- **Why:** 26 normal frames (`selection` in `tools/source_sprites.py`) cover what the
  opening needs and fit every console's sprite memory. Abilities the opening does not
  use (dash, double jump, wall slide) have no frames.
- **Left and right:** only right-facing normal frames are stored. Left is mirrored, by
  the hardware on GBA, SNES and SMD, and into a small cache on the Amiga.

### With the sword

After the sword is taken, the sword set replaces the normal frames. It keeps every
clip the original uses for the opening: idle 8, run 10, jump up 2, midair 3, down 2,
crouch 1, swim 8 and swim idle 5, plus the standing attack (12 frames, 144 x 72), the
crouching attack (9) and the jump attack (12). That is 72 frames per side, 144 in all,
and both sides are stored (`SWORD_CLIPS` in `tools/gba_assets.py`).

- **Not ported:** sword combos, impact particles, camera shake and attack movement
  limits. Attacking under water is ignored ([sword](SWORD.md)).

## What the Amiga loads per room

The cartridge consoles keep all art in ROM and copy what is on screen into video memory.
The PC loads one file per room with everything the room can show, with and without the
sword (400 KB to 1 MB); 4 MB of memory leaves room to spare.
The Amiga loads each room from disk into its small RAM, so it only loads the art the room
can need (`room_families` in `tools/amiga_opening_assets.py`):

- rope pieces and the hanging player only in rooms with a rope;
- swimming frames and the splash only in rooms with water;
- each mechanism and enemy only where it is placed (levers, spikes, hearts, rats, ...);
- the headtorch, the inventory icons and the player in every room.

Each room exists twice on disk: without and with the sword. The player's hardware
sprite frames take about 17 KB per room without the sword (about 25 KB with rope or
water) and about 90 KB with it, because of the bigger and two-sided sword set.

## Effects

| Effect | Original | Consoles |
| --- | --- | --- |
| Headtorch light | shader light with shadows and dust | a 64 x 32 light sprite with 16 warm levels; on the Amiga a dithered checkerboard of white inside the beam's shape (`DITHERED_FAMILIES` in `tools/amiga_native_assets.py`); on DOS 4 strengths of the warm light added to what lies under it, through one colour table per strength |
| Sword ward ring | live shader | a 24-frame precomputed loop, outer glow cropped ([content pipeline](CONTENT_PIPELINE.md#sword-ward-shader)) |
| Water surface | live simulation | a 12-frame loop computed offline; ambient foam left out |
| Graveyard backdrop | parallax layers and ghosts | one still layer, no ghosts |
| Message box | original artwork | original artwork on GBA and Amiga; plain box with the original font on SNES, SMD and DOS (#11). On the Amiga the rows beside the box show colour 0, not the room ([Amiga](AMIGA.md#message-box)) |
| Text | TrueType font | the original bitmap font at 13 px, ASCII only |

## Ropes

| | Original | GBA | SNES | SMD | A500 / A1200 | DOS |
| --- | --- | --- | --- | --- | --- | --- |
| Rope physics | Box2D chain of 22 bodies | fixed-point chain, 22 bodies | 3 segments | 12 segments | one straight, stiff line swinging round its anchor | fixed-point chain, 22 bodies |
| Drawn as | stretched rope texture | 8 px strand pieces turned along the rope | same | same | 20 px pieces along the straight line | same as GBA |

- **Why:** every chain segment costs square roots and a division per tick. The SNES and
  SMD cap the chain (`SNES_ROPE_SEGMENTS`, `SMD_ROPE_SEGMENTS`); 12 is the smallest count
  that comes to rest. The Amiga could not afford a chain at all
  (`src/platform/amiga/mechanisms/rigidrope.c`), and longer pieces mean fewer blits.
- **Everywhere:** the knot stays upright instead of turning with the rope
  ([rope](ROPE.md)).

## Game rules

- **Health:** the original counts health in quarter hearts. The consoles use a fixed
  maximum of 100 (`max_health` in `tools/campaign_assets.py`). A heart refills health
  but does not raise the maximum (#157).
- **Far enemies rest:** rats, blobs and orbs stand still while more than 384 pixels
  across or 288 up or down from the player. Shooters keep firing everywhere. The
  original updates every enemy in the room ([architecture](ARCHITECTURE.md)).
- **Simplified scenes:** timed lever camera moves happen at once, the monk does not
  fade, the headtorch turns on when picked up ([status](STATUS.md)).
- **Mechanism limits:** the moveable box moves in pixel steps and does not slide on; the
  crusher's block cannot be stood on; spike balls hang on straight links; no camera shake
  ([porting backlog](PORTING_BACKLOG.md)).
- **Audio:** tracked modules in place of the recorded music, switched without crossfades;
  the original sound effects ([architecture](ARCHITECTURE.md#music)).

## Not ported because the opening does not use them

These exist in the original but appear in none of the 26 opening rooms:

- **Wall insects and the anglerfish boss:** their behaviour is in shared code and tested
  against the original (#155, #158), but no console draws them yet.
- **Homing projectiles:** only the anglerfish fires them. Best ported with its fight.
- **Water mines:** no map places one.

## Open ideas

Not decided yet:

- **Mirror the sword frames on the Amiga.** Store only the right-facing sword frames and
  mirror them like the normal ones. About 45 KB less in every sword room. To measure: the
  cost of mirroring on the A500 when the player turns.
- **Sword swimming only where there is water.** Load the 13 sword swim frames per side
  only in water rooms, as the normal swim frames already are.
- **Shorter sword jump.** Use the same 2 jump frames as the normal player instead of 7.
  Saves memory but looks choppier. A look decision, still open.
